#include "native_sample_query_scope.h"
#include "native_perf.h"
#include "native_draw_invocation.h"
// Draws (docs/NVN.md, N6): replays the bind, state and draw commands of nvn_state.cpp into Vulkan. Everything a draw
// reads from guest memory (vertices, indices, uniform and storage buffers, textures) is copied at replay time into
// the submit's upload buffer: the replay runs right when the game submits and is waited for, so the memory holds
// what the GPU would have read. Render targets become a dynamic-rendering pass, begun at the first draw and ended
// before any transfer.
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <cstring>
#include <set>

#include "native_compute_profile.h"
#include "nvn_draw_context.h"
#include "nvn_parallel.h"
#include "nvn_plan_fast.h"
#include "nvn_replay_counts.h"
#include "nvn_tween.h"
#include "native_raster_policy.h"
#include "nvn_res_scale.h"
#include "nvn_res_trace.h"
#include "nvn_ultrawide.h"
#include "platform.h"
#include "native_bc3_block_view.h"
#include "native_counters.h"
#include "nvn_sphere_test.h"
#include "native_conditional.h"
#include "native_debug_buffer_snapshot.h"

namespace nx::nvn::replay {
void trace_zero_draw(const Targets& t, bool indexed, const Cmd& c);  // nvn_draw_trace.cpp (NX_TRACE_FRAME)
}

namespace nx::nvn {
VkPhysicalDevice vk_physical();

using namespace nx::vk;

// The replay state shared with nvn_draw_trace.cpp (nvn_draw_state.h).
namespace replay {

DrawContext g_context;
State& g_state = g_context.state;
Stats g_stats;

const uint8_t* guest_bytes(uint64_t gpu) {
    uint64_t off = 0;
    MemoryPool* p = pool_at_gpu(gpu, &off);
    uint64_t host = p ? pool_host(*p, off) : 0;
    return host ? reinterpret_cast<const uint8_t*>(host) : nullptr;
}

}  // namespace replay

using namespace replay;

namespace {

bool g_rendering = false;
bool g_render_pass = false;
bool g_vertex_pending = false;  // a narrow pass-end barrier since the last one that covers vertex stages (G4)
uint64_t g_pass_begins = 0;     // passes begun so far
uint64_t g_pass_serial = 0, g_vertex_visible_at = 0;  // pass ends so far; the serial a full barrier covered
uint64_t g_vertex_barriers = 0;

// Off by default (NX_PASS_BARRIER_NARROW=1 turns it on): the first S23 run with it showed a black band over the course
// background in 2 of 28 frames (phone_n6def, 15000 and 16200), a timing-dependent hazard of the DEBUG-2 #71 class.
bool narrow_pass_barrier() {
    static const bool on = std::getenv("NX_PASS_BARRIER_NARROW") != nullptr;
    return on;
}

// Waits only where needed (nvn_draw_state.h). Passes are numbered by g_pass_begins; a barrier covers all up to
// g_covered. g_late: what goes before the open pass, decided while its draws are planned (its job is not recorded before
// the pass has ended). A pass whose targets were only written as targets (one depth buffer, other colours) or
// sampled before needs no more than to come after that: g_covered_targets is the last pass a target may follow.
enum : uint32_t { kNoWait, kTargetsWait, kFullWait };
uint64_t g_covered = 0, g_covered_targets = 0;
uint32_t* g_late = nullptr;
bool g_pass_stores = false;  // a draw of the open pass has storage images or other stages than targets_barrier waits for
uint64_t g_late_passes = 0, g_late_shared = 0, g_late_target = 0, g_late_sampled = 0, g_late_outside = 0;
bool late_pass_barrier(VkCommandBuffer cb) {
    static const bool on = [] { const char* e = std::getenv("NX_PASS_BARRIER_LATE"); return e && e[0] == '1'; }();
    return (on || tween::g_trial == 2 || tween::g_trial == 3) && !narrow_pass_barrier() && parallel::is_virtual(cb);
}
void full_pass_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0,
                           nullptr);
}
void targets_barrier(VkCommandBuffer cb) {
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    constexpr VkPipelineStageFlags sampled = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    constexpr VkPipelineStageFlags stages = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    p_vkCmdPipelineBarrier(cb, stages | sampled, stages, 0, 1, &mb, 0, nullptr, 0, nullptr);
}
// The open pass (or the one about to begin) has to wait for those before it.
void need_late(uint32_t wait, uint64_t& count) {
    if (g_late && *g_late < wait) *g_late = wait, count++;
}
// The images a draw of the open pass samples.
void late_sampled(const std::vector<const ShaderInfo*>& shaders) {
    if (!g_late) return;
    for (GpuImage* img : g_draw_images) {
        if (img->pass_wrote > g_covered && img->pass_wrote != g_pass_begins) need_late(kFullWait, g_late_sampled);
        img->pass_read = g_pass_begins;
    }
    for (const ShaderInfo* s : shaders) {
        g_pass_stores |= s->stage != ShaderStage::Vertex && s->stage != ShaderStage::Fragment;
        for (const DescriptorBinding& b : s->refl.bindings)
            if (b.set == 3) need_late(kFullWait, g_late_sampled), g_pass_stores = true;
    }
}

// A vertex shader sampling a rendered image after a narrow pass-end barrier: the pass ends (it cannot take a barrier
// inside) and the writes so far are made visible to the vertex stages.
void vertex_read_barrier(VkCommandBuffer cb, const DrawTextures& textures, const ShaderInfo* vs);  // the open pass is a render pass object (nvn_renderpass.cpp), not dynamic rendering
Targets g_pass;           // what the open pass renders to
GpuImage* g_pass_images[9];  // their images (8: depth), resolved once per pass for gather_textures
// BC3 integer block attachments of the open pass drawn into staging images (bc3_block_stage_view), copied into
// their BC3 level and layer when the pass ends.
struct BlockStage { GpuImage* img = nullptr; uint32_t level = 0, layer = 0; };
BlockStage g_block_stage[8];
uint32_t g_pass_written = 0;  // targets the open pass's draws wrote: bit c colour c, bit 8 depth
uint64_t g_pass_ends[8];  // passes ended, by draw_end_rendering reason
uint64_t g_submit_ns = 0;  // when the submit being replayed started
VkExtent2D g_pass_extent{};
VkExtent2D g_pass_guest{};  // NX_RES_SCALE: the same in the game's pixels
bool g_pass_scaled = false;

template <typename T>
bool same_bytes(const T& a, const T& b) { return std::memcmp(&a, &b, sizeof(T)) == 0; }

void bind_vertex(VkCommandBuffer cb, DrawContext& ctx, uint32_t binding, const Upload& u) {
    Upload& now = ctx.bound.vertex[binding];
    if ((ctx.bound.vertex_set >> binding & 1) && now.buffer == u.buffer && now.offset == u.offset) {
        ctx.state_kept++;
        return;
    }
    VkDeviceSize off = u.offset;
    p_vkCmdBindVertexBuffers(cb, binding, 1, &u.buffer, &off);
    now = u, ctx.bound.vertex_set |= 1u << binding, ctx.state_set++;
}

// Viewport, scissor, blend constants and the rasterizer's dynamic state (every pipeline declares them dynamic).
void set_dynamic(VkCommandBuffer cb, DrawContext& ctx, const VkViewport& vp, const VkRect2D& sc) {
    Bound& b = ctx.bound;
    const State& s = ctx.state;
    uint32_t raster[10] = {s.stencil_ref[0],        s.stencil_ref[1],        s.stencil_compare_mask[0],
                          s.stencil_compare_mask[1], s.stencil_write_mask[0], s.stencil_write_mask[1]};
    std::memcpy(raster + 6, &s.bias_factor, 4), std::memcpy(raster + 7, &s.bias_units, 4);
    std::memcpy(raster + 8, &s.bias_clamp, 4);
    bool slack = s.depth.depth_test && equal_slack_pass(s.depth);
    raster[9] = slack;
    bool all = !b.has_dynamic;
    b.has_dynamic = true;
    auto differs = [&](bool d) { return (all || d) ? (ctx.state_set++, true) : (ctx.state_kept++, false); };
    if (differs(!same_bytes(b.viewport, vp))) p_vkCmdSetViewport(cb, 0, 1, &vp), b.viewport = vp;
    if (differs(!same_bytes(b.scissor, sc))) p_vkCmdSetScissor(cb, 0, 1, &sc), b.scissor = sc;
    if (differs(std::memcmp(b.blend, s.blend_color, sizeof b.blend) != 0))
        p_vkCmdSetBlendConstants(cb, s.blend_color), std::memcpy(b.blend, s.blend_color, sizeof b.blend);
    if (differs(std::memcmp(b.raster, raster, sizeof raster) != 0))  // stencil reference and masks, depth bias
        raster_dynamic(cb, s, slack), std::memcpy(b.raster, raster, sizeof raster);  // (nvn_raster.cpp)
}

// The pipeline, sets, buffers and dynamic state of a draw into the command buffer, except what it has already: the
// same for the replay thread and for a worker of NX_PARALLEL_REPLAY. zero: the stream of binding 15.
void record_state(VkCommandBuffer cb, DrawContext& ctx, VkPipeline pipeline, const ProgramLayout& layout,
                  const DrawInputs& in, const Upload& zero, bool indexed, const VkViewport& vp, const VkRect2D& sc) {
    if (ctx.bound.pipeline != pipeline) {
        p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        ctx.bound.pipeline = pipeline, ctx.state_set++;
    } else {
        ctx.state_kept++;
    }
    bind_sets(cb, ctx, VK_PIPELINE_BIND_POINT_GRAPHICS, layout);
    // The vertex buffers draw_inputs_shared resolved, plus the zero stream (binding 15).
    for (uint32_t s = 0; s < 15; s++)
        if (in.used >> s & 1) bind_vertex(cb, ctx, s, in.vertex[s]);
    bind_vertex(cb, ctx, 15, zero);
    set_dynamic(cb, ctx, vp, sc);
    if (!indexed) return;
    if (ctx.bound.has_index && ctx.bound.index.buffer == in.index.buffer && ctx.bound.index.offset == in.index.offset &&
        ctx.bound.index_type == in.index_type) {
        ctx.state_kept++;
    } else {
        p_vkCmdBindIndexBuffer(cb, in.index.buffer, in.index.offset, in.index_type);
        ctx.bound.has_index = true, ctx.bound.index = in.index, ctx.bound.index_type = in.index_type, ctx.state_set++;
    }
}

