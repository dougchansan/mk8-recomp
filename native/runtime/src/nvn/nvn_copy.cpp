// NVN copies between textures (docs/NVN.md, N6). nvnCommandBufferCopyTextureToTexture(cmd, const NVNtexture* src,
// const NVNtextureView* srcView, const NVNcopyRegion* srcRegion, const NVNtexture* dst, const NVNtextureView* dstView,
// const NVNcopyRegion* dstRegion, int copyFlags) (Wonder's call sites). NVNcopyRegion {int x, y, z, width, height,
// depth}; for array textures z/depth are layers. Flags: 1 linear filter, 4/8/16 mirror x/y/z (2 selects the 2D
// engine: no difference here). Replayed as a vkCmdCopyImage when formats and sizes match, else a vkCmdBlitImage.
// Wonder copies its frame into a texture for screen transitions (the opening's cloud wipe).
// Copies within one image (another level or layer, or another rectangle of the same one: blur chains, mips, atlases;
// textures over one storage share an image since #36) are replayed with the image in GENERAL, as Vulkan allows when
// the regions do not overlap; overlapping ones are dropped (G10). NX_COPY_NO_SAME_IMAGE=1: all dropped, the old way.
#include "native_perf.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "nvn_pipeline.h"
#include "nvn_res_scale.h"
#include "nvn_res_trace.h"
#include "nvn_vk.h"
#include "native_texture_clear.h"
#include "native_texture_clear_view.h"
#include "native_buffer_texture_copy.h"
#include "native_guest_span.h"
#include "nvn_draw_state.h"
#include "platform.h"
#include <cstdio>

