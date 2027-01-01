// What replaying one draw reads and changes, gathered in one object that is passed to the code doing it, so that a second
// thread can later replay draws with an object of its own (PARALLEL-REPLAY.md, step 1). Images, passes, clears,
// written ranges and uploads are not in here: they belong to the thread that replays in order.
#pragma once

#include <array>
#include <memory>
#include <vector>

#include "nvn_draw_state.h"

namespace nx::nvn::replay {

// What the command buffer already has bound and set. Vulkan keeps the pipeline, vertex and index buffers
// and dynamic state of a command buffer across its dynamic-rendering passes, and most draws repeated what the draw
// before them set (the vertex streams and the viewport of a whole pass): only what differs is recorded. Forgotten
// at each submit, on another command buffer, and when something else binds a pipeline there (the masked clear's
// fullscreen draw, nvn_mask_clear.cpp). NX_DRAW_SLOW: forgotten before every draw.
struct Bound {
    VkCommandBuffer cb = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    uint32_t vertex_set = 0;  // bit s: binding s holds vertex[s]
    Upload vertex[16];
    bool has_index = false, has_dynamic = false;
    Upload index;
    VkIndexType index_type = VK_INDEX_TYPE_UINT16;
    VkViewport viewport{};
    VkRect2D scissor{};
    float blend[4] = {};
    uint32_t raster[10] = {};  // raster_dynamic's inputs: stencil reference and masks per face, the depth bias
};

// Host data every draw binds (the support buffer, c[0]) is the same for most draws of a submit, and was built and
// copied for each stage of each draw (~11 KB per draw). DEBUG.md #30's rule stands: dedup shares bytes by address, so
// only bytes that do not change during the submit may go through it, and the stack copies these were built in did.
// Here each distinct content gets a block of its own for the submit, found by what it is made from, and dedup keeps
// one upload of it. The blocks are reused from sets_begin_submit on, where dedup starts over too.
struct SupportBlock {
    float width = 0, height = 0;  // the key: support_buffer_set_viewport's arguments
    SupportBuffer sb;
    HostUpload upload;
};
struct ConstantsBlock {
    int hw = 0;         // the key: the Maxwell stage (vertex 0, fragment 4) and the stage's storage bindings,
    Range storage[16];  // all driver_constants reads outside compute
    std::array<uint8_t, 0x1000> bytes;
    HostUpload upload;
};
inline constexpr size_t kBlocks = 32;  // more distinct ones in a submit: copied per draw, as before

// The sets being built: scratch kept from draw to draw (three vectors, one of them ~130 KB, were allocated per draw).
struct SetWrite {  // one write of a set, as the set cache compares it
    uint32_t binding = 0, type = 0;
    uint64_t a = 0, b = 0, c = 0;  // buffer, offset, range; or view, sampler, layout
};
SetWrite set_write(const VkWriteDescriptorSet& w);  // nvn_sets.cpp
struct Descriptors {
    VkDescriptorSet sets[4] = {};
    std::vector<VkWriteDescriptorSet> writes;
    std::vector<uint8_t> set_index;  // the set of each write (its dstSet is filled when the set is known)
    std::vector<VkDescriptorBufferInfo> buffers;
    std::vector<VkDescriptorImageInfo> images;
    std::vector<SetWrite> key[4];  // scratch for the set cache, by set
    // A draw planned for a worker takes its writes from here instead of `writes`, `buffers` and `images`.
    bool direct = false;
    std::vector<SetWrite> plan;
    uint64_t dynamic = 0;              // set 0 bindings given a dynamic offset (ProgramLayout::dynamic)
    uint32_t dynamic_offset[64] = {};  // their ring offsets, by binding
};

// The set cache (docs/nvn/android-perf/PLAN.md R3): a set with the same layout and the same writes as one made earlier
// in this submit is that set. Every draw allocated and wrote up to four sets (~1,500 allocations and ~5,000 writes per
// course frame), most of it driver time on Adreno; texture sets repeat across the draws of a material, and buffer sets
// whenever dedup gave the same ring offsets. Sets come from the submit's pool and are reset with it, so entries live
// one submit (sets_begin_submit). The writes are compared in full, not by hash only. NX_SET_CACHE=0: off.
struct CachedSet {
    uint64_t generation = 0, hash = 0;
    VkDescriptorSetLayout layout = VK_NULL_HANDLE;
    uint32_t at = 0, n = 0;  // its writes in SetState::arena
    VkDescriptorSet set = VK_NULL_HANDLE;
};
// Half are used at most. An 8-player submit makes about 3,900 sets, near the 4096 that 8192 slots could keep.
inline constexpr uint32_t kSetSlots = 16384;

// A set with no binding in the layout is statically used by no shader, so nothing need be bound there: the runs of
// sets build_sets allocated are bound, in ascending order (each bind leaves the lower sets, bound with this same
// layout, undisturbed).
//
// A set the command buffer already has at its number, bound with this same pipeline layout, stays bound: only a bind
// with another layout or a new command buffer takes it away, and a set is never written again within its submit. What
// is bound is forgotten wherever DrawContext::bound forgets the pipeline. Set 0 is bound each time when it has
// dynamic offsets. NX_SET_REBIND=1: every set, every draw.
struct BoundSets {
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkDescriptorSet sets[4] = {};
};

struct SetState {
    Descriptors building;
    BoundSets bound;
    CachedSet cache[kSetSlots];
    std::vector<SetWrite> arena;
    uint64_t generation = 1, hits = 0, misses = 0, kept = 0, skipped = 0;
    uint32_t used = 0;
    std::vector<std::unique_ptr<SupportBlock>> support;
    std::vector<std::unique_ptr<ConstantsBlock>> constants;
    size_t support_used = 0, constants_used = 0;
    size_t recent_constants[2] = {};  // the last block of the vertex and of the fragment stage: most draws repeat it
    // Where bind_sets gets new sets: null, the submit's pool (descriptor_set). A replay worker has pools of its own.
    VkDescriptorSet (*allocate)(void* allocator, VkDescriptorSetLayout layout) = nullptr;
    void* allocator = nullptr;
};

struct DrawContext {
    State state;
    DrawTextures textures;  // filled by gather_textures, read by build_sets and the traces of the same draw
    Bound bound;
    SetState sets;
    uint64_t state_set = 0, state_kept = 0;  // state commands recorded and left out, for the log
};
extern DrawContext g_context;  // the replay thread's (nvn_draw.cpp); g_state is its state

uint32_t gather_textures(DrawContext& ctx, const std::vector<const ShaderInfo*>& shaders);
void build_sets(VkCommandBuffer cb, DrawContext& ctx, const std::vector<const ShaderInfo*>& shaders,
                const ProgramLayout& layout, bool trace_sampled_state = false);
// vkUpdateDescriptorSets for what build_sets made, then the sets bound at `point`.
void bind_sets(VkCommandBuffer cb, DrawContext& ctx, VkPipelineBindPoint point, const ProgramLayout& layout);
// The graphics sets a command buffer holds are no longer known: a new one, or another pipeline layout bound in it.
void sets_unbound(DrawContext& ctx);

}  // namespace nx::nvn::replay