// A draw planned for a worker (nvn_parallel.h): all that record_state reads, which the next draw changes.
struct PlannedDraw {
    const PipelineKey* key;
    const ProgramLayout* layout;
    const Upload* vertex;  // the used streams', in order
    uint32_t used;
    Upload index;
    VkIndexType index_type;
    Upload zero;
    VkViewport vp;
    VkRect2D sc;
    // What set_dynamic takes from the state.
    DepthStencilInfo depth;
    float blend_color[4], bias_factor, bias_units, bias_clamp;
    uint8_t stencil_ref[2], stencil_compare_mask[2], stencil_write_mask[2];
    bool indexed;
    // The descriptor writes of build_sets, and the dynamic offsets by binding.
    uint32_t write_count;
    const SetWrite* writes;
    const uint8_t* set_index;
    uint64_t dynamic;
    const uint32_t* dynamic_offsets;
};

void record_planned(parallel::Exec& x, const PlannedDraw& p) {
    const VkPipeline pipeline = parallel::pipeline(x, *p.key, *p.layout);
    if (!pipeline) {
        x.skip_draw = true, x.failed++;
        return;
    }
    State& s = x.ctx.state;
    s.depth = p.depth, s.bias_factor = p.bias_factor, s.bias_units = p.bias_units, s.bias_clamp = p.bias_clamp;
    std::copy_n(p.blend_color, 4, s.blend_color), std::copy_n(p.stencil_ref, 2, s.stencil_ref);
    std::copy_n(p.stencil_compare_mask, 2, s.stencil_compare_mask);
    std::copy_n(p.stencil_write_mask, 2, s.stencil_write_mask);
    Descriptors& d = x.ctx.sets.building;
    d.writes.clear(), d.set_index.assign(p.set_index, p.set_index + p.write_count);
    d.buffers.clear(), d.images.clear();
    d.buffers.reserve(p.write_count), d.images.reserve(p.write_count);  // pointers into them are kept
    for (uint32_t k = 0; k < p.write_count; k++) {
        const SetWrite& w = p.writes[k];
        VkWriteDescriptorSet out{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        out.dstBinding = w.binding, out.descriptorCount = 1, out.descriptorType = VkDescriptorType(w.type);
        if (p.set_index[k] < 2) {
            d.buffers.push_back({reinterpret_cast<VkBuffer>(w.a), w.b, w.c});
            out.pBufferInfo = &d.buffers.back();
        } else {
            d.images.push_back({reinterpret_cast<VkSampler>(w.b), reinterpret_cast<VkImageView>(w.a), VkImageLayout(w.c)});
            out.pImageInfo = &d.images.back();
        }
        d.writes.push_back(out);
    }
    d.dynamic = p.dynamic;
    for (uint64_t m = p.dynamic, k = 0; m; m &= m - 1, k++) d.dynamic_offset[__builtin_ctzll(m)] = p.dynamic_offsets[k];
    DrawInputs in;
    in.used = p.used, in.index = p.index, in.index_type = p.index_type;
    for (uint32_t m = p.used, k = 0; m; m &= m - 1, k++) in.vertex[__builtin_ctz(m)] = p.vertex[k];
    record_state(x.cb, x.ctx, pipeline, *p.layout, in, p.zero, p.indexed, p.vp, p.sc);
}

// The last draw's pipeline key, and what it was made from. It is the next draw's too while these are the same:
//   - the decoded state in it: State::key_serial, which every command that changes a byte of it moves on, and the three
//     fields other commands set (compared as they are);
//   - the shaders and the primitive type;
//   - the targets' formats: the pass is the one the key was made in. A pass keeps the targets, views and images it was
//     begun with (draw() ends it for others), and an image's format never changes.
// `kept`: its copy in the open job (parallel::keep_key), which is reused while that is still the job's last key.
// NX_PLAN_SLOW=k: a new key for every draw. Not with NX_ULTRAWIDE, whose scale is decided per draw.
struct LastKey {
    PipelineKey key;
    uint64_t serial = 0, pass = 0;
    float point_size = 0;
    bool depth_clamp = false, alpha_to_coverage = false;
    const PipelineKey* kept = nullptr;
};
LastKey g_last_key;
bool last_key_holds(const State& s, const ShaderInfo* vs, const ShaderInfo* fs, uint32_t mode) {
    const LastKey& k = g_last_key;
    return k.serial && k.serial == s.key_serial && k.pass == g_pass_begins && k.key.vs == vs && k.key.fs == fs &&
           k.key.topology == mode && k.point_size == s.point_size && k.depth_clamp == s.depth_clamp &&
           k.alpha_to_coverage == s.alpha_to_coverage;
}

void plan_state(DrawContext& ctx, const PipelineKey& key, const ProgramLayout& layout, const DrawInputs& in,
                bool indexed, const VkViewport& vp, const VkRect2D& sc) {
    const State& s = ctx.state;
    const Descriptors& d = ctx.sets.building;
    PlannedDraw p;
    if (&key != &g_last_key.key) p.key = parallel::keep_key(key), g_last_key.kept = nullptr;
    else if (g_last_key.kept && g_last_key.kept == parallel::last_key()) p.key = g_last_key.kept;
    else p.key = g_last_key.kept = parallel::keep_key(key);
    p.layout = &layout, p.zero = zero_stream();
    p.used = in.used & 0x7fff, p.index = in.index, p.index_type = in.index_type;
    auto* vertex = static_cast<Upload*>(parallel::arena(size_t(__builtin_popcount(p.used)) * sizeof(Upload)));
    p.vertex = vertex;
    for (uint32_t m = p.used; m; m &= m - 1) *vertex++ = in.vertex[__builtin_ctz(m)];
    p.vp = vp, p.sc = sc, p.depth = s.depth, p.indexed = indexed;
    p.bias_factor = s.bias_factor, p.bias_units = s.bias_units, p.bias_clamp = s.bias_clamp;
    std::copy_n(s.blend_color, 4, p.blend_color), std::copy_n(s.stencil_ref, 2, p.stencil_ref);
    std::copy_n(s.stencil_compare_mask, 2, p.stencil_compare_mask);
    std::copy_n(s.stencil_write_mask, 2, p.stencil_write_mask);
    p.write_count = uint32_t(d.set_index.size());
    p.set_index = parallel::keep(d.set_index.data(), d.set_index.size());
    if (d.direct) {
        p.writes = parallel::keep(d.plan.data(), d.plan.size());
    } else {
        auto* writes = static_cast<SetWrite*>(parallel::arena(d.writes.size() * sizeof(SetWrite)));
        for (size_t k = 0; k < d.writes.size(); k++) writes[k] = set_write(d.writes[k]);
        p.writes = writes;
    }
    p.dynamic = d.dynamic;
    auto* offsets = static_cast<uint32_t*>(parallel::arena(size_t(__builtin_popcountll(d.dynamic)) * sizeof(uint32_t)));
    for (uint64_t m = d.dynamic, k = 0; m; m &= m - 1, k++) offsets[k] = d.dynamic_offset[__builtin_ctzll(m)];
    p.dynamic_offsets = offsets;
    parallel::push([p](parallel::Exec& x) { record_planned(x, p); });
    parallel::count_draw();
}

// NX_RES_SCALE: one more attachment of the pass, for the pass's size as the game knows it. All of them are scaled or
// none is: mixed ones would draw into a corner of the larger, which is said once per pair.
// `host`: its size in this pass, which for blocks drawn as texels is not the image's.
void res_attachment(const GpuImage& img, uint32_t level, VkExtent2D host, VkExtent2D& guest) {
    const VkExtent2D e = img.guest_w ? guest_extent(img, level) : host;
    static uint32_t logged = 0;
    if (guest.width != UINT32_MAX && g_pass_scaled != (img.guest_w != 0) && logged++ < 32)
        log("res: a pass mixes scaled and unscaled targets: %ux%u with %ux%u format %#x", guest.width, guest.height, e.width,
            e.height, img.nvn_format);
    g_pass_scaled = img.guest_w != 0;
    guest = {std::min(guest.width, e.width), std::min(guest.height, e.height)};
}

void begin_rendering(VkCommandBuffer cb, const Targets& t) {
    if (parallel::is_virtual(cb)) parallel::maybe_cut();  // between passes, and before this one's transfers
    native_conditional_ahead(cb);
    if (clears_pending_other(t)) clears_flush(cb);  // other targets' clears first, in order
    // An image never written (layout UNDEFINED) has nothing to load: loadOp CLEAR to zero, not a LOAD of whatever
    // the memory held (G3, docs/nvn/DEBUG.md #50); a pending clear still wins (clears_apply). Env: bisecting.
    static const bool load_undefined = std::getenv("NX_UNDEFINED_LOAD") != nullptr;
    uint32_t fresh = 0;  // bit c colour c, bit 8 depth: begun cleared to 0 (depth 0, stencil 0)
    VkRenderingAttachmentInfo colors[8]{};
    VkRenderingAttachmentInfo depth{VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO};
    VkExtent2D extent{UINT32_MAX, UINT32_MAX}, guest{UINT32_MAX, UINT32_MAX};
    VkFormat formats[8]{};  // the views' (render pass objects)
    for (auto& s : g_block_stage) s = {};
    for (uint32_t k = 0; k < t.color_count; k++) {
        colors[k].sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        GpuImage* img = color_slot_image(t.colors[k]);
        g_pass_images[k] = img;
        if (!img) continue;
        if (img->layout == VK_IMAGE_LAYOUT_UNDEFINED && !load_undefined) fresh |= 1u << k;
        transition(cb, *img, VK_IMAGE_LAYOUT_GENERAL);  // rendered images stay GENERAL (sampled while rendered)
        img->rendered = true;
        uint32_t level = std::min<uint32_t>(t.views.level[k], img->levels - 1);
        formats[k] = view_format(*img, t.views.format[k]);
        if (img->block_texel_views && formats[k] == VK_FORMAT_R32G32B32A32_UINT && bc3_block_staging()) {
            const uint32_t layer = std::min<uint32_t>(t.views.layer[k], img->layers - 1);
            colors[k].imageView = bc3_block_stage_view(cb, *img, layer);
            g_block_stage[k] = {img, level, layer};
        } else {
            colors[k].imageView = attachment_view(*img, level, t.views.layer[k], formats[k]);
        }
        // NX_TRACE_CUBES=<first frame>: writes into cube images from that frame on. With 400 from the start, the log
        // ran out at the first 3D scene (frame ~171) and never reached a course load.
        static const char* trace_cubes = std::getenv("NX_TRACE_CUBES");
        static const uint64_t cube_from = trace_cubes ? std::strtoull(trace_cubes, nullptr, 10) : 0;
        static int cube_logs = 0;
        if (trace_cubes && (img->view_type == VK_IMAGE_VIEW_TYPE_CUBE || img->view_type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) &&
            g_frame >= cube_from && cube_logs++ < 2000)
            log("cubes: render into %llx level %u layer %u (%ux%u, %u levels, %u layers) view %s",
                (unsigned long long)t.colors[k], level, t.views.layer[k], img->width, img->height, img->levels,
                img->layers, colors[k].imageView == img->view ? "WHOLE IMAGE (fallback)" : "ok");
        colors[k].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        colors[k].loadOp = fresh >> k & 1 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        colors[k].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        uint32_t attachment_width = std::max(1u, img->width >> level);
        uint32_t attachment_height = std::max(1u, img->height >> level);
        if (img->block_texel_views && formats[k] == VK_FORMAT_R32G32B32A32_UINT) {
            attachment_width = native_bc3_block_extent(attachment_width);
            attachment_height = native_bc3_block_extent(attachment_height);
            if (std::getenv("NX_TRACE_BLOCKS")) {
                static unsigned traced = 0;
                if (traced++ < 24) log("native BC3 block attachment %llx level %u layer %u: %ux%u blocks",
                    (unsigned long long)t.colors[k], level, t.views.layer[k], attachment_width, attachment_height);
            }
        }
        extent = {std::min(extent.width, attachment_width), std::min(extent.height, attachment_height)};
        if (res::on()) res_attachment(*img, level, {attachment_width, attachment_height}, guest);
    }
    GpuImage* dimg = t.depth ? image_of(t.depth) : nullptr;
    g_pass_images[8] = dimg;
    if (dimg && dimg->aspect != VK_IMAGE_ASPECT_COLOR_BIT) {
        if (dimg->layout == VK_IMAGE_LAYOUT_UNDEFINED && !load_undefined) fresh |= 1u << 8;
        transition(cb, *dimg, VK_IMAGE_LAYOUT_GENERAL);
        dimg->rendered = true;
        uint32_t level = std::min<uint32_t>(t.views.level[8], dimg->levels - 1);
        depth.imageView = attachment_view(*dimg, level, t.views.layer[8]);
        depth.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        depth.loadOp = fresh >> 8 & 1 ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
        depth.clearValue.depthStencil = {1.0f, 0};  // far (a fresh depth buffer; the course passes test LESS)
        depth.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        extent = {std::min(extent.width, std::max(1u, dimg->width >> level)),
                  std::min(extent.height, std::max(1u, dimg->height >> level))};
        if (res::on()) res_attachment(*dimg, level, {std::max(1u, dimg->width >> level), std::max(1u, dimg->height >> level)}, guest);
    } else {
        dimg = nullptr;
    }
    if (extent.width == UINT32_MAX) extent = {1, 1};
    VkRenderingAttachmentInfo stencil = depth;  // same view, its own loadOp
    uint32_t cleared = clears_apply(t, colors, depth, stencil);  // pending clears of these targets: loadOp CLEAR
    for (uint32_t k = 0; k < t.color_count; k++)  // a staged BC3 attachment that loads: its blocks first
        if (g_block_stage[k].img && colors[k].loadOp == VK_ATTACHMENT_LOAD_OP_LOAD)
            bc3_block_stage_copy(cb, *g_block_stage[k].img, g_block_stage[k].level, g_block_stage[k].layer, true);
    VkRenderingInfo ri{VK_STRUCTURE_TYPE_RENDERING_INFO};
    ri.renderArea = {{0, 0}, extent};
    ri.layerCount = 1;
    ri.colorAttachmentCount = t.color_count;
    ri.pColorAttachments = colors;
    if (dimg) {
        if (dimg->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ri.pDepthAttachment = &depth;
        if (dimg->aspect & VK_IMAGE_ASPECT_STENCIL_BIT) ri.pStencilAttachment = &stencil;
    }
    g_late = nullptr, g_pass_stores = false;
    if (late_pass_barrier(cb)) {
        const uint64_t now = g_pass_begins + 1;
        g_late = parallel::late_command([](parallel::Exec& x, uint32_t wait) {
            wait == kFullWait ? full_pass_barrier(x.cb) : targets_barrier(x.cb);
        });
        g_late_passes++;
        for (uint32_t k = 0; k < 9; k++) {
            GpuImage* img = k < t.color_count || k == 8 ? g_pass_images[k] : nullptr;
            if (k == 8) img = dimg;
            if (!img) continue;
            const uint64_t followed = std::max(g_covered, g_covered_targets);
            if (img->pass_read > followed) need_late(kTargetsWait, g_late_target);
            else if (img->pass_wrote > followed) need_late(kTargetsWait, g_late_shared);
            img->pass_wrote = now;
        }
    }
    g_render_pass = render_pass_objects();
    if (g_render_pass)
        begin_render_pass(cb, t.color_count, formats, colors, dimg ? dimg->format : VK_FORMAT_UNDEFINED, depth, stencil,
                          extent);
    else
        p_vkCmdBeginRendering(cb, &ri);
    g_rendering = true, g_pass_begins++;
    if (counts::sampling) counts::pass_begin();
    g_pass_written = cleared | fresh;  // as a clear inside the pass: sampling it needs it stored first
    trace_pass("begin: cleared, fresh", t, cleared, fresh);
    g_pass = t;
    g_pass_extent = extent, g_pass_guest = guest.width == UINT32_MAX || !res::on() ? extent : guest;
}

uint64_t g_dump_draws = 0, g_dump_request = 0;

// DispatchCompute: the bound program's compute stage over (x, y, z) groups, outside render passes, then a barrier
// so what it wrote is visible to what follows.
void dispatch(VkCommandBuffer cb, DrawContext& ctx, const Cmd& c) {
    perf::Scope perf_scope(perf::Region::Compute);
    static const bool off = std::getenv("NX_NO_COMPUTE") != nullptr;  // debug: skip compute dispatches
    if (off) return;
    const auto* shaders = program_shaders(ctx.state.program);
    const ShaderInfo* cs = nullptr;
    if (shaders)
        for (const ShaderInfo* s : *shaders)
            if (s->stage == ShaderStage::Compute) cs = s;
    if (!cs && shaders && shaders->empty() && std::getenv("NX_SKIP_MISSING_SHADERS")) {
        static uint64_t skipped = 0;  // NX_SKIP_MISSING_SHADERS: a program without a translation (nvn_program.cpp)
        if (++skipped == 1 || skipped % 1000 == 0) log("nvn: %llu dispatches skipped: no translation", (unsigned long long)skipped);
        return;
    }
    if (!cs) fatal("native compute dispatch requires a compute shader");
    uint32_t x = uint32_t(c.i[0]), y = uint32_t(c.i[1]), z = uint32_t(c.i[2]);
    const uint8_t* args = c.n == 1 ? guest_bytes(c.a[0]) : nullptr;  // indirect: {x, y, z}
    if (c.n == 1 && !args) fatal("native indirect compute arguments are unavailable");
    // Written by an earlier dispatch of this submit: only the GPU knows them (vkCmdDispatchIndirect, below).
    bool gpu_args = args && !written_separate() && written_overlaps(args, 12);
    if (args && !gpu_args) std::memcpy(&x, args, 4), std::memcpy(&y, args + 4, 4), std::memcpy(&z, args + 8, 4);
    if (!gpu_args && (!x || !y || !z)) return;
    if(native_shader_uses_compute_profile(cs)) {
        VkPhysicalDeviceProperties physical{};p_vkGetPhysicalDeviceProperties(vk_physical(),&physical);
        const auto& limit=physical.limits;
        if(!gpu_args&&(x>limit.maxComputeWorkGroupCount[0]||y>limit.maxComputeWorkGroupCount[1]||z>limit.maxComputeWorkGroupCount[2]))fatal("native compute dispatch exceeds physical group limits");
        uint64_t invocations=1;for(unsigned axis=0;axis<3;++axis){if(cs->local_size[axis]>limit.maxComputeWorkGroupSize[axis])fatal("native compute local size exceeds physical limits");invocations*=cs->local_size[axis];}
        if(invocations>limit.maxComputeWorkGroupInvocations||cs->control.shared_size>limit.maxComputeSharedMemorySize)fatal("native compute workgroup exceeds physical capacity");
    }
    trace_compute_once(cs, x, y, z);  // 0, 0, 0 for GPU arguments
    trace_nan_dispatch(cs);
    std::vector<const ShaderInfo*> stages{cs};
    const ProgramLayout& layout = program_layout(stages);
    VkPipeline pipeline = compute_pipeline(cs, layout);
    if (!pipeline) fatal("required native compute pipeline creation failed");
    draw_end_rendering(cb, 2);
    if (counts::sampling) counts::draw_begin();
    gather_textures(ctx, stages);
    build_sets(cb, ctx, stages, layout);
    p_vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    bind_sets(cb, ctx, VK_PIPELINE_BIND_POINT_COMPUTE, layout);
    if (gpu_profile_marks_on()) gpu_profile_mark(cb, "compute " + cs->hash);
    if (!gpu_args || !written_indirect(cb, args)) p_vkCmdDispatch(cb, x, y, z);
    if (gpu_profile_marks_on()) gpu_profile_mark(cb, "outside passes (clears, uploads, copies)");
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0,
                           nullptr, 0, nullptr);
    conditions().begin_operation();  // its writes are recorded
    g_stats.dispatches++;
}

void vertex_read_barrier(VkCommandBuffer cb, const DrawTextures& textures, const ShaderInfo* vs) {
    if (!g_vertex_pending || !vs) return;
    bool reads = false;
    for (size_t k = 0; k < textures.bindings.size() && !reads; k++)
        if (textures.bindings[k].first == vs && k < textures.resolved.size() && textures.resolved[k].texture)
            if (GpuImage* img = image_of(textures.resolved[k].texture))
                reads = img->rendered && img->rendered_at > g_vertex_visible_at;
    if (!reads) return;
    draw_end_rendering(cb, 1);
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                       VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &mb, 0,
                           nullptr, 0, nullptr);
    g_vertex_pending = false, g_vertex_barriers++, g_vertex_visible_at = g_pass_serial;
}

