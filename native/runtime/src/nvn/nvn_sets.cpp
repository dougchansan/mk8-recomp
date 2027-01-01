#include "native_perf.h"
#include "native_draw_invocation.h"
// The descriptor sets of a draw or dispatch (split from nvn_draw.cpp): the textures its bindings name, resolved once
// per draw (gather_textures), the sets built from the bound state (build_sets) and bound (bind_sets), and the draw's
// shared inputs. The replay's CPU shortcuts of docs/nvn/PERF-PLAN.md live here and in nvn_draw.cpp; NX_DRAW_SLOW
// turns them off (draw_slow, nvn_draw_state.h). Everything here runs under the GPU lock, one draw at a time.
#include <tuple>
#include <set>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <map>

#include "nvn_tween.h"
#include "nvn_draw_context.h"
#include "nvn_replay_counts.h"
#include "native_debug_buffer_snapshot.h"
#include "native_capture_window.h"
#include "native_measurement.h"
#include "native_sampled_profile.h"
#include "native_compute_profile.h"
#include "native_graphics_buffer_profile.h"
#include "native_guest_span.h"
#include "native_memory_epoch.h"
#include "native_volume_profile.h"
#include "nvn_ultrawide.h"
#include "nvn_parallel.h"
#include "nvn_plan_fast.h"

namespace nx::nvn {void debug_registered_texture_view(uint64_t,uint32_t);bool vk_null_descriptors();}
namespace nx::nvn::replay {

using namespace nx::vk;

bool draw_slow(uint32_t what) {
    static const uint32_t mask = [] {
        const char* e = std::getenv("NX_DRAW_SLOW");
        if (!e) return 0u;
        uint32_t m = 0;
        for (; *e; e++) {  // only letters of "mehsu": those; anything else (1): all
            const char* letters = "mehsu";
            const char* at = std::strchr(letters, *e);
            if (!at) return ~0u;
            m |= 1u << (at - letters);
        }
        return m ? m : ~0u;
    }();
    return (mask & what) != 0;
}

uint32_t handle_texture(uint64_t handle, uint32_t* sampler) {
    if (sampler) *sampler = uint32_t(handle >> 20) & 0xFFF;
    return uint32_t(handle & 0xFFFFF);
}

namespace {

int api_stage(ShaderStage s) { return s == ShaderStage::Fragment ? 1 : s == ShaderStage::Compute ? 5 : 0; }

// The texture and sampler a handle names in the bound pools, looked up (texture_for without its cache).
// `has_sampler`: the sampler pool had the slot (`sampler` is left alone otherwise).
bool unassigned_texture_zero(uint32_t tid, uint32_t sid, bool live_pool,
                             const PoolEntry& texture, bool sampler_present) {
    return tid == 0 && sid && live_pool && !texture.has && !texture.texture &&
           !texture.snapshot && !texture.has_view && sampler_present;
}

void lookup_handle(const State& state, uint64_t handle, uint64_t& texture, SamplerInfo& sampler, ViewInfo* view,
                   bool* has_sampler = nullptr, bool* sampler_only = nullptr, bool* unregistered = nullptr) {
    uint32_t sid = 0;
    uint32_t tid = handle_texture(handle, &sid);
    texture = 0;
    if (view) *view = {};
    // The pools' maps are read under the objects lock, and at the replay's mark (nvn_incarnation.cpp): the game's
    // recording thread registers the next frame's slots meanwhile (98% of the registrations, DEBUG.md #56).
    auto* tp = get<DescriptorPool>(state.texture_pool);
    auto* sp = get<DescriptorPool>(state.sampler_pool);
    PoolEntry e;
    {
        std::shared_lock lk(objects_lock());
        // A slot empty at the mark was registered after the lists were recorded but before the submit: the current
        // entry (NVN reads descriptors when the GPU runs; DEBUG.md #64). NX_MARK_EMPTY_OLD=1: the empty entry.
        if (tp && (!pool_entry_at(state.texture_pool, tid, t_replay_mark, e) || (!e.has && !mark_empty_old()))) {
            e = {};
            if (auto it = tp->textures.find(tid); it != tp->textures.end()) e.has = true, e.texture = it->second;
            if (auto it = tp->snapshots.find(tid); it != tp->snapshots.end()) e.snapshot = it->second;
            if (auto it = tp->views.find(tid); it != tp->views.end()) e.has_view = true, e.view = it->second;
        }
        SamplerSlot ss;
        bool sampler_present = false;
        // A slot empty at the mark was registered after the lists were recorded but before the submit (NVN reads
        // descriptors when the GPU runs): the current entry is the one.
        if (sp && sampler_entry_at(state.sampler_pool, sid, t_replay_mark, ss) && ss.has) {
            sampler = ss.info;
            sampler_present = true;
        } else if (sp) {
            if (auto it = sp->samplers.find(sid); it != sp->samplers.end()) {
                sampler = it->second;
                sampler_present = true;
            }
        }
        if (has_sampler && sampler_present) *has_sampler = true;
        if (sampler_only) *sampler_only = unassigned_texture_zero(tid, sid, tp, e, sampler_present);
    }
    if (unregistered) *unregistered = tp && sp && !e.texture && !e.snapshot;
    if (tp) {
        texture = e.texture;
        // The slot's texture gone or re-initialized as another kind: the copy made at registration (nvn_objects.cpp).
        // The copy is also used when only the memory or size changed: a pool keeps the descriptor as registered. MK8D
        // sends every blur of a view's glow through one scratch struct, re-initialized in place as 60x68, 30x34, 15x17
        // and 7x8 within a submit. Followed, a blur read the last one, 7x8, which still held another view's glow: lit
        // signs and the whole picture jumped in brightness from frame to frame, worst with eight views.
        // NX_SNAPSHOT_SHAPE=0: only the rules below, as before. They were made for Wonder, whose course flowers broke
        // when a target re-initialized in place was not followed (docs/nvn/DEBUG.md #45).
        static const bool kind_only = [] {
            const char* e = std::getenv("NX_SNAPSHOT_SHAPE");
            return e && e[0] == '0';
        }();
        // Re-initialized over other memory: the struct now holds another texture, while the pool's descriptor still
        // names the registered memory. Wonder registers its 64x36 aerial-haze texture in a new slot every frame and
        // reuses the struct for a dynamic-resolution target of the same format before the replay: 6.5% of course
        // frames sampled that target instead, and the background lost its haze for a frame (DEBUG-2 #92). A target
        // re-initialized in place (same memory, new size) is still followed (#45). NX_SNAPSHOT_MEMORY=0: as before.
        static const bool memory_rule = [] {
            const char* e = std::getenv("NX_SNAPSHOT_MEMORY");
            return !(e && e[0] == '0');
        }();
        if (texture && e.snapshot) {
            Texture* now = get<Texture>(texture);
            Texture* then = get<Texture>(e.snapshot);
            bool moved = now && then && !kind_only &&
                         (now->memory != then->memory || now->width != then->width || now->height != then->height ||
                          now->depth != then->depth || now->levels != then->levels);
            moved = moved || (now && then && memory_rule && now->memory != then->memory);
            // Except a cube: MK8D blurs its environment map through one struct re-initialized in place as 128, 64, ...
            // 2 wide within a submit. Followed, every blur but two read the last 2x2 cube before it was drawn, and
            // surfaces that reflect the rougher levels were black (podium rims, tyres). NX_SNAPSHOT_CUBES=0: as before.
            static const bool cubes = [] {
                const char* e = std::getenv("NX_SNAPSHOT_CUBES");
                return !(e && e[0] == '0');
            }();
            moved = moved || (cubes && now && then && then->target == 8 &&
                              (now->width != then->width || now->height != then->height ||
                               now->depth != then->depth || now->levels != then->levels));
            if (then && (!now || moved || now->target != then->target || now->format != then->format)) texture = e.snapshot;
        }
        if (view && e.has_view) *view = e.view;
        if(texture&&!get<Texture>(texture))
            log("CRASH: lookup selected absent texture handle=%llx selected=%llx source=%llx snapshot=%llx mark=%llu serial=%llu epoch=%llu",
                (unsigned long long)handle,(unsigned long long)texture,(unsigned long long)e.texture,
                (unsigned long long)e.snapshot,(unsigned long long)t_replay_mark,(unsigned long long)t_replay_serial,
                (unsigned long long)current_epoch());
    }
}

}  // namespace

// NX_FRAME_SIG's watched draws: how a handle's texture slot resolves (the mark's entry against the current one).
std::string explain_texture_slot(uint64_t handle) {
    uint32_t sid = 0, tid = handle_texture(handle, &sid);
    auto* tp = get<DescriptorPool>(g_state.texture_pool);
    if (!tp) return "no pool";
    PoolEntry marked;
    {std::shared_lock lk(objects_lock());if(!pool_entry_at(g_state.texture_pool,tid,t_replay_mark,marked)) {
        if(auto it=tp->textures.find(tid);it!=tp->textures.end())marked.texture=it->second;
        if(auto it=tp->snapshots.find(tid);it!=tp->snapshots.end())marked.snapshot=it->second;
    }}
    const auto* marked_source=marked.texture?get<Texture>(marked.texture):nullptr;
    const auto* marked_snapshot=marked.snapshot?get<Texture>(marked.snapshot):nullptr;
    log("CRASH: marked slot source=%llx snapshot=%llx resolved-source=%p resolved-snapshot=%p replay=%llu/%llu epoch=%llu floor=%llu keep-env=%s",
        (unsigned long long)marked.texture,(unsigned long long)marked.snapshot,(const void*)marked_source,(const void*)marked_snapshot,
        (unsigned long long)t_replay_mark,(unsigned long long)t_replay_serial,(unsigned long long)current_epoch(),
        (unsigned long long)replay_floor(),std::getenv("NX_KEEP_TEXTURES")?std::getenv("NX_KEEP_TEXTURES"):"unset");
    std::shared_lock lk(objects_lock());
    PoolEntry e;
    bool at_mark = pool_entry_at(g_state.texture_pool, tid, t_replay_mark, e);
    auto cur = tp->textures.find(tid);
    auto cs = tp->snapshots.find(tid);
    auto desc = [](uint64_t key) {
        auto o = objects().find(key);
        auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
        char b[96];
        std::snprintf(b, sizeof b, "%llx(%ux%u f%x m%llx)", (unsigned long long)key, t ? t->width : 0,
                      t ? t->height : 0, t ? t->format : 0, (unsigned long long)(t ? t->memory : 0));
        return std::string(b);
    };
    char b[160];
    std::snprintf(b, sizeof b, "{id %x mark %llu now %llu: ", tid, (unsigned long long)t_replay_mark,
                  (unsigned long long)current_epoch());
    std::string s = b;
    if (at_mark) s += "at mark " + (e.has ? desc(e.texture) : std::string("empty")) + " snap " + desc(e.snapshot) + "; ";
    s += "current " + (cur != tp->textures.end() ? desc(cur->second) : std::string("none")) + " snap " +
         (cs != tp->snapshots.end() ? desc(cs->second) : std::string("none")) + "}";
    return s;
}

namespace {

// What a handle resolves to, once per submit (docs/nvn/PERF-PLAN.md step 4). The replay's mark (nvn_incarnation.cpp,
// DEBUG.md #55-#57) makes (texture pool, sampler pool, handle) -> (texture, its object, view) constant within a
// submit: every lookup answers as of the mark, and what the mark resolves to is freed only by drain_objects, between
// replays. Sampler slots have no such history; one registered again during a replay keeps its first value here. The
// image's state is not cached (sampled_ready and sampled_view run for every draw). Open addressing, no removal;
// emptied by bumping the generation.
struct HandleSlot {
    uint64_t generation = 0;  // g_handle_generation when filled
    uint64_t handle = 0, texture_pool = 0, sampler_pool = 0;  // the key (handle: its 32 bits)
    uint64_t texture = 0;       // as lookup_handle gives it
    Texture* object = nullptr;  // get<Texture>(texture)
    bool has_sampler = false, sampler_only = false;
    uint64_t missing_at = 0;  // without an object: the registry's generation from before the lookup
    SamplerInfo sampler;
    ViewInfo view;
    VkSampler vk_sampler[2] = {};  // sampler_for(sampler, shadow), once a binding asked
    // Neither slot names a texture, though both pools are there (the replay keeps the pools it found): only a change of
    // one of the two slots can alter that, and each is noted before it is made (pool_slot_version). The numbers from
    // before the lookup, by which the empty answer stands when other registry changes would have it asked again.
    bool unregistered = false;
    uint32_t texture_version = 0, sampler_version = 0;
    // By shape (dim, arrayed, depth): the object passed gather_textures' check of the sampled float profile with this
    // slot's view and sampler. A texture's description never changes once it is initialized. Not kept for volumes (their
    // contents count) nor for shadow companions.
    uint32_t fits = 0;
    SampledViewMemo memo;  // its `fill`: another number each time a slot is filled
};
constexpr uint32_t kHandleSlots = 8192;  // a course frame names a few hundred handles; a half full table is emptied
HandleSlot g_handle_slots[kHandleSlots];
uint64_t g_handle_generation = 1, g_handle_mark = 0, g_handle_serial = 0;
uint32_t g_handle_used = 0;
uint64_t g_handle_fills = 0;
uint64_t g_handle_hits = 0, g_handle_misses = 0;

void handles_reset() { g_handle_generation++, g_handle_used = 0; }

// A handle nothing is behind stays that way until something changes: the pools' slots, the objects and their history
// are all written with the objects lock held alone, and every such hold raises its generation before it writes. So the
// empty answer stands while the generation read before the lookup is still the current one, and is asked for again
// after any change, as every one was before (an empty slot may be registered before a later draw of the replay).
// NX_NULL_HANDLE_CACHE=0: asked every time; the slot is then given up, and counts towards emptying the table.
bool null_handles_kept() {
    static const bool on = [] {
        const char* e = std::getenv("NX_NULL_HANDLE_CACHE");
        return !(e && e[0] == '0');
    }();
    return on;
}
// NX_TEXTURE_POINTERS=0: a binding's texture is looked up by its key at each step, as before.
bool texture_pointers_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_TEXTURE_POINTERS");
        return !(e && e[0] == '0');
    }();
    return on;
}

