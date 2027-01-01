// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include "native_program_stages.h"
#include "native_point_test_shaders.h"
#include "platform.h"
#include <filesystem>
#include <fstream>
#include <cstring>
#include <iterator>
#include <iostream>
#include <cstdlib>
namespace native_null_probe {
inline std::vector<uint32_t> fragment(unsigned kind){
 std::vector<uint32_t> w{0x07230203,0x00010000,0,32,0};
 auto op=[&](unsigned code,std::initializer_list<uint32_t> args){w.push_back(uint32_t((args.size()+1)<<16)|code);w.insert(w.end(),args);};
 auto text=[](const char* value){std::vector<uint32_t> out((std::strlen(value)+4)/4);std::memcpy(out.data(),value,std::strlen(value));return out;};
 auto string_op=[&](unsigned code,std::initializer_list<uint32_t> prefix,const char* value,std::initializer_list<uint32_t> suffix){const auto data=text(value);w.push_back(uint32_t((prefix.size()+data.size()+suffix.size()+1)<<16)|code);w.insert(w.end(),prefix);w.insert(w.end(),data.begin(),data.end());w.insert(w.end(),suffix);};
 const bool cube=kind==1,shadow=kind==2;
 op(17,{1});op(14,{0,1});string_op(15,{4,15},"main",{11});op(16,{15,7});string_op(5,{9},"fp_t_cb2_8",{});
 op(71,{9,34,2});op(71,{9,33,128});op(71,{11,30,0});
 op(19,{1});op(33,{2,1});op(22,{3,32});op(23,{4,3,4});op(23,{5,3,cube?3u:2u});
 op(25,{6,3,cube?3u:1u,shadow?1u:0u,0,0,1,0});op(27,{7,6});op(32,{8,0,7});op(59,{8,9,0});op(32,{10,3,4});op(59,{10,11,3});
 op(43,{3,12,0});op(43,{3,13,0x3f800000});
 if(cube)op(44,{5,14,12,12,13});else op(44,{5,14,12,12});
 op(54,{1,15,0,2});op(248,{16});op(61,{7,17,9});
 if(shadow){op(90,{3,18,17,14,13,2,12});op(80,{4,19,18,18,18,13});op(62,{11,19});}
 else{op(88,{4,18,17,14,2,12});op(62,{11,18});}
 op(253,{});op(56,{});return w;
}
}
template<class Check> void native_null_sampler_probe(uint64_t device,Check check){
 using namespace nx;using namespace nx::nvn;
 auto alloc=[](uint64_t bytes){auto p=kernel_alloc(bytes,4096);vm_set(p,bytes,kMemHeap,3);return p;};
 static ShaderInfo vertex;vertex.hash="authored-null-sampler-vertex";vertex.spirv.assign(std::begin(native_point_vertex),std::end(native_point_vertex));check(reflect_spirv(vertex.spirv.data(),vertex.spirv.size(),vertex.refl));vertex.stage=vertex.refl.stage;
 const auto program=alloc(256),target_key=alloc(256),image2d_key=alloc(256),cube_key=alloc(256),descriptors=alloc(256);
 const auto directory=std::filesystem::u8path(plat::data_root())/"spirv";std::filesystem::create_directories(directory);
 const ShaderInfo* fragments[3]{};
 for(unsigned kind=0;kind<3;++kind){
  const auto code=alloc(256),control=alloc(0x880);std::memset(reinterpret_cast<void*>(code),0,256);std::memset(reinterpret_cast<void*>(control),0,0x880);
  st<uint32_t>(code,0x12345678);st<uint32_t>(code+4,0x4e554c00+kind);st<uint32_t>(control,kShaderControlMagic);st<uint32_t>(control+0x704,256);st<uint32_t>(control+0x708,0x30);st<uint32_t>(control+0x6f8,0x80);
  const auto hash=shader_hash(reinterpret_cast<const uint8_t*>(code),256);const auto words=native_null_probe::fragment(kind);
  {std::ofstream f(directory/(hash+".spv"),std::ios::binary);f.write(reinterpret_cast<const char*>(words.data()),std::streamsize(words.size()*4));}
  {std::ofstream f(directory/(hash+".profile"));f<<"NVN_NATIVE_PROFILE_V7 normalized-sampled-float-arrays viewport1 triangles float-attributes\n";}
  fragments[kind]=shader_for(code,control);check(fragments[kind]!=nullptr);check(fragments[kind]->refl.bindings.size()==1&&fragments[kind]->refl.bindings[0].nvn.index==0);
 }
 auto& target=make<Texture>(target_key);target.target=1;target.width=target.height=8;target.depth=target.levels=1;target.format=0x25;
 auto& image2d=make<Texture>(image2d_key);image2d.target=1;image2d.width=image2d.height=4;image2d.depth=image2d.levels=1;image2d.format=0x25;
 auto& cube=make<Texture>(cube_key);cube.target=8;cube.width=cube.height=4;cube.depth=cube.levels=1;cube.format=0x25;
 auto& pool=make<DescriptorPool>(descriptors);pool.count=32;pool.textures[17]=image2d_key;pool.textures[18]=cube_key;pool.samplers[0]=SamplerInfo{};
 CPU api{};api.x[0]=program;api.x[1]=device;const auto initialize=hle_lookup("nvnProgramInitialize");check(initialize!=nullptr);initialize(api);check(api.x[0]==1);
 Targets targets{};targets.color_count=1;targets.colors[0]=target_key;
 for(unsigned variant=0;variant<6;++variant){
  const unsigned kind=variant==1||variant==3||variant==5?1:variant==4?2:0;
  const uint64_t handle=variant==0?17:variant==1?18:variant==5?17:std::getenv("NX_NULL_PROBE_BAD_HANDLE")?31:0;
  const uint32_t expected=variant==0?0xff0000ffu:variant==1?0xff00ff00u:variant==4?0xff000000u:0;
  set_program_stages(program,{&vertex,fragments[kind]});
  std::lock_guard guard(gpu_lock());const auto command=frame_begin(false);draw_begin_submit();replay::g_state={};replay::g_state.program=program;replay::g_state.polygon.mode=2;replay::g_state.mask.mask[0]=15;replay::g_state.texture_pool=replay::g_state.sampler_pool=descriptors;replay::g_state.textures[1][0]=handle;
  for(auto key:{image2d_key,cube_key}){auto* source=image_of(key);check(source!=nullptr);transition(command,*source,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkClearColorValue clear{};clear.float32[key==image2d_key?0:1]=clear.float32[3]=1;VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,source->layers};vk::p_vkCmdClearColorImage(command,source->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&clear,1,&range);source->rendered=true;}
  auto* image=image_of(target_key);check(image!=nullptr);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkClearColorValue blue{};blue.float32[2]=blue.float32[3]=1;VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&blue,1,&range);image->rendered=true;
  Cmd draw{Cmd::DrawArrays};draw.i[1]=draw.i[3]=1;check(draw_call(command,targets,0,false,draw));draw_end_rendering(command);
  const auto output=upload_alloc(256,16);transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy copy{};copy.bufferOffset=output.offset;copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};copy.imageExtent={8,8,1};vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,output.buffer,1,&copy);
  VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=output.buffer;barrier.offset=output.offset;barrier.size=256;vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
  unsigned matches=0;bool other=true;for(unsigned pixel=0;pixel<64;++pixel){uint32_t value;std::memcpy(&value,output.ptr+pixel*4,4);matches+=value==expected;other&=value==expected||value==0xffff0000u;}
  std::cout<<"native null sampler variant="<<variant<<" kind="<<kind<<" handle="<<handle<<" expected-pixels=1 actual="<<matches<<' '<<(matches==1&&other?"PASS":"FAIL")<<'\n';check(matches==1&&other);
 }
 replay::g_state={};destroy(program);destroy(target_key);destroy(image2d_key);destroy(cube_key);api.x[0]=descriptors;const auto finalize=hle_lookup("nvnTexturePoolFinalize");check(finalize!=nullptr);finalize(api);
}
