// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/native_counters.h"
#include "native_conditional_probe.h"
#include "nvn/native_device.h"
#include <iostream>
namespace nx::nvn {void gpu_submit(const std::vector<std::shared_ptr<CmdList>>&,std::shared_ptr<const DeferredValues>);}

inline int native_counter_sync_probe() {
    using namespace nx;using namespace nx::nvn;
    if(_putenv_s("NX_PIPELINED","0"))throw std::runtime_error("sync counter fixture setup failed");
    unsigned checks=0;auto check=[&](bool value){++checks;if(!value)throw std::runtime_error("sync counter assertion "+std::to_string(checks));};
    check(find_symbol("nnMain")==0);memory_init();
    auto alloc=[](uint64_t size){auto p=kernel_alloc(size,4096);vm_set(p,size,kMemHeap,3);return p;};
    const auto device=alloc(7008);check(initialize_native_device(device,0));
    const auto memory=alloc(4096),pool_key=alloc(256),command_key=alloc(256),control=alloc(4096);
    auto& pool=make<MemoryPool>(pool_key);pool.memory=memory;pool.size=4096;pool.gpu=gpu_alloc(4096);pool_register(&pool);
    std::memset(reinterpret_cast<void*>(memory),0xcd,4096);
    CPU api{};auto call=[&](const char* name){auto fn=hle_lookup(name);check(fn!=nullptr);fn(api);};
    api.x[0]=command_key;api.x[1]=device;call("nvnCommandBufferInitialize");check(api.x[0]==1);
    api.x[0]=command_key;api.x[1]=pool_key;api.x[2]=0;api.x[3]=4096;call("nvnCommandBufferAddCommandMemory");
    api.x[0]=command_key;api.x[1]=control;api.x[2]=4096;call("nvnCommandBufferAddControlMemory");
    api.x[0]=command_key;call("nvnCommandBufferBeginRecording");
    auto report=[&](uint32_t type,uint32_t offset){api.x[0]=command_key;api.x[1]=type;api.x[2]=pool.gpu+offset;call("nvnCommandBufferReportCounter");};
    report(16,0);api.x[0]=command_key;api.x[1]=1;call("nvnCommandBufferResetCounter");report(1,16);report(0,32);
    api.x[0]=command_key;call("nvnCommandBufferEndRecording");auto list=command_list(api.x[0]);check(list&&list->cmds.size()==4);
    gpu_submit({list},nullptr); // The game's real synchronous entry point, rather than frame_begin().
    check(ld<uint64_t>(memory)==0&&ld<uint64_t>(memory+16)==0&&ld<uint64_t>(memory+32)==0);
    check(ld<uint64_t>(memory+8)>0&&ld<uint64_t>(memory+40)>=ld<uint64_t>(memory+8));
    const auto first=ld<uint64_t>(memory+40);gpu_submit({list},nullptr);check(ld<uint64_t>(memory+40)>first);
    api.x[0]=command_key;call("nvnCommandBufferFinalize");api.x[0]=pool_key;call("nvnMemoryPoolFinalize");
    native_conditional_probe(device,check,true);
    finalize_native_device(device);check(!native_device_alive(device));
    std::cout<<"native counter sync checks="<<checks<<" guest_modules=0 PASS\n";return 0;
}