// The slot of `handle` in the bound pools, filled on first use; null without a replay mark (NX_TEXTURE_RACE_OLD: a
// lookup then answers as of now) or with NX_DRAW_SLOW. Valid until the next call.
HandleSlot* handle_slot(const State& state, uint64_t handle) {
    uint64_t mark = t_replay_mark;
    if (!mark || draw_slow(kSlowHandles)) return nullptr;
    // Distinct submits can reuse the same recording epoch. A post-mark first
    // selection belongs to this ReplayScope only, even when its mark repeats.
    if (mark != g_handle_mark || t_replay_serial != g_handle_serial || g_handle_used > kHandleSlots / 2)
        handles_reset(), g_handle_mark = mark, g_handle_serial = t_replay_serial;
    handle &= 0xFFFFFFFFull;  // 20 bits of texture id, 12 of sampler id
    uint64_t tp = state.texture_pool, sp = state.sampler_pool;
    uint64_t h = (handle + 1) * 0x9E3779B97F4A7C15ull ^ tp * 0xC2B2AE3D27D4EB4Full ^ sp * 0x165667B19E3779F9ull;
    for (uint32_t k = uint32_t(h >> 40);; k++) {
        HandleSlot& s = g_handle_slots[k & (kHandleSlots - 1)];
        if (s.generation == g_handle_generation) {
            if (s.handle != handle || s.texture_pool != tp || s.sampler_pool != sp) continue;
            if (s.object || s.missing_at == objects_lock().generation.load(std::memory_order_acquire) ||
                (s.unregistered && plan_fast(kPlanNulls) &&
                 s.texture_version == pool_slot_version(tp, uint32_t(handle & 0xFFFFF)).load(std::memory_order_acquire) &&
                 s.sampler_version == pool_slot_version(sp, uint32_t(handle >> 20)).load(std::memory_order_acquire))) {
                g_handle_hits++;
                return &s;
            }
            g_handle_used--;  // the same slot, filled again
        }
        s = HandleSlot{};
        s.generation = g_handle_generation, s.handle = handle, s.texture_pool = tp, s.sampler_pool = sp;
        s.missing_at = objects_lock().generation.load(std::memory_order_acquire);
        s.texture_version = pool_slot_version(tp, uint32_t(handle & 0xFFFFF)).load(std::memory_order_acquire);
        s.sampler_version = pool_slot_version(sp, uint32_t(handle >> 20)).load(std::memory_order_acquire);
        s.memo.fill = ++g_handle_fills;
        lookup_handle(state, handle, s.texture, s.sampler, &s.view, &s.has_sampler, &s.sampler_only, &s.unregistered);
        s.object = s.texture ? get<Texture>(s.texture) : nullptr;
        // An empty-at-mark slot may be registered before a later draw in this
        // replay. Retain positive choices, but let a missing descriptor retry.
        if (!s.object && !null_handles_kept()) s.generation = 0;
        g_handle_used++, g_handle_misses++;
        return &s;
    }
}

SupportBlock* support_block(DrawContext& ctx, float width, float height) {
    for (size_t k = 0; k < ctx.sets.support_used; k++)
        if (std::memcmp(&ctx.sets.support[k]->width, &width, 4) == 0 && std::memcmp(&ctx.sets.support[k]->height, &height, 4) == 0)
            return ctx.sets.support[k].get();
    if (ctx.sets.support_used == kBlocks) return nullptr;
    if (ctx.sets.support_used == ctx.sets.support.size()) ctx.sets.support.push_back(std::make_unique<SupportBlock>());
    SupportBlock& b = *ctx.sets.support[ctx.sets.support_used++];
    b.width = width, b.height = height;
    b.sb = support_buffer_defaults();
    support_buffer_set_viewport(b.sb, width, height);
    return &b;
}

ConstantsBlock* constants_block(DrawContext& ctx, ShaderStage stage, int st) {
    if (stage == ShaderStage::Compute) return nullptr;  // its table also lists the uniform blocks; a few per frame
    int hw = stage == ShaderStage::Fragment ? 4 : 0;
    const Range* key = ctx.state.storage[st];
    // The stage's last block first: most draws repeat it. No two blocks of a submit have the same key.
    size_t& recent = ctx.sets.recent_constants[hw != 0];
    auto same = [&](size_t k) {
        return ctx.sets.constants[k]->hw == hw && std::memcmp(ctx.sets.constants[k]->storage, key, sizeof ctx.sets.constants[k]->storage) == 0;
    };
    if (recent < ctx.sets.constants_used && same(recent)) return ctx.sets.constants[recent].get();
    for (size_t k = 0; k < ctx.sets.constants_used; k++)
        if (same(k)) return ctx.sets.constants[recent = k].get();
    if (ctx.sets.constants_used == kBlocks) return nullptr;
    if (ctx.sets.constants_used == ctx.sets.constants.size()) ctx.sets.constants.push_back(std::make_unique<ConstantsBlock>());
    ConstantsBlock& b = *ctx.sets.constants[ctx.sets.constants_used++];
    b.hw = hw;
    std::memcpy(b.storage, key, sizeof b.storage);
    b.bytes = driver_constants(ctx.state, stage, st);
    return &b;
}

