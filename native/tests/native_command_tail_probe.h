// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include <cstdlib>
#include <cstring>
template<class Check> void native_command_tail_probe(uint64_t device,Check check){
 using namespace nx;using namespace nx::nvn;
 auto alloc=[](uint64_t bytes){const auto p=kernel_alloc(bytes,4096);vm_set(p,bytes,kMemHeap,3);return p;};
 const auto memory=alloc(65536),pool_key=alloc(256),command=alloc(256),control=alloc(4096);
 auto& pool=make<MemoryPool>(pool_key);pool.memory=memory;pool.size=65536;pool.gpu=gpu_alloc(pool.size);pool_register(&pool);
 CPU c{};auto call=[&](const char* name){const auto fn=hle_lookup(name);check(fn!=nullptr);fn(c);};
 c.x[0]=command;c.x[1]=device;call("nvnCommandBufferInitialize");check(c.x[0]==1);
 c.x[0]=command;c.x[1]=control;c.x[2]=4096;call("nvnCommandBufferAddControlMemory");
 // The original wrapper rounds its available112 bytes up to512. The physical
 // pool tail in the observed call is272 bytes. Only that backed tail is usable.
 const auto* bad=std::getenv("NX_ARENA_TAIL_BAD");
 c.x[0]=command;c.x[1]=pool_key;c.x[2]=bad&&std::strcmp(bad,"end")==0?65536:bad&&std::strcmp(bad,"exhaust")==0?65520:0xfef0;
 c.x[3]=bad&&std::strcmp(bad,"large")==0?513:512;call("nvnCommandBufferAddCommandMemory");
 const uint64_t capacity=bad&&std::strcmp(bad,"exhaust")==0?16:272;
 c.x[0]=command;call("nvnCommandBufferGetCommandMemorySize");check(c.x[0]==capacity);
 c.x[0]=command;call("nvnCommandBufferBeginRecording");
 for(unsigned index=0;index<4;++index){c.x[0]=command;c.x[1]=0;c.v[0].f32[0]=0;c.v[1].f32[0]=0;c.v[2].f32[0]=4;c.v[3].f32[0]=4;call("nvnCommandBufferSetViewport");}
 c.x[0]=command;call("nvnCommandBufferEndRecording");const auto handle=c.x[0];check(handle!=0);
 const auto list=command_list(handle);check(list&&list->cmds.size()==4);
 c.x[0]=command;call("nvnCommandBufferGetCommandMemoryUsed");const auto used=c.x[0];check(used>0&&used<=capacity);
 c.x[0]=command;call("nvnCommandBufferGetCommandMemoryFree");check(c.x[0]+used==capacity);
 c.x[0]=command;call("nvnCommandBufferFinalize");
 c.x[0]=pool_key;call("nvnMemoryPoolFinalize");
}
