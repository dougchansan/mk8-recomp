// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include "nvn/native_guest_span.h"
#include "nvn/sdk53_texture_wire.h"
template<class Check> void native_buffer_texture_probe(uint64_t device,Check check){
 using namespace nx;using namespace nx::nvn;
 auto alloc=[](uint64_t size){const auto address=kernel_alloc(size,4096);vm_set(address,size,kMemHeap,3);return address;};
 for(unsigned variant=0;variant<4;++variant){const uint32_t format=variant==1?0xdu:variant==2?0x25u:1u,bytes=variant==1?2u:variant==2?4u:1u;const bool partial=variant==3,gpu_source=variant==2;
  const auto texture_key=alloc(256),pool_key=alloc(256),data=alloc(4096),control=alloc(4096),command_key=alloc(256),region=alloc(24),zero=alloc(64),descriptor=alloc(0xb0);
  auto& texture=make<Texture>(texture_key);texture.target=1;texture.width=texture.height=4;texture.depth=texture.levels=1;texture.format=format;
  auto& pool=make<MemoryPool>(pool_key);pool.memory=data;pool.size=4096;pool.gpu=gpu_alloc(4096);pool_register(&pool);texture.pool=pool_key;texture.offset=2048;texture.gpu=pool.gpu+2048;
  Sdk53TextureWire wire;wire.device=device;wire.gpu=texture.gpu;wire.pool=texture.pool;wire.offset=texture.offset;wire.aspect=format_aspect(texture.format);wire.fields={texture.flags,texture.target,texture.width,texture.height,texture.depth,texture.levels,texture.format,texture.samples,texture.swizzle[0],texture.swizzle[1],texture.swizzle[2],texture.swizzle[3],texture.depth_stencil_mode};const auto wire_bytes=sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(descriptor),wire_bytes.data(),wire_bytes.size());
  const auto source=pool.gpu+256;const auto width=partial?2u:4u,height=partial?2u:4u,source_bytes=width*height*bytes;
  for(unsigned n=0;n<6;++n)st<int32_t>(region+4*n,n<3?0:n==5?1:4);CPU call{};auto api=[&](const char* name){auto fn=hle_lookup(name);check(fn!=nullptr);fn(call);};
  std::memset(reinterpret_cast<void*>(zero),0,64);call.x[0]=texture_key;call.x[1]=0;call.x[2]=region;call.x[3]=zero;api("nvnTextureWriteTexels");
  if(partial){st<int32_t>(region,1);st<int32_t>(region+4,1);st<int32_t>(region+12,2);st<int32_t>(region+16,2);}
  call.x[0]=command_key;call.x[1]=device;api("nvnCommandBufferInitialize");check(call.x[0]==1);call.x[0]=command_key;call.x[1]=pool_key;call.x[2]=0;call.x[3]=4096;api("nvnCommandBufferAddCommandMemory");call.x[0]=command_key;call.x[1]=control;call.x[2]=4096;api("nvnCommandBufferAddControlMemory");call.x[0]=command_key;api("nvnCommandBufferBeginRecording");
  auto copy=[&](uint64_t address,uint32_t flags){call.x[0]=command_key;call.x[1]=address;call.x[2]=descriptor;call.x[3]=0;call.x[4]=region;call.x[5]=flags;api("nvnCommandBufferCopyBufferToTexture");};
  for(unsigned bad=0;bad<3;++bad){bool rejected=false;try{if(bad==0)copy(source,1);else if(bad==1)copy(pool.gpu+4094,0);else{st<int32_t>(region+12,5);copy(source,0);}}catch(const std::invalid_argument&){rejected=true;}check(rejected);st<int32_t>(region+12,int32_t(width));}
  std::memset(reinterpret_cast<void*>(data+256),0x11,source_bytes);copy(source,0);call.x[0]=command_key;api("nvnCommandBufferEndRecording");auto list=command_list(call.x[0]);check(list&&list->cmds.size()==1&&list->cmds[0].op==Cmd::CopyBufferToTexture&&list->cmds[0].a[1]==texture_key);
  // These bytes change after recording: the command must read submission-time contents.
  std::vector<uint8_t> expected(source_bytes);for(unsigned n=0;n<source_bytes;++n)expected[n]=uint8_t(0x40+n);std::memcpy(reinterpret_cast<void*>(data+256),expected.data(),expected.size());
  {std::lock_guard lock(gpu_lock());auto command=frame_begin(false);clears_begin_submit();nx::nvn::replay::written_reset();nx::nvn::replay::dedup_reset();
   if(gpu_source){auto written=nx::nvn::replay::written_bind(command,reinterpret_cast<const uint8_t*>(data+256),source_bytes,source_bytes);vk::p_vkCmdFillBuffer(command,written.buffer,written.offset,source_bytes,0x5a5a5a5au);std::fill(expected.begin(),expected.end(),0x5a);}
   Targets targets{};replay_list(command,targets,*list,0);auto* image=image_of(texture_key);check(image&&image->uploaded&&image->rendered);auto readback=upload_alloc(16*bytes,16);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy read{};read.bufferOffset=readback.offset;read.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};read.imageExtent={4,4,1};vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&read);
   VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=16*bytes;vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
   bool exact=true;for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x)for(unsigned channel=0;channel<bytes;++channel){const bool inside=!partial||(x>=1&&x<3&&y>=1&&y<3);const auto value=inside?expected[((y-(partial?1:0))*width+(x-(partial?1:0)))*bytes+channel]:0;exact&=readback.ptr[(y*4+x)*bytes+channel]==value;}check(exact);nx::nvn::replay::written_reset();nx::nvn::replay::dedup_reset();
  }
  call.x[0]=command_key;api("nvnCommandBufferFinalize");call.x[0]=pool_key;api("nvnMemoryPoolFinalize");destroy(texture_key);
 }
}