// The buffer a descriptor points to: `bytes` copied into the upload buffer (at least 16 bytes, zero padded).
// Storage buffers written by compute shaders go back to guest memory after the submit (the GPU's writes are what the
// game and later work read; WriteBack in nvn_vk.h). One copy per written range, shared by the later work of the
// submit (nvn_written.cpp); g_write_backs: NX_COMPUTE_SEPARATE=1, a copy per binding.
std::vector<WriteBack> g_write_backs;
bool all_write_backs() {  // NX_WRITE_BACK_ALL=1: every compute storage binding, written or not (bisecting)
    static const bool on = std::getenv("NX_WRITE_BACK_ALL") != nullptr;
    return on;
}

// Zero padding after bound data (4 KB for uniform blocks, 64 KB for dynamically indexed ones and storage buffers) exists
// because Metal does not bound-check. Where the GPU has robustBufferAccess (Vulkan on Intel, NVIDIA, Adreno: every
// device but MoltenVK) a read past a binding's range returns 0 by itself, so the padding is pure CPU cost (a memset
// and a copy of up to 64 KB per unique block: ~6 MB per frame in gameplay on the Intel iGPU, 30% of the replay thread).
// NX_PAD_BUFFERS=1 brings the padding back (bisecting); Apple always pads.
uint64_t pad_min(uint64_t want) {
    static const bool pad = [] {
#if defined(__APPLE__)
        return true;
#else
        return std::getenv("NX_PAD_BUFFERS") != nullptr || !vk_features().robustBufferAccess;
#endif
    }();
    return pad ? want : 16;
}

// guest: the bytes are guest memory (a copy is shared by later draws of the submit); host scratch data (the support
// buffer, c[0]: on the stack, at the same address for every draw) is copied every time (docs/nvn/DEBUG.md #30).
VkDescriptorBufferInfo buffer_of(VkCommandBuffer cb, const void* bytes, uint64_t size, uint64_t min_size = 16,
                                 bool write_back = false, bool guest = true) {
    uint64_t n = std::max<uint64_t>((size + 15) & ~15ull, min_size);
    const auto* p = static_cast<const uint8_t*>(bytes);
    if (!write_back && guest) {
        Upload u = read_upload(cb, p, size, n, 256);
        return {u.buffer, u.offset, n};
    }
    if (write_back && p && size && !written_separate()) {
        Upload u = written_bind(cb, p, size, n);
        return {u.buffer, u.offset, n};
    }
    Upload u = upload_alloc(n, 256);
    std::memset(u.ptr, 0, n);
    if (bytes && size) std::memcpy(u.ptr, bytes, size);
    // Only what a compute shader may have written goes back. Host scratch data came here too and was "written back"
    // after the submit to the stack address it had been built at (the support buffer and c[0] of every stage of every
    // draw, into a dead frame; with NX_ASYNC_GPU from whichever thread retired the submit). NX_DRAW_SLOW keeps that.
    if (bytes && size && (write_back || draw_slow(kSlowUploads)))
        g_write_backs.push_back({u.ptr, const_cast<uint8_t*>(static_cast<const uint8_t*>(bytes)), size});
    return {u.buffer, u.offset, n};
}

// buffer_of for a guest range a shader reads, by its GPU address: found again (range_find, nvn_dedup.cpp) without
// resolving the address. `size` is what is bound when the address resolves.
bool buffer_again(uint64_t gpu, uint64_t size, uint64_t min_size, VkDescriptorBufferInfo& info) {
    const uint64_t n = std::max<uint64_t>((size + 15) & ~15ull, min_size);
    Upload u;
    if (!size || !range_find(gpu, size, n, 256, u)) return false;
    info = {u.buffer, u.offset, n};
    return true;
}

// Buffer ranges that passed build_sets' check of required bindings. The verdict depends on the arguments, on what the
// address maps to (pools_generation) and on the guest memory map (memory_epoch, the rule of native_guest_span's own
// cache), so it holds while those two stay the same; only passes are kept. NX_RANGE_CACHE=0: checked every time.
struct CheckedRange {
    uint64_t address = 0, size = 0, pools = 0, epoch = 0;
    uint32_t kind = 0;
};
CheckedRange g_checked[2048];
CheckedRange& checked_range(uint64_t address, uint32_t kind) {
    return g_checked[((address >> 4) + kind) * 0x9E3779B97F4A7C15ull >> 53];
}
bool checked_ranges_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_RANGE_CACHE");
        return !(e && e[0] == '0');
    }();
    return on;
}

bool set_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_SET_CACHE");
        return !(e && e[0] == '0') && !draw_slow(kSlowEmptySets);
    }();
    return on;
}

template <typename H>
uint64_t handle_bits(H h) {
    uint64_t v = 0;
    std::memcpy(&v, &h, sizeof h < sizeof v ? sizeof h : sizeof v);
    return v;
}

// d.sets from the cache or newly made, the writes of the cached ones dropped and the rest pointed at their new sets.
void resolve_sets(DrawContext& ctx, const ProgramLayout& layout) {
    Descriptors& d = ctx.sets.building;
    // One pass over the writes for the four sets' keys (it was one per set, and another per new set).
    uint64_t hashes[4];
    for (uint32_t k = 0; k < 4; k++) d.key[k].clear(), hashes[k] = handle_bits(layout.sets[k]) * 0x9E3779B97F4A7C15ull;
    for (size_t i = 0; i < d.writes.size(); i++) {
        const uint32_t k = d.set_index[i];
        const SetWrite e = set_write(d.writes[i]);
        uint64_t h = hashes[k];
        for (uint64_t v : {uint64_t(e.binding) << 32 | e.type, e.a, e.b, e.c})
            h = (h ^ v) * 0x100000001B3ull, h ^= h >> 31;
        hashes[k] = h;
        d.key[k].push_back(e);
    }
    VkDescriptorSet made[4] = {};
    for (uint32_t k = 0; k < 4; k++) {
        const std::vector<SetWrite>& key = d.key[k];
        const uint64_t h = hashes[k];
        d.sets[k] = VK_NULL_HANDLE;
        if (key.empty()) continue;
        CachedSet* slot = nullptr;
        for (uint32_t probe = uint32_t(h >> 32);; probe++) {
            CachedSet& c = ctx.sets.cache[probe & (kSetSlots - 1)];
            if (c.generation != ctx.sets.generation) {
                slot = &c;
                break;
            }
            if (c.hash == h && c.layout == layout.sets[k] && c.n == key.size() &&
                std::memcmp(&ctx.sets.arena[c.at], key.data(), key.size() * sizeof(SetWrite)) == 0) {
                d.sets[k] = c.set, ctx.sets.hits++;
                break;
            }
        }
        if (d.sets[k]) continue;
        d.sets[k] = made[k] = ctx.sets.allocate ? ctx.sets.allocate(ctx.sets.allocator, layout.sets[k])
                                                : descriptor_set(layout.sets[k]);
        ctx.sets.misses++;
        // Fresh descriptor writes are still valid when no cache slot can be retained.
        if (!d.sets[k] || !slot || ctx.sets.used >= kSetSlots / 2) continue;
        *slot = {ctx.sets.generation, h, layout.sets[k], uint32_t(ctx.sets.arena.size()), uint32_t(key.size()), d.sets[k]};
        ctx.sets.arena.insert(ctx.sets.arena.end(), key.begin(), key.end());
        ctx.sets.used++;
    }
    size_t kept = 0;  // the writes of new sets only
    for (size_t i = 0; i < d.writes.size(); i++)
        if (VkDescriptorSet set = made[d.set_index[i]]) {
            VkWriteDescriptorSet w = d.writes[i];
            w.dstSet = set;
            d.writes[kept++] = w;
        }
    d.writes.resize(kept);
}

}  // namespace

SetWrite set_write(const VkWriteDescriptorSet& w) {
    SetWrite e;
    e.binding = w.dstBinding, e.type = uint32_t(w.descriptorType);
    if (w.pBufferInfo)
        e.a = handle_bits(w.pBufferInfo->buffer), e.b = w.pBufferInfo->offset, e.c = w.pBufferInfo->range;
    else if (w.pImageInfo)
        e.a = handle_bits(w.pImageInfo->imageView), e.b = handle_bits(w.pImageInfo->sampler),
        e.c = uint64_t(w.pImageInfo->imageLayout);
    return e;
}

std::vector<WriteBack>& separate_write_backs() { return g_write_backs; }

void texture_for(const State& state, uint64_t handle, uint64_t& texture, SamplerInfo& sampler, ViewInfo* view) {
    HandleSlot* s = handle_slot(state, handle);
    if (!s) return lookup_handle(state, handle, texture, sampler, view);
    texture = s->texture;
    if (s->has_sampler) sampler = s->sampler;
    if (view) *view = s->view;
}

