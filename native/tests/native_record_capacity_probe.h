// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn.h"
#include "native_perf.h"
#include "native_cpu_cycles.h"
#include <array>
#include <iostream>
#include <stdexcept>

inline int native_record_capacity_bench() {
    using namespace nx;
    using namespace nx::nvn;
    unsigned checks=0;
    auto check=[&](bool value){++checks;if(!value)throw std::runtime_error("record capacity assertion "+std::to_string(checks));};
    memory_init();
    auto alloc=[](uint64_t bytes){const auto p=kernel_alloc(bytes,4096);vm_set(p,bytes,kMemHeap,3);return p;};
    const auto device=alloc(7008);check(initialize_native_device(device,0));
    const auto cb=alloc(256),pool_key=alloc(128);
    constexpr uint64_t bytes=2*1024*1024;
    const auto memory=alloc(bytes),control=alloc(bytes);
    auto& pool=make<MemoryPool>(pool_key);pool.memory=memory;pool.size=bytes;pool.gpu=gpu_alloc(bytes);
    CPU c{};
    auto api=[&](const char* name){const auto fn=hle_lookup(name);check(fn!=nullptr);fn(c);};
    c.x[0]=cb;c.x[1]=device;api("nvnCommandBufferInitialize");check(c.x[0]==1);
    uint64_t offset=0,checksum=0,records=0,wall=0,cycles=0,cycle_samples=0;
    for(unsigned count:{16u,64u,512u})for(unsigned list_index=0;list_index<64;++list_index){
        const uint64_t capacity=uint64_t(count+1)*16;
        c.x[0]=cb;c.x[1]=pool_key;c.x[2]=offset;c.x[3]=capacity;api("nvnCommandBufferAddCommandMemory");
        c.x[0]=cb;c.x[1]=control+offset;c.x[2]=uint64_t(count+1)*4;api("nvnCommandBufferAddControlMemory");
        c.x[0]=cb;api("nvnCommandBufferBeginRecording");
        uint64_t before=0,after=0;const auto valid=read_thread_cycles(before);
        const auto start=perf::now();
        for(unsigned i=0;i<count;++i){
            Cmd command{i%8?Cmd::SetViewport:Cmd::UpdateUniformBuffer};
            command.a[0]=pool.gpu;command.a[1]=i;command.i[0]=list_index;command.i[1]=count;
            std::array<uint32_t,4> payload{i,list_index,count,0xfeedbeef};
            record(cb,command,i%8?nullptr:payload.data(),i%8?0:sizeof(payload));
            payload.fill(0); // The recorded blob must own the bytes.
        }
        wall+=perf::now()-start;
        if(read_thread_cycles(after)&&valid&&after>=before){cycles+=after-before;++cycle_samples;}
        c.x[0]=cb;api("nvnCommandBufferEndRecording");const auto handle=c.x[0];check(handle!=0);
        const auto list=command_list(handle);check(list&&list->cmds.size()==count&&list->blobs.size()==count/8);
        for(unsigned i=0;i<count;++i){
            const auto& command=list->cmds[i];
            check(command.op==(i%8?Cmd::SetViewport:Cmd::UpdateUniformBuffer)&&command.a[0]==pool.gpu&&command.a[1]==i&&command.i[0]==int32_t(list_index)&&command.i[1]==int32_t(count));
            if(!(i%8)){
                const auto& blob=list->blobs.at(command.blob);std::array<uint32_t,4> payload{};
                check(blob.size()==sizeof(payload));std::memcpy(payload.data(),blob.data(),blob.size());
                check(payload==std::array<uint32_t,4>{i,list_index,count,0xfeedbeef});
            }
            checksum+=command.a[1]+uint64_t(command.i[0])*17+uint64_t(command.i[1])*31;
        }
        c.x[0]=cb;api("nvnCommandBufferGetCommandMemoryUsed");check(c.x[0]==capacity);
        c.x[0]=cb;api("nvnCommandBufferGetControlMemoryUsed");check(c.x[0]==uint64_t(count+1)*4);
        records+=count;offset+=capacity;
    }
    check(offset<=bytes&&records==37888&&cycle_samples==192);
    c.x[0]=cb;api("nvnCommandBufferFinalize");c.x[0]=pool_key;api("nvnMemoryPoolFinalize");
    std::cout<<"native record capacity checks="<<checks<<" records="<<records<<" checksum="<<checksum
             <<" wall_ns="<<wall<<" cycles="<<cycles<<" cycle_samples="<<cycle_samples<<" PASS\n";
    return 0;
}
