// The draw replay's bound state (nvn_draw.cpp), shared with its debug traces (nvn_draw_trace.cpp).
#pragma once

#include <array>
#include <utility>
#include <vector>

#include "nvn_pipeline.h"

namespace nx::nvn::replay {

constexpr int kStages = 6;  // NVN shader stages: 0 vertex, 1 fragment, 2 geometry, 3/4 tessellation, 5 compute

struct Range {
    uint64_t address = 0, size = 0;
};

struct State {
    uint64_t program = 0;
    Range uniforms[kStages][18], storage[kStages][16], vertex_buffers[16];
    uint64_t textures[kStages][32] = {};  // NVN texture handles by sampler binding
    uint64_t images[kStages][16] = {};    // NVN image handles by image binding (BindImage)
    uint64_t texture_pool = 0, sampler_pool = 0;
    std::vector<VertexAttrib> attribs;
    std::vector<VertexStream> streams;
    BlendTarget blend[8];
    ColorStateInfo color;
    ChannelMaskInfo mask;
    DepthStencilInfo depth;
    PolygonInfo polygon;
    float blend_color[4] = {};
    int32_t viewport[4] = {}, scissor[4] = {};
    bool rasterizer_discard = false, render_enable = true;  // SetRasterizerDiscard / SetRenderEnable: draws skipped
    uint64_t conditional_address = 0;
    uint32_t conditional_mode = 0;
    bool has_viewport = false, has_scissor = false;
    float depth_near = 0, depth_far = 1;
    float point_size = 1;
    // Command-buffer rasterizer state (nvn_raster.cpp), per face 0 front, 1 back. NVN's defaults: masks 0xFF, ref 0.
    uint8_t stencil_ref[2] = {0, 0}, stencil_compare_mask[2] = {0xFF, 0xFF}, stencil_write_mask[2] = {0xFF, 0xFF};
    float bias_factor = 0, bias_units = 0, bias_clamp = 0;  // SetPolygonOffsetClamp
    bool depth_bounds = false, depth_clamp = false;
    bool alpha_to_coverage = false;  // BindMultisampleState (G7)
    float depth_bounds_range[2] = {0, 1};
    // Another number after every change of attribs, streams, blend, color, mask, depth or polygon by a command
    // (nvn_draw_state.cpp), never one used before; 0: none of them was set by a command yet.
    uint64_t key_serial = 0;
};

struct Stats {
    uint64_t total = 0, no_program = 0, no_vertex = 0, no_pipeline = 0, no_indices = 0, done = 0, to_window = 0;
    uint64_t dispatches = 0;
    uint64_t breaks_textures = 0, breaks_targets = 0;  // render passes ended by a draw: uploads/layouts, new targets
};

// The state of the thread that replays in order (nvn_draw_context.h), for the code only that thread runs: clears, passes
// and traces. What a draw does for itself is given its state.
extern State& g_state;
extern Stats g_stats;

const uint8_t* guest_bytes(uint64_t gpu);
uint32_t handle_texture(uint64_t handle, uint32_t* sampler);
// The texture and sampler a handle names in the bound pools.
void texture_for(const State& state, uint64_t handle, uint64_t& texture, SamplerInfo& sampler, ViewInfo* view = nullptr);
inline void texture_for(uint64_t handle, uint64_t& texture, SamplerInfo& sampler, ViewInfo* view = nullptr) {
    texture_for(g_state, handle, texture, sampler, view);
}
std::string explain_texture_slot(uint64_t handle);  // NX_FRAME_SIG: the slot at the mark and now (nvn_sets.cpp)

// NX_SNAP_FOLLOW (nvn_draw_trace.cpp): log and snapshot this draw.
bool snap_follow(const Targets& t, const ShaderInfo* vs, const ShaderInfo* fs, const std::vector<uint64_t>& handles);
// NX_TRACE_NAN=1 (nvn_draw_trace.cpp): non-finite or huge floats in what compute shaders wrote, with the shader.
void trace_nan_dispatch(const ShaderInfo* cs);
void trace_nan_write_back(const uint8_t* from, const uint8_t* to, uint64_t size);
// NX_TRACE_PASSES=<first draw> (nvn_draw_trace.cpp): 4000 pass events from that draw on (begin with its load ops,
// end with its reason, clears deferred or done in the pass), each with its colour target 0 and depth.
void trace_pass(const char* what, const Targets& t, uint32_t a, uint32_t b);
using TexBindings = std::vector<std::pair<const ShaderInfo*, const DescriptorBinding*>>;
// NX_TRACE_DRAWS & co (docs/nvn/DEBUG.md): logs a replayed draw with its state, when the switches select it.
void trace_draw(const Targets& t, uint32_t mode, bool indexed, const Cmd& c, const ShaderInfo* vs,
                const ShaderInfo* fs, const TexBindings& tex_bindings, const std::vector<uint64_t>& handles);

}  // namespace nx::nvn::replay