// Descriptor sets for a program's stages from the bound state: buffers (sets 0/1), textures (set 2, ctx.textures as
// gather_textures left them), storage images (set 3). Records uploads and layout changes, so it runs outside render
// passes when textures or images need them. A set is allocated when its first binding is written: the sets no stage
// declares anything in (usually two of the four) are neither allocated nor bound.
// A depth-compare 2D lookup of an R32F texture (one layer, or an array for an arrayed lookup): Maxwell compares the
// stored float, Vulkan depth formats only, so it reads the texture's D32F companion (nvn_dummy.cpp), copied before
// the draw. Shy Guy Falls binds a 4x4 R32F array to a shadow sampler.
bool reads_shadow_companion(const ImageShape& shape, const Texture* t, uint32_t format, const SamplerInfo& s) {
    return t && shape.depth && shape.dim == 1 && format == 0xa && t->samples <= 1 &&
           (shape.arrayed ? (t->target == 4 && t->depth > 0) || (t->target == 1 && t->depth == 1)
                          : t->target == 1 && t->depth == 1) &&
           s.compare_mode == 1 && s.compare_func >= 1 && s.compare_func <= 8;
}

void build_sets(VkCommandBuffer cb, DrawContext& ctx, const std::vector<const ShaderInfo*>& shaders,
                const ProgramLayout& layout, bool trace_sampled_state) {
    perf::Scope perf_scope(perf::Region::Sets);
    written_next_operation();  // a draw or dispatch: what the one before it wrote is ordered before this one's copies
    Descriptors& d = ctx.sets.building;
    if (draw_slow(kSlowScratch))
        d = Descriptors{};
    else
        d.writes.clear(), d.set_index.clear(), d.buffers.clear(), d.images.clear();
    d.plan.clear(), d.dynamic = 0;
    const bool every_set = draw_slow(kSlowEmptySets), shared = !draw_slow(kSlowUploads), cached = set_cache_on();
    for (int k = 0; k < 4; k++) d.sets[k] = every_set ? descriptor_set(layout.sets[k]) : VK_NULL_HANDLE;
    auto set_of = [&](uint32_t k) {  // with the set cache, made (or found) in bind_sets
        d.set_index.push_back(uint8_t(k));
        if (cached) return VkDescriptorSet(VK_NULL_HANDLE);
        if (!d.sets[k]) d.sets[k] = descriptor_set(layout.sets[k]);
        return d.sets[k];
    };
    auto& writes = d.writes;
    auto& buffers = d.buffers;
    auto& images = d.images;
    buffers.reserve(1024), images.reserve(1024), writes.reserve(2048);  // pointers into them are kept
    // A draw planned for a worker only hands its writes over (plan_state): they are stored as the worker reads them,
    // not built for the driver first.
    d.direct = cached && parallel::is_virtual(cb) && plan_fast(kPlanWrites) && !shaders.empty() &&
               shaders.front()->stage != ShaderStage::Compute;
    auto write_image = [&](uint32_t set, const DescriptorBinding& b, const VkDescriptorImageInfo& ii) {
        const VkDescriptorSet to = set_of(set);
        if (d.direct) {
            d.plan.push_back({b.binding, uint32_t(b.type), handle_bits(ii.imageView), handle_bits(ii.sampler), uint64_t(ii.imageLayout)});
            return;
        }
        images.push_back(ii);
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = to;
        w.dstBinding = b.binding;
        w.descriptorCount = 1;
        w.descriptorType = VkDescriptorType(b.type);
        w.pImageInfo = &images.back();
        writes.push_back(w);
    };
    float vw = ctx.state.has_viewport ? float(ctx.state.viewport[2]) : 1280.0f;
    float vh = ctx.state.has_viewport ? float(ctx.state.viewport[3]) : 720.0f;
    if (g_uw_wide && ctx.state.has_viewport) {  // NX_ULTRAWIDE: the viewport the shaders see is the widened one
        int32_t x = ctx.state.viewport[0], w = ctx.state.viewport[2];
        uw_span(x, w, UINT32_MAX);
        vw = float(w);
    }
    SupportBuffer sb;  // built when a binding gets a copy of its own
    bool sb_built = false;
    auto support = [&]() -> VkDescriptorBufferInfo {
        SupportBlock* block = shared ? support_block(ctx, vw, vh) : nullptr;
        if (block) {
            Upload u = dedup_host(reinterpret_cast<const uint8_t*>(&block->sb), sizeof sb, 256, block->upload);
            return {u.buffer, u.offset, sizeof sb};
        }
        if (!sb_built) {
            sb = support_buffer_defaults();
            support_buffer_set_viewport(sb, vw, vh);
            sb_built = true;
        }
        return buffer_of(cb, &sb, sizeof sb, 16, false, false);
    };
    // A storage binding's bytes, and whether this compute stage writes them.
    auto storage = [&](const ShaderInfo* s, const DescriptorBinding& b, int st, const uint8_t*& p, uint64_t& size) {
        const Range& r = b.nvn.index >= 0 && b.nvn.index < 16 ? ctx.state.storage[st][b.nvn.index] : Range{};
        p = r.address ? guest_bytes(r.address) : nullptr;
        size = p ? std::min<uint64_t>(r.size, 16ull << 20) : 0;
        return s->stage == ShaderStage::Compute &&
               (all_write_backs() || (b.binding < 64 && written_storage_bindings(s) >> b.binding & 1));
    };
    // Whether the shader's code stores through this storage binding (only the first 64 are known apart).
    auto may_write = [](const ShaderInfo* s, const DescriptorBinding& b) {
        return b.binding >= 64 || (written_storage_bindings(s) >> b.binding & 1);
    };
    // Required compute bindings must resolve before recording uploads or writes.
    for(const auto* shader:shaders)if(native_shader_uses_compute_profile(shader)||native_shader_uses_graphics_buffer_profile(shader)) {
        const auto stage=api_stage(shader->stage);
        const auto writes=written_storage_bindings(shader);
        for(const auto& binding:shader->refl.bindings) {
            if(binding.set>=2)continue; // separately checked by gather_textures
            const auto source=binding.nvn.source;
            if(source==NvnSource::DriverConstants)continue;
            if(source==NvnSource::ConstantData) {
                if(shader->constants.empty())fatal("required native compute constant data is empty");
                continue;
            }
            const bool storage_binding=source==NvnSource::StorageBuffer;
            const bool uniform_binding=source==NvnSource::UniformBlock||source==NvnSource::UniformAsStorage;
            const auto index=binding.nvn.index;
            if((!storage_binding&&!uniform_binding)||index<0||index>=(storage_binding?16:18))fatal("required native compute binding is unsupported");
            const auto range=storage_binding?ctx.state.storage[stage][index]:ctx.state.uniforms[stage][index];
            const bool writable=storage_binding&&binding.binding<64&&((writes>>binding.binding)&1);
            if(native_shader_uses_graphics_buffer_profile(shader)&&writable)fatal("graphics storage writes require native integration");
            if(!storage_binding&&binding.set==1&&binding.binding<64&&((writes>>binding.binding)&1))fatal("native compute writes through a uniform descriptor are unsupported");
            const uint32_t kind=uint32_t(storage_binding)|uint32_t(writable)<<1;
            const CheckedRange now{range.address,range.size,pools_generation(),memory_epoch::stable(),kind};
            auto& checked=checked_range(range.address,kind);
            if(now.epoch&&checked.epoch==now.epoch&&checked.pools==now.pools&&checked.address==now.address&&checked.size==now.size&&checked.kind==kind)continue;
            uint64_t offset=0;const auto* pool=range.address?pool_at_gpu(range.address,&offset):nullptr;
            const uint64_t limit=storage_binding?16ull<<20:0x10000;
            // The host bytes the binding will read (guest_bytes): a virtual pool's through its mappings, which must
            // cover the whole range contiguously.
            // A read-only range of a physical pool may run past the pool's end (the game binds whole blocks near
            // it): the binding reads those guest bytes as they are, so they must only be readable guest memory.
            const bool in_pool=pool&&native_compute_buffer_extent_valid(offset,range.size,pool->size,limit);
            const bool past_end_read=pool&&pool->memory&&!writable&&range.size>0&&range.size<=limit&&offset<pool->size;
            const uint64_t host=in_pool||past_end_read?pool_host(*pool,offset):0;
            const bool contiguous=host&&range.size&&(pool->memory||pool_host(*pool,offset+range.size-1)==host+range.size-1);
            if(past_end_read&&!in_pool&&contiguous){static uint64_t noted=0;if(noted++<8)log("nvn: read-only buffer binding index=%d runs %llu bytes past its pool (offset %llx of %llx): read as guest memory",index,static_cast<unsigned long long>(offset+range.size-pool->size),static_cast<unsigned long long>(offset),static_cast<unsigned long long>(pool->size));}
            if(!contiguous||!native_guest_span(host,range.size,writable?3:1))
                fatal("required native compute buffer is missing or outside supported backing index=%d storage=%d address=%llx bytes=%llu pool=%s offset=%llx pool_size=%llx mappings=%zu host=%llx",index,int(storage_binding),static_cast<unsigned long long>(range.address),static_cast<unsigned long long>(range.size),
                      !pool?"none":pool->memory?"physical":"virtual",static_cast<unsigned long long>(offset),static_cast<unsigned long long>(pool?pool->size:0),pool?pool->mappings.size():size_t(0),static_cast<unsigned long long>(host));
            if(now.epoch&&checked_ranges_on())checked=now;
        }
    }
    // The written ranges first (nvn_written.cpp): two bindings of one dispatch that meet get one copy, and bindings
    // that read what the dispatch writes see it, as on the GPU.
    for (const ShaderInfo* s : shaders)
        for (const DescriptorBinding& b : s->refl.bindings) {
            if (s->stage != ShaderStage::Compute) break;  // storage() is false for every other stage
            const uint8_t* p;
            uint64_t size;
            if (b.set < 2 && b.nvn.source == NvnSource::StorageBuffer && storage(s, b, api_stage(s->stage), p, size) &&
                p && size && !written_separate())
                written_bind(cb, p, size, std::max<uint64_t>((size + 15) & ~15ull, 0x10000));
        }
    for (const ShaderInfo* s : shaders) {
        int st = api_stage(s->stage);
        for (const DescriptorBinding& b : s->refl.bindings) {
            if (b.set >= 2) continue;
            VkDescriptorBufferInfo info{};
            switch (b.nvn.source) {
                case NvnSource::SupportBuffer: info = support(); break;
                case NvnSource::ConstantData: info = buffer_of(cb, s->constants.data(), s->constants.size()); break;
                case NvnSource::UniformBlock:
                case NvnSource::UniformAsStorage: {
                    const Range& r = b.nvn.index >= 0 && b.nvn.index < 18 ? ctx.state.uniforms[st][b.nvn.index] : Range{};
                    const bool indexed = b.set == 0 && b.binding < 64 && (dynamic_uniform_bindings(s) >> b.binding & 1);
                    const uint64_t bound = std::min<uint64_t>(r.size, 0x10000), least = pad_min(indexed ? 0x10000 : 0x1000);
                    if (counts::sampling) counts::read(counts::kUniform, r.address, bound);
                    static const bool traced = std::getenv("NX_TRACE_C8") != nullptr;
                    // Found again, it meets no written range, so there is no composed copy for a write to spoil.
                    if (!traced && buffer_again(r.address, bound, least, info)) break;
                    const uint64_t pools = pools_generation();
                    const uint8_t* p = r.address ? guest_bytes(r.address) : nullptr;
                    if (b.nvn.source == NvnSource::UniformAsStorage && p && may_write(s, b))
                        written_may_write(p, bound);
                    // Reads past the bound size return 0 on Maxwell and garbage on Metal (a UI shader read c3[10]
                    // of a 0x90-byte block and wrote Inf): the bound data goes in a zero-padded 4 KB at least.
                    // Banks the shader indexes with a computed value (clamped to 64 KB, nvn_spirv_patch.cpp): all
                    // 64 KB, so every read past the data returns 0 as on Maxwell.
                    if (static const bool tr8 = std::getenv("NX_TRACE_C8") != nullptr; tr8 && s->stage == ShaderStage::Fragment && b.nvn.index == 5 && p) {
                        static int shown = 0;
                        if (shown++ % 5000 == 0) {  // tile light counts of the uber shaders' c8: word at 8196 + tile * 256
                            const uint32_t* w = reinterpret_cast<const uint32_t*>(p);
                            std::string line;
                            uint32_t nonzero = 0;
                            for (uint32_t t = 0; t < 144 && (8196 + t * 256 + 4) <= r.size; t++) {
                                uint32_t c = w[(8196 + t * 256) / 4];
                                nonzero += c != 0;
                                if (t < 24) line += " " + std::to_string(c);
                            }
                            uint64_t nz = 0, first = UINT64_MAX;
                            for (uint64_t k = 0; k < r.size / 4; k++)
                                if (w[k]) nz++, first = std::min<uint64_t>(first, k);
                            log("c8 @%llx: fs %s size %llu overlaps_written %d tiles with lights %u; nonzero words %llu first at %lld; counts:%s",
                                (unsigned long long)r.address, s->hash.c_str(), (unsigned long long)r.size, int(written_overlaps(p, r.size)), nonzero,
                                (unsigned long long)nz, (long long)first, line.c_str());
                        }
                    }
                    {
                        const tween::UniformRead reading(ctx.state.program, ctx.state.vertex_buffers[0].address, st, b.nvn.index);
                        info = buffer_of(cb, p, p ? bound : 0, least);
                    }
                    range_keep(r.address, bound, info.range, p, pools);
                    break;
                }
                case NvnSource::StorageBuffer: {
                    const uint8_t* p;
                    uint64_t size;
                    const uint64_t gpu = b.nvn.index >= 0 && b.nvn.index < 16 ? ctx.state.storage[st][b.nvn.index].address : 0;
                    if (counts::sampling && gpu)
                        counts::read(counts::kStorage, gpu, std::min<uint64_t>(ctx.state.storage[st][b.nvn.index].size, 16ull << 20));
                    if (s->stage != ShaderStage::Compute && !may_write(s, b) &&
                        buffer_again(gpu, std::min<uint64_t>(ctx.state.storage[st][b.nvn.index & 15].size, 16ull << 20),
                                     pad_min(0x10000), info))
                        break;
                    const uint64_t pools = pools_generation();
                    bool written = storage(s, b, st, p, size);
                    if (!written && s->stage != ShaderStage::Compute && written_overlaps(p, size)) written_count_bind();
                    if (!written && p && may_write(s, b)) written_may_write(p, size);
                    // At least 64 KB: Metal does not bound-check, and a shader writing past a small or missing
                    // buffer overwrote the next data in the upload buffer (garbage everywhere after a compute).
                    info = buffer_of(cb, p, size, written ? 0x10000 : pad_min(0x10000), written);
                    if (!written) range_keep(gpu, size, info.range, p, pools);
                    break;
                }
                case NvnSource::DriverConstants: {
                    if (ConstantsBlock* block = shared ? constants_block(ctx, s->stage, st) : nullptr) {
                        Upload u = dedup_host(block->bytes.data(), 0x1000, 256, block->upload);
                        info = {u.buffer, u.offset, 0x1000};
                        break;
                    }
                    auto c0 = driver_constants(ctx.state, s->stage, st);
                    info = buffer_of(cb, c0.data(), c0.size(), 16, false, false);
                    break;
                }
                default: info = buffer_of(cb, nullptr, 0x1000, 16, false, false); break;
            }
            // The composite uses the vertex exposure float and two fragment LUT-coordinate floats.
            if (trace_sampled_state && b.set == 0 && b.binding == 22 &&
                s->hash == "b6efe9c718a80e35" && info.range >= 0x6c) {
                VkDescriptorBufferInfo weights = info;
                weights.offset += 0x60;
                weights.range = 12;
                const uint64_t tag = 0xE200000000000000ull + g_stats.total;
                const bool captured = debug_buffer_snapshot(cb, weights, tag);
                log("flash-bloom-weights draw=%llu tag=%llx captured=%u",
                    (unsigned long long)g_stats.total, (unsigned long long)tag, unsigned(captured));
            }
            static const bool exposure_probe = std::getenv("NX_FLASH_EXPOSURE") != nullptr;
            if (exposure_probe && b.set == 0 &&
                ((b.binding == 4 && s->hash == "c0437ac64ccfc111") ||
                 (b.binding == 22 && s->hash == "c61922efb137d6e4"))) {
                static uint64_t polled = UINT64_MAX;
                static bool armed = false;
                static uint32_t remaining[2] = {640, 640};
                const uint64_t frame = g_frame.load();
                const bool lut = b.binding == 22;
                const uint32_t offset = lut ? 0x30 : 0;
                const uint32_t bytes = lut ? 8 : 0x30;
                if (!armed && polled != frame) {
                    polled = frame;
                    if (FILE* file = plat::fopen_utf8(plat::data_root() + "/flash_draw_probe", "rb")) {
                        std::fclose(file);
                        armed = true;
                    }
                }
                if (armed && remaining[lut] && info.range >= offset + bytes) {
                    --remaining[lut];
                    VkDescriptorBufferInfo scalar = info;
                    scalar.offset += offset;
                    scalar.range = bytes;
                    const uint64_t tag = (lut ? 0xE100000000000000ull : 0xE000000000000000ull) + g_stats.total;
                    const bool captured = debug_buffer_snapshot(cb, scalar, tag);
                    log("flash-%s frame=%llu submit=%llu draw=%llu tag=%llx captured=%u viewport=%d,%d,%d,%d",
                        lut ? "lut" : "exposure",
                        (unsigned long long)frame, (unsigned long long)t_replay_serial,
                        (unsigned long long)g_stats.total, (unsigned long long)tag, unsigned(captured),
                        ctx.state.viewport[0], ctx.state.viewport[1], ctx.state.viewport[2], ctx.state.viewport[3]);
                }
            }
            // Capture the actual bound GPU allocation before dynamic offsets are
            // split out. A CPU shadow may be stale after an earlier GPU write.
            static const std::string selection = [] {
                const char* value = std::getenv("NX_DUMP_FS_UNIFORMS");
                return std::string(value ? value : "");
            }();
            const bool selected = !selection.empty() && (selection.find(s->hash) != std::string::npos ||
                (s->stage == ShaderStage::Vertex && std::any_of(shaders.begin(), shaders.end(), [&](const ShaderInfo* stage) {
                    return stage->stage == ShaderStage::Fragment && selection.find(stage->hash) != std::string::npos;
                })));
            if (selected &&
                b.nvn.source == NvnSource::UniformBlock && b.nvn.index >= 0 && b.nvn.index < 18) {
                static const auto window = [] {
                    const auto range = diagnostic::capture_window(std::getenv("NX_DUMP_UNIFORM_FIRST_FRAME"),
                                                                   std::getenv("NX_DUMP_UNIFORM_LAST_FRAME"));
                    if (!range) log("uniform-capture: disabled invalid observed-frame window");
                    return range;
                }();
                const auto observed_frame = g_frame.load(std::memory_order_relaxed);
                if (window && window->contains(observed_frame)) {
                    static std::map<std::string, std::vector<uint64_t>> captured_draws;
                    static uint64_t sequence = 0;
                    auto& draws = captured_draws[s->hash];
                    static const uint64_t from = [] {  // NX_DUMP_FS_UNIFORMS=...@<draw>: not before that draw
                        const auto at = selection.find('@');
                        return at == std::string::npos ? 0ull : std::strtoull(selection.c_str() + at + 1, nullptr, 10);
                    }();
                    if (g_stats.done >= from && draws.size() < 2 &&
                        std::find(draws.begin(), draws.end(), g_stats.done) == draws.end())
                        draws.push_back(g_stats.done);
                    if (sequence < 64 && std::find(draws.begin(), draws.end(), g_stats.done) != draws.end()) {
                        const auto tag = 0xd000000000000000ull | ++sequence;
                        const auto& bound = ctx.state.uniforms[st][b.nvn.index];
                        const bool captured = debug_buffer_snapshot(cb, info, tag);
                        log("uniform-capture shader=%s draw=%llu stage=%u bank=%u source-gpu=%llx source-bytes=%llu descriptor-bytes=%llu tag=%llx captured=%u observed-frame=%llu submit=%llu present=%llu",
                            s->hash.c_str(), (unsigned long long)g_stats.done, unsigned(st), unsigned(b.nvn.index + 3),
                            (unsigned long long)bound.address, (unsigned long long)bound.size,
                            (unsigned long long)info.range, (unsigned long long)tag, unsigned(captured),
                            (unsigned long long)observed_frame, (unsigned long long)measurement::submit_id,
                            (unsigned long long)measurement::present_id);
                    }
                }
            }
            VkDescriptorType type = VkDescriptorType(b.type);
            if (b.set == 0 && b.binding < 64 && layout.dynamic >> b.binding & 1) {  // the offset goes with the bind
                d.dynamic |= 1ull << b.binding, d.dynamic_offset[b.binding] = uint32_t(info.offset);
                info.offset = 0, type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            }
            const VkDescriptorSet to = set_of(b.set);
            if (d.direct) {
                d.plan.push_back({b.binding, uint32_t(type), handle_bits(info.buffer), info.offset, info.range});
                continue;
            }
            buffers.push_back(info);
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = to;
            w.dstBinding = b.binding;
            w.descriptorCount = 1;
            w.descriptorType = type;
            w.pBufferInfo = &buffers.back();
            writes.push_back(w);
        }
    }
    const DrawTextures& t = ctx.textures;
    for (size_t k = 0; k < t.bindings.size(); k++) {
        auto [s, b] = t.bindings[k];
        const ResolvedTexture r = k < t.resolved.size() ? t.resolved[k] : ResolvedTexture{};
        VkDescriptorImageInfo ii{};
        ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        const bool native_null=!r.texture&&vk_null_descriptors()&&native_shader_uses_sampled_float_profile(s);
        const Texture* companion_source=r.texture&&b->image.depth&&native_shader_uses_sampled_float_profile(s)?(r.object?r.object:get<Texture>(r.texture)):nullptr;
        const bool companion=companion_source&&!native_sampled_shadow_compatible(b->image.arrayed,companion_source->target,companion_source->depth,companion_source->samples,r.view.format?r.view.format:companion_source->format,companion_source->depth_stencil_mode,r.sampler.compare_mode,r.sampler.compare_func)&&
            reads_shadow_companion(b->image,companion_source,r.view.format?r.view.format:companion_source->format,r.sampler);
        try {
            ii.imageView = native_null?VK_NULL_HANDLE:companion ? shadow_companion_view(cb, r.texture, b->image, r.view, &ii.imageLayout)
                                     : r.texture ? sampled_view(cb, r.texture, b->image, &r.view, &ii.imageLayout, native_shader_uses_sampled_float_profile(s), r.object,
                                                   r.memo&&r.memo->fill==r.memo_fill?r.memo:nullptr)
                                     : dummy_view(cb, b->image);
        } catch(...) {
            const auto& draw=current_draw_invocation;
            log("CRASH: sampled descriptor shader=%s texture=%llx handle=%llx binding=%u slot=%d texture-pool=%llx sampler-pool=%llx dim=%u array=%u depth=%u view=%u/%u:%u/%u format=%u draw=%u/%u/%d/%d",
                s->hash.c_str(),(unsigned long long)r.texture,(unsigned long long)(k<t.handles.size()?t.handles[k]:0),
                b->binding,b->nvn.index,(unsigned long long)ctx.state.texture_pool,(unsigned long long)ctx.state.sampler_pool,
                b->image.dim,unsigned(b->image.arrayed),unsigned(b->image.depth),r.view.base_level,r.view.levels,
                r.view.min_layer,r.view.layers,r.view.format,unsigned(draw.active),unsigned(draw.indexed),draw.count,draw.instances);
            throw;
        }
        // The 4x2 race composite can receive a corrupt bloom mip 1.
        // Use its valid base bloom image until the mip producer is repaired.
        static const bool split_bloom_base = std::getenv("NX_PROBE_SPLIT_BLOOM_BASE") != nullptr;
        SamplerInfo sampled = r.sampler;
        const bool pin_bloom = split_bloom_base && r.texture && b->binding == 129 &&
            s->hash == "c61922efb137d6e4" && r.view.base_level == 0 &&
            sampled.lod_min == 1.0f && sampled.lod_max == 1.0f &&
            ctx.state.viewport[2] == 480 && ctx.state.viewport[3] == 540;
        if (pin_bloom) {
            sampled.lod_min = sampled.lod_max = 0.0f;
            static bool reported = false;
            if (!reported) {
                reported = true;
                log("nvn: split-screen composite uses bloom mip 0");
            }
        }
        ii.sampler = r.vk_sampler && !pin_bloom ? r.vk_sampler : sampler_for(sampled, b->image.depth);
        if (trace_sampled_state) {
            const Texture* texture = r.texture ? get<Texture>(r.texture) : nullptr;
            const GpuImage* image = texture ? texture->image.get() : nullptr;
            log("flash-sampled draw=%llu binding=%u shader=%s texture=%llx image=%p view=%p layout=%u "
                "mips=%u+%u layers=%u+%u image-mips=%u sampler=%p filter=%u/%u wrap=%u,%u,%u "
                "lod=%g,%g,%g border=%g,%g,%g,%g",
                (unsigned long long)g_stats.total, b->binding, s->hash.c_str(),
                (unsigned long long)r.texture, image ? (void*)image->image : nullptr,
                (void*)ii.imageView, unsigned(ii.imageLayout), r.view.base_level, r.view.levels,
                r.view.min_layer, r.view.layers, image ? image->levels : 0, (void*)ii.sampler,
                r.sampler.min_filter, r.sampler.mag_filter, r.sampler.wrap[0], r.sampler.wrap[1],
                r.sampler.wrap[2], sampled.lod_min, sampled.lod_max, sampled.lod_bias,
                r.sampler.border[0], r.sampler.border[1], r.sampler.border[2], r.sampler.border[3]);
        }
        write_image(2, *b, ii);
    }
    for (const ShaderInfo* s : shaders) {
        int st = api_stage(s->stage);
        for (const DescriptorBinding& b : s->refl.bindings) {
            if (b.set != 3) continue;
            uint64_t handle = b.nvn.source == NvnSource::ImageBinding && b.nvn.index >= 0 && b.nvn.index < 16
                                  ? ctx.state.images[st][b.nvn.index]
                                  : 0;
            uint64_t texture = 0;
            SamplerInfo si;
            ViewInfo view;
            if (handle) texture_for(ctx.state, handle & 0xFFFFF, texture, si, &view);
            VkDescriptorImageInfo ii{};
            ii.imageView = storage_view(cb, texture, b.image, texture ? &view : nullptr);
            ii.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            write_image(3, b, ii);
        }
    }
}

