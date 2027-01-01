// NX_RES_SCALE: texels the CPU writes into a scaled image, or reads from it (nvn_res_scale.h). Those keep the game's size:
// they pass through a second image of that size, blitted to or from the scaled one.
#include "nvn_res_scale.h"

#include <cstdlib>

#include "nvn_vk.h"

namespace nx::nvn {

using namespace nx::vk;

namespace {
void blit(VkCommandBuffer cb, GpuImage& src, GpuImage& dst) {
    transition(cb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    transition(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    for (uint32_t l = 0; l < std::min(src.levels, dst.levels); l++) {
        VkImageBlit b{};
        b.srcSubresource = {src.aspect, l, 0, src.layers}, b.dstSubresource = {dst.aspect, l, 0, dst.layers};
        b.srcOffsets[1] = {int32_t(res::level_size(src.width, l)), int32_t(res::level_size(src.height, l)), 1};
        b.dstOffsets[1] = {int32_t(res::level_size(dst.width, l)), int32_t(res::level_size(dst.height, l)), 1};
        p_vkCmdBlitImage(cb, src.image, src.layout, dst.image, dst.layout, 1, &b,
                         src.aspect == VK_IMAGE_ASPECT_COLOR_BIT ? VK_FILTER_LINEAR : VK_FILTER_NEAREST);
    }
}
}  // namespace

GpuImage& plain_image(VkCommandBuffer cb, GpuImage& scaled) {
    (void)cb;
    if (scaled.plain) return *scaled.plain;
    auto p = std::make_shared<GpuImage>();
    p->format = scaled.format, p->aspect = scaled.aspect, p->nvn_format = scaled.nvn_format;
    p->width = scaled.guest_w, p->height = scaled.guest_h, p->levels = scaled.levels, p->layers = scaled.layers;
    VkImageCreateInfo ci{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    ci.imageType = VK_IMAGE_TYPE_2D, ci.format = p->format, ci.extent = {p->width, p->height, 1};
    ci.mipLevels = p->levels, ci.arrayLayers = p->layers, ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    VkMemoryRequirements req{};
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    bool ok = p_vkCreateImage(vk_device(), &ci, nullptr, &p->image) == VK_SUCCESS;
    if (ok) {
        p_vkGetImageMemoryRequirements(vk_device(), p->image, &req);
        ai.allocationSize = req.size;
        ai.memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        ok = p_vkAllocateMemory(vk_device(), &ai, nullptr, &p->memory) == VK_SUCCESS &&
             p_vkBindImageMemory(vk_device(), p->image, p->memory, 0) == VK_SUCCESS;
    }
    if (!ok) fatal("no memory for a %ux%u image behind a scaled one", p->width, p->height);
    static uint32_t made = 0;
    if (made++ < 16)
        log("res: the CPU writes or reads a scaled image: %ux%u format %#x", p->width, p->height, p->nvn_format);
    return *(scaled.plain = std::move(p));
}

void plain_to_scaled(VkCommandBuffer cb, GpuImage& scaled) { blit(cb, plain_image(cb, scaled), scaled); }
void scaled_to_plain(VkCommandBuffer cb, GpuImage& scaled) { blit(cb, scaled, plain_image(cb, scaled)); }

void plain_destroy(GpuImage& scaled) {
    if (!scaled.plain) return;
    p_vkDestroyImage(vk_device(), scaled.plain->image, nullptr);
    p_vkFreeMemory(vk_device(), scaled.plain->memory, nullptr);
    scaled.plain.reset();
}

}  // namespace nx::nvn