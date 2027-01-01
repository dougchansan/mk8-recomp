#include <atomic>
#include "native_perf.h"
// Module loader and dynamic linker (what rtld does on Horizon), indirect-call dispatch and HLE thunks.
#include <algorithm>
#include <cstdarg>
#include <cstring>
#include <cstdio>
#include <fstream>
#include <exception>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <nx/runtime.h>

#include "platform.h"
#include "mk8_focus_policy.h"
#include "native_cpu_cycles.h"
#include "native_call_phase.h"

namespace nx {

bool g_trace = false;
std::atomic<uint64_t> g_frame{0};

namespace {

std::mutex g_log_lock;
FILE* g_log_file = nullptr;

std::vector<LoadedModule> g_modules;
std::unordered_map<std::string, uint64_t> g_exports;

struct Thunk {
    std::string name;
    HleFn fn;
};
std::vector<Thunk> g_thunks;
std::unordered_map<std::string, uint64_t> g_thunk_by_name;

std::unordered_map<std::string, HleFn>& registry() {
    static std::unordered_map<std::string, HleFn> r;
    return r;
}

thread_local const char* t_missing_name = nullptr;

struct CallCost { uint64_t samples{}, cycles{}, cpu_samples{}, wall_ns{}; };
thread_local std::unordered_map<uint64_t,CallCost> call_costs;
thread_local uint32_t call_sample_count = 0;
thread_local uint64_t call_report_frame = 0, call_samples_dropped = 0;
class CallProfile {
    uint64_t target{}, started{}, cycles{};
    bool cpu_valid = false;
public:
    explicit CallProfile(uint64_t address) : target(address) {
        static const bool on = [] { const auto* e=std::getenv("NX_CPU_CALL_PROFILE");return e&&e[0]=='1'; }();
        if (!on || ++call_sample_count != 4093) return;
        call_sample_count=0;
        cpu_valid=read_thread_cycles(cycles);
        started=perf::now();
    }
    ~CallProfile() {
        if (!started) return;
        const auto wall=perf::now()-started;
        uint64_t after=0;const bool valid=read_thread_cycles(after)&&cpu_valid&&after>=cycles;
        auto found=call_costs.find(target);
        if(found==call_costs.end()&&call_costs.size()>=4096)++call_samples_dropped;
        else{
            auto& cost=call_costs[target];++cost.samples;cost.wall_ns+=wall;
            if(valid){cost.cycles+=after-cycles;++cost.cpu_samples;}
        }
        const auto frame=g_frame.load(std::memory_order_relaxed);
        if(frame-call_report_frame<120)return;
        call_report_frame=frame;
        std::vector<std::pair<uint64_t,CallCost>> ranked(call_costs.begin(),call_costs.end());
        std::sort(ranked.begin(),ranked.end(),[](const auto& a,const auto& b){return a.second.cycles>b.second.cycles;});
        log("native CPU calls: tid=%llu frame=%llu stride=4093 targets=%zu dropped=%llu inclusive sampled cycles; no time conversion",
            (unsigned long long)profile_thread_id(),(unsigned long long)frame,ranked.size(),(unsigned long long)call_samples_dropped);
        for(size_t k=0;k<ranked.size()&&k<8;++k){const auto& [address,c]=ranked[k];
            log("native CPU call: tid=%llu target=%llx samples=%llu cpu_samples=%llu cycles=%llu wall_ms=%.3f",
                (unsigned long long)profile_thread_id(),(unsigned long long)address,(unsigned long long)c.samples,
                (unsigned long long)c.cpu_samples,(unsigned long long)c.cycles,double(c.wall_ns)/1e6);
        }
        call_costs.clear();call_samples_dropped=0;
    }
};

}  // namespace

// ---- logging --------------------------------------------------------------------------------------------------

void log(const char* fmt, ...) {
    perf::Scope perf_scope(perf::Region::Logging);
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    std::lock_guard lk(g_log_lock);
    if (!g_log_file) {
        const char* path = std::getenv("NX_LOG");
#if defined(__ANDROID__)
        std::string def = plat::data_root() + "/nx.log";  // next to the data, readable from the phone
#else
        std::string def = plat::data_root() + "/../nx.log";
#endif
        std::string file = path ? path : def;
        // Keep the previous session's log (a problem report should survive reopening the game).
        std::remove((file + ".prev").c_str());
        std::rename(file.c_str(), (file + ".prev").c_str());
        g_log_file = std::fopen(file.c_str(), "w");
        if (g_log_file) std::setvbuf(g_log_file, nullptr, _IOFBF, 65536);
    }
    static const bool stderr_enabled = [] { const auto* e = std::getenv("NX_LOG_STDERR"); return !e || e[0]!='0'; }();
    const bool critical_message = std::strncmp(buf, "FATAL:", 6)==0 || std::strncmp(buf, "CRASH:", 6)==0;
    if (stderr_enabled || critical_message) plat::log_line(buf);
    if (g_log_file) {
        std::fprintf(g_log_file, "%s\n", buf);
        static const bool buffered = [] { const auto* e = std::getenv("NX_BUFFERED_LOG"); return e && e[0]=='1'; }();
        static uint64_t last_flush = 0;
        const auto now = buffered ? perf::now() : 0;
        if (!buffered || critical_message || now-last_flush>=250000000ull) {
            std::fflush(g_log_file);
            last_flush = now;
        }
    }
}

void fatal(const char* fmt, ...) {
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    log("FATAL: %s", buf);
    plat::exit_process(1);
}

// ---- HLE registry ---------------------------------------------------------------------------------------------

HleRegistrar::HleRegistrar(const char* name, HleFn fn) { registry()[name] = fn; }

HleFn hle_lookup(const char* name) {
    auto it = registry().find(name);
    return it == registry().end() ? nullptr : it->second;
}

static void missing_stub(CPU& c) {
    // Name comes from the thunk that dispatched here.
    log("unsupported import called: %s (lr %s)", t_missing_name, describe(c.x[30]).c_str());
    fatal("unsupported import: %s", t_missing_name);
}

uint64_t hle_address_or(const char* name, HleFn fallback) {
    static std::mutex lock;  // NVN hands out procs by name at run time, from any thread
    std::lock_guard lk(lock);
    // Other threads index g_thunks while we add to it: never reallocate (one entry per 16 bytes of the region).
    if (g_thunks.capacity() < kThunkSize / 16) g_thunks.reserve(kThunkSize / 16);
    auto it = g_thunk_by_name.find(name);
    if (it != g_thunk_by_name.end()) return it->second;
    if (g_thunks.size() == kThunkSize / 16) fatal("out of HLE thunks");
    HleFn fn = hle_lookup(name);
    uint64_t addr = kThunkBase + g_thunks.size() * 16;
    g_thunks.push_back({name, fn ? fn : fallback});
    g_thunk_by_name[name] = addr;
    return addr;
}

uint64_t hle_address(const char* name) { return hle_address_or(name, missing_stub); }

const char* hle_current_name() { return t_missing_name; }

// ---- dispatch -------------------------------------------------------------------------------------------------

const LoadedModule* module_at(uint64_t addr) {
    for (auto& m : g_modules)
        if (addr - m.base < m.size) return &m;
    return nullptr;
}

std::string describe(uint64_t addr) {
    char buf[512];
    if (addr - kThunkBase < kThunkSize) {
        size_t i = (addr - kThunkBase) / 16;
        snprintf(buf, sizeof buf, "hle:%s", i < g_thunks.size() ? g_thunks[i].name.c_str() : "?");
        return buf;
    }
    const LoadedModule* m = module_at(addr);
    if (!m) {
        snprintf(buf, sizeof buf, "%llx", (unsigned long long)addr);
        return buf;
    }
    uint64_t off = addr - m->base;
    // Nearest preceding function symbol.
    const Symbol* best = nullptr;
    for (size_t k = 0; k < m->info->symbol_count; k++) {
        const Symbol& s = m->info->symbols[k];
        if (s.imported || s.type != 2 || s.value > off) continue;
        if (!best || s.value > best->value) best = &s;
    }
    if (best && off - best->value < 0x10000)
        snprintf(buf, sizeof buf, "%s+%llx (%s+%llx)", m->info->name, (unsigned long long)off, best->name,
                 (unsigned long long)(off - best->value));
    else
        snprintf(buf, sizeof buf, "%s+%llx", m->info->name, (unsigned long long)off);
    return buf;
}

void backtrace(CPU& c);

// Indirect calls (every blr of the game) look the target up here: the modules' text ranges in a small flat array.
struct FastModule {
    uint64_t base, text_size;
    const Fn* table;
};
FastModule g_fast[4];
size_t g_fast_count = 0;

bool compiled_callback_target(uint64_t target){
 if(auto* module=module_at(target)){const auto off=target-module->base;return !(off&3)&&off<module->info->text_size&&module->table[off/4];}
 const auto off=target-kThunkBase;return off<kThunkSize&&!(off&15)&&off/16<g_thunks.size()&&g_thunks[off/16].fn;
}
namespace {
[[gnu::noinline]] void trace_compiled_call(CPU& c, uint64_t t, Fn fn) {
    const char* codec_operation=nullptr;uint64_t codec_name=0;
    static const uint64_t master=find_symbol("_ZN7android9OMXMaster21makeComponentInstanceEPKcPK16OMX_CALLBACKTYPEPvPP17OMX_COMPONENTTYPE");
    static const uint64_t soft=find_symbol("_ZN7android13SoftOMXPlugin21makeComponentInstanceEPKcPK16OMX_CALLBACKTYPEPvPP17OMX_COMPONENTTYPE");
    static const uint64_t list=find_symbol("_ZNK7android14MediaCodecList15findCodecByNameEPKc");
    static const uint64_t proxy=find_symbol("_ZNK7android16BpMediaCodecList15findCodecByNameEPKc");
    static const uint64_t factory=find_symbol("_Z30SoftAVC_createSoftOMXComponentPKcPK16OMX_CALLBACKTYPEPvPP17OMX_COMPONENTTYPE");
    if(t==master)codec_operation="master-make",codec_name=c.x[1];
    else if(t==soft)codec_operation="soft-make",codec_name=c.x[1];
    else if(t==list||t==proxy)codec_operation="codec-list-find",codec_name=c.x[1];
    else if(t==factory)codec_operation="soft-avc-factory",codec_name=c.x[0];
    // These watched APIs take a live, NUL-terminated component name by contract.
    // Snapshot it before the original call can release its temporary String8.
    std::string codec_text;
    if(codec_operation&&codec_name)for(size_t n=0;n<64;++n){const auto ch=ld<uint8_t>(codec_name+n);if(!ch)break;codec_text+=char(ch);}
    fn(c);
    if(codec_operation)log("movie: native-call operation=%s component=%s result=%016llx",codec_operation,codec_text.c_str(),(unsigned long long)c.x[0]);
}

void dispatch(CPU& c, uint64_t t) {
    mk8_focus_gate();
    for (size_t k = 0; k < g_fast_count; k++) {
        const FastModule& m = g_fast[k];
        uint64_t off = t - m.base;
        if (off < m.text_size) [[likely]] {
            Fn fn = m.table[off >> 2];
            if (!fn) [[unlikely]] {
                for (int k = 0; k < 31; k += 4)
                    log("  x%-2d %016llx %016llx %016llx %016llx", k, (unsigned long long)c.x[k],
                        (unsigned long long)c.x[k + 1], (unsigned long long)c.x[k + 2],
                        (unsigned long long)(k + 3 < 31 ? c.x[k + 3] : c.x[31]));
                backtrace(c);
                fatal("call into the middle of a function: %s (lr %s)", describe(t).c_str(), describe(c.x[30]).c_str());
            }
            // NX_TRACE_PATCH=N: log the first N calls into the fourth module (a mod's subsdk1) with their caller.
            if (k == 3) [[unlikely]] {
                static const long budget = [] { const char* e = std::getenv("NX_TRACE_PATCH"); return e ? std::atol(e) : 0L; }();
                static std::atomic<long> seen{0};
                if (seen.load(std::memory_order_relaxed) < budget && seen.fetch_add(1) < budget)
                    log("patch: call %s (lr %s)", describe(t).c_str(), describe(c.x[30]).c_str());
            }
            static const bool trace_codec = std::getenv("NX_TRACE_CODEC") != nullptr;
            if (trace_codec) trace_compiled_call(c, t, fn);
            else fn(c);
            return;
        }
    }
    uint64_t off = t - kThunkBase;
    if (off < kThunkSize && off / 16 < g_thunks.size()) {
        const Thunk& th = g_thunks[off / 16];
        if (g_trace) log("hle %s", th.name.c_str());
        const char* prev = t_missing_name;
        t_missing_name = th.name.c_str();
        th.fn(c);
        t_missing_name = prev;
        return;
    }
    fatal("call to %llx (%s), lr %s", (unsigned long long)t, describe(t).c_str(), describe(c.x[30]).c_str());
}
[[gnu::noinline]] void profiled_call(CPU& c, uint64_t t) {
    CallProfile profile(t);
    dispatch(c, t);
}
}  // namespace

#include "native_call_phase_impl.h"

namespace {
[[gnu::noinline]] void observed_call(CPU& c, uint64_t target, unsigned mode) {
    call_phase::CallbackScope callback(c, target);
    call_phase::Scope phase(c, target);
    call_phase::hle(target);
    if (mode & 1) profiled_call(c, target);
    else dispatch(c, target);
}
}

void call(CPU& c, uint64_t t) {
    static const unsigned mode = [] {
        const auto* value = std::getenv("NX_CPU_CALL_PROFILE");
        return (value && value[0] == '1' ? 1u : 0u) | (call_phase::config().on ? 2u : 0u);
    }();
    if (mode) observed_call(c, t, mode);
    else dispatch(c, t);
}

// The first NX_PROBE_LIMIT (default 40) entries of each probed function, with caller, thread and first arguments.
void probe(CPU& c, uint64_t pc) {
    static const long limit = [] { const char* e = std::getenv("NX_PROBE_LIMIT"); return e ? std::atol(e) : 40L; }();
    static std::mutex m;
    static std::unordered_map<uint64_t, long> seen;
    {
        std::lock_guard lk(m);
        if (seen[pc]++ >= limit) return;
    }
    log("probe %s lr %s tid %lu x0 %llx x1 %llx", describe(pc).c_str(), describe(c.x[30]).c_str(),
        (unsigned long)plat::current_thread_id(), (unsigned long long)c.x[0], (unsigned long long)c.x[1]);
}

void trace_sp(CPU& c, uint64_t pc) {
    log("sp %llx x19 %llx at %s", (unsigned long long)c.x[31], (unsigned long long)c.x[19], describe(pc).c_str());
}

[[noreturn]] void unimpl(CPU& c, uint64_t pc, const char* what) {
    for (int k = 0; k < 31; k += 4)
        log("  x%-2d %016llx %016llx %016llx %016llx", k, (unsigned long long)c.x[k], (unsigned long long)c.x[k + 1],
            (unsigned long long)c.x[k + 2], (unsigned long long)(k + 3 < 32 ? c.x[k + 3] : 0));
    backtrace(c);
    fatal("unimplemented instruction at %s: %s (lr %s)", describe(pc).c_str(), what, describe(c.x[30]).c_str());
}

Fn replace_function(uint64_t addr, Fn fn) {
    const LoadedModule* m = module_at(addr);
    if (!m || addr - m->base >= m->info->text_size) return nullptr;
    return std::exchange(m->table[(addr - m->base) / 4], fn);
}

// ---- loading and linking --------------------------------------------------------------------------------------

uint64_t find_symbol(const char* name) {
    auto it = g_exports.find(name);
    return it == g_exports.end() ? 0 : it->second;
}

void load_modules(const ModuleInfo* const* mods, size_t count, const std::string& data_dir) {
    // Map every module first so symbols of all of them are known before relocating.
    for (size_t i = 0; i < count; i++) {
        const ModuleInfo* mi = mods[i];
        uint64_t image = mi->data + mi->data_size;
        uint64_t size = ((mi->bss + mi->bss_size) + 0xFFF) & ~0xFFFull;
        if (!commit(mi->base, size)) fatal("cannot commit module %s", mi->name);
        std::string path = data_dir + "/" + mi->name + ".bin";
        std::ifstream f(path, std::ios::binary);
        if (!f) fatal("missing %s (run tools/nso2bin.py)", path.c_str());
        f.read(reinterpret_cast<char*>(mi->base), std::streamsize(image));
        if (uint64_t(f.gcount()) != image) fatal("%s: expected %llx bytes", path.c_str(), (unsigned long long)image);
        vm_set(mi->base + mi->text, mi->text_size, kMemCode, 5);
        vm_set(mi->base + mi->ro, mi->ro_size, kMemCode, 1);
        vm_set(mi->base + mi->data, size - mi->data, kMemCodeData, 3);

        LoadedModule lm{mi, mi->base, size, new Fn[mi->text_size / 4]()};
        for (size_t k = 0; k < mi->func_count; k++) lm.table[mi->funcs[k].offset / 4] = mi->funcs[k].fn;
        g_modules.push_back(lm);
        if (g_fast_count < 4) g_fast[g_fast_count++] = {lm.base, mi->text_size, lm.table};

        for (size_t k = 0; k < mi->symbol_count; k++) {
            const Symbol& s = mi->symbols[k];
            if (s.imported || !s.name[0] || s.bind == 0) continue;  // skip locals
            auto it = g_exports.find(s.name);
            if (it == g_exports.end() || s.bind == 1)  // global beats weak; first global wins
                if (it == g_exports.end()) g_exports[s.name] = mi->base + s.value;
        }
        log("loaded %s at %llx (%llu functions, %llu relocs)", mi->name, (unsigned long long)mi->base,
            (unsigned long long)mi->func_count, (unsigned long long)mi->reloc_count);
    }

    size_t hle = 0, missing = 0, linked = 0;
    for (auto& lm : g_modules) {
        const ModuleInfo* mi = lm.info;
        for (size_t k = 0; k < mi->reloc_count; k++) {
            const Reloc& r = mi->relocs[k];
            uint64_t* slot = reinterpret_cast<uint64_t*>(lm.base + r.offset);
            if (r.type == R_AARCH64_RELATIVE) {
                *slot = lm.base + uint64_t(r.addend);
                continue;
            }
            if (r.type != R_AARCH64_GLOB_DAT && r.type != R_AARCH64_JUMP_SLOT && r.type != R_AARCH64_ABS64) {
                log("%s: relocation type %u at %llx not handled", mi->name, r.type, (unsigned long long)r.offset);
                continue;
            }
            const Symbol& s = mi->symbols[r.sym];
            uint64_t target = 0;
            if (s.type == 2 || s.imported) {
                if (hle_lookup(s.name)) {
                    target = hle_address(s.name);
                    hle++;
                }
            }
            if (!target) {
                target = find_symbol(s.name);
                if (target) linked++;
            }
            if (!target && !s.imported) target = lm.base + s.value;
            if (!target) {
                // Undefined ELF weak symbols resolve to zero. Strong functions retain a fatal diagnostic thunk.
                if (s.bind != 2 && (s.type == 2 || s.type == 0)) target = hle_address(s.name);
                missing++;
            }
            *slot = target + uint64_t(r.addend);
        }
    }
    log("linked: %zu to HLE, %zu across modules, %zu unresolved", hle, linked, missing);
}

}  // namespace nx