void sets_unbound(DrawContext& ctx) { ctx.sets.bound = {}; }

void bind_sets(VkCommandBuffer cb, DrawContext& ctx, VkPipelineBindPoint point, const ProgramLayout& layout) {
    Descriptors& d = ctx.sets.building;
    if (set_cache_on()) resolve_sets(ctx, layout);
    if (!d.writes.empty()) p_vkUpdateDescriptorSets(vk_device(), uint32_t(d.writes.size()), d.writes.data(), 0, nullptr);
    // Set 0's dynamic offsets, in binding order (every dynamic binding of the layout; one no stage wrote: 0).
    uint32_t offsets[64];
    uint32_t noff = 0;
    for (uint64_t m = layout.dynamic; m; m &= m - 1) {
        uint32_t b = uint32_t(__builtin_ctzll(m));
        offsets[noff++] = d.dynamic >> b & 1 ? d.dynamic_offset[b] : 0;
    }
    if (draw_slow(kSlowEmptySets)) {
        if (point == VK_PIPELINE_BIND_POINT_GRAPHICS) sets_unbound(ctx);
        p_vkCmdBindDescriptorSets(cb, point, layout.layout, 0, 4, d.sets, noff, offsets);
        return;
    }
    static const bool rebind = [] {
        const char* e = std::getenv("NX_SET_REBIND");
        return e && e[0] == '1';
    }();
    bool bound[4] = {};
    if (point == VK_PIPELINE_BIND_POINT_GRAPHICS) {
        BoundSets& have = ctx.sets.bound;
        if (have.layout != layout.layout) have = {}, have.layout = layout.layout;
        for (uint32_t k = 0; k < 4; k++) {
            if (!d.sets[k]) continue;
            bound[k] = !rebind && have.sets[k] == d.sets[k] && !(k == 0 && noff);
            have.sets[k] = d.sets[k], ctx.sets.kept += bound[k];
        }
    }
    for (uint32_t k = 0; k < 4;) {
        if (!d.sets[k]) {
            k++, ctx.sets.skipped++;
            continue;
        }
        if (bound[k]) {
            k++;
            continue;
        }
        uint32_t n = 1;
        while (k + n < 4 && d.sets[k + n] && !bound[k + n]) n++;
        p_vkCmdBindDescriptorSets(cb, point, layout.layout, k, n, d.sets + k, k == 0 ? noff : 0, offsets);
        k += n;
    }
}