namespace nx::nvn {

using namespace vk;
uint64_t native_texture_identity_locked(uint64_t);

namespace {

// What a texture pointer described when the copy was recorded: the storage its incarnation then had.
struct CopyShape {
    uint64_t memory = 0;
    uint32_t format = 0, target = 0, width = 0, height = 0, depth = 0, levels = 0, samples = 0;
    bool valid = false;
};

struct CopyInfo {
    ViewInfo src_view, dst_view;
    int32_t src[6] = {}, dst[6] = {};
    uint32_t flags = 0;
    CopyShape src_shape, dst_shape;
};

CopyShape shape_of(const Texture* t) {
    if (!t) return {};
    return {t->memory, t->format, t->target, t->width, t->height, t->depth, t->levels, t->samples, true};
}

bool shape_matches(const Texture& t, const CopyShape& s) {
    return t.memory == s.memory && t.format == s.format && t.target == s.target && t.width == s.width &&
           t.height == s.height && t.depth == s.depth && t.levels == s.levels && t.samples == s.samples;
}

bool copy_recorded_shape() {
    static const bool on = [] {
        const char* e = std::getenv("NX_COPY_RECORDED_SHAPE");
        return e && e[0] == '1';
    }();
    return on;
}

bool trace_copies() {
    static const bool on = std::getenv("NX_TRACE_COPIES") != nullptr;
    return on;
}

// A copy names textures by their structs, and the replay resolves every struct as it was when the submit's lists
// ended recording (nvn_incarnation.cpp). A struct the game re-initialized later in the same lists (agl's scratch
// texture, re-used for a cube, then mip chains, within one boot command list) then resolves to its last shape and the
// copy goes to the wrong storage: the cube the environment generator samples stayed empty, and the characters' image
// based lighting with it. With NX_COPY_RECORDED_SHAPE=1 such a pointer is replaced by a live texture over exactly the
// recorded storage; live textures over one storage share one image (image_of), so the copy reaches what is sampled.
uint64_t recorded_texture(uint64_t key, const CopyShape& shape, const char* role) {
    if (!shape.valid) return key;
    const Texture* now = get<Texture>(key);
    if (now && shape_matches(*now, shape)) return key;
    uint64_t found = 0;
    if (copy_recorded_shape()) {
        std::shared_lock lk(objects_lock());
        for (const auto& [k, object] : objects())
            if (const auto* t = dynamic_cast<const Texture*>(object.get()); t && shape_matches(*t, shape)) {
                found = k;
                break;
            }
    }
    static int logged = 0;
    if (trace_copies() && logged++ < 400)
        log("copy: %s %llx was memory %llx format %#x target %u %ux%ux%u levels %u when recorded, now %s%s %llx",
            role, (unsigned long long)key, (unsigned long long)shape.memory, shape.format, shape.target, shape.width,
            shape.height, shape.depth, shape.levels, now ? "another shape" : "gone", found ? "; replaced by" : "; kept",
            (unsigned long long)(found ? found : key));
    return found ? found : key;
}

void CopyTextureToTexture(CPU& c) {
    CopyInfo info;
    info.src_view = read_view(c, c.x[2]);
    info.dst_view = read_view(c, c.x[5]);
    for (int k = 0; k < 6; k++) {
        info.src[k] = c.x[3] ? ld<int32_t>(c.x[3] + 4ull * k) : 0;
        info.dst[k] = c.x[6] ? ld<int32_t>(c.x[6] + 4ull * k) : 0;
    }
    info.flags = uint32_t(c.x[7]);
    info.src_shape = shape_of(get<Texture>(c.x[1]));  // a game thread: the current incarnation
    info.dst_shape = shape_of(get<Texture>(c.x[4]));
    Cmd cmd{Cmd::CopyTextureToTexture};
    cmd.a[0] = c.x[1], cmd.a[1] = c.x[4];
    record(c.x[0], cmd, &info, sizeof info);
}

void CopyBufferToTexture(CPU& c){
 const auto command_buffer=c.x[0],source=c.x[1],destination=c.x[2],view=c.x[3],region=c.x[4];const auto flags=uint32_t(c.x[5]);
 if(!command_buffer_recording_thread(command_buffer)||!native_guest_span(region,24,1))throw std::invalid_argument("native buffer-to-texture recording/input storage");
 BufferTextureCopyInfo info;std::memcpy(info.region.data(),reinterpret_cast<void*>(region),24);info.view=read_view(c,view);Cmd command{Cmd::CopyBufferToTexture};command.a[0]=source;command.mask=flags;
 {std::shared_lock lock(objects_lock());command.a[1]=native_texture_identity_locked(destination);const auto* texture=static_cast<const Texture*>(objects().at(command.a[1]).get()); // Identity is already typed; get() would reacquire this lock.
  if(!texture||texture->target!=1||texture->depth!=1||format_aspect(texture->format))throw std::invalid_argument("native buffer-to-texture requires 2D color destination");
  const auto bytes=native_buffer_texture_bytes(texture->width,texture->height,texture->levels,texture->format,texture->samples,info.view,info.region,flags);uint64_t offset=0;const auto* pool=pool_at_gpu(source,&offset);
  if(!pool||!pool->memory||offset>pool->size||bytes>pool->size-offset||pool->memory>UINT64_MAX-offset||!native_guest_span(pool->memory+offset,bytes,1))throw std::invalid_argument("native buffer-to-texture source pool span");
  static std::atomic<unsigned> count{0};if(++count<=12)log("nvn: buffer-to-texture record format=%u size=%dx%d offset=%d,%d bytes=%llu",texture->format,info.region[3],info.region[4],info.region[0],info.region[1],(unsigned long long)bytes);
 }
 record(command_buffer,command,&info,sizeof info);
}

bool compressed(VkFormat f) {
    return (f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK);
}

// A copy within one image keeps it GENERAL, where transition() records nothing: the writes before it (a pass,
// another copy) and the reads after it need a barrier of their own.
void general_barrier(VkCommandBuffer cb, const GpuImage& img) {
    VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img.image;
    b.subresourceRange = {img.aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0,
                           nullptr, 1, &b);
}

// Half-open ranges [a0, a0 + an) and [b0, b0 + bn) intersect.
bool ranges_meet(int64_t a0, int64_t an, int64_t b0, int64_t bn) { return a0 < b0 + bn && b0 < a0 + an; }

uint64_t g_same_image = 0, g_same_overlap = 0;

}  // namespace

void replay_clear_texture(VkCommandBuffer cb,const Cmd& c,const CmdList& list){
 if(c.blob>=list.blobs.size()||list.blobs[c.blob].size()!=sizeof(TextureClearInfo))throw std::invalid_argument("native texture clear payload");
 TextureClearInfo info;std::memcpy(&info,list.blobs[c.blob].data(),sizeof info);auto* image=ensure_contents(cb,c.a[0]);
 if(!image||image->aspect!=VK_IMAGE_ASPECT_COLOR_BIT||image->view_type==VK_IMAGE_VIEW_TYPE_3D||!native_texture_clear_view_compatible(image->nvn_format,info.view.format,c.f))throw std::invalid_argument("native texture clear image profile");
 const auto range=native_texture_clear_range(guest_extent(*image,0).width,guest_extent(*image,0).height,image->levels,image->layers,info.view.base_level,info.view.levels,info.view.min_layer,info.view.layers,info.region,c.mask);
 transition(cb,*image,VK_IMAGE_LAYOUT_GENERAL);general_barrier(cb,*image);VkClearColorValue color{};std::memcpy(color.float32,c.f,sizeof c.f);VkImageSubresourceRange sub{VK_IMAGE_ASPECT_COLOR_BIT,range.level,1,range.base_layer,range.layers};p_vkCmdClearColorImage(cb,image->image,VK_IMAGE_LAYOUT_GENERAL,&color,1,&sub);image->rendered=true;image->uploaded=true;
}

void replay_buffer_texture_copy(VkCommandBuffer cb,const Cmd& c,const CmdList& list){
    perf::Scope perf_scope(perf::Region::Copy);
 if(c.blob>=list.blobs.size()||list.blobs[c.blob].size()!=sizeof(BufferTextureCopyInfo))throw std::invalid_argument("native buffer-to-texture payload");BufferTextureCopyInfo info;std::memcpy(&info,list.blobs[c.blob].data(),sizeof info);
 auto* image=ensure_contents(cb,c.a[1]);if(res::tracing())res::trace_upload(c.a[1],"buffer copy");if(!image||image->aspect!=VK_IMAGE_ASPECT_COLOR_BIT||image->view_type!=VK_IMAGE_VIEW_TYPE_2D||image->layers!=1)throw std::invalid_argument("native buffer-to-texture image profile");
 auto* const scaled=image->guest_w?image:nullptr;if(scaled)scaled_to_plain(cb,*scaled),image=&plain_image(cb,*scaled);
 const auto bytes=native_buffer_texture_bytes(image->width,image->height,image->levels,image->nvn_format,1,info.view,info.region,c.mask);const auto block=native_texture_block(image->nvn_format);if(vk_block_bytes(image->format)!=block.bytes)throw std::invalid_argument("native buffer-to-texture host storage conversion is not admitted");
 Upload data;
 {std::shared_lock lock(objects_lock());uint64_t offset=0;const auto* pool=pool_at_gpu(c.a[0],&offset);if(!pool||!pool->memory||offset>pool->size||bytes>pool->size-offset||pool->memory>UINT64_MAX-offset||!native_guest_span(pool->memory+offset,bytes,1))throw std::invalid_argument("native buffer-to-texture source retired or unmapped");
  // The enclosing replay case has already ended rendering and flushed clears.
  // Keep pool retirement excluded until CPU staging / written-range resolution completes.
  data=replay::read_upload(cb,reinterpret_cast<const uint8_t*>(pool->memory+offset),bytes,bytes,std::max(4u,block.bytes));
  if(std::getenv("NX_DUMP_VIDEO_TRANSFERS")){static unsigned number=0;if(number<4&&bytes<=4*1024*1024){const auto n=++number;const auto* input=reinterpret_cast<const uint8_t*>(pool->memory+offset);const bool gpu_written=replay::written_overlaps(input,bytes);log("video-transfer: n=%u format=%u size=%dx%d bytes=%llu gpu-written=%u",n,image->nvn_format,info.region[3],info.region[4],(unsigned long long)bytes,unsigned(gpu_written));if(!gpu_written){const auto path=plat::data_root()+"/video_transfer_"+std::to_string(n)+"_f"+std::to_string(image->nvn_format)+".bin";if(FILE* file=plat::fopen_utf8(path,"wb")){const auto saved=std::fwrite(input,1,size_t(bytes),file);std::fclose(file);if(saved!=bytes)throw std::runtime_error("video transfer diagnostic write failed");}}}}

 }
 transition(cb,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};memory.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT;vk::p_vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&memory,0,nullptr,0,nullptr);
 VkBufferImageCopy copy{};copy.bufferOffset=data.offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,info.view.base_level,0,1};copy.imageOffset={info.region[0],info.region[1],0};copy.imageExtent={uint32_t(info.region[3]),uint32_t(info.region[4]),1};vk::p_vkCmdCopyBufferToImage(cb,data.buffer,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);if(scaled)plain_to_scaled(cb,*scaled),image=scaled;image->rendered=true;image->uploaded=true;
}

