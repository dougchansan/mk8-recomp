// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_point_test_shaders.h"
#include "native_program_stages.h"
#include "nvn/nvn_draw_state.h"
#include <cstring>
#include <iterator>
#include <stdexcept>
namespace nx::nvn {uint64_t native_early_chunks_for_probe();}
inline void native_early_chunk_probe(uint64_t device) {
 using namespace nx;using namespace nx::nvn;
 auto require=[](bool ok){if(!ok)throw std::runtime_error("native replayed chunk assertion");};
 auto alloc=[](uint64_t bytes){const auto p=kernel_alloc(bytes,4096);vm_set(p,bytes,kMemHeap,3);return p;};
 static ShaderInfo vertex,fragment;
 vertex.hash="authored-replayed-chunk-vertex";vertex.spirv.assign(std::begin(native_point_vertex),std::end(native_point_vertex));
 fragment.hash="authored-replayed-chunk-fragment";fragment.spirv.assign(std::begin(native_point_fragment),std::end(native_point_fragment));
 for(auto* shader:{&vertex,&fragment}){require(reflect_spirv(shader->spirv.data(),shader->spirv.size(),shader->refl));shader->stage=shader->refl.stage;}
 const auto program=alloc(256),texture_key=alloc(256),memory=alloc(4096),pool_key=alloc(256),region=alloc(24),output=alloc(288);
 auto& backing=make<MemoryPool>(pool_key);backing.memory=memory;backing.size=4096;backing.gpu=gpu_alloc(4096);pool_register(&backing);
 auto& texture=make<Texture>(texture_key);texture.target=1;texture.format=0x25;texture.width=texture.height=8;texture.depth=texture.levels=texture.samples=1;
 CPU api{};auto initialize=hle_lookup("nvnProgramInitialize");require(initialize!=nullptr);api.x[0]=program;api.x[1]=device;initialize(api);require(api.x[0]==1);
 set_program_stages(program,{&vertex,&fragment});
 std::lock_guard guard(gpu_lock());replay::g_state={};replay::g_state.program=program;replay::g_state.polygon.mode=2;replay::g_state.mask.mask[0]=15;
 auto list=std::make_shared<CmdList>();Cmd targets{Cmd::SetRenderTargets};targets.n=1;targets.a[0]=texture_key;list->cmds.push_back(targets);
 Cmd clear{Cmd::ClearColor};clear.mask=15;clear.f[3]=1;list->cmds.push_back(clear);
 Cmd reset{Cmd::ResetCounter};reset.n=1;list->cmds.push_back(reset);
 Cmd draw{Cmd::DrawArrays};draw.i[1]=draw.i[3]=1;
 for(unsigned i=0;i<17;++i)list->cmds.push_back(draw);
 Cmd report{Cmd::ReportCounter};report.n=1;report.a[0]=backing.gpu;list->cmds.push_back(report);
 std::memset(reinterpret_cast<void*>(memory),0xcd,4096);
 const auto before=native_early_chunks_for_probe();gpu_submit({list},{});frame_wait_all();
 const auto chunks=native_early_chunks_for_probe()-before;
 require(chunks>0);require(ld<uint64_t>(memory)==17);require(ld<uint64_t>(memory+8)>0);
 for(unsigned i=16;i<4096;++i)require(ld<uint8_t>(memory+i)==0xcd);
 const int32_t area[]={0,0,0,8,8,1};std::memcpy(reinterpret_cast<void*>(region),area,sizeof area);
 std::memset(reinterpret_cast<void*>(output),0xa5,288);auto read=hle_lookup("nvnTextureReadTexels");require(read!=nullptr);
 api={};api.x[0]=texture_key;api.x[2]=region;api.x[3]=output+16;read(api);
 unsigned red=0;for(unsigned i=0;i<64;++i){const auto pixel=ld<uint32_t>(output+16+i*4);require(pixel==0xff000000u||pixel==0xff0000ffu);red+=pixel==0xff0000ffu;}require(red==1);
 for(unsigned i=0;i<16;++i){require(ld<uint8_t>(output+i)==0xa5);require(ld<uint8_t>(output+272+i)==0xa5);}
 replay::g_state={};destroy(texture_key);api={};api.x[0]=program;auto finalize=hle_lookup("nvnProgramFinalize");require(finalize!=nullptr);finalize(api);
 api={};api.x[0]=pool_key;auto drop=hle_lookup("nvnMemoryPoolFinalize");require(drop!=nullptr);drop(api);
 std::printf("native replayed chunks=%llu draws=17 samples=17 exact-red=1 guarded-readback PASS\n",(unsigned long long)chunks);
}