static void trace_flash_binding(const State& state, const ShaderInfo& shader, const DescriptorBinding& binding, uint64_t handle,
                                uint64_t key, const Texture* texture, const ResolvedTexture& resolved, bool null_view) {
    static const auto window = [] {
        const char* enabled = std::getenv("NX_FLASH_BIND_TRACE");
        if (!enabled || std::strcmp(enabled, "1") != 0) return std::optional<diagnostic::CaptureWindow>{};
        const auto range = diagnostic::capture_window(std::getenv("NX_FLASH_BIND_FIRST_FRAME"),
                                                       std::getenv("NX_FLASH_BIND_LAST_FRAME"));
        if (!range) log("flash-bind: disabled invalid observed-frame window");
        return range;
    }();
    const uint32_t id = handle_texture(handle, nullptr);
    if (!window || !id) return;
    const auto frame = g_frame.load(std::memory_order_relaxed);
    if (!window->contains(frame)) return;
    static uint32_t lines = 0;
    if (lines >= 4096) return;
    ++lines;

    const auto* pool = get<DescriptorPool>(state.texture_pool);
    PoolEntry marked;
    uint64_t current = 0, current_snapshot = 0;
    bool historical = false;
    if (pool) {
        std::shared_lock lock(objects_lock());
        historical = pool_entry_at(state.texture_pool, id, t_replay_mark, marked);
        if (const auto entry = pool->textures.find(id); entry != pool->textures.end()) current = entry->second;
        if (const auto entry = pool->snapshots.find(id); entry != pool->snapshots.end())
            current_snapshot = entry->second;
    }
    const auto& view = resolved.view;
    log("flash-bind frame=%llu present-epoch=%llu submit=%llu replay=%llu mark=%llu draw=%llu done=%llu "
        "shader=%s stage=%d slot=%d handle=%llx pool=%llx sampler-pool=%llx selected=%llx object=%p image=%p "
        "memory=%llx gpu=%llx expected=%u/%u/%u actual=%u:%ux%ux%u format=%u "
        "mip=%u+%u layer=%u+%u view-format=%u swizzle=%x compare=%u/%u "
        "historical=%u marked=%llx marked-snapshot=%llx current=%llx current-snapshot=%llx outcome=%s",
        (unsigned long long)frame, (unsigned long long)measurement::present_epoch.load(std::memory_order_relaxed),
        (unsigned long long)measurement::submit_id, (unsigned long long)t_replay_serial,
        (unsigned long long)t_replay_mark, (unsigned long long)g_stats.total, (unsigned long long)g_stats.done,
        shader.hash.c_str(), api_stage(shader.stage), binding.nvn.index, (unsigned long long)handle,
        (unsigned long long)state.texture_pool, (unsigned long long)state.sampler_pool, (unsigned long long)key,
        (const void*)texture, texture ? (const void*)texture->image.get() : nullptr,
        (unsigned long long)(texture ? texture->memory : 0), (unsigned long long)(texture ? texture->gpu : 0),
        unsigned(binding.image.dim), unsigned(binding.image.arrayed), unsigned(binding.image.depth),
        texture ? texture->target : 0, texture ? texture->width : 0, texture ? texture->height : 0,
        texture ? texture->depth : 0, texture ? texture->format : 0,
        view.base_level, view.levels, view.min_layer, view.layers, view.format, view.swizzle,
        resolved.sampler.compare_mode, resolved.sampler.compare_func, unsigned(historical),
        (unsigned long long)marked.texture, (unsigned long long)marked.snapshot,
        (unsigned long long)current, (unsigned long long)current_snapshot, null_view ? "null-descriptor" : "fatal");
}

