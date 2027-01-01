#include "native_perf.h"
// The replay of recorded NVN command lists into a Vulkan command buffer (split from nvn_vk.cpp): render targets,
// clears, calls into other lists, copies; draws and state go to nvn_draw.cpp.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "nvn_draw_state.h"
#include "nvn_parallel.h"
#include "nvn_plan_fast.h"
#include "nvn_vk.h"
#include "native_recorded_shape.h"

namespace nx::nvn {
const std::vector<uint64_t>& texture_keys_at_memory(uint64_t memory);  // nvn_objects.cpp, under objects_lock

using namespace nx::vk;

bool native_copied_target_key(uint64_t);

namespace {
// The lists called during one submit, by handle (PHASE4.md C5): command_list() takes a mutex and walks a map, and a
// course frame calls hundreds of lists, each looked up twice (the dispatch count, then the replay). The first lookup
// of a handle in a submit is kept for the rest of it: a list re-recorded meanwhile on the game's recording thread
// is not mixed into a submit already being replayed. NX_CALL_TABLE=0: every call looks up.
std::unordered_map<uint64_t, std::shared_ptr<CmdList>> g_called;
uint64_t g_link_submit = 1;  // the submit being replayed, for CmdList::link_submit

// The list behind the `call`th CallList command of `list`: through its link (CmdList::links) when that holds. As with
// g_called, a list first used in this submit stays what the handle means for the rest of it, though it be dropped
// from the handle table meanwhile (its caller keeps it alive); one dropped before its first use is looked up, and
// found missing, as before. The dispatch count used to visit every list as the submit began and so kept those dropped
// between then and their first call; it no longer does (CmdList::dispatch_calls), so a link dropped since the submit
// began is taken here, by the count of drops at that time.
uint64_t g_drops_at_begin = 0;
}  // namespace

CmdList* submit_called_list(const CmdList& list, size_t call, uint64_t handle, std::shared_ptr<CmdList>& hold) {
    if (call < list.links.size()) {
        CmdList* l = list.links[call].get();
        if (l && l->link_submit == g_link_submit) return l;
        if (l && (l = linked_list(list, call))) {
            l->link_submit = g_link_submit;
            return l;
        }
        l = list.links[call].get();
        if (l && plan_fast(kPlanTree) && l->dropped_at.load(std::memory_order_relaxed) > g_drops_at_begin) {
            l->link_submit = g_link_submit;
            return l;
        }
    }
    return submit_command_list(handle, hold);
}

namespace {
void ahead(const void* p) { __builtin_prefetch(p); }
// The lists of the next calls: a race's frame calls thousands of short ones, which no cache holds. A link keeps its
// list alive, and a recorded list does not change.
void calls_ahead(const CmdList& list, size_t call) {
    if (call + 2 < list.links.size())
        if (const CmdList* l = list.links[call + 2].get()) ahead(l), ahead(&l->link_submit);
    if (call + 1 < list.links.size())
        if (const CmdList* l = list.links[call + 1].get()) {
            const char* cmds = reinterpret_cast<const char*>(l->cmds.data());
            const size_t bytes = std::min<size_t>(l->cmds.size() * sizeof(Cmd), 512);
            for (size_t k = 0; k < bytes; k += 64) ahead(cmds + k);
            if (!l->blobs.empty()) ahead(l->blobs.data()), ahead(l->blobs.data() + l->blobs.size() / 2);
        }
}
// Where the replay is: the lists being replayed, innermost first, then the submit's lists after them.
struct ReplayPlace {
    const CmdList& list;
    const Cmd* at;
    int depth;
    ReplayPlace* caller;
};
ReplayPlace* g_place = nullptr;
const std::vector<std::shared_ptr<CmdList>>* g_submit_lists = nullptr;
size_t g_submit_next = 0;
}  // namespace

ReplaySubmitLists::ReplaySubmitLists(const std::vector<std::shared_ptr<CmdList>>& lists) { g_submit_lists = &lists, g_submit_next = 0; }
ReplaySubmitLists::~ReplaySubmitLists() { g_submit_lists = nullptr; }
void ReplaySubmitLists::next(size_t k) { g_submit_next = k; }

void replay_conditions_ahead(const std::function<bool(const Cmd&)>& found) {
    for (const ReplayPlace* p = g_place; p; p = p->caller)  // a caller stands at its call
        if (!conditions_ahead(p->list, size_t(p->at - p->list.cmds.data()) + (p != g_place), p->depth, found)) return;
    if (g_submit_lists)
        for (size_t k = g_submit_next; k < g_submit_lists->size(); k++)
            if (!conditions_ahead(*(*g_submit_lists)[k], 0, 0, found)) return;
}

NextCounter replay_next_counter() {
    for (const ReplayPlace* p = g_place; p; p = p->caller)  // a caller stands at its call
        if (const auto n = next_counter(p->list, size_t(p->at - p->list.cmds.data()) + (p != g_place), p->depth); n != NextCounter::None) return n;
    if (g_submit_lists)
        for (size_t k = g_submit_next; k < g_submit_lists->size(); k++)
            if (const auto n = next_counter(*(*g_submit_lists)[k], 0, 0); n != NextCounter::None) return n;
    return NextCounter::None;
}

void submit_lists_reset() { g_called.clear(), g_link_submit++, g_drops_at_begin = list_drops(); }

CmdList* submit_command_list(uint64_t handle, std::shared_ptr<CmdList>& hold) {
    perf::Scope perf_scope(perf::Region::ListLookup);
    static const bool off = [] {
        const char* e = std::getenv("NX_CALL_TABLE");
        return e && e[0] == '0';
    }();
    if (off) return (hold = command_list(handle)).get();
    auto it = g_called.find(handle);
    if (it != g_called.end()) return it->second.get();
    auto l = command_list(handle);
    CmdList* list = l.get();
    if (l) g_called.emplace(handle, std::move(l));
    return list;
}

// A render target whose struct has another shape at the replay than when SetRenderTargets was recorded: a live
// texture over the recorded storage, if there is one (native_recorded_shape.h). Found ones are kept (and checked).
uint64_t recorded_target(uint64_t key, const RecordedShape& shape) {
    const Texture* now = get<Texture>(key);
    if (now && recorded_shape_matches(*now, shape)) return key;
    static std::mutex lock;
    std::lock_guard guard(lock);
    static uint64_t mismatches = 0, replaced = 0;
    mismatches++;
    uint64_t found = 0;
    if (target_recorded_shape_on()) {
        static std::map<RecordedShape, uint64_t> known;
        if (auto it = known.find(shape); it != known.end())
            if (const Texture* t = get<Texture>(it->second); t && recorded_shape_matches(*t, shape)) found = it->second;
        if (!found) {
            // The scan sees each struct's newest incarnation; the draw resolves the key at this replay's mark, so a
            // candidate counts only if that resolution has the shape too (get<> takes objects_lock itself).
            std::vector<uint64_t> candidates;
            {
                std::shared_lock lk(objects_lock());
                // NX_IDENTITY_ADDRESS=0: every object, as before; else those at the recorded memory, newest first.
                static const bool by_address = [] {
                    const char* e = std::getenv("NX_IDENTITY_ADDRESS");
                    return (!e || e[0] != '0') && !texture_race_old();
                }();
                if (by_address) {
                    const auto& keys = texture_keys_at_memory(shape.memory);
                    for (auto k = keys.rbegin(); k != keys.rend(); ++k) {
                        if (native_copied_target_key(*k)) continue;
                        const auto o = objects().find(*k);
                        const auto* t = o == objects().end() || !o->second ? nullptr : o->second->as_texture();
                        if (t && recorded_shape_matches(*t, shape)) candidates.push_back(*k);
                    }
                } else for (const auto& [k, object] : objects()) {
                    if (native_copied_target_key(k)) continue;  // only an exact descriptor can recover this key
                    if (const auto* t = dynamic_cast<const Texture*>(object.get()); t && recorded_shape_matches(*t, shape))
                        candidates.push_back(k);
                }
            }
            for (uint64_t k : candidates)
                if (const Texture* t = get<Texture>(k); t && recorded_shape_matches(*t, shape)) {
                    found = k;
                    break;
                }
        }
        if (found) known[shape] = found, replaced++;
    }
    static const bool trace = std::getenv("NX_TRACE_TARGET_SHAPES") != nullptr;
    if ((trace && mismatches <= 400) || mismatches == 1 || mismatches % 10000 == 0)
        log("nvn: %llu render targets had another shape than when recorded (%llu replaced); this one %llx was memory "
            "%llx format %#x target %u %ux%ux%u levels %u, %s %llx", (unsigned long long)mismatches,
            (unsigned long long)replaced, (unsigned long long)key, (unsigned long long)shape.memory, shape.format,
            shape.target, shape.width, shape.height, shape.depth, shape.levels, found ? "now" : "kept",
            (unsigned long long)(found ? found : key));
    return found ? found : key;
}

void replay_list(VkCommandBuffer cb, Targets& st, const CmdList& list, int depth) {
    perf::Scope perf_scope(perf::Region::Replay);
    if (skin_lists_on()) skin_list_replayed(list, depth);
    static const char* tc = std::getenv("NX_TRACE_CMDS");
    static const uint64_t tc_from = tc ? std::strtoull(tc, nullptr, 10) : 0;
    const bool traced = tc != nullptr;
    size_t call = 0;  // CallList commands passed: the index into callees and links
    ReplayPlace place{list, list.cmds.data(), depth, g_place};
    g_place = &place;
    struct Leave {
        ~Leave() { g_place = g_place->caller; }
    } leave;
    // A run of commands that only change the bound state goes in one step (draw_state_run). What is done between
    // commands otherwise can wait for the next command that records something: it cuts the submit and its jobs by what
    // was recorded so far, which those commands do not change.
    const bool runs = plan_fast(kPlanRuns) && !traced;
    if (plan_fast(kPlanAhead) && depth)
        for (size_t k = 0; k < std::min<size_t>(list.blobs.size(), 8); k++) ahead(list.blobs[k].data());
    for (const Cmd *at = list.cmds.data(), *end = at + list.cmds.size(); at != end; ++at) {
        if (runs && (at = draw_state_run(at, end, list)) == end) break;
        const Cmd& c = *at;
        place.at = &c;
        cb = frame_chunk(cb, replay::g_stats.done, pass_open());  // part of the submit queued early (PLAN.md R1)
        if (parallel::is_virtual(cb)) parallel::maybe_cut();
        // NX_TRACE_CMDS=<first draw>: the ops replayed from that draw on (20000), with n, mask and a[0].
        static int tc_n = 0;
        if (traced && replay::g_stats.done >= tc_from && tc_n++ < 20000)
            log("cmd after draw %llu: op %u n %u mask %x a0 %llx a1 %llx i %d %d %d %d f %g %g %g %g depth %d",
                (unsigned long long)replay::g_stats.done, unsigned(c.op), c.n, c.mask, (unsigned long long)c.a[0],
                (unsigned long long)c.a[1], c.i[0], c.i[1], c.i[2], c.i[3], c.f[0], c.f[1], c.f[2], c.f[3], depth);
        switch (c.op) {
            case Cmd::SetRenderTargets: {  // the pass ends only when a draw or clear needs other targets
                static const bool always = std::getenv("NX_TARGETS_BREAK") != nullptr;  // bisecting: the old way
                if (always) draw_end_rendering(cb, 7);
                st.color_count = c.n;
                for (uint32_t k = 0; k < 8; k++) st.colors[k] = k < c.n ? c.a[k] : 0;
                st.depth = c.a[8];
                st.views = {};
                if (c.blob < list.blobs.size() && list.blobs[c.blob].size() >= sizeof(TargetViews))
                    std::memcpy(&st.views, list.blobs[c.blob].data(), sizeof st.views);
                if (c.blob < list.blobs.size() && list.blobs[c.blob].size() == sizeof(TargetViews) + 9 * sizeof(RecordedShape))
                    for (uint32_t k = 0; k < 9; k++) {
                        RecordedShape shape;
                        std::memcpy(&shape, list.blobs[c.blob].data() + sizeof(TargetViews) + k * sizeof shape, sizeof shape);
                        uint64_t& key = k == 8 ? st.depth : st.colors[k];
                        if (key && shape.valid) key = recorded_target(key, shape);
                    }
                break;
            }
            case Cmd::ClearColor:
            case Cmd::ClearDepthStencil: draw_clear(cb, st, c); break;
            case Cmd::CallList: {
                const size_t this_call = call++;
                if (plan_fast(kPlanAhead)) calls_ahead(list, this_call);
                if (depth < 8) {
                    std::shared_ptr<CmdList> hold;
                    if (const CmdList* l = submit_called_list(list, this_call, c.a[0], hold)) {
                        replay_list(cb, st, *l, depth + 1);
                        cb = frame_cb(cb);  // NX_PIPELINED: the called list may have split the submit
                    } else {
                        static uint64_t missing = 0;
                        if (++missing <= 20 || missing % 1000 == 0)
                            log("nvn: called handle %llx is unknown (%llu calls of unknown handles): %s",
                                (unsigned long long)c.a[0], (unsigned long long)missing,
                                explain_handle(c.a[0]).c_str());
                    }
                }
                break;
            }
            case Cmd::FenceSync: break; // The enclosing submit publishes an ordered native VkFence.
            case Cmd::ClearTexture:
                draw_end_rendering(cb,5);clears_flush(cb);replay_clear_texture(cb,c,list);break;
            case Cmd::CopyBufferToTexture:
                draw_end_rendering(cb,5);replay_buffer_texture_copy(cb,c,list);break;
            case Cmd::CopyTextureToTexture:
                draw_end_rendering(cb, 5);
                if (gpu_profile_marks_on()) gpu_profile_mark(cb, "texture copies");
                replay_copy(cb, c, list);
                if (gpu_profile_marks_on()) gpu_profile_mark(cb, "outside passes (clears, uploads, copies)");
                break;
            default:
                draw_command(cb, c, list, st);
                // NX_PIPELINED: after the submit's last dispatch the rest goes into a second command buffer.
                if (c.op == Cmd::DispatchCompute) cb = frame_after_dispatch(cb);
                break;
        }
    }
}

}  // namespace nx::nvn