void replay_copy(VkCommandBuffer cb, const Cmd& c, const CmdList& list) {
    perf::Scope perf_scope(perf::Region::Copy);
    static const bool off = std::getenv("NX_NO_COPY") != nullptr;  // debug: skip texture copies
    if (off) return;
    if (c.blob >= list.blobs.size() || list.blobs[c.blob].size() != sizeof(CopyInfo)) return;
    CopyInfo info;
    std::memcpy(&info, list.blobs[c.blob].data(), sizeof info);
    const uint64_t src_key = recorded_texture(c.a[0], info.src_shape, "source");
    const uint64_t dst_key = recorded_texture(c.a[1], info.dst_shape, "destination");
    GpuImage* src = ensure_contents(cb, src_key);
    GpuImage* dst = ensure_contents(cb, dst_key);
    static const bool bloom_trace = std::getenv("NX_TRACE_BLOOM_COPY") != nullptr;
    if (bloom_trace && info.dst_view.base_level == 1 && info.dst[3] >= 20 && info.dst[3] <= 80 &&
        info.dst[4] >= 20 && info.dst[4] <= 80) {
        static uint64_t polled = UINT64_MAX;
        static bool armed = false;
        static uint32_t remaining = 512;
        const uint64_t frame = g_frame.load();
        if (!armed && polled != frame) {
            polled = frame;
            if (FILE* file = plat::fopen_utf8(plat::data_root() + "/flash_draw_probe", "rb")) {
                std::fclose(file);
                armed = true;
            }
        }
        if (armed && remaining) {
            --remaining;
            log("flash-copy frame=%llu submit=%llu draw=%llu src=%llx->%llx dst=%llx->%llx "
                "shape=%u/%u image=%p->%p mip=%u->%u region=%dx%d->%dx%d",
                (unsigned long long)frame, (unsigned long long)t_replay_serial,
                (unsigned long long)replay::g_stats.total, (unsigned long long)c.a[0], (unsigned long long)src_key,
                (unsigned long long)c.a[1], (unsigned long long)dst_key, unsigned(info.src_shape.valid),
                unsigned(info.dst_shape.valid), (void*)src, (void*)dst, info.src_view.base_level,
                info.dst_view.base_level, info.src[3], info.src[4], info.dst[3], info.dst[4]);
        }
    }
    if (trace_copies()) {
        static int logged = 0;
        if (logged++ < 400)
            log("copy: %llx -> %llx (%s%s) level %u -> %u layer z %d -> %d, %dx%d", (unsigned long long)src_key,
                (unsigned long long)dst_key, src ? "src ok" : "no src", dst ? ", dst ok" : ", no dst",
                info.src_view.base_level, info.dst_view.base_level, info.src[2], info.dst[2], info.dst[3], info.dst[4]);
    }
    if (!src || !dst) return;
    if (res::tracing())
        res::trace_copy(src_key, info.src_view.base_level, info.src, dst_key, info.dst_view.base_level, info.dst);
    bool same = src == dst;
    static const bool no_same = std::getenv("NX_COPY_NO_SAME_IMAGE") != nullptr;  // bisecting: the old way
    if (same && no_same) return;
    uint32_t sl = std::min(info.src_view.base_level, src->levels - 1), dl = std::min(info.dst_view.base_level, dst->levels - 1);
    bool s3d = src->view_type == VK_IMAGE_VIEW_TYPE_3D, d3d = dst->view_type == VK_IMAGE_VIEW_TYPE_3D;
    auto sub = [](const GpuImage& img, uint32_t level, int32_t z, int32_t depth, uint32_t view_layer, bool is3d) {
        VkImageAspectFlags aspect = img.aspect;
        uint32_t layer = is3d ? 0 : std::min<uint32_t>(uint32_t(std::max(z, 0)) + view_layer, img.layers - 1);
        uint32_t count = is3d ? 1 : std::clamp<uint32_t>(uint32_t(std::max(depth, 1)), 1, img.layers - layer);
        return VkImageSubresourceLayers{aspect, level, layer, count};
    };
    VkImageSubresourceLayers ss = sub(*src, sl, info.src[2], info.src[5], info.src_view.min_layer, s3d);
    VkImageSubresourceLayers ds = sub(*dst, dl, info.dst[2], info.dst[5], info.dst_view.min_layer, d3d);
    int32_t sw = std::max(info.src[3], 1), sh = std::max(info.src[4], 1);
    int32_t dw = std::max(info.dst[3], 1), dh = std::max(info.dst[4], 1);
    bool resized = false;  // NX_RES_SCALE: only one of the two is scaled, so the copy the game asked for is a filter here
    if (src->guest_w || dst->guest_w) {
        resized = sw == dw && sh == dh;
        const VkExtent2D sg = guest_extent(*src, sl), dg = guest_extent(*dst, dl);
        res::span(info.src[0], sw, sg.width, res::level_size(src->width, sl));
        res::span(info.src[1], sh, sg.height, res::level_size(src->height, sl));
        res::span(info.dst[0], dw, dg.width, res::level_size(dst->width, dl));
        res::span(info.dst[1], dh, dg.height, res::level_size(dst->height, dl));
        resized = resized && (sw != dw || sh != dh);
    }
    if (same) {
        // One subresource and layer range, and the rectangles (and 3D slices) meet: Vulkan forbids it, dropped.
        bool overlap = ss.mipLevel == ds.mipLevel &&
                       ranges_meet(ss.baseArrayLayer, ss.layerCount, ds.baseArrayLayer, ds.layerCount) &&
                       ranges_meet(info.src[0], sw, info.dst[0], dw) && ranges_meet(info.src[1], sh, info.dst[1], dh) &&
                       (!s3d || ranges_meet(info.src[2], std::max(info.src[5], 1), info.dst[2],
                                            std::max(info.dst[5], 1)));
        g_same_image++, g_same_overlap += overlap;
        if (g_same_image == 1 || g_same_image % 1000 == 0 || (overlap && g_same_overlap <= 5))
            log("nvn: %llu copies within one image (%llu overlapping, dropped); this one %llx level %u -> %u, "
                "layer %u -> %u%s",
                (unsigned long long)g_same_image, (unsigned long long)g_same_overlap, (unsigned long long)c.a[0],
                ss.mipLevel, ds.mipLevel, ss.baseArrayLayer, ds.baseArrayLayer, overlap ? " (overlapping)" : "");
        if (overlap) return;
    }
    static const bool trace_cubes = std::getenv("NX_TRACE_CUBES") != nullptr;
    static int cube_logs = 0;
    if (trace_cubes && (dst->view_type == VK_IMAGE_VIEW_TYPE_CUBE || dst->view_type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) &&
        cube_logs++ < 400)
        log("cubes: copy %llx -> %llx level %u layer %u+%u (z %d depth %d view layer %u) %dx%d", (unsigned long long)c.a[0],
            (unsigned long long)c.a[1], ds.mipLevel, ds.baseArrayLayer, ds.layerCount, info.dst[2], info.dst[5],
            info.dst_view.min_layer, info.dst[3], info.dst[4]);
    VkImageLayout sly = same ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkImageLayout dly = same ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    transition(cb, *src, sly);
    transition(cb, *dst, dly);
    if (same) general_barrier(cb, *src);
    bool mirror = info.flags & (4 | 8 | 16);
    if (src->format == dst->format && sw == dw && sh == dh && !mirror && ss.layerCount == ds.layerCount) {
        VkImageCopy r{};
        r.srcSubresource = ss, r.dstSubresource = ds;
        r.srcOffset = {info.src[0], info.src[1], s3d ? info.src[2] : 0};
        r.dstOffset = {info.dst[0], info.dst[1], d3d ? info.dst[2] : 0};
        r.extent = {uint32_t(sw), uint32_t(sh), s3d ? uint32_t(std::max(info.src[5], 1)) : 1u};
        p_vkCmdCopyImage(cb, src->image, sly, dst->image, dly, 1, &r);
    } else if (!compressed(src->format) && !compressed(dst->format) && src->aspect == dst->aspect) {
        VkImageBlit b{};
        b.srcSubresource = ss, b.dstSubresource = ds;
        ds.layerCount = ss.layerCount = std::min(ss.layerCount, ds.layerCount);
        b.srcSubresource.layerCount = b.dstSubresource.layerCount = ss.layerCount;
        b.srcOffsets[0] = {info.src[0], info.src[1], 0};
        b.srcOffsets[1] = {info.src[0] + sw, info.src[1] + sh, 1};
        b.dstOffsets[0] = {info.dst[0], info.dst[1], 0};
        b.dstOffsets[1] = {info.dst[0] + dw, info.dst[1] + dh, 1};
        if (info.flags & 4) std::swap(b.dstOffsets[0].x, b.dstOffsets[1].x);
        if (info.flags & 8) std::swap(b.dstOffsets[0].y, b.dstOffsets[1].y);
        bool linear = ((info.flags & 1) || resized) && src->aspect == VK_IMAGE_ASPECT_COLOR_BIT;
        p_vkCmdBlitImage(cb, src->image, sly, dst->image, dly, 1, &b, linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    } else {
        static int logged = 0;
        if (logged++ < 5)
            log("nvn: copy %llx -> %llx not replayed (formats %d -> %d, %dx%d -> %dx%d)", (unsigned long long)c.a[0],
                (unsigned long long)c.a[1], int(src->format), int(dst->format), sw, sh, dw, dh);
        return;
    }
    if (same) general_barrier(cb, *dst);
    dst->rendered = true;  // GPU-written from now on
    flash_note_copy(*dst, ds.mipLevel, ds.baseArrayLayer, ds.layerCount, *src, ss.mipLevel, ss.baseArrayLayer);
}

NX_HLE("nvnCommandBufferCopyTextureToTexture", CopyTextureToTexture);
NX_HLE("nvnCommandBufferCopyBufferToTexture",CopyBufferToTexture);

}  // namespace nx::nvn