struct FlashWriter {
    uint64_t frame, submit, draw;
    const ShaderInfo* shader;
    const GpuImage* source;
    uint32_t source_mip, source_layer;
    uint32_t blend = 0;
    int32_t width = 0, height = 0;
};
std::map<std::tuple<VkImage, uint32_t, uint32_t>, FlashWriter> flash_writers;

bool flash_writer_probe() {
    static const bool enabled = [] {
        const char* env = std::getenv("NX_FLASH_DRAW_PROBE");
        return env && std::strstr(env, "writer");
    }();
    return enabled;
}

bool flash_writer_extent(const GpuImage& image) {
    return (image.width >= 400 && image.width <= 640 && image.height >= 350 && image.height <= 560) ||
           (image.width >= 64 && image.width <= 160 && image.height >= 64 && image.height <= 160 && image.levels > 1);
}

void flash_note_draw_targets(const Targets& targets, const ShaderInfo* fs) {
    if (!flash_writer_probe()) return;
    for (uint32_t i = 0; i < targets.color_count; ++i) {
        const Texture* texture = targets.colors[i] ? get<Texture>(targets.colors[i]) : nullptr;
        const GpuImage* img = texture ? texture->image.get() : nullptr;
        if (!img || !flash_writer_extent(*img)) continue;
        const ResolvedTexture* sample = g_context.textures.resolved.empty() ? nullptr : &g_context.textures.resolved.front();
        const Texture* input = sample && sample->texture ? get<Texture>(sample->texture) : nullptr;
        if (flash_writers.size() >= 8192) flash_writers.clear();
        flash_writers[{img->image, targets.views.level[i], targets.views.layer[i]}] = {
            g_frame.load(), t_replay_serial, g_stats.total, fs, input ? input->image.get() : nullptr,
            sample ? sample->view.base_level : 0, sample ? sample->view.min_layer : 0,
            g_state.color.blend_enable[i], g_state.viewport[2], g_state.viewport[3]};
    }
}

