// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/native_volume_profile.h"
template<class Check> void native_gpu_volume_probe(Check check){
 using namespace nx;using namespace nx::nvn;const auto key=kernel_alloc(256,4096);auto& texture=make<Texture>(key);texture.target=2;texture.width=texture.height=texture.depth=4;texture.levels=1;texture.format=0x25;
 {std::lock_guard lock(gpu_lock());auto* image=image_of(key);check(image&&image->view_type==VK_IMAGE_VIEW_TYPE_3D);check(!native_volume_ready_for_sample(texture));auto command=frame_begin(false);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkClearColorValue color{};color.float32[3]=1.0f;VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&color,1,&range);image->rendered=true;frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);check(!image->uploaded&&!image->texels&&texture.memory==0);check(native_volume_ready_for_sample(texture));}
 native_volume_sample_probe(key,check,4,0.0f);destroy(key);
}