// Texture bindings of a program's stages and their handles, into the context. kNeedBreak: one needs a transfer or a
// layout change (so no render pass may be open while the sets are built); kSampledPending: one has a pending clear.
uint32_t gather_textures(DrawContext& ctx, const std::vector<const ShaderInfo*>& shaders) {
    perf::Scope perf_scope(perf::Region::Textures);
    DrawTextures& t = ctx.textures;
    if (draw_slow(kSlowScratch))
        t = DrawTextures{};
    else
        t.bindings.clear();
    uint32_t out = 0;
    for (const ShaderInfo* s : shaders)
        for (const DescriptorBinding& b : s->refl.bindings) {
            if (b.set == 2) t.bindings.push_back({s, &b});
            if (b.set == 3) out |= kNeedBreak;  // storage images change layout
        }
    g_draw_images.clear();
    t.handles.assign(t.bindings.size(), 0);
    t.resolved.assign(t.bindings.size(), ResolvedTexture{});
    const uint64_t submit_ns = submit_start_ns();
    for (size_t k = 0; k < t.bindings.size(); k++) {
        auto [s, b] = t.bindings[k];
        int st = api_stage(s->stage);
        uint64_t handle = 0;
        if (b->nvn.source == NvnSource::SamplerBinding && b->nvn.index >= 0 && b->nvn.index < 32)
            handle = ctx.state.textures[st][b->nvn.index];
        else if (b->nvn.source == NvnSource::HandleInUniform && b->nvn.bank >= 3) {
            const Range& r = ctx.state.uniforms[st][b->nvn.bank - 3];
            const uint8_t* p = r.address ? guest_bytes(r.address) : nullptr;
            if (p && uint64_t(b->nvn.word) * 4 + 4 <= r.size) handle = *reinterpret_cast<const uint32_t*>(p + b->nvn.word * 4);
        }
        t.handles[k] = handle;
        ResolvedTexture& r = t.resolved[k];
        uint64_t texture = 0;
        Texture* object = nullptr;  // get<Texture>(texture), kept beside it
        bool native_null_binding=false;
        bool shadow_companion=false;
        bool sampler_only = false;
        // A pool entry naming a texture that no longer exists samples the dummy, like no texture: it ended the
        // render pass at every draw (~1.4M times in a run, docs/nvn/DEBUG.md #34).
        HandleSlot* slot = handle_slot(ctx.state, handle);
        if (slot) {
            if (slot->object) texture = slot->texture, object = slot->object, object->last_sampled = submit_ns;
            r.sampler = slot->sampler, r.view = slot->view;
            sampler_only = slot->sampler_only;
            VkSampler& vk = slot->vk_sampler[b->image.depth ? 1 : 0];  // the same for every draw: a cache key built
            if (!vk) vk = sampler_for(slot->sampler, b->image.depth);  // per binding otherwise (nvn_sampler.cpp)
            r.vk_sampler = vk;
            if (plan_fast(kPlanViews)) r.memo = &slot->memo, r.memo_fill = slot->memo.fill;
        } else {
            lookup_handle(ctx.state, handle, texture, r.sampler, &r.view, nullptr, &sampler_only);
            if (Texture* sampled = texture ? get<Texture>(texture) : nullptr)
                object = sampled, sampled->last_sampled = submit_ns;
            else
                texture = 0;
        }
        const uint32_t shape_bit=1u<<((b->image.dim&7)|uint32_t(b->image.arrayed)<<3|uint32_t(b->image.depth)<<4);
        const bool fits=slot&&object&&(slot->fits&shape_bit)&&plan_fast(kPlanViews);
        if(!fits&&native_shader_uses_sampled_float_profile(s)) {
            const auto* actual=object;
            const uint32_t format=actual?(r.view.format?r.view.format:actual->format):0;
            bool compatible=false;
            if(actual){
                if(b->image.dim==2)compatible=native_volume_ready_for_sample(*actual);
                else if(b->image.depth){
                    compatible=native_sampled_shadow_compatible(b->image.arrayed,actual->target,actual->depth,actual->samples,format,actual->depth_stencil_mode,r.sampler.compare_mode,r.sampler.compare_func);
                    if(!compatible)compatible=shadow_companion=reads_shadow_companion(b->image,actual,format,r.sampler);
                }
                else if(b->image.arrayed&&b->image.dim==3)compatible=native_sampled_cube_array_float_compatible(actual->target,actual->width,actual->height,actual->depth,actual->samples,format);
                else if(b->image.arrayed)compatible=native_sampled_array_float_compatible(actual->target,actual->depth,actual->samples,format)||native_sampled_depth_float_compatible(true,actual->target,actual->depth,actual->samples,format,actual->depth_stencil_mode,r.sampler.compare_mode);
                else if(b->image.dim==3)compatible=native_sampled_cube_float_compatible(actual->target,actual->width,actual->height,actual->samples,format);
                else compatible=native_sampled_2d_float_compatible(actual->target,actual->depth,actual->samples,format)||native_sampled_depth_float_compatible(false,actual->target,actual->depth,actual->samples,format,actual->depth_stencil_mode,r.sampler.compare_mode);
                if(!b->image.depth&&r.sampler.compare_mode!=0)compatible=false;
                // A plain 2D lookup of an array reads the view's first layer (view_of makes that one-layer view), as the
                // texture unit does. Rejecting it bound a null view. NX_LAYER_AS_2D=0: reject it as before.
                static const bool layer_as_2d=[]{const char* e=std::getenv("NX_LAYER_AS_2D");return !e||e[0]!='0';}();
                if(!compatible&&layer_as_2d&&!b->image.arrayed&&!b->image.depth&&b->image.dim!=2&&b->image.dim!=3&&
                   actual->target==4&&r.view.min_layer<actual->depth&&r.sampler.compare_mode==0)
                    compatible=native_sampled_array_float_compatible(4,actual->depth,actual->samples,format)||
                               native_sampled_depth_float_compatible(true,4,actual->depth,actual->samples,format,actual->depth_stencil_mode,0);
            }
            const bool mismatch = !compatible;
            if(compatible&&slot&&object&&!shadow_companion&&b->image.dim!=2)slot->fits|=shape_bit;
            const uint64_t selected = texture;
            if(!compatible){
                // A patch module's extra views can bind a handle whose texture was never registered.
                static const bool null_missing=[]{const char* e=std::getenv("NX_NULL_MISSING_TEXTURES");
#if NX_PATCH_MODULE
    return !e||e[0]!='0';
#else
    return e&&e[0]=='1';
#endif
}();
                static const bool sampler_only_null = [] {
                    const auto* value = std::getenv("NX_SAMPLER_ONLY_NULL");
                    return value && value[0] == '1';
                }();
                const bool empty=!actual&&(handle==0||null_missing||(sampler_only_null&&sampler_only));
                // A one-layer 2D view has no cube view. Match the reference's
                // unavailable typed-view handling with a real Vulkan null view.
                const bool no_cube_view=actual&&b->image.dim==3&&!b->image.depth&&actual->width&&actual->height&&
                    native_sampled_2d_float_compatible(actual->target,actual->depth,actual->samples,format)&&r.sampler.compare_mode==0;
                // Without null descriptors (MoltenVK) the slot reads the 1x1 stand-in of its shape instead
                // (nvn_dummy.cpp): depth 1 for a depth slot, zero colour otherwise. Both cases came up in a race on an
                // Apple M5.
                if(empty||no_cube_view||null_missing){compatible=true;native_null_binding=vk_null_descriptors();texture=0;
                    // Once per shader slot and kind of texture: a plain count was used up before the first menu.
                    using Case=std::tuple<const ShaderInfo*,int,bool,uint32_t,uint32_t,uint32_t>;
                    static std::set<Case> seen;
                    // The cases met lately: a slot empty in every draw walked the tree each time to say nothing.
                    static Case lately[64];
                    const Case now{s,b->nvn.index,handle==0,actual?actual->target:~0u,actual?std::min(actual->depth,2u):0,format};
                    Case& before=lately[(uintptr_t(s)>>4^uintptr_t(b->nvn.index)*7)&63];
                    if(before==now){}
                    else if(before=now;seen.size()<2000&&seen.insert(now).second)
                        log("native %s sampled view shader=%s slot=%d handle=%llx dim=%u array=%u depth=%u unavailable-cube=%u actual target=%d %ux%ux%u format=%u compare=%u frame=%llu",
                            native_null_binding?"null":"stand-in",s->hash.c_str(),b->nvn.index,(unsigned long long)handle,b->image.dim,unsigned(b->image.arrayed),
                            unsigned(b->image.depth),unsigned(no_cube_view),actual?int(actual->target):-1,actual?actual->width:0,actual?actual->height:0,
                            actual?actual->depth:0,format,r.sampler.compare_mode,(unsigned long long)g_frame.load());
                }
            }
            if (mismatch) trace_flash_binding(ctx.state, *s, *b, handle, selected, actual, r, native_null_binding);
            if(!compatible){
                log("nvn: required texture resolution %s",explain_texture_slot(handle).c_str());
                log("native failed handle selected=%llx replay=%llu/%llu handle-cache-mark=%llu cache-serial=%llu generation=%llu used=%u",
                    (unsigned long long)texture,(unsigned long long)t_replay_mark,(unsigned long long)t_replay_serial,
                    (unsigned long long)g_handle_mark,(unsigned long long)g_handle_serial,(unsigned long long)g_handle_generation,g_handle_used);
                for(const auto& cached:g_handle_slots)
                    if(cached.generation==g_handle_generation&&cached.handle==(handle&0xffffffffull)&&
                       cached.texture_pool==ctx.state.texture_pool&&cached.sampler_pool==ctx.state.sampler_pool)
                        log("native failed cached handle texture=%llx object=%p",(unsigned long long)cached.texture,(void*)cached.object);

                const auto& draw=current_draw_invocation;
                log("native failed draw active=%u indexed=%u count=%d instances=%d base=%d",unsigned(draw.active),unsigned(draw.indexed),draw.count,draw.instances,draw.base);
                log("native sampled view levels=%u/%u layers=%u/%u format=%u swizzle=%x",r.view.base_level,r.view.levels,r.view.min_layer,r.view.layers,r.view.format,r.view.swizzle);
                debug_registered_texture_view(ctx.state.texture_pool,uint32_t(handle&0xfffff));
            }
            if(!compatible)fatal("bound texture does not match offline sampled float shader profile shader=%s handle=%llx texture_pool=%llx sampler_pool=%llx slot=%d expected_dim=%u expected_array=%u expected_depth=%u target=%u depth=%u format=%u compare=%u/%u",s->hash.c_str(),(unsigned long long)handle,(unsigned long long)ctx.state.texture_pool,(unsigned long long)ctx.state.sampler_pool,b->nvn.index,b->image.dim,unsigned(b->image.arrayed),unsigned(b->image.depth),actual?actual->target:0,actual?actual->depth:0,format,r.sampler.compare_mode,r.sampler.compare_func);
        }
        r.texture = texture;
        if (!texture || !texture_pointers_on()) object = nullptr;
        r.object = object;
        if(native_null_binding)continue; // No upload, layout transition or dummy image.
        if(shadow_companion)out |= kNeedBreak; // its copy
        if (object ? !sampled_ready(object) : texture ? !sampled_ready(texture) : !dummy_ready(b->image)) out |= kNeedBreak;
        if (!texture) continue;
        GpuImage* img = object && object->image ? object->image.get() : image_of(texture);
        // Sampling one of the open pass's targets (a depth buffer read back by the character lighting) needs what
        // was rendered stored first: a fresh pass. SetRenderTargets used to end every pass, which did this by chance
        // (docs/nvn/DEBUG.md #35). Only when a draw of this pass wrote it (pass_wrote, nvn_draw.cpp).
        if (img) g_draw_images.push_back(img);
        if (pass_wrote(img)) out |= kNeedBreak;
        if (clears_pending_image(img)) out |= kNeedBreak | kSampledPending;
    }
    return out;
}