bool flash_draw_probe(const Targets& t, const ShaderInfo* fs, int32_t vertices) {
    static const char* shaders = std::getenv("NX_FLASH_DRAW_PROBE");
    static const bool producer = [] {
        const char* mode = std::getenv("NX_FLASH_DRAW_STATE");
        return mode && std::strcmp(mode, "producer") == 0;
    }();
    static uint32_t remaining = producer ? 512 : std::getenv("NX_FLASH_COMPOSITE_RAW") ? 128 : 640;
    static bool armed = false;
    static uint64_t polled = UINT64_MAX;
    if (!shaders || !remaining || !fs || !t.color_count || !t.colors[0]) return false;
    const bool watched_shader = std::strstr(shaders, fs->hash.c_str());
    const bool watch_composite = std::strstr(shaders, "composite") && vertices <= 6;
    if (!watched_shader && !watch_composite && !producer) return false;
    if (!armed && polled != g_frame) {
        polled = g_frame;
        const std::string path = plat::data_root() + "/flash_draw_probe";
        if (FILE* file = plat::fopen_utf8(path, "rb")) {
            std::fclose(file);
            armed = true;
        }
    }
    if (!armed) return false;
    const auto tile_size = [](int32_t width, int32_t height) {
        return width >= 400 && width <= 640 && height >= 350 && height <= 560;
    };
    const Texture* target = get<Texture>(t.colors[0]);
    if (!target) return false;
    if (producer) {
        // The chain's own levels, and the one-level scratch images its blurs go through.
        const bool scratch = target->levels == 1 && target->format == 0x3f && target->width >= 7 && target->width <= 80 &&
                             target->height >= 8 && target->height <= 80;
        if (!scratch && (t.views.level[0] == 0 || t.views.level[0] >= 5 || target->levels != 5 ||
            target->width < 64 || target->width > 160 ||
            target->height < 64 || target->height > 160)) return false;
        --remaining;
        return true;
    }
    const bool tiled = tile_size(g_state.viewport[2], g_state.viewport[3]) ||
                       tile_size(g_state.scissor[2], g_state.scissor[3]);
    if (!tiled) return false;
    if (!watched_shader || target->width != 1920 || target->height != 1080) {
        if (!watch_composite) return false;
        bool scene = false, quarter = false, auxiliary = false;
        for (const ResolvedTexture& source : g_context.textures.resolved) {
            const Texture* image = source.texture ? get<Texture>(source.texture) : nullptr;
            if (!image) continue;
            scene |= tile_size(image->width, image->height);
            quarter |= image->width >= 80 && image->width <= 160 && image->height >= 80 && image->height <= 150;
            auxiliary |= image->width == 8 && image->height == 8;
        }
        if (!(scene && quarter && auxiliary)) return false;
    }
    --remaining;
    return true;
}

void flash_draw_image(VkCommandBuffer cb, uint64_t texture, uint32_t level, uint32_t layer,
                      uint32_t slot, const char* direction, const ShaderInfo& fs) {
    GpuImage* img = texture ? image_of(texture) : nullptr;
    if (!img || img->layout == VK_IMAGE_LAYOUT_UNDEFINED || level >= img->levels || layer >= img->layers ||
        !(img->aspect & VK_IMAGE_ASPECT_COLOR_BIT)) return;
    const uint64_t tag = 0xF0000000ull + g_stats.total * 128 + slot;
    log("flash-draw frame=%llu submit=%llu draw=%llu fs=%s %s=%u texture=%llx image=%p level=%u layer=%u tag=%llx viewport=%d,%d,%d,%d",
        (unsigned long long)g_frame.load(), (unsigned long long)t_replay_serial, (unsigned long long)g_stats.total,
        fs.hash.c_str(), direction, slot, (unsigned long long)texture, (void*)img, level, layer,
        (unsigned long long)tag, g_state.viewport[0], g_state.viewport[1], g_state.viewport[2], g_state.viewport[3]);
    if (const Texture* named = get<Texture>(texture))
        log("flash-memory tag=%llx memory=%llx %ux%u levels=%u format=%x", (unsigned long long)tag,
            (unsigned long long)named->memory, named->width, named->height, named->levels, named->format);
    if (auto it = flash_writers.find({img->image, level, layer}); it != flash_writers.end()) {
        const FlashWriter& writer = it->second;
        log("flash-writer tag=%llx frame=%llu submit=%llu draw=%llu writer=%s source-image=%p source-mip=%u source-layer=%u blend=%u size=%dx%d",
            (unsigned long long)tag, (unsigned long long)writer.frame, (unsigned long long)writer.submit,
            (unsigned long long)writer.draw, writer.shader ? writer.shader->hash.c_str() : "copy",
            (const void*)writer.source, writer.source_mip, writer.source_layer, writer.blend, writer.width, writer.height);
    }
    static const bool metadata_only = [] {
        const char* state = std::getenv("NX_FLASH_DRAW_STATE");
        return state && std::strcmp(state, "metadata") == 0;
    }();
    if (metadata_only) return;
    draw_end_rendering(cb, 6);
    g_snap_level = level;
    g_snap_layer = layer;
    static const bool raw_composite = std::getenv("NX_FLASH_COMPOSITE_RAW") != nullptr;
    debug_snapshot(cb, *img, tag, raw_composite && (slot == 64 || slot == 65) ? g_state.viewport : nullptr);
    g_snap_level = g_snap_layer = 0;
}

