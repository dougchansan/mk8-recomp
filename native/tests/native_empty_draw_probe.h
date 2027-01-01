// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include "native_point_test_shaders.h"
#include "native_program_stages.h"
#include <cstring>
#include <iterator>
#include <iostream>
template<class Check> void native_empty_draw_probe(uint64_t device,Check check){
 using namespace nx;using namespace nx::nvn;
 static ShaderInfo vertex,fragment;
 auto stage=[&](ShaderInfo& shader,const auto& code,const char* name){shader.hash=name;shader.spirv.assign(std::begin(code),std::end(code));check(reflect_spirv(shader.spirv.data(),shader.spirv.size(),shader.refl));shader.stage=shader.refl.stage;};
 stage(vertex,native_point_vertex,"authored-empty-draw-vertex");stage(fragment,native_point_fragment,"authored-empty-draw-fragment");
 auto alloc=[](uint64_t bytes){const auto key=kernel_alloc(bytes,4096);vm_set(key,bytes,kMemHeap,3);return key;};
 const auto program=alloc(256),texture_key=alloc(256),pool_key=alloc(256),indices=alloc(4096);
 auto& pool=make<MemoryPool>(pool_key);pool.memory=indices;pool.size=4096;pool.gpu=gpu_alloc(4096);pool_register(&pool);st<uint16_t>(indices,0);
 CPU api{};api.x[0]=program;api.x[1]=device;const auto initialize=hle_lookup("nvnProgramInitialize");check(initialize!=nullptr);initialize(api);check(api.x[0]==1);set_program_stages(program,{&vertex,&fragment});
 auto& texture=make<Texture>(texture_key);texture.target=1;texture.width=texture.height=8;texture.depth=texture.levels=1;texture.format=0x25;
 Targets targets{};targets.color_count=1;targets.colors[0]=texture_key;
 bool all=true;
 for(unsigned variant=0;variant<6;++variant){
  const bool indexed=variant==2||variant==3||variant==5;
  const int count=variant==1||variant==2?0:1,instances=variant==0||variant==3?0:1;
  std::lock_guard guard(gpu_lock());const auto command=frame_begin(false);draw_begin_submit();
  replay::g_state={};replay::g_state.program=program;replay::g_state.polygon.mode=2;replay::g_state.mask.mask[0]=15;
  auto* image=image_of(texture_key);check(image!=nullptr);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
  VkClearColorValue clear{};clear.float32[3]=1;VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
  vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&range);image->rendered=true;
  Cmd draw{indexed?Cmd::DrawElements:Cmd::DrawArrays};draw.n=0;draw.mask=1;draw.a[0]=pool.gpu;draw.i[indexed?0:1]=count;draw.i[3]=instances;
  const bool attempted=draw_call(command,targets,0,indexed,draw);draw_end_rendering(command);
  const auto output=upload_alloc(256,16);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy copy{};copy.bufferOffset=output.offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={8,8,1};
  vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,output.buffer,1,&copy);
  VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=output.buffer;barrier.offset=output.offset;barrier.size=256;
  vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
  unsigned pixels=0;for(unsigned pixel=0;pixel<64;++pixel){uint32_t value;std::memcpy(&value,output.ptr+pixel*4,4);pixels+=(value&0x00ffffffu)!=0;}
  const bool work=count&&instances;const bool pass=pixels==(work?1u:0u)&&attempted==work;all&=pass;
  std::cout<<"native empty draw indexed="<<indexed<<" count="<<count<<" instances="<<instances<<" pixels="<<pixels<<" expected="<<(work?1:0)<<" emitted="<<attempted<<' '<<(pass?"PASS":"FAIL")<<'\n';
 }
 check(all);replay::g_state={};destroy(program);destroy(texture_key);api.x[0]=pool_key;const auto finalize=hle_lookup("nvnMemoryPoolFinalize");check(finalize!=nullptr);finalize(api);
}
