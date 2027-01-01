// The 1x1 stand-in images sampled where a texture has no usable image (nvn_pipeline.h). Split from nvn_pipeline.cpp
// (700-line rule).
#include <algorithm>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <tuple>
#include <vector>

#include "nvn_pipeline.h"

namespace nx::nvn {

using namespace nx::vk;

std::map<VkImageViewType, GpuImage>& dummies() {
    static std::map<VkImageViewType, GpuImage> d;
    return d;
}

bool dummy_ready(const ImageShape& shape) {
    auto it = dummies().find(view_type(shape));
    return it != dummies().end() && it->second.image;
}

VkImageView dummy_view(VkCommandBuffer cb, const ImageShape& shape) {
    VkImageViewType type = view_type(shape);
    auto& d = dummies()[type];
    if (d.image) return d.view;
    bool cube = type == VK_IMAGE_VIEW_TYPE_CUBE || type == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = type == VK_IMAGE_VIEW_TYPE_3D ? VK_IMAGE_TYPE_3D
                   : (type == VK_IMAGE_VIEW_TYPE_1D || type == VK_IMAGE_VIEW_TYPE_1D_ARRAY) ? VK_IMAGE_TYPE_1D
                                                                                            : VK_IMAGE_TYPE_2D;
    ci.format = shape.depth ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    ci.extent = {1, 1, 1};
    ci.mipLevels = 1;
    ci.arrayLayers = cube ? 6 : 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    p_vkCreateImage(vk_device(), &ci, nullptr, &d.image);
    VkMemoryRequirements req{};
    p_vkGetImageMemoryRequirements(vk_device(), d.image, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    p_vkAllocateMemory(vk_device(), &ai, nullptr, &d.memory);
    p_vkBindImageMemory(vk_device(), d.image, d.memory, 0);
    d.format = ci.format;
    d.aspect = shape.depth ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
    d.layers = ci.arrayLayers;
    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = d.image;
    vi.viewType = type;
    vi.format = ci.format;
    vi.subresourceRange = {d.aspect, 0, 1, 0, ci.arrayLayers};
    p_vkCreateImageView(vk_device(), &vi, nullptr, &d.view);
    transition(cb, d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageSubresourceRange r{d.aspect, 0, 1, 0, ci.arrayLayers};
    if (shape.depth) {
        VkClearDepthStencilValue v{1.0f, 0};
        p_vkCmdClearDepthStencilImage(cb, d.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &r);
    } else {
        VkClearColorValue v{};
        if (std::getenv("NX_DUMMY_MAGENTA")) v = {{1.0f, 0.0f, 1.0f, 1.0f}};  // debug: where the dummy is sampled
        p_vkCmdClearColorImage(cb, d.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &v, 1, &r);
    }
    transition(cb, d, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return d.view;
}

// A depth-compare lookup of a one-channel 32-bit colour texture (R32F; nvn_sets.cpp decides): Maxwell compares the
// stored value, Vulkan compares depth formats only. The lookup reads a D32F image of the same shape holding the same
// bits, copied from the texture's image through a buffer before every draw that reads it (that draw ends the pass).
// One companion per shape: draws read it in command order, each after its own copy. Shy Guy Falls binds a 4x4 R32F
// array to a shadow sampler. Without VK_EXT_depth_range_unrestricted, stored values outside [0, 1] are undefined.
namespace {
struct ShadowCompanion {
    GpuImage img;
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory buffer_memory = VK_NULL_HANDLE;
    std::map<std::tuple<VkImageViewType, uint32_t, uint32_t, uint32_t, uint32_t>, VkImageView> views;
};

void memory_barrier(VkCommandBuffer cb, VkAccessFlags src, VkAccessFlags dst) {
    VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    m.srcAccessMask = src;
    m.dstAccessMask = dst;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &m, 0,
                           nullptr, 0, nullptr);
}
}  // namespace

VkImageView shadow_companion_view(VkCommandBuffer cb, uint64_t texture, const ImageShape& shape, const ViewInfo& view,
                                  VkImageLayout* layout) {
    GpuImage* src = ensure_contents(cb, texture);
    if (!src || src->aspect != VK_IMAGE_ASPECT_COLOR_BIT || src->view_type == VK_IMAGE_VIEW_TYPE_3D ||
        (src->format != VK_FORMAT_R32_SFLOAT && src->format != VK_FORMAT_R32_UINT && src->format != VK_FORMAT_R32_SINT)) {
        log("CRASH: shadow companion source texture=%llx image=%p format=%d aspect=%u", (unsigned long long)texture,
            (void*)src, src ? int(src->format) : 0, src ? unsigned(src->aspect) : 0u);
        throw std::invalid_argument("native shadow companion needs a one-channel 32-bit colour image");
    }
    static std::map<std::tuple<uint32_t, uint32_t, uint32_t, uint32_t>, ShadowCompanion> companions;
    auto& c = companions[{src->width, src->height, src->layers, src->levels}];
    GpuImage& d = c.img;
    VkDeviceSize bytes = 0;
    std::vector<VkBufferImageCopy> regions;
    for (uint32_t l = 0; l < src->levels; l++) {
        VkBufferImageCopy r{};
        r.bufferOffset = bytes;
        r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, src->layers};
        r.imageExtent = {std::max(1u, src->width >> l), std::max(1u, src->height >> l), 1};
        bytes += VkDeviceSize(r.imageExtent.width) * r.imageExtent.height * src->layers * 4;
        regions.push_back(r);
    }
    if (!d.image) {
        VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
        ci.imageType = VK_IMAGE_TYPE_2D;
        ci.format = VK_FORMAT_D32_SFLOAT;
        ci.extent = {src->width, src->height, 1};
        ci.mipLevels = src->levels;
        ci.arrayLayers = src->layers;
        ci.samples = VK_SAMPLE_COUNT_1_BIT;
        ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        p_vkCreateImage(vk_device(), &ci, nullptr, &d.image);
        VkMemoryRequirements req{};
        p_vkGetImageMemoryRequirements(vk_device(), d.image, &req);
        VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        p_vkAllocateMemory(vk_device(), &ai, nullptr, &d.memory);
        p_vkBindImageMemory(vk_device(), d.image, d.memory, 0);
        d.format = ci.format, d.aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
        d.width = src->width, d.height = src->height, d.levels = src->levels, d.layers = src->layers;
        VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bi.size = bytes;
        bi.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        p_vkCreateBuffer(vk_device(), &bi, nullptr, &c.buffer);
        p_vkGetBufferMemoryRequirements(vk_device(), c.buffer, &req);
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        p_vkAllocateMemory(vk_device(), &ai, nullptr, &c.buffer_memory);
        p_vkBindBufferMemory(vk_device(), c.buffer, c.buffer_memory, 0);
        static uint64_t made = 0;
        if (made++ < 8)
            log("nvn/vk: shadow companion D32F %ux%u x%u, %u levels, for a depth-compare lookup of a 32-bit colour texture",
                d.width, d.height, d.layers, d.levels);
    }
    // Earlier writes of the source (a pass, an upload) and earlier reads of the buffer and the companion first.
    memory_barrier(cb, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    const VkImageLayout back = src->layout;
    if (src->layout != VK_IMAGE_LAYOUT_GENERAL) transition(cb, *src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    p_vkCmdCopyImageToBuffer(cb, src->image, src->layout, c.buffer, uint32_t(regions.size()), regions.data());
    memory_barrier(cb, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    transition(cb, d, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for (auto& r : regions) r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    p_vkCmdCopyBufferToImage(cb, c.buffer, d.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()),
                             regions.data());
    transition(cb, d, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (back != VK_IMAGE_LAYOUT_UNDEFINED) transition(cb, *src, back);
    // The view the slot asks for (levels and layers; a depth view's swizzle stays identity for the comparison).
    const VkImageViewType type = view_type(shape);
    const uint32_t base = std::min(view.base_level, d.levels - 1);
    const uint32_t levels = view.levels ? std::min(view.levels, d.levels - base) : d.levels - base;
    const uint32_t first = std::min(view.min_layer, d.layers - 1);
    uint32_t layers = view.layers ? std::min(view.layers, d.layers - first) : d.layers - first;
    if (type != VK_IMAGE_VIEW_TYPE_2D_ARRAY) layers = 1;
    VkImageView& v = c.views[{type, base, levels, first, layers}];
    if (!v) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = d.image;
        vi.viewType = type;
        vi.format = VK_FORMAT_D32_SFLOAT;
        vi.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, base, levels, first, layers};
        p_vkCreateImageView(vk_device(), &vi, nullptr, &v);
    }
    *layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return v;
}

}  // namespace nx::nvn