bool draw(VkCommandBuffer cb, DrawContext& ctx, const Targets& t, uint32_t mode, bool indexed, const Cmd& c) {
    perf::Scope perf_scope(perf::Region::Draw);
    if(native_window_origin()!=1)fatal("native draw requires configured upper-left origin");
    g_stats.total++;
    const auto count=indexed?c.i[0]:c.i[1];
    DrawInvocationScope invocation({true,indexed,count,c.i[3],indexed?c.i[1]:c.i[0]});
    if(count<0||c.i[3]<0)throw std::invalid_argument("negative native draw count or instance count");
    // A zero-work draw invokes no vertex or fragment shader and cannot access
    // their descriptors or indices. Preserve its recorded command, skip replay.
    if(!count||!c.i[3]){replay::trace_zero_draw(t,indexed,c);return false;}
    if (ctx.state.rasterizer_discard || !ctx.state.render_enable) return false;  // nothing reaches the targets
    const auto* shaders = program_shaders(ctx.state.program);
    if (!shaders || shaders->empty()) {
        g_stats.no_program++;
        return false;
    }
    const ShaderInfo* vs = nullptr;
    const ShaderInfo* fs = nullptr;
    for (const ShaderInfo* s : *shaders) {
        if (s->stage == ShaderStage::Vertex) vs = s;
        if (s->stage == ShaderStage::Fragment) fs = s;
    }
    if (!vs) {
        g_stats.no_vertex++;
        return false;
    }
    std::vector<const ShaderInfo*> swapped;  // NX_SWAP_FS / NX_SKIP_FS (nvn_draw_trace.cpp)
    if (!debug_shader_overrides(shaders, fs, swapped)) return false;
    const ProgramLayout& layout = program_layout(*shaders);

    // NX_SNAP_FS_BEFORE=<hash>[@<first draw>]: snapshot colour target 0 before draws with that fragment shader
    // (what a feedback pass like a tonemap reads), 8 at most.
    {
        static const std::string before = std::getenv("NX_SNAP_FS_BEFORE") ? std::getenv("NX_SNAP_FS_BEFORE") : "";
        static const uint64_t from = before.find('@') != std::string::npos
                                         ? std::strtoull(before.c_str() + before.find('@') + 1, nullptr, 10) : 0;
        static int taken = 0;
        bool match = (fs && before.compare(0, 16, fs->hash) == 0) || before.compare(0, 16, vs->hash) == 0;
        if (!before.empty() && match && g_stats.total >= from && taken < 8 &&
            t.color_count && t.colors[0])
            if (GpuImage* img = image_of(t.colors[0])) {
                taken++;
                draw_end_rendering(cb, 6);
                debug_snapshot(cb, *img, 0xB0000000ull + g_stats.total);
            }
    }
    // Textures first: an upload or a layout change cannot happen inside the render pass.
    const uint64_t textures_from = counts::sampling ? plat::monotonic_ns() : 0;
    uint32_t gathered = gather_textures(ctx, *shaders);
    if (counts::sampling) {
        counts::lap(counts::kTextures, plat::monotonic_ns() - textures_from);
        counts::draw_begin();
        counts::textures(ctx.state.program, ctx.state.texture_pool ^ ctx.state.sampler_pool << 1, ctx.textures.handles);
    }
    {   // NX_DUMP_DRAW_TEXTURES=<fs hash>@<draw>: the images the first such draw samples, snapshotted (frames/00000_c00000NN)
        static const char* env = std::getenv("NX_DUMP_DRAW_TEXTURES");
        static int done_count = 0;
        static bool said = false;
        if (env && !said && fs) said = true, log("nvn: draw-textures watch %s, first fs %s total %llu", env, fs->hash.c_str(), (unsigned long long)g_stats.total);
        if (env && done_count < 6 && fs && std::strncmp(env, fs->hash.c_str(), 16) == 0 && env[16] == '@' &&
            g_stats.total >= std::strtoull(env + 17, nullptr, 10)) {
            const uint64_t tag = uint64_t(done_count++) << 8;
            draw_end_rendering(cb, 6);
            for (size_t k = 0; k < ctx.textures.resolved.size(); k++) {
                const ResolvedTexture& r = ctx.textures.resolved[k];
                GpuImage* img = r.texture ? image_of(r.texture) : nullptr;
                log("draw textures %zu: texture %llx image %p %ux%u fmt %d levels %u layers %u uploaded %d rendered %d", k,
                    (unsigned long long)r.texture, (void*)img, img ? img->width : 0, img ? img->height : 0,
                    img ? int(img->format) : 0, img ? img->levels : 0, img ? img->layers : 0, img ? int(img->uploaded) : 0,
                    img ? int(img->rendered) : 0);
                if (img) {
                    const uint32_t levels = std::getenv("NX_DUMP_DRAW_MIPS") ? std::min(img->levels, 2u) : 1u;
                    for (uint32_t level = 0; level < levels; ++level)
                        for (uint32_t l = 0; l < (img->layers > 1 ? std::min(img->layers, 12u) : 1u); ++l) {
                            g_snap_layer = l, g_snap_level = level;
                            const uint64_t snapshot = level ? 0xA0000000ull + tag * 4096 + k * 256 + level * 16 + l :
                                                              0xC0000000ull + tag * 4096 + k * 16 + l;
                            debug_snapshot(cb, *img, snapshot);
                        }
                }
                g_snap_layer = g_snap_level = 0;
            }
        }
    }
    // A pass that neither tests nor writes depth but keeps its depth image bound while sampling that same image (the
    // world map's depth-to-colour linearization, fs 0aa56d1b): on Metal the image is then attached and read in one
    // encoder, which is undefined, and the copy came out 0 everywhere; the composite then took the player for
    // occluded (a flat silhouette, issue #50; DEBUG-2.md #67). The depth is unused: the pass runs without it.
    // NX_KEEP_SAMPLED_DEPTH=1: as before.
    Targets detached;
    const Targets& tt = [&]() -> const Targets& {
        static const bool keep = std::getenv("NX_KEEP_SAMPLED_DEPTH") != nullptr;
        const DepthStencilInfo& d = ctx.state.depth;
        if (keep || !t.depth || d.depth_test || d.depth_write || d.stencil_test) return t;
        GpuImage* dimg = image_of(t.depth);
        if (!dimg) return t;
        for (const ResolvedTexture& r : ctx.textures.resolved)
            if (r.texture && image_of(r.texture) == dimg) {
                static uint64_t n = 0;
                if (n++ == 0) log("nvn: a pass samples its own unused depth image: drawn without it (#50)");
                detached = t, detached.depth = 0;
                return detached;
            }
        return t;
    }();
    vertex_read_barrier(cb, ctx.textures, vs);  // G4
    g_uw_wide = false;  // NX_ULTRAWIDE: is this draw's target a widened one (viewport, scissor, clears, vs scale)
    if (uw_on()) {
        GpuImage* wi = t.color_count && t.colors[0] ? image_of(t.colors[0]) : (t.depth ? image_of(t.depth) : nullptr);
        g_uw_wide = wi && wi->uw;
    }
    bool need_break = gathered & kNeedBreak;
    if (gathered & kSampledPending) clears_flush(cb);  // cleared (and stored) before it is sampled
    static const bool bytes = std::getenv("NX_TARGETS_MEMCMP") != nullptr;  // bisecting
    bool targets_changed = !g_rendering || (bytes ? std::memcmp(&g_pass, &tt, sizeof tt) != 0 : !targets_same(g_pass, tt));
    if (g_rendering && (need_break || targets_changed)) {
        (targets_changed ? g_stats.breaks_targets : g_stats.breaks_textures)++;
        draw_end_rendering(cb, 1);
    }

    const bool flash_probe = flash_draw_probe(t, fs, count);
    static const bool state_probe = std::getenv("NX_FLASH_DRAW_STATE") != nullptr;
    const uint64_t sets_from = counts::sampling ? plat::monotonic_ns() : 0;
    if (tween::g_probing) tween::probe_draw(ctx.state, *shaders, indexed, c);
    build_sets(cb, ctx, *shaders, layout, flash_probe && state_probe);
    // Vertex and index data before the pass begins: a range a dispatch of this submit wrote may need a GPU copy
    // (nvn_written.cpp), which cannot be recorded inside a pass.
    DrawInputs in;
    if (!draw_inputs_shared(cb, ctx.state, vs, indexed, c, in)) {
        g_stats.no_indices++;
        return false;
    }
    if (counts::sampling) {
        counts::lap(counts::kSets, plat::monotonic_ns() - sets_from);
        for (uint32_t s = 0; s < 15; s++)
            if (in.used >> s & 1) counts::read(counts::kVertex, ctx.state.vertex_buffers[s].address, ctx.state.vertex_buffers[s].size);
        if (indexed) counts::read(counts::kIndex, c.a[0], uint64_t(uint32_t(c.i[0])) * index_size(c.mask));
    }
    check_vertex_ranges(ctx.state, vs, fs, indexed, c, in);  // NX_CHECK_VERTS (nvn_written.cpp)
    { // Optional actual GPU-bound vertex/index evidence; never substitute CPU shadows.
        static const char* watched=std::getenv("NX_DUMP_DRAW_INPUTS");
        static std::set<std::string> captured;
        static uint32_t serial=0;
        if(watched&&fs&&std::strstr(watched,fs->hash.c_str())&&serial<64&&captured.insert(vs->hash+":"+fs->hash).second) {
            auto snapshot=[&](const Upload& source,uint64_t bytes,int stream,uint32_t stride) {
                const uint64_t size=std::min<uint64_t>(bytes,0x10000)&~3ull;
                if(!size||serial>=64)return;
                const uint64_t tag=0xe000000000000000ull+serial++;
                const bool copied=debug_buffer_snapshot(cb,{source.buffer,source.offset,size},tag);
                log("input-capture vs=%s fs=%s draw=%llu stream=%d stride=%u index-type=%u bytes=%llu captured-bytes=%llu tag=%llx captured=%u",
                    vs->hash.c_str(),fs->hash.c_str(),(unsigned long long)g_stats.total,stream,stride,unsigned(in.index_type),
                    (unsigned long long)bytes,(unsigned long long)size,(unsigned long long)tag,unsigned(copied));
            };
            for(uint32_t stream=0;stream<15;++stream)
                if((in.used>>stream)&1)snapshot(in.vertex[stream],ctx.state.vertex_buffers[stream].size,
                    int(stream),stream<ctx.state.streams.size()?ctx.state.streams[stream].stride:0);
            if(indexed)snapshot(in.index,uint64_t(uint32_t(c.i[0]))*(in.index_type==VK_INDEX_TYPE_UINT32?4u:2u),-1,0);
        }
    }

    static const bool exposure_probe = std::getenv("NX_FLASH_EXPOSURE") &&
                                       !std::getenv("NX_FLASH_COMPOSITE_RAW");
    static const bool producer_probe = [] {
        const char* mode = std::getenv("NX_FLASH_DRAW_STATE");
        return mode && std::strcmp(mode, "producer") == 0;
    }();
    if (flash_probe && state_probe) {
        flash_draw_image(cb, t.colors[0], t.views.level[0], t.views.layer[0], 65, "before", *fs);
        for (size_t i = 0; i < ctx.textures.bindings.size() && i < ctx.textures.resolved.size(); ++i) {
            const auto [stage, binding] = ctx.textures.bindings[i];
            if (producer_probe) {
                if (i >= 8) break;
                const ResolvedTexture& source = ctx.textures.resolved[i];
                uint32_t mip = source.view.base_level;
                const float lod = source.sampler.lod_min;
                if (source.sampler.min_filter > 1 && lod == source.sampler.lod_max &&
                    lod >= 0 && lod < 16 && lod == uint32_t(lod))
                    mip += uint32_t(lod);
                flash_draw_image(cb, source.texture, mip, source.view.min_layer,
                                 uint32_t(i), "input", *fs);
                continue;
            }
            if (stage != fs || binding->binding != 129) continue;
            const ResolvedTexture& bloom = ctx.textures.resolved[i];
            const Texture* texture = bloom.texture ? get<Texture>(bloom.texture) : nullptr;
            if (!texture || bloom.view.base_level >= texture->levels) break;
            const uint32_t levels = std::min(8u, texture->levels - bloom.view.base_level);
            for (uint32_t mip = 0; mip < levels; ++mip)
                flash_draw_image(cb, bloom.texture, bloom.view.base_level + mip, bloom.view.min_layer,
                                 80 + mip, "bloom", *fs);
            break;
        }
    } else if (flash_probe) {
        for (uint32_t i = 0; i < ctx.textures.resolved.size() && i < (exposure_probe ? 1u : 8u); ++i) {
            const ResolvedTexture& source = ctx.textures.resolved[i];
            flash_draw_image(cb, source.texture, source.view.base_level, source.view.min_layer, i, "input", *fs);
        }
    }
    if (ctx.state.conditional_address) {
        const bool ends_pass = g_rendering;
        const uint64_t from = counts::sampling ? plat::monotonic_ns() : 0;
        native_conditional_prepare(cb, ctx.state.conditional_address, ctx.state.conditional_mode);
        if (counts::sampling)
            counts::conditional(ctx.state.conditional_address, ctx.state.conditional_mode, ends_pass && !g_rendering,
                                plat::monotonic_ns() - from);
    }
    if (!g_rendering) {
        if (gpu_profile_marks_on()) {
            GpuImage* img = t.color_count && t.colors[0] ? image_of(t.colors[0]) : nullptr;
            char label[128];
            std::snprintf(label, sizeof label, "%ux%u L%u fs %s", img ? img->width : 0, img ? img->height : 0,
                          t.views.level[0], fs ? fs->hash.c_str() : "-");
            gpu_profile_mark(cb, label);
        }
        begin_rendering(cb, tt);
    }
    late_sampled(*shaders);

    // Pipeline.
    const uint64_t record_from = counts::sampling ? plat::monotonic_ns() : 0;
    // The spheres that test whether a racer is seen are drawn whole, not as points (nvn_sphere_test.h).
    // NX_SPHERE_POINTS=1: as the game has them.
    static const bool points = std::getenv("NX_SPHERE_POINTS") != nullptr;
    const bool whole = !points && sphere_test(ctx.state, mode, indexed, c.i[0]);
    if (whole) mode = kSphereTestMode;
    const bool keep = plan_fast(kPlanKey) && ctx.state.key_serial && !uw_on() && !whole;
    PipelineKey own;
    PipelineKey& key = keep ? g_last_key.key : own;
    if (!keep || !last_key_holds(ctx.state, vs, fs, mode)) {
        g_last_key.serial = 0, g_last_key.kept = nullptr;  // until the new one is whole
        std::memset(&key, 0, sizeof key);  // the key is compared byte for byte
        key.vs = vs, key.fs = fs;
        key.topology = mode;
        key.point_size = mode == 0 ? ctx.state.point_size : 0;
        if (mode == 0 && g_pass_guest.height != g_pass_extent.height)  // NX_RES_SCALE
            key.point_size = std::max(1.0f, key.point_size * float(g_pass_extent.height) / float(g_pass_guest.height));
        key.attrib_count = uint32_t(std::min<size_t>(ctx.state.attribs.size(), 16));
        std::copy_n(ctx.state.attribs.begin(), key.attrib_count, key.attribs);
        key.stream_count = uint32_t(std::min<size_t>(ctx.state.streams.size(), 16));
        std::copy_n(ctx.state.streams.begin(), key.stream_count, key.streams);
        std::copy_n(ctx.state.blend, 8, key.blend);
        key.color = ctx.state.color, key.mask = ctx.state.mask, key.depth = ctx.state.depth, key.polygon = ctx.state.polygon;
        if (whole) key.polygon = sphere_test_polygon(key.polygon);
        key.color_count = t.color_count, key.depth_clamp = ctx.state.depth_clamp;
        key.alpha_to_coverage = ctx.state.alpha_to_coverage;
        for (uint32_t k = 0; k < t.color_count; k++) {
            GpuImage* img = color_slot_image(t.colors[k]);
            key.color_formats[k] = img ? view_format(*img, t.views.format[k]) : unused_slot_format();
            if (img && (img->nvn_format == 0x3f || t.views.format[k] == 0x3f)) key.ufloat_colors |= 1u << k;  // G4
        }
        GpuImage* dimg = tt.depth ? image_of(tt.depth) : nullptr;
        key.depth_format = dimg && dimg->aspect != VK_IMAGE_ASPECT_COLOR_BIT ? dimg->format : VK_FORMAT_UNDEFINED;
        if (keep) {
            LastKey& k = g_last_key;
            k.serial = ctx.state.key_serial, k.pass = g_pass_begins, k.point_size = ctx.state.point_size;
            k.depth_clamp = ctx.state.depth_clamp, k.alpha_to_coverage = ctx.state.alpha_to_coverage;
        }
    }
    // NX_ULTRAWIDE. The world is widened by the camera aspect patch (nvn_ultrawide.cpp), so only the 16:9 UI is
    // squeezed by 1/k (centred safe area). The UI is drawn into small BGRA8 layer targets (430x180 for the HUD, never
    // widened) and composited into the scene target by a quad: the vertex shaders seen drawing into such layer targets
    // are the "UI" ones, and a UI quad into a widened target that does not sample a widened texture is squeezed.
    // NX_UW_CAMERA=0 (no camera patch): every geometry draw is squeezed, a world-and-UI shrink.
    static const bool cam_patch = !(std::getenv("NX_UW_CAMERA") && std::getenv("NX_UW_CAMERA")[0] == '0');
    if (uw_on() && cam_patch && !g_uw_wide && t.color_count && t.colors[0]) {
        const Texture* lt = get<Texture>(t.colors[0]);
        if (lt && lt->format == 0x25 && (lt->flags & 8)) uw_ui_vertex_shader(vs);
    }
    // NX_UW_UI=learn: only the vertex shaders learned above; default: every draw without depth test (screen-space UI).
    static const bool ui_learn = std::getenv("NX_UW_UI") && std::string(std::getenv("NX_UW_UI")) == "learn";
    const bool ui_pick = !cam_patch || (ui_learn ? uw_is_ui_vertex_shader(vs) : !ctx.state.depth.depth_test);
    if (g_uw_wide && uw_vs_scaled(vs) && ui_pick) {
        // A short draw (a triangle or a quad) that samples a widened render target is a screen-space pass (post
        // chain, composite): it already covers the widened target.
        bool samples_wide = false;
        const uint64_t count = indexed ? uint64_t(c.i[0]) : uint64_t(c.i[1]);
        if (count <= 6)
            for (const ResolvedTexture& r : ctx.textures.resolved)
                if (r.texture)
                    if (GpuImage* si = image_of(r.texture); si && si->uw) samples_wide = true;
        if (!samples_wide) key.uw_x = 1.0f / uw_factor();
    }
    if (uw_on()) {  // NX_UW_TRACE=<first draw>:<count>: draws (wide = a widened target)
        static const char* e = std::getenv("NX_UW_TRACE");
        static uint64_t from = 0, n = 0;
        static bool init = [&] { if (e) std::sscanf(e, "%lu:%lu", &from, &n); return true; }();
        (void)init;
        if (e && g_stats.total >= from && g_stats.total < from + n) {
            GpuImage* wi = t.color_count && t.colors[0] ? image_of(t.colors[0]) : nullptr;
            const Texture* tx = t.color_count && t.colors[0] ? get<Texture>(t.colors[0]) : nullptr;
            std::string smp;
            for (const ResolvedTexture& r : ctx.textures.resolved) {
                GpuImage* si = r.texture ? image_of(r.texture) : nullptr;
                char bb[48];
                const Texture* st = r.texture ? get<Texture>(r.texture) : nullptr;
                std::snprintf(bb, sizeof bb, " %ux%u%s(f%x,fmt%x,%llx)", si ? si->width : 0, si ? si->height : 0, si && si->uw ? "w" : "", st ? st->flags : 0, st ? st->format : 0, (unsigned long long)r.texture);
                smp += bb;
            }
            log("uwsamples:%s", smp.c_str());
            log("uwdraw %llu vs %s fs %s %s count %d tgt %ux%u fl %x fmt %x wide %d scaled %d dt %d dw %d bl %d vp %d %d %d %d", (unsigned long long)g_stats.total,
                vs->hash.c_str(), fs ? fs->hash.c_str() : "-", indexed ? "idx" : "arr", indexed ? c.i[0] : c.i[1],
                wi ? wi->width : 0, wi ? wi->height : 0, tx ? tx->flags : 0, wi ? wi->nvn_format : 0, g_uw_wide ? 1 : 0, key.uw_x > 0 ? 1 : 0,
                ctx.state.depth.depth_test, ctx.state.depth.depth_write, ctx.state.color.blend_enable[0],
                ctx.state.viewport[0], ctx.state.viewport[1], ctx.state.viewport[2], ctx.state.viewport[3]);
        }
    }
    const bool planned = parallel::is_virtual(cb);  // NX_PARALLEL_REPLAY: a worker looks the pipeline up
    VkPipeline pipeline = planned ? VK_NULL_HANDLE : graphics_pipeline(key, layout);
    if (!pipeline && !planned) {
        g_stats.no_pipeline++;
        return false;
    }

    if (res::tracing()) res::trace_draw(t);
    VkViewport vp{0, 0, float(g_pass_extent.width), float(g_pass_extent.height), 0, 1};
    if (ctx.state.has_viewport)
        vp = {float(ctx.state.viewport[0]), float(ctx.state.viewport[1]), float(ctx.state.viewport[2]),
              float(ctx.state.viewport[3]), ctx.state.depth_near, ctx.state.depth_far};
    // NVN's upper-left window origin (what Wonder sets) maps NDC +Y to the top of the render target, like D3D;
    // Vulkan maps it to the bottom. A negative-height viewport gives NVN's mapping, and with it NVN's front faces.
    // (Before this, the front face was inverted instead: triangles were culled right, but every render target was
    // upside down, which the post chain undid in some scenes and not in others: the first course showed a
    // mirrored sky.)
    VkRect2D sc{{0, 0}, g_pass_extent};
    if (ctx.state.has_scissor)
        sc = {{std::max(0, ctx.state.scissor[0]), std::max(0, ctx.state.scissor[1])},
              {uint32_t(std::max(0, ctx.state.scissor[2])), uint32_t(std::max(0, ctx.state.scissor[3]))}};
    if (g_uw_wide) {  // NX_ULTRAWIDE: the guest's 16:9 pixel spans, widened
        if (ctx.state.has_viewport) {
            int32_t x = int32_t(vp.x), w = int32_t(vp.width);
            uw_span(x, w, g_pass_extent.width);
            vp.x = float(x), vp.width = float(w);
        }
        if (ctx.state.has_scissor) {
            int32_t x = sc.offset.x, w = int32_t(sc.extent.width);
            uw_span(x, w, g_pass_extent.width);
            sc.offset.x = x, sc.extent.width = uint32_t(w);
        }
    }
    if (g_pass_guest.width != g_pass_extent.width || g_pass_guest.height != g_pass_extent.height) {  // NX_RES_SCALE
        const VkExtent2D g = g_pass_guest, h = g_pass_extent;
        if (ctx.state.has_viewport) {
            int32_t v[4] = {ctx.state.viewport[0], ctx.state.viewport[1], ctx.state.viewport[2], ctx.state.viewport[3]};
            res::span(v[0], v[2], g.width, h.width), res::span(v[1], v[3], g.height, h.height);
            vp.x = float(v[0]), vp.y = float(v[1]), vp.width = float(v[2]), vp.height = float(v[3]);
        }
        if (ctx.state.has_scissor) {
            int32_t w = int32_t(sc.extent.width), l = int32_t(sc.extent.height);
            res::span(sc.offset.x, w, g.width, h.width), res::span(sc.offset.y, l, g.height, h.height);
            sc.extent = {uint32_t(w), uint32_t(l)};
        }
    }
    vp.y += vp.height, vp.height = -vp.height;
    if (planned) {
        plan_state(ctx, key, layout, in, indexed, vp, sc);
    } else {
        if (ctx.bound.cb != cb || draw_slow(kSlowState)) ctx.bound = Bound{}, ctx.bound.cb = cb, sets_unbound(ctx);
        record_state(cb, ctx, pipeline, layout, in, zero_stream(), indexed, vp, sc);
    }
    if (flash_probe && state_probe)
        log("flash-state draw=%llu target=%llx conditional=%llx blend=%u rgb=%u/%u/%u mask=%u logic=%u "
            "depth=%u/%u scissor=%d,%d,%u,%u pass=%ux%u",
            (unsigned long long)g_stats.total, (unsigned long long)t.colors[0],
            (unsigned long long)ctx.state.conditional_address, ctx.state.color.blend_enable[0],
            ctx.state.blend[0].src_rgb, ctx.state.blend[0].dst_rgb, ctx.state.blend[0].eq_rgb,
            ctx.state.mask.mask[0], ctx.state.color.logic_op, ctx.state.depth.depth_test, ctx.state.depth.depth_write,
            sc.offset.x, sc.offset.y, sc.extent.width, sc.extent.height, g_pass_extent.width, g_pass_extent.height);

    trace_skin(indexed, c, vs, fs);
    if (indexed) {
        uint32_t count = uint32_t(c.i[0]);
        if (ctx.state.conditional_address) native_conditional_begin(cb);
        const auto counter=native_counter_draw_begin(cb);
        bool q = zero_draws_on() && zero_draws_begin(cb, vs->hash + " " + (fs ? fs->hash : std::string("-")) +
              (std::getenv("NX_ZERO_DRAW_DETAIL") ? " count="+std::to_string(indexed?c.i[0]:c.i[1])+
               " base="+std::to_string(indexed?c.i[1]:c.i[0])+" test="+std::to_string(ctx.state.depth.depth_test)+" depth="+std::to_string(ctx.state.depth.depth_func)+
               " write="+std::to_string(ctx.state.depth.depth_write) : std::string()));
        p_vkCmdDrawIndexed(cb, count, uint32_t(c.i[3]), 0, c.i[1], uint32_t(c.i[2]));
        if (q) zero_draws_end(cb);
        native_counter_draw_end(cb,counter);
        if (ctx.state.conditional_address) native_conditional_end(cb);
    } else {
        if (ctx.state.conditional_address) native_conditional_begin(cb);
        const auto counter=native_counter_draw_begin(cb);
        bool q = zero_draws_on() && zero_draws_begin(cb, vs->hash + " " + (fs ? fs->hash : std::string("-")) +
              (std::getenv("NX_ZERO_DRAW_DETAIL") ? " count="+std::to_string(indexed?c.i[0]:c.i[1])+
               " base="+std::to_string(indexed?c.i[1]:c.i[0])+" test="+std::to_string(ctx.state.depth.depth_test)+" depth="+std::to_string(ctx.state.depth.depth_func)+
               " write="+std::to_string(ctx.state.depth.depth_write) : std::string()));
        p_vkCmdDraw(cb, uint32_t(c.i[1]), uint32_t(c.i[3]), uint32_t(c.i[0]), uint32_t(c.i[2]));
        if (q) zero_draws_end(cb);
        native_counter_draw_end(cb,counter);
        if (ctx.state.conditional_address) native_conditional_end(cb);
    }
    if (counts::sampling) {
        counts::lap(counts::kRecord, plat::monotonic_ns() - record_from);
        uint32_t serial = ctx.state.conditional_address ? counts::kConditional : 0;
        for (const ShaderInfo* s : *shaders)
            for (const DescriptorBinding& b : s->refl.bindings)
                if (b.set == 3) serial |= counts::kStorageImage;
        counts::draw_done(serial);
    }
    g_stats.done++;
    g_pass_written |= ((1u << t.color_count) - 1) | (ctx.state.depth.depth_write || ctx.state.depth.stencil_test ? 1u << 8 : 0);
    flash_note_draw_targets(tt, fs);
    if (flash_probe && !exposure_probe)
        flash_draw_image(cb, t.colors[0], t.views.level[0], t.views.layer[0], 64, "output", *fs);
    // NX_SNAP_FS=<hash>,<hash>[@<first draw>]: also snapshot after draws with those fragment shaders (8 at most, or
    // NX_SNAP_FS_MAX).
    static const std::string snap_fs = std::getenv("NX_SNAP_FS") ? std::getenv("NX_SNAP_FS") : "";
    static const uint64_t snap_from = snap_fs.find('@') != std::string::npos
                                          ? std::strtoull(snap_fs.c_str() + snap_fs.find('@') + 1, nullptr, 10) : 0;
    static int snap_count = 0;
    static const int snap_max = std::getenv("NX_SNAP_FS_MAX") ? std::atoi(std::getenv("NX_SNAP_FS_MAX")) : 8;
    static const uint64_t snap_frame = [] {  // NX_SNAP_FROM_FRAME=<frame>: not before that frame
        const char* e = std::getenv("NX_SNAP_FROM_FRAME");
        return e ? std::strtoull(e, nullptr, 10) : 0ull;
    }();
    bool snap_by_fs = !snap_fs.empty() && g_stats.done >= snap_from && g_frame >= snap_frame && snap_count < snap_max &&
                      ((fs && snap_fs.find(fs->hash) != std::string::npos) ||
                       snap_fs.find(vs->hash) != std::string::npos) &&
                      ++snap_count;  // the vertex shader's hash matches too
    if ((snap_by_fs || snap_follow(t, vs, fs, ctx.textures.handles) || debug_snap_wanted(g_stats.done)) && t.color_count && t.colors[0])
        if (GpuImage* snap = image_of(t.colors[0])) draw_end_rendering(cb, 6), debug_snapshot(cb, *snap, g_stats.done);
    // NX_DUMP_ON_TARGET=<hex NVNtexture*>: every NX_DUMP_FRAMES-th draw into it asks for NX_DUMP_TEXTURES to be read
    // back right after this submit (before later frames change them).
    static const char* dump_env = std::getenv("NX_DUMP_ON_TARGET");
    static const uint64_t dump_target = dump_env ? std::strtoull(dump_env, nullptr, 16) : 0;
    if (dump_target && t.colors[0] == dump_target) g_dump_request = ++g_dump_draws;
    // NX_DUMP_ON_FS=<fs hash>[,...]: a draw with one of these fragment shaders dumps its target 0 and what it samples.
    static const std::string dump_fs = [] { const char* e = std::getenv("NX_DUMP_ON_FS"); return std::string(e ? e : ""); }();
    static const uint64_t dump_from = [] { const char* e = std::getenv("NX_DUMP_FROM"); return e ? std::strtoull(e, nullptr, 10) : 0; }();
    if (!dump_fs.empty() && fs && g_frame >= dump_from && dump_fs.find(fs->hash) != std::string::npos && g_dump_draws < 400 &&
        t.colors[0] && image_of(t.colors[0]) && (std::getenv("NX_DUMP_ANY") || image_of(t.colors[0])->view_type == VK_IMAGE_VIEW_TYPE_CUBE ||
                                                           image_of(t.colors[0])->view_type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY)) {
        debug_dump_add(t.colors[0]);
        for (const ResolvedTexture& r : ctx.textures.resolved) debug_dump_add(r.texture);
        g_dump_request = ++g_dump_draws;
    }
    trace_draw(t, mode, indexed, c, vs, fs, ctx.textures.bindings, ctx.textures.handles);
    return true;
}

}  // namespace