// The zero stream (vertex binding 15): one per submit instead of 64 bytes per draw. Host bytes that never change, so
// dedup may share them.
Upload zero_stream() {
    static const uint8_t zeros[64] = {};
    static HostUpload kept;
    if (!draw_slow(kSlowUploads)) return dedup_host(zeros, sizeof zeros, 16, kept);
    Upload z = upload_alloc(64, 16);
    std::memset(z.ptr, 0, 64);
    return z;
}

// draw_inputs (nvn_written.cpp) with the indices shared: a mesh drawn in several passes of a submit (depth, shadows,
// colour) had its index buffer copied each time. Guest bytes, like the vertex streams, so dedup's rule holds; 8-bit
// indices are widened per draw as before.
bool draw_inputs_shared(VkCommandBuffer cb, const State& state, const ShaderInfo* vs, bool indexed, const Cmd& c, DrawInputs& in) {
    if (!indexed || draw_slow(kSlowUploads) || vk_index_type(c.mask) == VK_INDEX_TYPE_UINT8_EXT)
        return draw_inputs(cb, state, vs, indexed, c, in);
    draw_inputs(cb, state, vs, false, c, in);  // the vertex streams
    in.index_type = vk_index_type(c.mask);
    uint64_t bytes = uint64_t(uint32_t(c.i[0])) * index_size(c.mask);
    if (range_find(c.a[0], bytes, bytes, 16, in.index)) return true;
    const uint64_t pools = pools_generation();
    const uint8_t* p = guest_bytes(c.a[0]);
    if (!p) return false;
    dedup_forget_last();
    if (!written_read(cb, p, bytes, bytes, index_size(c.mask), in.index)) in.index = dedup_upload(p, bytes, bytes, 16);
    range_keep(c.a[0], bytes, bytes, p, pools);
    return true;
}

void sets_begin_submit(DrawContext& ctx) {
    handles_reset();
    ctx.sets.generation++, ctx.sets.used = 0, ctx.sets.arena.clear();
    ctx.sets.support_used = ctx.sets.constants_used = 0;
}

void sets_log(DrawContext& ctx) {
    if (g_handle_hits + g_handle_misses + ctx.sets.skipped)
        log("nvn: texture handles: %llu from the submit's cache, %llu looked up; %llu empty descriptor sets skipped",
            (unsigned long long)g_handle_hits, (unsigned long long)g_handle_misses, (unsigned long long)ctx.sets.skipped);
    if (ctx.sets.hits + ctx.sets.misses)
        log("nvn: descriptor sets: %llu reused from the submit's cache, %llu made, %llu still bound", (unsigned long long)ctx.sets.hits,
            (unsigned long long)ctx.sets.misses, (unsigned long long)ctx.sets.kept);
    ctx.sets.kept = 0;
    g_handle_hits = g_handle_misses = ctx.sets.skipped = ctx.sets.hits = ctx.sets.misses = 0;
}

}  // namespace nx::nvn::replay