namespace nx::nvn {
uint64_t submit_start_ns();  // host ns at the start of the submit being replayed
bool draw_call(VkCommandBuffer cb, const Targets& t, uint32_t mode, bool indexed, const Cmd& c);
void dispatch_call(VkCommandBuffer cb, const Cmd& c);
}  // namespace nx::nvn

namespace nx::nvn::replay {

// nvn_dedup.cpp: one copy per submit of the same guest bytes (padded to `padded` with zeros).
Upload dedup_upload(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align);
void range_ahead(uint64_t gpu);  // range_find(gpu, ...) comes soon: a prefetch
// dedup_upload of a host block no guest write can reach, that keeps its bytes until dedup_reset: `kept` (one per block,
// always asked with the same size and alignment) remembers the answer until the submit's copies are forgotten.
struct HostUpload {
    uint64_t generation = 0;
    Upload upload;
};
Upload dedup_host(const uint8_t* p, uint64_t size, uint64_t align, HostUpload& kept);
// read_upload of the guest bytes behind a GPU address, answered by address when a draw of the submit read the same
// range before. range_find: such an answer (bytes not in a written range, `offset` a multiple of align). range_keep:
// after read_upload(p, ...), keeps what it returned; `pools`: pools_generation() from before `gpu` was resolved to p.
bool range_find(uint64_t gpu, uint64_t size, uint64_t padded, uint64_t align, Upload& out);
void range_keep(uint64_t gpu, uint64_t size, uint64_t padded, const uint8_t* p, uint64_t pools);
Upload range_upload(VkCommandBuffer cb, uint64_t gpu, uint64_t size, uint64_t padded, uint64_t align);  // null: zeros
// read_upload where no render pass is open: pending clears stay pending (they do not touch buffers).
Upload read_upload_outside(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align);
ConvertedConditions& conditions();  // this submit's (nvn_written.cpp hears of every write to guest ranges)
void dedup_forget_last();                               // read_upload: the next range_keep needs a new dedup_upload
void dedup_reset();                                     // at each submit
void dedup_invalidate(const uint8_t* p, uint64_t size);  // guest bytes written during the replay
void dedup_log();
// nvn_written.cpp: compute results within a submit (docs/nvn/GLITCH-PLAN.md G5), one copy per written guest range.
bool written_separate();  // NX_COMPUTE_SEPARATE=1: a copy per binding, as before
// A dispatch's storage binding it writes: the range's copy (made, reused or merged), kAlign aligned.
Upload written_bind(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded);
Upload written_report_bind_later(VkCommandBuffer cb, const uint8_t* p);  // the same, inside a render pass: no buffer if it cannot be
Upload written_report_bind(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded);  // a counter report's record
// Bytes read by later work: the written copy when [p, p + size) meets one (may end the render pass), else false.
bool written_read(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align, Upload& out);
Upload read_upload(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align);  // or dedup
bool written_overlaps(const uint8_t* p, uint64_t size);
// The composed copies kept for later reads (native_composed_copies.h): a draw or dispatch begins; its shader may write
// [p, p + size) through a storage binding; guest bytes changed; the upload memory is reused.
void written_next_operation();
void written_may_write(const uint8_t* p, uint64_t size);
void written_copies_changed(const uint8_t* p, uint64_t size);
void written_copies_forget();
// A draw's storage binding over a written region (it may write the copy): counted as written_bind calls are, so a
// pipelined split (nvn_frames.cpp) does not copy the region back before that draw ran.
void written_count_bind();
bool written_indirect(VkCommandBuffer cb, const uint8_t* p);  // vkCmdDispatchIndirect when a dispatch wrote {x, y, z}
// A draw's vertex buffers (the streams `vs` reads) and index buffer; false: its indices are not in guest memory.
struct DrawInputs {
    Upload vertex[15], index;
    uint32_t used = 0;  // bit s: stream s
    VkIndexType index_type = VK_INDEX_TYPE_UINT16;
};
bool draw_inputs(VkCommandBuffer cb, const State& state, const ShaderInfo* vs, bool indexed, const Cmd& c, DrawInputs& in);
// NX_CHECK_VERTS=1: logs draws that fetch vertices or instances past their bound vertex buffer range (debugging).
void check_vertex_ranges(const State& state, const ShaderInfo* vs, const ShaderInfo* fs, bool indexed, const Cmd& c,
                         const DrawInputs& in);

// nvn_sets.cpp: the descriptor sets of a draw or dispatch, and the replay's CPU shortcuts (docs/nvn/PERF-PLAN.md).
// NX_DRAW_SLOW=1 turns every shortcut off, for bisecting; letters instead of 1 pick them: m the scratch memory kept
// from draw to draw, e empty descriptor sets not allocated, h the submit's handle cache, s state the command buffer
// already has not set again (nvn_draw.cpp), u uploads shared (indices, zero stream, support buffer, c[0]).
enum : uint32_t { kSlowScratch = 1, kSlowEmptySets = 2, kSlowHandles = 4, kSlowState = 8, kSlowUploads = 16 };
bool draw_slow(uint32_t what);
// What a texture binding of the draw being replayed samples.
struct ResolvedTexture {
    uint64_t texture = 0;  // guest NVNtexture*; 0: nothing behind the binding (the dummy)
    Texture* object = nullptr;  // get<Texture>(texture) when it is known: the same object for the whole replay
    SamplerInfo sampler;
    ViewInfo view;
    VkSampler vk_sampler = VK_NULL_HANDLE;  // sampler_for(sampler, shadow) when the handle cache has it
    SampledViewMemo* memo = nullptr;  // the handle's slot's, while its `fill` is memo_fill (the slot may be reused)
    uint64_t memo_fill = 0;
};
struct DrawTextures {
    TexBindings bindings;  // the set 2 bindings of the program's stages
    std::vector<uint64_t> handles;
    std::vector<ResolvedTexture> resolved;
};
enum : uint32_t { kNeedBreak = 1, kSampledPending = 2 };
Upload zero_stream();  // 64 zero bytes for vertex binding 15
// draw_inputs, with 16- and 32-bit indices through dedup_upload.
bool draw_inputs_shared(VkCommandBuffer cb, const State& state, const ShaderInfo* vs, bool indexed, const Cmd& c, DrawInputs& in);
std::vector<WriteBack>& separate_write_backs();  // NX_COMPUTE_SEPARATE=1: a write-back per binding
struct DrawContext;  // nvn_draw_context.h
void sets_begin_submit(DrawContext& ctx);
void sets_log(DrawContext& ctx);
// nvn_draw.cpp: `img` is a target of the open pass that a draw or clear of the pass wrote.
bool pass_wrote(const GpuImage* img);
// Waits only where needed (NX_PASS_BARRIER_LATE=1, parallel replay only): the end of a pass records no barrier. One
// comes before the first pass that has as a target, or samples, what a pass since the last barrier wrote (or has as a
// target what one sampled), and before every command outside passes that may touch an image (nvn_parallel.cpp).
void pass_settle(VkCommandBuffer cb);
extern std::vector<GpuImage*> g_draw_images;  // what the draw gather_textures was last called for samples
void written_cpu_write(const uint8_t* p, uint64_t size);       // replay-time guest writes (logged when they meet one)
std::vector<WriteBack> written_take();                         // one write-back per range, at the end of the submit
void written_reset();
void written_log();
// c[0], the NVN driver constants of a stage (nvn_dedup.cpp).
std::array<uint8_t, 0x1000> driver_constants(const State& state, ShaderStage stage, int st);

bool debug_shader_overrides(const std::vector<const ShaderInfo*>*& shaders, const ShaderInfo*& fs,
                            std::vector<const ShaderInfo*>& swapped);
// nvn_raster.cpp: the stencil, polygon offset, depth bounds and depth clamp commands into `state` (false for other
// commands), and their dynamic state for the next draw (stencil reference and masks, depth bias).
bool raster_command(State& state, const Cmd& c);
void raster_dynamic(VkCommandBuffer cb, const State& state, bool slack);  // slack: equal_slack_pass (nvn.h)

void trace_compute_once(const ShaderInfo* cs, uint32_t x, uint32_t y, uint32_t z);

// NX_TRACE_SKIN: skinned draws' inputs, vertex uniform blocks and the bone rows they select.
void trace_skin(bool indexed, const Cmd& c, const ShaderInfo* vs, const ShaderInfo* fs);

}  // namespace nx::nvn::replay