void flash_note_copy(const GpuImage& destination, uint32_t mip, uint32_t layer, uint32_t layers,
                     const GpuImage& source, uint32_t source_mip, uint32_t source_layer) {
    if (!flash_writer_probe() || !flash_writer_extent(destination)) return;
    if (flash_writers.size() >= 8192) flash_writers.clear();
    for (uint32_t i = 0; i < layers; ++i) {
        flash_writers[{destination.image, mip, layer + i}] = {
            g_frame.load(), t_replay_serial, g_stats.total, nullptr, &source, source_mip, source_layer + i};
    }
}

void draw_end_submit() {  // after the submit's fence: compute results to guest memory, debug snapshots
    counts::end_submit();
    counts::primaries_probe();
    debug_snapshots_write();
    for (const WriteBack& w : draw_take_write_backs()) {
        trace_nan_write_back(w.from, w.to, w.size);
        apply_write_back(w);
    }
}

std::vector<WriteBack> draw_take_write_backs() {  // an asynchronous submit copies them when it is retired
    std::vector<WriteBack> v = written_take();  // one per written range (disjoint), then NX_COMPUTE_SEPARATE's
    v.insert(v.end(), separate_write_backs().begin(), separate_write_backs().end());
    separate_write_backs().clear();
    return v;
}

