// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/native_debug_buffer_snapshot.h"
#include "platform.h"
#include "nvn/nvn_draw_state.h"
#include <vector>
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstring>

template<class Check> void native_uniform_snapshot_probe(Check check) {
    using namespace nx;
    using namespace nx::nvn;
    std::lock_guard lock(gpu_lock());
    const auto command = frame_begin(false);
    const auto source = upload_alloc(96, 16);
    std::memset(source.ptr, 0xa5, 96);
    vk::p_vkCmdFillBuffer(command, source.buffer, source.offset, 96, 0x11223344);
    VkDescriptorBufferInfo descriptor{source.buffer, source.offset + 16, 32};
    check(!debug_buffer_snapshot(VK_NULL_HANDLE, descriptor, 0xdfff0001));
    check(!debug_buffer_snapshot(command, {VK_NULL_HANDLE, 0, 4}, 0xdfff0001));
    check(!debug_buffer_snapshot(command, {source.buffer, source.offset + 2, 32}, 0xdfff0001));
    check(!debug_buffer_snapshot(command, {source.buffer, source.offset, 0x10004}, 0xdfff0001));
    check(debug_buffer_snapshot(command, descriptor, 0xdfff0001));
    frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, true);
    debug_snapshots_write();
    FILE* file = plat::fopen_utf8(plat::data_root() + "/frames/00000_dfff0001.raw", "rb");
    check(file != nullptr);
    std::array<uint32_t, 11> words{};
    check(std::fread(words.data(), sizeof(uint32_t), words.size(), file) == words.size());
    check(std::fgetc(file) == EOF);
    check(std::fclose(file) == 0);
    check(words[0] == 8 && words[1] == 1 && words[2] == VK_FORMAT_R32_UINT);
    for (unsigned index = 3; index < words.size(); ++index) check(words[index] == 0x11223344);
}

// Distinct authored GPU writes expose accidental face-zero or base-mip copies.
template<class Check> void native_image_snapshot_subresource_probe(Check check) {
    using namespace nx;
    using namespace nx::nvn;
    const auto key = kernel_alloc(256, 4096);
    auto& texture = make<Texture>(key);
    texture.target = 8;
    texture.width = texture.height = 8;
    texture.depth = 6;
    texture.levels = 2;
    texture.format = 0x29; // RGBA16F; checked below before any commands.
    {
        std::lock_guard lock(gpu_lock());
        auto* image = image_of(key);
        check(image && image->format == VK_FORMAT_R16G16B16A16_SFLOAT);
        const auto command = frame_begin(false);
        transition(command, *image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        for (uint32_t level = 0; level < 2; ++level) {
            for (uint32_t face = 0; face < 6; ++face) {
                VkClearColorValue colour{};
                colour.float32[0] = float(face + 1);
                colour.float32[1] = float(level + 1);
                colour.float32[2] = 4.0f;
                colour.float32[3] = 1.0f;
                VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, level, 1, face, 1};
                vk::p_vkCmdClearColorImage(command, image->image,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &colour, 1, &range);
            }
        }
        for (uint32_t level = 0; level < 2; ++level)
            for (uint32_t face = 0; face < 6; ++face) {
                g_snap_level = level;
                g_snap_layer = face;
                debug_snapshot(command, *image, 0xdffe0000 + level * 16 + face);
            }
        g_snap_level = g_snap_layer = 0;
        frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, true);
        debug_snapshots_write();
        constexpr uint16_t half_faces[] = {0x3c00, 0x4000, 0x4200, 0x4400, 0x4500, 0x4600};
        for (uint32_t level = 0; level < 2; ++level)
            for (uint32_t face = 0; face < 6; ++face) {
                char suffix[64];
                std::snprintf(suffix, sizeof suffix, "/frames/00000_%08x.raw", 0xdffe0000 + level * 16 + face);
                FILE* file = plat::fopen_utf8(plat::data_root() + suffix, "rb");
                check(file != nullptr);
                std::array<uint32_t, 3> header{};
                check(std::fread(header.data(), 4, 3, file) == 3);
                const uint32_t extent = 8 >> level;
                check(header[0] == extent && header[1] == extent && header[2] == VK_FORMAT_R16G16B16A16_SFLOAT);
                std::vector<uint16_t> payload(extent * extent * 4);
                check(std::fread(payload.data(), 2, payload.size(), file) == payload.size());
                check(std::fgetc(file) == EOF);
                check(std::fclose(file) == 0);
                bool exact = true;
                for (size_t i = 0; i < payload.size(); i += 4)
                    exact &= payload[i] == half_faces[face] && payload[i + 1] == (level ? 0x4000 : 0x3c00) &&
                             payload[i + 2] == 0x4400 && payload[i + 3] == 0x3c00;
                check(exact);
            }
    }
    destroy(key);
}

// A full-HD HDR model target exceeds the old 4 MiB file limit.
template<class Check> void native_full_hd_hdr_snapshot_probe(Check check) {
    using namespace nx;using namespace nx::nvn;
    const auto key=kernel_alloc(256,4096);auto& texture=make<Texture>(key);
    texture.target=1;texture.width=1920;texture.height=1080;texture.depth=texture.levels=1;texture.format=0x29;
    {
        std::lock_guard lock(gpu_lock());auto* image=image_of(key);
        check(image&&image->format==VK_FORMAT_R16G16B16A16_SFLOAT);
        auto command=frame_begin(false);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue colour{};colour.float32[0]=0.25f;colour.float32[1]=0.5f;colour.float32[2]=colour.float32[3]=1;
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&colour,1,&range);
        g_snap_level=g_snap_layer=0;debug_snapshot(command,*image,0xdffd0000);
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);debug_snapshots_write();
        FILE* file=plat::fopen_utf8(plat::data_root()+"/frames/00000_dffd0000.raw","rb");check(file!=nullptr);
        std::array<uint32_t,3> header{};check(std::fread(header.data(),4,3,file)==3);
        check(header[0]==1920&&header[1]==1080&&header[2]==VK_FORMAT_R16G16B16A16_SFLOAT);
        std::array<uint64_t,4096> pixels{};size_t left=1920u*1080u;bool exact=true;
        while(left){const auto count=std::min(left,pixels.size());if(std::fread(pixels.data(),8,count,file)!=count){exact=false;break;}
            for(size_t n=0;n<count;++n)exact&=pixels[n]==0x3c003c0038003400ull;left-=count;}
        check(exact&&left==0);check(std::fgetc(file)==EOF);check(std::fclose(file)==0);
    }
    destroy(key);
}
