// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include "native_depth_test_shader.h"
#include "native_point_test_shaders.h"
#include <cstring>
#include <iostream>
#include <iterator>

template<class Check> void native_depth_contract_probe(uint64_t device, Check check) {
    using namespace nx;using namespace nx::nvn;
    check(vk_depth_clip_control() || depth_remap());
    static ShaderInfo vertex,fragment;
    vertex.hash="authored-depth-contract-vertex";vertex.spirv.assign(std::begin(native_depth_triangle),std::end(native_depth_triangle));
    fragment.hash="authored-depth-contract-fragment";fragment.spirv.assign(std::begin(native_point_fragment),std::end(native_point_fragment));
    check(reflect_spirv(vertex.spirv.data(),vertex.spirv.size(),vertex.refl));vertex.stage=vertex.refl.stage;
    check(reflect_spirv(fragment.spirv.data(),fragment.spirv.size(),fragment.refl));fragment.stage=fragment.refl.stage;
    auto alloc=[](uint64_t bytes){auto address=kernel_alloc(bytes,4096);vm_set(address,bytes,kMemHeap,3);return address;};
    const auto colour_key=alloc(256),depth_key=alloc(256),command_key=alloc(256),control=alloc(4096),pool_key=alloc(256),memory=alloc(4096);
    auto& pool=make<MemoryPool>(pool_key);pool.memory=memory;pool.size=4096;pool.gpu=gpu_alloc(4096);pool_register(&pool);
    auto& colour=make<Texture>(colour_key);colour.target=1;colour.width=colour.height=4;colour.depth=colour.levels=1;colour.format=0x25;
    auto& depth=make<Texture>(depth_key);depth.target=1;depth.width=depth.height=4;depth.depth=depth.levels=1;depth.format=0x34;
    CPU api{};auto call=[&](const char* name){auto function=hle_lookup(name);check(function!=nullptr);function(api);};
    api.x[0]=command_key;api.x[1]=device;call("nvnCommandBufferInitialize");check(api.x[0]==1);
    api.x[0]=command_key;api.x[1]=pool_key;api.x[2]=0;api.x[3]=4096;call("nvnCommandBufferAddCommandMemory");
    api.x[0]=command_key;api.x[1]=control;api.x[2]=4096;call("nvnCommandBufferAddControlMemory");
    struct Case{const char* name;float clear_depth,units;uint32_t compare;bool bias;unsigned expected;};
    const Case cases[]={
        {"equal_disabled_stored_bias",0.5f,1000,3,false,16},
        {"equal_matching_depth",0.5f,0,3,false,16},
        {"equal_rejects_closer",0.75f,0,3,false,0},
        {"less_equal_accepts_closer",0.75f,0,4,false,16},
        {"equal_enabled_positive_bias",0.5f,1000,3,true,0},
        {"equal_enabled_zero_bias",0.5f,0,3,true,16},
        {"less_equal_enabled_bias",0.5f,1000,4,true,0},
        {"less_equal_disabled_bias",0.5f,1000,4,false,16}
    };
    Targets targets{};targets.color_count=1;targets.colors[0]=colour_key;targets.depth=depth_key;
    bool all=true;
    for(const auto& test:cases){
        api.x[0]=command_key;call("nvnCommandBufferBeginRecording");
        api.x[0]=command_key;api.v[0].f32[0]=0;api.v[1].f32[0]=test.units;api.v[2].f32[0]=0;
        call("nvnCommandBufferSetPolygonOffsetClamp");
        api.x[0]=command_key;call("nvnCommandBufferEndRecording");auto list=command_list(api.x[0]);
        check(list&&list->cmds.size()==1&&list->cmds[0].op==Cmd::SetPolygonOffsetClamp);
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);clears_begin_submit();
        replay::g_state={};replay_list(command,targets,*list,0);check(replay::g_state.bias_units==test.units);
        auto* image=image_of(colour_key);auto* zimage=image_of(depth_key);check(image&&zimage&&zimage->format==VK_FORMAT_D32_SFLOAT);
        transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkClearColorValue black{};black.float32[3]=1;
        VkImageSubresourceRange crange{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
        vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&black,1,&crange);image->rendered=true;
        transition(command,*zimage,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkClearDepthStencilValue clear{test.clear_depth,0};
        VkImageSubresourceRange zrange{VK_IMAGE_ASPECT_DEPTH_BIT,0,1,0,1};
        vk::p_vkCmdClearDepthStencilImage(command,zimage->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&zrange);zimage->rendered=true;
        PipelineKey key{};key.vs=&vertex;key.fs=&fragment;key.topology=4;key.polygon.mode=2;key.polygon.offset_enables=test.bias?4:0;
        key.color_count=1;key.color_formats[0]=image->format;key.depth_format=zimage->format;key.mask.mask[0]=15;
        key.depth.depth_test=1;key.depth.depth_write=0;key.depth.depth_func=test.compare;
        replay::g_state.depth=key.depth;replay::g_state.polygon=key.polygon;
        const std::vector<const ShaderInfo*> shaders{&vertex,&fragment};const auto& layout=program_layout(shaders);
        const auto pipeline=graphics_pipeline(key,layout);check(pipeline!=VK_NULL_HANDLE);
        pass_begin(command,targets);vk::p_vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
        VkViewport viewport{0,0,4,4,0,1};VkRect2D scissor{{0,0},{4,4}};
        vk::p_vkCmdSetViewport(command,0,1,&viewport);vk::p_vkCmdSetScissor(command,0,1,&scissor);
        const float blend[4]={};vk::p_vkCmdSetBlendConstants(command,blend);
        replay::raster_dynamic(command,replay::g_state,equal_slack_pass(replay::g_state.depth));
        vk::p_vkCmdDraw(command,3,1,0,0);pass_mark_written(1);draw_end_rendering(command);
        const auto pixels=upload_alloc(64,16);std::memset(pixels.ptr,0xcd,64);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{};copy.bufferOffset=pixels.offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={4,4,1};
        vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,pixels.buffer,1,&copy);
        VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
        barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=pixels.buffer;barrier.offset=pixels.offset;barrier.size=64;
        vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);unsigned red=0;bool valid=true;
        for(unsigned index=0;index<16;++index){uint32_t value;std::memcpy(&value,pixels.ptr+index*4,4);valid&=value==0xff000000u||value==0xff0000ffu;red+=value==0xff0000ffu;}
        const bool pass=valid&&red==test.expected;all&=pass;
        std::cout<<"native depth case="<<test.name<<" pixels="<<red<<" expected="<<test.expected<<" "<<(pass?"PASS":"FAIL")<<"\n";
    }
    replay::g_state={};api.x[0]=command_key;call("nvnCommandBufferFinalize");api.x[0]=pool_key;call("nvnMemoryPoolFinalize");destroy(colour_key);destroy(depth_key);
    check(all);
}