void draw_begin_submit() {
    tween::probe_submit();
    counts::begin_submit();
    g_rendering = false;
    g_vertex_pending = false, g_vertex_visible_at = g_pass_serial;  // each command buffer begins with a full barrier
    g_context.bound = Bound{};  // a new command buffer
    sets_unbound(g_context);
    submit_lists_reset();
    sets_begin_submit(g_context);
    clears_begin_submit();
    g_late = nullptr, g_covered = g_covered_targets = g_pass_begins;  // the submit before this one waited at its end
    g_submit_ns = plat::monotonic_ns();
    dedup_reset();
    written_reset();
    pipeline_begin_submit();
}

uint64_t recorded_draws();

void draw_log_stats() {
    parallel::log_stats();
    counts::log_counts();
    native_conditional_log();
    if (g_vertex_barriers) log("nvn passes: %llu vertex-read barriers (G4)", (unsigned long long)g_vertex_barriers);
    if (g_late_passes)
        log("nvn passes: %llu ended without a barrier; waits: %llu for shared targets, %llu for a target read before, %llu for a sampled image, %llu outside passes",
            (unsigned long long)g_late_passes, (unsigned long long)g_late_shared, (unsigned long long)g_late_target, (unsigned long long)g_late_sampled,
            (unsigned long long)g_late_outside);
    g_late_passes = g_late_shared = g_late_target = g_late_sampled = g_late_outside = 0;
    dedup_log();
    render_pass_log();
    written_log();
    sampled_ready_log();
    sets_log(g_context);
    if (g_context.state_set + g_context.state_kept)
        log("nvn: draw state: %llu binds and sets recorded, %llu already in place", (unsigned long long)g_context.state_set,
            (unsigned long long)g_context.state_kept);
    g_context.state_set = g_context.state_kept = 0;
    clears_log();
    log("nvn passes ended: %llu submit end, %llu draw, %llu dispatch, %llu clear of other targets, %llu clear larger than "
        "the pass, %llu copy, %llu snapshot, %llu SetRenderTargets", (unsigned long long)g_pass_ends[0],
        (unsigned long long)g_pass_ends[1], (unsigned long long)g_pass_ends[2], (unsigned long long)g_pass_ends[3],
        (unsigned long long)g_pass_ends[4], (unsigned long long)g_pass_ends[5], (unsigned long long)g_pass_ends[6],
        (unsigned long long)g_pass_ends[7]);
    Stats& t = g_stats;
    log("nvn draws: %llu recorded, %llu replayed:", (unsigned long long)recorded_draws(), (unsigned long long)t.total);
    log("nvn draws: %llu total, %llu done, %llu no program, %llu no vertex shader, %llu no pipeline, %llu no indices",
        (unsigned long long)t.total, (unsigned long long)t.done, (unsigned long long)t.no_program,
        (unsigned long long)t.no_vertex, (unsigned long long)t.no_pipeline, (unsigned long long)t.no_indices);
    log("nvn passes: %llu ended by a draw's texture uploads or layout changes, %llu by new targets, %llu dispatches",
        (unsigned long long)t.breaks_textures, (unsigned long long)t.breaks_targets, (unsigned long long)t.dispatches);
}

