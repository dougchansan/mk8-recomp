// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include "native_point_test_shaders.h"
#include <cstring>
#include <iterator>

template<class Check> void native_point_probe(uint64_t device, Check check) {
    using namespace nx;
    using namespace nx::nvn;
    static ShaderInfo vertex, fragment, programmable, programmable_block;
    auto stage = [&](ShaderInfo& shader, const auto& words, const char* hash) {
        shader.hash = hash; shader.spirv.assign(std::begin(words), std::end(words));
        check(reflect_spirv(shader.spirv.data(), shader.spirv.size(), shader.refl));
        shader.stage = shader.refl.stage;
    };
    stage(vertex, native_point_vertex, "authored-point-fixed");
    stage(fragment, native_point_fragment, "authored-point-fragment");
    stage(programmable, native_point_programmable, "authored-point-programmable");
    stage(programmable_block, native_point_programmable_block, "authored-point-programmable-block");
    const auto key = kernel_alloc(256, 4096), command_key = kernel_alloc(256,4096);
    const auto control = kernel_alloc(4096,4096), pool_key = kernel_alloc(256,4096), memory = kernel_alloc(4096,4096);
    for(auto address:{key,command_key,pool_key})vm_set(address,256,kMemHeap,3);
    vm_set(memory,4096,kMemHeap,3);vm_set(control,4096,kMemHeap,3);
    auto& pool=make<MemoryPool>(pool_key);pool.memory=memory;pool.size=4096;pool.gpu=gpu_alloc(4096);pool_register(&pool);
    CPU api{};auto call=[&](const char* name){auto function=hle_lookup(name);check(function!=nullptr);function(api);};
    api.x[0]=command_key;api.x[1]=device;call("nvnCommandBufferInitialize");check(api.x[0]==1);
    api.x[0]=command_key;api.x[1]=pool_key;api.x[2]=0;api.x[3]=4096;call("nvnCommandBufferAddCommandMemory");
    api.x[0]=command_key;api.x[1]=control;api.x[2]=4096;call("nvnCommandBufferAddControlMemory");
    auto& texture=make<Texture>(key);texture.target=1;texture.width=texture.height=8;texture.depth=texture.levels=1;texture.format=0x25;
    Targets targets{};targets.color_count=1;targets.colors[0]=key;
    for (unsigned variant = 0; variant < 4; ++variant) {
        const float size = variant == 1 ? 3.0f : 1.0f;
        api.x[0]=command_key;call("nvnCommandBufferBeginRecording");
        api.x[0]=command_key;api.v[0].f32[0]=size;call("nvnCommandBufferSetPointSize");
        api.x[0]=command_key;call("nvnCommandBufferEndRecording");
        auto list=command_list(api.x[0]);check(list&&list->cmds.size()==1&&list->cmds[0].op==Cmd::SetPointSize&&list->cmds[0].f[0]==size);
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);clears_begin_submit();
        replay_list(command,targets,*list,0);check(replay::g_state.point_size==size);
        auto* image=image_of(key);check(image&&image->format==VK_FORMAT_R8G8B8A8_UNORM);
        transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue black{};black.float32[3]=1;VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&black,1,&range);image->rendered=true;
        PipelineKey pipeline_key{};pipeline_key.vs=variant==3?&programmable_block:variant==2?&programmable:&vertex;pipeline_key.fs=&fragment;
        pipeline_key.topology=0;pipeline_key.point_size=replay::g_state.point_size;pipeline_key.polygon.mode=2;
        pipeline_key.color_count=1;pipeline_key.color_formats[0]=image->format;pipeline_key.mask.mask[0]=15;
        const std::vector<const ShaderInfo*> shaders{pipeline_key.vs,&fragment};const auto& layout=program_layout(shaders);
        const auto pipeline=graphics_pipeline(pipeline_key,layout);check(pipeline!=VK_NULL_HANDLE);
        pass_begin(command,targets);vk::p_vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        VkViewport viewport{0,0,8,8,0,1};VkRect2D scissor{{0,0},{8,8}};
        vk::p_vkCmdSetViewport(command,0,1,&viewport);vk::p_vkCmdSetScissor(command,0,1,&scissor);
        const float blend[4]={};vk::p_vkCmdSetBlendConstants(command,blend);vk::p_vkCmdSetDepthBias(command,0,0,0);
        vk::p_vkCmdSetStencilReference(command,VK_STENCIL_FACE_FRONT_AND_BACK,0);
        vk::p_vkCmdSetStencilCompareMask(command,VK_STENCIL_FACE_FRONT_AND_BACK,255);
        vk::p_vkCmdSetStencilWriteMask(command,VK_STENCIL_FACE_FRONT_AND_BACK,255);
        vk::p_vkCmdDraw(command,1,1,0,0);pass_mark_written(1);draw_end_rendering(command);
        const auto result=upload_alloc(256,16);std::memset(result.ptr,0xcd,256);
        transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy copy{};
        copy.bufferOffset=result.offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={8,8,1};
        vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,result.buffer,1,&copy);
        VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=result.buffer;barrier.offset=result.offset;barrier.size=256;
        vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
        unsigned red=0;
        for(unsigned pixel=0;pixel<64;++pixel){uint32_t value;std::memcpy(&value,result.ptr+pixel*4,4);check(value==0xff000000u||value==0xff0000ffu);red+=value==0xff0000ffu;}
        check(red==(variant==0?1u:9u)); // Includes preservation of original programmable size3 when fixed state says1.
    }
    replay::g_state={};api.x[0]=command_key;call("nvnCommandBufferFinalize");api.x[0]=pool_key;call("nvnMemoryPoolFinalize");destroy(key);
}
