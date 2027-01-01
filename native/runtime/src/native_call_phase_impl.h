// SPDX-License-Identifier: GPL-3.0-or-later
// Included only by loader.cpp after its dispatch tables. Passive observer;
// never owns CPU state, target lifetime, scheduling, or guest synchronization.
namespace call_phase {
namespace {
struct Config {
    Sites sites;
    ContextFilter context;
    StateSelection state;
    uint64_t first = 9000, last = 12600, every = 127, limit = 32;
    uint64_t callback_caller{};
    bool on = false;
};
const Config& config() {
    static const Config value = [] {
        Config c;
        const auto* flag = std::getenv("NX_CPU_PHASE_PROFILE");
        if (!flag || std::strcmp(flag, "1")) return c;
        const auto* sites = std::getenv("NX_CPU_PHASE_SITES");
        auto option = [](const char* name, uint64_t& value) {
            const auto* text = std::getenv(name);
            return !text || number(text, value);
        };
        const auto* callback = std::getenv("NX_CPU_PHASE_CALLBACK_CALLER");
        if ((callback && (!number(callback, c.callback_caller, 16) || !c.callback_caller || (c.callback_caller & 3))) ||
            !sites || !parse(sites, c.sites) || !option("NX_CPU_PHASE_START", c.first) ||
            !option("NX_CPU_PHASE_STOP", c.last) || !option("NX_CPU_PHASE_EVERY", c.every) ||
            !option("NX_CPU_PHASE_LIMIT", c.limit) || c.last < c.first ||
            c.last - c.first > 100000 || !c.every || !c.limit || c.limit > 128) {
            log("call phase: disabled invalid configuration");
            return c;
        }
        const auto* reg = std::getenv("NX_CPU_PHASE_ROOT_REGISTER");
        const auto* offset = std::getenv("NX_CPU_PHASE_ROOT_OFFSET");
        const auto* values = std::getenv("NX_CPU_PHASE_ROOT_VALUES");
        if ((reg || offset || values) &&
            (!reg || !offset || !values || !parse_context(reg, offset, values, c.context))) {
            log("call phase: disabled invalid root context configuration");
            return c;
        }
        const auto* state_target = std::getenv("NX_CPU_PHASE_STATE_TARGET");
        const auto* state_offset = std::getenv("NX_CPU_PHASE_STATE_OFFSET");
        const auto* state_bytes = std::getenv("NX_CPU_PHASE_STATE_BYTES");
        if ((state_target || state_offset || state_bytes) &&
            (!c.callback_caller || !state_target || !state_offset || !state_bytes ||
             !parse_state(state_target, state_offset, state_bytes, c.state))) {
            log("call phase: disabled invalid callback state configuration");
            return c;
        }
        c.on = true;
        log("call phase: enabled sites=%zu first=%llu last=%llu every=%llu limit=%llu; inclusive wall/cycles/HLE, observer overhead, no scheduling changes",
            c.sites.count, (unsigned long long)c.first, (unsigned long long)c.last,
            (unsigned long long)c.every, (unsigned long long)c.limit);
        if (c.sites.values[0].any_target)
            log("call phase: wildcard root inventory; actual targets; per-thread/frame target/object/vptr observations, not incarnation IDs; global root cap=%llu",
                (unsigned long long)c.limit);
        if (c.context.count)
            log("call phase: root context filter register=%llu offset=%llx values=%zu; bounded VM read, passive metadata only",
                (unsigned long long)c.context.reg, (unsigned long long)c.context.offset, c.context.count);
        if (c.state.target)
            log("call phase: callback state target=%llx offset=%llx bytes=%llu capacity=32; before/after raw address observations with overhead, no lifetime or incarnation guarantee",
                (unsigned long long)c.state.target, (unsigned long long)c.state.offset, (unsigned long long)c.state.bytes);
        return c;
    }();
    return value;
}
struct HleCount { uint64_t target{}, calls{}; };
struct Result {
    uint64_t object{}, vptr{}, target{}, calls{}, wall{}, cycles{}, cpu_samples{}, hle_calls{}, hle_overflow{};
    bool readable = false, active = false, threw = false;
    std::array<HleCount, 128> hle{};
    size_t used{};
};
struct CallbackResult {
    uint64_t target{}, object{}, vptr{}, calls{}, wall{}, exclusive_wall{}, cycles{}, exclusive_cycles{}, cpu_samples{}, exclusive_cpu_samples{};
    uint64_t hle_calls{}, draw_calls{}, command_calls{}, input_calls{}, tick_calls{}, submit_calls{}, compute_calls{};
    unsigned max_depth{};
    bool readable{}, threw{};
};
struct Session {
    uint64_t id{}, frame{}, context{};
    std::array<Result, 8> results{};
    std::array<CallbackResult, 128> callbacks{};
    size_t callbacks_used{};
    uint64_t callbacks_dropped{};
    size_t states_used{};
    uint64_t states_dropped{};
};
struct StateResult {
    uint64_t object{}, vptr{};
    std::array<uint8_t, 256> before{}, after{};
    unsigned depth{};
    bool before_readable{}, after_readable{}, threw{};
};
// Separate storage avoids clearing these spans for ordinary phase-only roots.
thread_local std::array<StateResult, 32> state_results;
thread_local Session session;
thread_local uint64_t last_frame = UINT64_MAX;
struct RootKey {
    uint64_t target{}, object{}, vptr{}, context{};
    bool readable{};
    bool operator==(const RootKey&) const = default;
};
thread_local std::array<RootKey, 128> root_keys;
thread_local size_t root_keys_used{};
thread_local uint64_t root_keys_frame = UINT64_MAX;
thread_local unsigned wildcard_depth{};
std::atomic<uint64_t> roots{0};
uint64_t reserve() {
    auto previous = roots.load(std::memory_order_relaxed);
    while (previous < config().limit) {
        if (roots.compare_exchange_weak(previous, previous + 1, std::memory_order_relaxed)) return previous + 1;
    }
    return 0;
}
template<class Snapshot> void object_snapshot(Snapshot& result, uint64_t object) {
    result.object = object;
    if (!object || (object & 7) || object > UINT64_MAX - 8) return;
    const auto region = vm_query(object);
    if (!(region.perm & 1) || object < region.addr || region.size < 8 ||
        object - region.addr > region.size - 8) return;
    std::memcpy(&result.vptr, reinterpret_cast<const void*>(object), 8);
    result.readable = true;
}
bool context_match(const CPU& cpu, const ContextFilter& filter, uint64_t& value) {
    const auto base = cpu.x[filter.reg];
    if (!base || (base & 7) || base > UINT64_MAX - filter.offset) return false;
    const auto address = base + filter.offset;
    if (address > UINT64_MAX - 8) return false;
    const auto region = vm_query(address);
    if (!(region.perm & 1) || address < region.addr || region.size < 8 ||
        address - region.addr > region.size - 8) return false;
    std::memcpy(&value, reinterpret_cast<const void*>(address), 8);
    return filter.contains(value);
}
bool state_snapshot(uint64_t object, const StateSelection& selection, std::array<uint8_t, 256>& bytes) {
    if (!object || (object & 3) || object > UINT64_MAX - selection.offset) return false;
    const auto address = object + selection.offset;
    if (address > UINT64_MAX - selection.bytes) return false;
    const auto region = vm_query(address);
    if (!(region.perm & 1) || address < region.addr || region.size < selection.bytes ||
        address - region.addr > region.size - selection.bytes) return false;
    std::memcpy(bytes.data(), reinterpret_cast<const void*>(address), static_cast<size_t>(selection.bytes));
    return true;
}
class CallbackScope {
    inline static thread_local CallbackScope* current{};
    CallbackScope* parent{};
    size_t index = 128;
    size_t state_index = 32;
    uint64_t started{}, cycles{}, children_wall{}, children_cycles{};
    unsigned depth{};
    int exceptions{};
    bool cpu_valid{}, children_cpu_valid = true;
public:
    CallbackScope(CPU& cpu, uint64_t target) {
        if (!session.id || !config().callback_caller || cpu.x[30] != config().callback_caller) return;
        Result object;
        object_snapshot(object, cpu.x[0]);
        size_t i = 0;
        while (i < session.callbacks_used) {
            const auto& row = session.callbacks[i];
            if (row.target == target && row.object == object.object && row.vptr == object.vptr && row.readable == object.readable) break;
            ++i;
        }
        if (i == session.callbacks_used) {
            if (i == session.callbacks.size()) { ++session.callbacks_dropped; return; }
            auto& row = session.callbacks[session.callbacks_used++];
            row.target = target; row.object = object.object; row.vptr = object.vptr; row.readable = object.readable;
        }
        index = i;
        parent = current;
        depth = parent ? parent->depth + 1 : 0;
        current = this;
        ++session.callbacks[index].calls;
        session.callbacks[index].max_depth = std::max(depth, session.callbacks[index].max_depth);
        exceptions = std::uncaught_exceptions();
        cpu_valid = read_thread_cycles(cycles);
        started = perf::now();
        if (target == config().state.target) {
            if (session.states_used == state_results.size()) ++session.states_dropped;
            else {
                state_index = session.states_used++;
                auto& state = state_results[state_index];
                state = {};
                state.object = object.object; state.vptr = object.vptr; state.depth = depth;
                state.before_readable = state_snapshot(state.object, config().state, state.before);
            }
        }
    }
    CallbackScope(const CallbackScope&) = delete;
    CallbackScope& operator=(const CallbackScope&) = delete;
    ~CallbackScope() {
        if (index == 128) return;
        if (state_index != 32) {
            auto& state = state_results[state_index];
            state.after_readable = state_snapshot(state.object, config().state, state.after);
            state.threw = std::uncaught_exceptions() > exceptions;
        }
        const auto wall = perf::now() - started;
        uint64_t after = 0;
        const bool valid = read_thread_cycles(after) && cpu_valid && after >= cycles;
        auto& row = session.callbacks[index];
        row.wall += wall;
        row.exclusive_wall += wall > children_wall ? wall - children_wall : 0;
        if (valid) {
            ++row.cpu_samples;
            row.cycles += after - cycles;
            if (children_cpu_valid && after - cycles >= children_cycles) {
                ++row.exclusive_cpu_samples;
                row.exclusive_cycles += after - cycles - children_cycles;
            }
        }
        row.threw |= std::uncaught_exceptions() > exceptions;
        current = parent;
        if (parent) {
            parent->children_wall += wall;
            if (valid) parent->children_cycles += after - cycles;
            else parent->children_cpu_valid = false;
        }
    }
    static void hle(const char* name) {
        for (auto* scope = current; scope; scope = scope->parent) {
            auto& row = session.callbacks[scope->index];
            ++row.hle_calls;
            const std::string_view value(name);
            row.command_calls += value.starts_with("nvnCommandBuffer"); // Includes draw/compute calls.
            row.draw_calls += value.starts_with("nvnCommandBufferDraw");
            row.compute_calls += value == "nvnCommandBufferDispatchCompute";
            row.input_calls += value.starts_with("_ZN2nn3hid");
            row.tick_calls += value == "_ZN2nn2os13GetSystemTickEv";
            row.submit_calls += value == "nvnQueueSubmitCommands";
        }
    }
};
void hle(uint64_t target) {
    if (!session.id) return;
    const auto off = target - kThunkBase;
    if (off >= kThunkSize || off / 16 >= g_thunks.size()) return;
    CallbackScope::hle(g_thunks[off / 16].name.c_str());
    for (size_t i = 0; i < config().sites.count; ++i) {
        auto& r = session.results[i];
        if (!r.active) continue;
        ++r.hle_calls;
        size_t n = 0;
        while (n < r.used && r.hle[n].target != target) ++n;
        if (n == r.used) {
            if (r.used == r.hle.size()) { ++r.hle_overflow; continue; }
            r.hle[r.used++] = {target, 0};
        }
        ++r.hle[n].calls;
    }
}
void emit() {
    const auto& c = config();
    if (c.context.count)
        log("call phase context: v=1 root=%llu tid=%llu frame=%llu register=%llu offset=%llx value=%llx",
            (unsigned long long)session.id, (unsigned long long)profile_thread_id(),
            (unsigned long long)session.frame, (unsigned long long)c.context.reg,
            (unsigned long long)c.context.offset, (unsigned long long)session.context);
    for (size_t i = 0; i < c.sites.count; ++i) {
        const auto& r = session.results[i];
        log("call phase: v=1 root=%llu tid=%llu frame=%llu end_frame=%llu site=%zu caller=%llx target=%llx object=%llx vptr=%llx readable=%u calls=%llu wall_ns=%llu cpu_samples=%llu cycles=%llu hle_calls=%llu hle_kinds=%zu hle_overflow=%llu threw=%u",
            (unsigned long long)session.id, (unsigned long long)profile_thread_id(),
            (unsigned long long)session.frame, (unsigned long long)g_frame.load(std::memory_order_relaxed), i,
            (unsigned long long)c.sites.values[i].caller, (unsigned long long)(r.calls ? r.target : c.sites.values[i].target),
            (unsigned long long)r.object, (unsigned long long)r.vptr, r.readable ? 1u : 0u,
            (unsigned long long)r.calls, (unsigned long long)r.wall, (unsigned long long)r.cpu_samples,
            (unsigned long long)r.cycles, (unsigned long long)r.hle_calls, r.used,
            (unsigned long long)r.hle_overflow, r.threw ? 1u : 0u);
        for (size_t n = 0; n < r.used; ++n) {
            const auto& count = r.hle[n];
            const auto& thunk = g_thunks[(count.target - kThunkBase) / 16];
            log("call phase hle: root=%llu site=%zu target=%llx calls=%llu name=%s",
                (unsigned long long)session.id, i, (unsigned long long)count.target,
                (unsigned long long)count.calls, thunk.name.c_str());
        }
    }
    if (c.callback_caller) {
        log("call phase callback summary: root=%llu entries=%zu dropped_calls=%llu capacity=128; per-root address/vptr observations, not resource incarnation IDs; HLE inclusive; command counts include draws/compute",
            (unsigned long long)session.id, session.callbacks_used, (unsigned long long)session.callbacks_dropped);
        for (size_t i = 0; i < session.callbacks_used; ++i) {
            const auto& r = session.callbacks[i];
            log("call phase callback: v=1 root=%llu tid=%llu frame=%llu index=%zu caller=%llx target=%llx object=%llx vptr=%llx readable=%u calls=%llu wall_ns=%llu exclusive_ns=%llu cpu_samples=%llu cycles=%llu exclusive_cpu_samples=%llu exclusive_cycles=%llu hle_calls=%llu draw_calls=%llu command_calls=%llu input_calls=%llu tick_calls=%llu submit_calls=%llu compute_calls=%llu max_depth=%u threw=%u",
                (unsigned long long)session.id, (unsigned long long)profile_thread_id(), (unsigned long long)session.frame, i,
                (unsigned long long)c.callback_caller, (unsigned long long)r.target, (unsigned long long)r.object,
                (unsigned long long)r.vptr, r.readable ? 1u : 0u, (unsigned long long)r.calls,
                (unsigned long long)r.wall, (unsigned long long)r.exclusive_wall, (unsigned long long)r.cpu_samples,
                (unsigned long long)r.cycles, (unsigned long long)r.exclusive_cpu_samples, (unsigned long long)r.exclusive_cycles, (unsigned long long)r.hle_calls,
                (unsigned long long)r.draw_calls, (unsigned long long)r.command_calls, (unsigned long long)r.input_calls,
                (unsigned long long)r.tick_calls, (unsigned long long)r.submit_calls, (unsigned long long)r.compute_calls,
                r.max_depth, r.threw ? 1u : 0u);
        }
    }
    if (c.state.target) {
        log("call phase state summary: root=%llu entries=%zu dropped_calls=%llu capacity=32; raw byte observations, not lifetime or incarnation IDs",
            (unsigned long long)session.id, session.states_used, (unsigned long long)session.states_dropped);
        for (size_t i = 0; i < session.states_used; ++i) {
            const auto& state = state_results[i];
            auto hex = [&](const std::array<uint8_t, 256>& bytes, bool readable) {
                std::array<char, 513> text{};
                if (!readable) { text[0] = '-'; return text; }
                constexpr char digits[] = "0123456789abcdef";
                for (size_t n = 0; n < c.state.bytes; ++n) {
                    text[n * 2] = digits[bytes[n] >> 4];
                    text[n * 2 + 1] = digits[bytes[n] & 15];
                }
                return text;
            };
            const auto before = hex(state.before, state.before_readable);
            const auto after = hex(state.after, state.after_readable);
            log("call phase state: v=1 root=%llu tid=%llu frame=%llu index=%zu target=%llx object=%llx vptr=%llx offset=%llx bytes=%llu before_readable=%u after_readable=%u depth=%u threw=%u before=%s after=%s",
                (unsigned long long)session.id, (unsigned long long)profile_thread_id(), (unsigned long long)session.frame, i,
                (unsigned long long)c.state.target, (unsigned long long)state.object, (unsigned long long)state.vptr,
                (unsigned long long)c.state.offset, (unsigned long long)c.state.bytes,
                state.before_readable ? 1u : 0u, state.after_readable ? 1u : 0u, state.depth, state.threw ? 1u : 0u,
                before.data(), after.data());
        }
    }
}
class Scope {
    size_t site = 8;
    uint64_t started{}, cycles{};
    int exceptions{};
    bool cpu_valid = false;
    bool wildcard_entry = false;
public:
    Scope(CPU& cpu, uint64_t target) {
        const auto& c = config();
        if (!c.on) return;
        if (c.sites.values[0].any_target && matches(c.sites.values[0], cpu.x[30], target)) {
            wildcard_entry = true;
            // Even an unrecorded outer dispatch owns its nested tail calls.
            // Retain this guard through dedup, window/cap rejection and throws.
            if (wildcard_depth++ != 0) return;
        }
        // Unsampled dispatch only compares the configured root. Inner sites
        // are inspected during an already-owned sampled root, not every call.
        if (!session.id && !matches(c.sites.values[0], cpu.x[30], target)) return;
        size_t index = 0;
        while (index < c.sites.count &&
            !matches(c.sites.values[index], cpu.x[30], target)) ++index;
        if (index == c.sites.count) return;
        if (!session.id) {
            if (index) return;
            const auto frame = g_frame.load(std::memory_order_relaxed);
            if (!sampled(frame, c.first, c.last, c.every) || roots.load(std::memory_order_relaxed) >= c.limit) return;
            RootKey key{target};
            if (c.context.count && !context_match(cpu, c.context, key.context)) return;
            if (c.sites.values[0].any_target) {
                if (root_keys_frame != frame) { root_keys_frame = frame; root_keys_used = 0; }
                object_snapshot(key, cpu.x[0]);
                for (size_t i = 0; i < root_keys_used; ++i) if (root_keys[i] == key) return;
                if (root_keys_used == root_keys.size()) return;
            } else {
                if (last_frame == frame) return;
                last_frame = frame;
            }
            const auto id = reserve();
            if (!id) return;
            if (c.sites.values[0].any_target) root_keys[root_keys_used++] = key;
            session = {};
            session.id = id;
            session.frame = frame;
            session.context = key.context;
            if (c.sites.values[0].any_target) {
                session.results[0].object = key.object;
                session.results[0].vptr = key.vptr;
                session.results[0].readable = key.readable;
            }
        } else if (!index || session.results[index].active) {
            // A tail call retains LR; recursive calls must not replace the
            // owning root or double-count a currently open inclusive phase.
            return;
        }
        site = index;
        auto& result = session.results[site];
        if (!result.calls) {
            if (site || !c.sites.values[0].any_target) object_snapshot(result, cpu.x[0]);
            result.target = target;
        }
        ++result.calls;
        result.active = true;
        exceptions = std::uncaught_exceptions();
        cpu_valid = read_thread_cycles(cycles);
        started = perf::now();
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    ~Scope() {
        if (wildcard_entry) --wildcard_depth;
        if (site == 8) return;
        const auto wall = perf::now() - started;
        uint64_t after = 0;
        const auto valid = read_thread_cycles(after) && cpu_valid && after >= cycles;
        auto& result = session.results[site];
        result.wall += wall;
        if (valid) { ++result.cpu_samples; result.cycles += after - cycles; }
        result.active = false;
        result.threw |= std::uncaught_exceptions() > exceptions;
        if (!site) { emit(); session.id = 0; }
    }
};
}  // namespace
}  // namespace call_phase