void pass_end_only(VkCommandBuffer cb, int reason) {
    if (!g_rendering) return;
    if (counts::sampling) counts::pass_end();
    native_counter_end_render_pass(cb);
    g_pass_ends[reason & 7]++, trace_pass("end: reason", g_pass, uint32_t(reason), 0);
    if (g_render_pass)
        p_vkCmdEndRenderPass(cb);
    else
        p_vkCmdEndRendering(cb);
    g_rendering = false;
    // What the pass wrote is read by what follows (sampled, copied, loaded by the next pass), and what it sampled may
    // be rendered over next. The images stay GENERAL, so transition() records no barrier. Metal (MoltenVK) and the
    // Intel driver ordered passes anyway; NVIDIA overlaps them, and later passes read half-written tiles: the course
    // HUD in blocks (DEBUG-2 #71). NX_NO_PASS_BARRIER=1: none, as before (bisecting).
    // Narrow (PHASE4.md G4; NX_PASS_BARRIER_NARROW=1): the later stages only, so the next pass's vertex work and
    // binning may start while this one finishes. A draw whose vertex shader samples a rendered image gets a barrier
    // of its own first (vertex_read_barrier). By default ALL_COMMANDS, as before.
    static const bool no_barrier = std::getenv("NX_NO_PASS_BARRIER") != nullptr;
    const bool late = g_late != nullptr;
    if (late && *g_late) (*g_late == kFullWait ? g_covered : g_covered_targets) = g_pass_begins - 1;  // the wait before this pass
    g_late = nullptr;
    if (late && g_pass_stores) pass_settle(cb);
    if (!late) g_covered = g_pass_begins;
    if (!late && !no_barrier && tween::g_trial != 4) {
        VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_SHADER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        VkPipelineStageFlags dst = narrow_pass_barrier()
                                       ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                             VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT |
                                             VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT
                                       : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_GRAPHICS_BIT, dst, 0, 1, &mb, 0, nullptr, 0, nullptr);
        g_vertex_pending |= narrow_pass_barrier();
    }
    for (auto& s : g_block_stage)  // staged BC3 attachments into their blocks
        if (s.img) bc3_block_stage_copy(cb, *s.img, s.level, s.layer, false), s = {};
    g_pass_serial++;
    for (uint32_t k = 0; k < 9; k++)  // this pass's targets only (the other slots may name freed images)
        if ((k < g_pass.color_count || (k == 8 && g_pass.depth)) && g_pass_images[k])
            g_pass_images[k]->rendered_at = g_pass_serial;
    gpu_profile_mark(cb, "outside passes (clears, uploads, copies)");
}
void draw_end_rendering(VkCommandBuffer cb, int reason) {  // and the pending clears (nvn_clears.cpp)
    pass_end_only(cb, reason);
    clears_flush(cb);
}
void replay::pass_settle(VkCommandBuffer cb) {
    if (g_rendering || g_covered == g_pass_begins) return;
    g_covered = g_pass_begins, g_late_outside++;
    full_pass_barrier(cb);
}
bool pass_open() { return g_rendering; }
bool pass_open_on(const Targets& t) { return g_rendering && targets_same(g_pass, t); }
VkExtent2D pass_extent() { return g_pass_extent; }
void pass_begin(VkCommandBuffer cb, const Targets& t) {
    if (gpu_profile_marks_on()) {
        GpuImage* img = t.color_count && t.colors[0] ? image_of(t.colors[0]) : nullptr;
        gpu_profile_mark(cb, std::to_string(img ? img->width : 0) + "x" + std::to_string(img ? img->height : 0) + " begun by a clear");
    }
    begin_rendering(cb, t);
}
// After a clear inside the pass (nvn_clears.cpp). A masked one is a fullscreen draw with its own pipeline, viewport
// and scissor (nvn_mask_clear.cpp): the next draw sets everything again.
void pass_mark_written(uint32_t bits) { g_pass_written |= bits, g_context.bound = Bound{}, sets_unbound(g_context); }

std::vector<GpuImage*> replay::g_draw_images;
bool replay::pass_wrote(const GpuImage* img) {
    if (!g_rendering || !img) return false;
    uint32_t hit = g_pass.depth && g_pass_images[8] == img ? 1u << 8 : 0;
    for (uint32_t c = 0; c < g_pass.color_count; c++)
        if (g_pass.colors[c] && g_pass_images[c] == img) hit |= 1u << c;
    return (hit & g_pass_written) != 0;
}

uint64_t submit_start_ns() { return g_submit_ns; }

// Entry points of the draws and dispatches for draw_command (nvn_draw_state.cpp).
bool draw_call(VkCommandBuffer cb, const Targets& t, uint32_t mode, bool indexed, const Cmd& c) {
    return draw(cb, g_context, t, mode, indexed, c);
}
void dispatch_call(VkCommandBuffer cb, const Cmd& c) { dispatch(cb, g_context, c); }

uint64_t draw_take_dump_request() {
    uint64_t r = g_dump_request;
    g_dump_request = 0;
    return r;
}

}  // namespace nx::nvn
