// Kernel diagnostics: the hang report (no frame for 5 s, or a dump_threads file in the data folder), the host
// profiler request (a profile file), the stall sampler (NX_THREAD_DUMP_AT, stalls over 100 ms) and guest backtraces.
// Split from kernel.cpp (700-line rule); the state it reads is kernel_state.h.
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "kernel_state.h"
#include "platform.h"
#include "native_frame_context.h"
#include "native_measurement.h"
#include "nvn/native_guest_span.h"

namespace nx {

using namespace kstate;

static uint32_t load32(uint64_t a) { return __atomic_load_n(reinterpret_cast<uint32_t*>(a), __ATOMIC_SEQ_CST); }
// Guest call stack from the AArch64 frame records (x29 -> [prev x29, lr]).
void backtrace(CPU& c) {
    log("  at lr %s", describe(c.x[30]).c_str());
    uint64_t fp = c.x[29];
    for (int k = 0; k < 24 && fp && (fp & 7) == 0; k++) {
        const VmInfo v = vm_query(fp);
        if (v.state == kMemFree) break;
        uint64_t lr = ld<uint64_t>(fp + 8);
        if (!lr) break;
        log("  #%-2d %s  (fp %llx)", k, describe(lr).c_str(), (unsigned long long)fp);
        fp = ld<uint64_t>(fp);
    }
}

namespace frame_context {
namespace {
struct Config {
    bool on = false;
    uint64_t first = 3600, last = 5400, every = 127, limit = 1024;
};
const Config& config() {
    static const Config value = [] {
        Config c;
        const char* flag = std::getenv("NX_FRAME_CONTEXT");
        if (!flag || std::strcmp(flag, "1")) return c;
        auto parse = [](const char* name, uint64_t& number) {
            const char* text = std::getenv(name);
            if (!text) return true;
            const auto result = std::from_chars(text, text + std::strlen(text), number);
            return result.ec == std::errc{} && result.ptr == text + std::strlen(text);
        };
        if (!parse("NX_FRAME_CONTEXT_START", c.first) || !parse("NX_FRAME_CONTEXT_STOP", c.last) ||
            !parse("NX_FRAME_CONTEXT_EVERY", c.every) || !parse("NX_FRAME_CONTEXT_LIMIT", c.limit) ||
            c.last < c.first || c.last - c.first > 100000 || !c.every || c.limit < 2 || c.limit > 8192) {
            log("frame context: disabled invalid configuration");
            return c;
        }
        c.on = true;
        log("frame context: enabled first %llu last %llu every %llu limit %llu stack-records 16 wait-sites 8; v2 svc/owner/tag/handle/blocking-path; diagnostic overhead; completed-frame IDs",
            (unsigned long long)c.first, (unsigned long long)c.last,
            (unsigned long long)c.every, (unsigned long long)c.limit);
        return c;
    }();
    return value;
}
std::atomic<uint64_t> record_count{0};
std::atomic<bool> exhausted{false};
struct Owner {
    CPU* cpu = nullptr;
    uint64_t initial_sp{}, present_frame = UINT64_MAX, wait_frame = UINT64_MAX;
    struct Site { uint64_t mutex{}, key{}, lr{}; uint32_t svc{}; };
    std::array<Site, 8> sites{};
    size_t sites_used{};
    bool sites_capped = false;
    WaitToken active{};
};
thread_local Owner owner;
bool sampled(uint64_t frame) {
    const auto& c = config();
    return c.on && !exhausted.load(std::memory_order_relaxed) &&
        frame >= c.first && frame <= c.last && (frame - c.first) % c.every == 0;
}
uint64_t reserve(uint64_t count) {
    auto previous = record_count.load(std::memory_order_relaxed);
    for (;;) {
        if (count > config().limit - previous) {
            if (!exhausted.exchange(true, std::memory_order_relaxed))
                log("frame context: truncated limit %llu records %llu", (unsigned long long)config().limit,
                    (unsigned long long)previous);
            return 0;
        }
        if (record_count.compare_exchange_weak(previous, previous + count, std::memory_order_relaxed))
            return previous + 1;
    }
}
void emit(CPU& cpu, const char* kind, uint64_t id, uint64_t pair, uint64_t frame,
          uint64_t started, uint64_t mutex, uint64_t key, uint32_t result,
          uint32_t svc = 0, uint32_t lock_owner = 0, uint32_t tag = 0, int blocking_path = -1) {
    const auto* thread = self_thread();
    const bool owned = thread && &thread->ctx == &cpu && owner.cpu == &cpu;
    const auto top = owned ? owner.initial_sp : 0;
    const auto stack = capture(cpu.x[30], cpu.x[29], cpu.x[31], top,
        [](uint64_t address, std::array<uint64_t, 2>& record) {
            if (!nvn::native_guest_span(address, sizeof(record), 1)) return false;
            std::memcpy(record.data(), reinterpret_cast<const void*>(address), sizeof(record));
            return true;
        });
    static constexpr const char* stops[] = {"complete", "zero-lr", "unbound-stack", "alignment",
        "outside-stack", "unreadable", "non-increasing", "limit"};
    char pcs[17 * 18 + 1]{};
    size_t used = 0;
    for (size_t i = 0; i < stack.count; ++i)
        used += size_t(std::snprintf(pcs + used, sizeof(pcs) - used, "%s%llx", i ? "," : "",
                                   (unsigned long long)stack.pcs[i]));
    const auto now = plat::monotonic_ns();
    log("frame context: %s id %llu pair %llu frame %llu epoch %llu ns %llu elapsed %llu guest %llx tid %lld handle %x entry %llx mutex %llx key %llx svc %x owner %x tag %x blocking %d result %x sp %llx fp %llx top %llx stop %s pcs %s",
        kind, (unsigned long long)id, (unsigned long long)pair, (unsigned long long)frame,
        (unsigned long long)measurement::present_epoch.load(std::memory_order_relaxed),
        (unsigned long long)now, (unsigned long long)(started && now >= started ? now - started : 0),
        (unsigned long long)(thread ? thread->id : 0), (long long)plat::current_thread_id(),
        thread ? thread->handle : 0, (unsigned long long)(thread ? thread->entry : 0), (unsigned long long)mutex,
        (unsigned long long)key, svc, lock_owner, tag, blocking_path, result,
        (unsigned long long)cpu.x[31], (unsigned long long)cpu.x[29],
        (unsigned long long)top, stops[size_t(stack.stop)], pcs);
}
}  // namespace

bool enabled() { return config().on; }
void bind(CPU& cpu) {
    owner = Owner{};
    owner.cpu = &cpu;
    owner.initial_sp = cpu.x[31];
}
void present(CPU& cpu) {
    const auto frame = g_frame.load(std::memory_order_relaxed);
    if (!sampled(frame) || owner.present_frame == frame) return;
    owner.present_frame = frame;
    if (const auto id = reserve(1)) emit(cpu, "present", id, 0, frame, 0, 0, 0, 0);
}
WaitToken wait_begin(CPU& cpu, uint64_t mutex, uint64_t key, uint32_t svc, uint32_t lock_owner, uint32_t tag) {
    const auto frame = g_frame.load(std::memory_order_relaxed);
    if (!sampled(frame) || owner.active.id) return {};
    if (owner.wait_frame != frame) {
        owner.wait_frame = frame;
        owner.sites_used = 0;
        owner.sites_capped = false;
    }
    for (size_t i = 0; i < owner.sites_used; ++i)
        if (owner.sites[i].mutex == mutex && owner.sites[i].key == key &&
            owner.sites[i].lr == cpu.x[30] && owner.sites[i].svc == svc) return {};
    if (owner.sites_used == owner.sites.size()) {
        if (!owner.sites_capped) {
            log("frame context: wait-sites-capped frame %llu tid %lld limit 8",
                (unsigned long long)frame, (long long)plat::current_thread_id());
            owner.sites_capped = true;
        }
        return {};
    }
    owner.sites[owner.sites_used++] = {mutex, key, cpu.x[30], svc};
    const auto id = reserve(2);  // Completion is reserved too, even if retirement crosses the window or cap.
    if (!id) return {};
    owner.active = {id, frame, plat::monotonic_ns(), mutex, key, svc, lock_owner, tag};
    emit(cpu, svc == 0x1a ? "mutex-begin" : "wait-begin", id, id, frame, 0, mutex, key, 0,
         svc, lock_owner, tag);
    return owner.active;
}
void wait_end(CPU& cpu, const WaitToken& token, uint32_t result, int blocking_path) {
    if (!token.id || owner.cpu != &cpu || !(token == owner.active)) return;
    emit(cpu, token.svc == 0x1a ? "mutex-end" : "wait-end", token.id + 1, token.id, token.frame,
         token.started, token.mutex, token.key, result, token.svc, token.owner, token.tag, blocking_path);
    owner.active = {};
}
}  // namespace frame_context


// ---- hang report: when frames stop for a while, log what every guest thread is doing --------------------------

static void report_threads() {
    std::vector<std::shared_ptr<KThread>> all;
    {
        std::lock_guard al(g_all_lock);
        for (auto& w : g_all)
            if (auto t = w.lock()) all.push_back(t);
    }
    // The wait lists are read under the kernel lock when it can be had; a thread stuck holding it is itself news.
    std::unique_lock lk(g_k, std::defer_lock);
    for (int k = 0; k < 100 && !lk.try_lock(); k++) plat::sleep_ns(10'000'000);
    if (!lk.owns_lock()) log("hang: kernel lock held by someone, reading without it");
    auto in = [](const std::vector<KThread*>& v, KThread* t) { return std::find(v.begin(), v.end(), t) != v.end(); };
    for (auto& t : all) {
        if (!t->started || t->exited) continue;
        const char* state = "running (guest code or a host call)";
        uint64_t on = 0;
        if (lk.owns_lock() && in(g_mutex_waiters, t.get())) {
            state = "waits for mutex";
            on = t->wait_mutex;
        } else if (lk.owns_lock() && in(g_cv_waiters, t.get())) {
            state = "waits on condvar";
            on = t->wait_key;
        } else if (lk.owns_lock() && in(g_addr_waiters, t.get())) {
            state = "waits on address";
            on = t->wait_addr;
        }
        log("hang: thread %llx (handle %x, entry %s): %s %llx", (unsigned long long)t->id, t->handle,
            describe(t->entry).c_str(), state, (unsigned long long)on);
        if (on && std::strcmp(state, "waits for mutex") == 0)
            log("  mutex word %08x (owner handle %x)", load32(on), load32(on) & ~kHandleWaitMask);
        backtrace(t->ctx);
    }
}

static void watchdog(void*) {
    uint64_t last = 0, since = plat::monotonic_ns();
    bool reported = false;
    for (;;) {
        plat::sleep_ns(1'000'000'000);
        // On request: a file named dump_threads in the data folder (e.g. adb shell touch .../dump_threads). Frames
        // can keep coming while the game's logic is stuck (the render thread is separate).
        std::string req = plat::data_root() + "/dump_threads";
        if (FILE* f = plat::fopen_utf8(req, "rb")) {
            std::fclose(f);
            std::remove(req.c_str());
            log("hang: thread dump requested");
            report_threads();
        }
        // A file named profile (optionally holding a number of seconds): sample every guest thread's host pc into
        // profile.txt next to it.
        req = plat::data_root() + "/profile";
        if (FILE* f = plat::fopen_utf8(req, "rb")) {
            int seconds = 10;
            if (std::fscanf(f, "%d", &seconds) != 1 || seconds <= 0) seconds = 10;
            std::fclose(f);
            std::remove(req.c_str());
            std::vector<int64_t> tids;
            std::vector<const uint64_t*> lrs;
            std::vector<std::shared_ptr<KThread>> keep;  // alive while sampled
            {
                std::lock_guard al(g_all_lock);
                for (auto& w : g_all)
                    if (auto t = w.lock(); t && t->host_tid && !t->exited) {
                        tids.push_back(t->host_tid);
                        lrs.push_back(&t->ctx.x[30]);
                        keep.push_back(t);
                        log("profile: thread %llx is host tid %lld (entry %s)", (unsigned long long)t->id,
                            (long long)t->host_tid, describe(t->entry).c_str());
                    }
            }
            log("profile: sampling %zu threads for %d s", tids.size(), seconds);
            bool ok = plat::profile(tids.data(), lrs.data(), tids.size(), seconds, plat::data_root() + "/profile.txt");
            log("profile: %s", ok ? "written to profile.txt" : "not available on this platform");
        }
        uint64_t f = g_frame, now = plat::monotonic_ns();
        if (f != last || plat::window_minimized()) {
            last = f;
            since = now;
            reported = false;
            continue;
        }
        if (f && !reported && now - since > 5'000'000'000ull) {
            reported = true;
            log("hang: no frame for 5 s after frame %llu; threads (two samples, 1 s apart):", (unsigned long long)f);
            report_threads();
            plat::sleep_ns(1'000'000'000);
            log("hang: second sample");
            report_threads();
        }
    }
}


// Stalls: while no frame comes for more than 60 ms, sample where every guest thread is (its lr, every 5 ms); a
// stall over 100 ms is logged with each thread's most frequent place, to tell what the frame waited for.
// NX_THREAD_DUMP_AT=<seconds>: once, every guest thread's call chain (frame-pointer walk), to see what a stuck game
// waits for.
static void dump_threads() {
    std::lock_guard al(g_all_lock);
    for (auto& w : g_all) {
        auto t = w.lock();
        if (!t || !t->started || t->exited) continue;
        std::string chain = describe(t->ctx.x[30]);
        uint64_t fp = t->ctx.x[29];
        for (int k = 0; k < 12 && fp && (fp & 7) == 0 && fp >= kModuleBase; k++) {
            uint64_t lr = ld<uint64_t>(fp + 8);
            if (!lr) break;
            chain += " < " + describe(lr);
            uint64_t next = ld<uint64_t>(fp);
            if (next <= fp) break;
            fp = next;
        }
        log("threads: %llx %s", (unsigned long long)t->id, chain.c_str());
    }
}

static void stall_sampler(void*) {
    // The watchdog remains active. Disable expensive per-frame stall diagnostics
    // separately when measuring the renderer rather than investigating a hang.
    const auto* stall_log = std::getenv("NX_STALL_LOG");
    if (stall_log && stall_log[0]=='0') return;
    static const char* dump_env = std::getenv("NX_THREAD_DUMP_AT");
    uint64_t dump_at = dump_env ? plat::monotonic_ns() + uint64_t(std::atof(dump_env) * 1e9) : 0;
    uint64_t last_frame = 0, since = plat::monotonic_ns();
    std::map<std::pair<uint64_t, uint64_t>, uint32_t> hits;  // (thread id, guest lr) -> samples
    for (;;) {
        plat::sleep_ns(5'000'000);
        uint64_t f = g_frame, now = plat::monotonic_ns();
        if (dump_at && now >= dump_at) dump_threads(), dump_at = 0;
        if (f != last_frame || plat::window_minimized()) {
            uint64_t ms = (now - since) / 1'000'000;
            if (last_frame && ms > 100 && !hits.empty()) {
                log("stall: %llu ms without a frame after frame %llu; where the threads were:", (unsigned long long)ms,
                    (unsigned long long)last_frame);
                std::map<uint64_t, std::pair<uint64_t, uint32_t>> top;  // thread -> (lr, samples)
                std::map<uint64_t, uint32_t> total;
                for (auto& [k, n] : hits) {
                    total[k.first] += n;
                    if (n > top[k.first].second) top[k.first] = {k.second, n};
                }
                for (auto& [id, t] : top)
                    log("  thread %llx: %s (%u of %u samples)", (unsigned long long)id, describe(t.first).c_str(),
                        t.second, total[id]);
            }
            hits.clear();
            last_frame = f;
            since = now;
            continue;
        }
        if (!f || now - since < 60'000'000) continue;
        std::lock_guard al(g_all_lock);
        for (auto& w : g_all)
            if (auto t = w.lock(); t && t->started && !t->exited) hits[{t->id, t->ctx.x[30]}]++;
    }
}

void kernel_init() {
    plat::start_thread(watchdog, nullptr, 1ull << 20);
    plat::start_thread(stall_sampler, nullptr, 1ull << 20);
}

}  // namespace nx
