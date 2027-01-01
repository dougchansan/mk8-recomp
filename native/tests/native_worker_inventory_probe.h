// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "kernel.h"
#include "native_call_phase.h"
#include <array>
#include <cstring>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace authored_worker_inventory {
inline uint64_t leaf_target{};
inline unsigned calls{}, leaves{};
inline void leaf(nx::CPU& cpu) { ++leaves; cpu.x[2] = 0xabcd; }
inline void first(nx::CPU& cpu) {
    ++calls;
    nx::call(cpu, leaf_target); // Same LR, different target: retain owning root.
    cpu.x[0] ^= 0x55;
}
inline void second(nx::CPU& cpu) {
    ++calls; cpu.x[0] ^= 0xaa; cpu.x[2] = 0xdcba;
    throw std::runtime_error("authored wildcard throw");
}
inline int run(bool filtered = false, bool invalid_context = false) {
    using namespace nx::call_phase;
    unsigned checks = 0;
    auto check = [&](bool ok) { ++checks; if (!ok) throw std::runtime_error("worker inventory assertion " + std::to_string(checks)); };
    Sites sites;
    check(parse("100:*", sites) && sites.count == 1 && sites.values[0].any_target);
    check(matches(sites.values[0], 0x100, 0x200) && matches(sites.values[0], 0x100, 0x400));
    check(!matches(sites.values[0], 0x200, 0x400));
    for (const auto text : {"100:0", "100:*x", "100:**", "100: *", "100:* ", "100:*,", "100:200,300:*", "100:*,100:200"}) {
        check(!parse(text, sites));
        check(sites.count == 1 && sites.values[0].any_target);
    }
    if (filtered) {
        ContextFilter context;
        check(parse_context("21","8","111,222",context) && context.reg==21 && context.offset==8 && context.count==2);
        check(context.contains(0x111) && context.contains(0x222) && !context.contains(0x333));
        for (const auto reg : {"","32","-1"}) {
            check(!parse_context(reg,"8","111",context));
            check(context.reg==21 && context.count==2);
        }
        for (const auto offset : {"1","10000","fffffffffffffffff"}) {
            check(!parse_context("21",offset,"111",context));
            check(context.offset==8 && context.count==2);
        }
        for (const auto values : {"","111,",",111","111,111","xyz","1,2,3,4,5,6,7,8,9"}) {
            check(!parse_context("21","8",values,context));
            check(context.count==2 && context.values[0]==0x111);
        }
        check(parse_context("31","fff8","0,1,2,3,4,5,6,7",context) && context.count==8 && context.contains(0));
    }
    nx::memory_init();nx::create_main_thread(0x4000);
    auto& cpu = nx::current_cpu();
    const auto objects = nx::kernel_alloc(48,16);nx::vm_set(objects,48,nx::kMemHeap,3);
    for (unsigned i=0;i<3;++i)nx::st<uint64_t>(objects+i*16,0x123400+i*16);
    const auto one = nx::hle_address_or("authoredInventoryFirst",first);
    const auto two = nx::hle_address_or("authoredInventorySecond",second);
    leaf_target = nx::hle_address_or("authoredInventoryTail",leaf);
    _putenv_s("NX_CPU_PHASE_PROFILE","1");_putenv_s("NX_CPU_PHASE_SITES","100:*");
    _putenv_s("NX_CPU_PHASE_START","0");_putenv_s("NX_CPU_PHASE_STOP","0");
    _putenv_s("NX_CPU_PHASE_EVERY","1");_putenv_s("NX_CPU_PHASE_LIMIT","5");
    _putenv_s("NX_CPU_PHASE_CALLBACK_CALLER","100");
    uint64_t context_arg=0;
    if (filtered) {
        context_arg=nx::kernel_alloc(16,16);nx::vm_set(context_arg,16,nx::kMemHeap,3);
        nx::st<uint64_t>(context_arg+8,0x333);
    }
    const auto context_base=context_arg;
    _putenv_s("NX_CPU_PHASE_ROOT_REGISTER",filtered?"21":"");
    _putenv_s("NX_CPU_PHASE_ROOT_OFFSET",filtered&&!invalid_context?"8":"");
    _putenv_s("NX_CPU_PHASE_ROOT_VALUES",filtered?"111,222":"");
    if(filtered)_putenv_s("NX_CPU_PHASE_LIMIT","6");
    std::array<uint8_t,sizeof(nx::CPU)> input{};std::memcpy(input.data(),&cpu,sizeof cpu);
    auto invoke = [&](nx::CPU& context,uint64_t target,uint64_t object) {
        std::memcpy(&context,input.data(),sizeof context);context.x[0]=object;context.x[1]=0x1122;context.x[30]=0x100;
        if(filtered)context.x[21]=context_arg;
        nx::call(context,target);
    };
    nx::g_frame=0;
    unsigned extra=0;
    if(filtered){
        invoke(cpu,one,objects);check(calls==1&&leaves==1); // Filter mismatch, including nested leaf.
        context_arg=1;invoke(cpu,one,objects);check(calls==2&&leaves==2); // Unreadable context.
        context_arg=0x10;invoke(cpu,one,objects);check(calls==3&&leaves==3); // Aligned unmapped context.
        context_arg=UINT64_MAX-7;invoke(cpu,one,objects);check(calls==4&&leaves==4); // Address overflow.
        context_arg=context_base;nx::st<uint64_t>(context_base+8,0x111);extra=4;
    }
    invoke(cpu,one,objects);check(calls==1+extra&&leaves==1+extra);
    nx::CPU expected;std::memcpy(&expected,input.data(),sizeof expected);
    expected.x[0]=objects^0x55;expected.x[1]=0x1122;expected.x[2]=0xabcd;expected.x[30]=0x100;
    if(filtered)expected.x[21]=context_base;
    check(!std::memcmp(&cpu,&expected,sizeof cpu));
    invoke(cpu,one,objects);check(calls==2+extra&&leaves==2+extra); // Dedup never skips work.
    if(filtered){
        nx::st<uint64_t>(context_base+8,0x222);invoke(cpu,one,objects);++extra;
        check(calls==2+extra&&leaves==2+extra); // Same object/frame, distinct context.
    }
    bool threw=false;
    try { invoke(cpu,two,objects); } catch (const std::runtime_error& error) { threw=std::string(error.what())=="authored wildcard throw"; }
    check(threw&&calls==3+extra&&leaves==2+extra&&cpu.x[0]==(objects^0xaa)&&cpu.x[2]==0xdcba);
    invoke(cpu,one,objects+16);check(calls==4+extra&&leaves==3+extra);
    invoke(cpu,one,1);check(calls==5+extra&&leaves==4+extra); // Invalid observation object is never dereferenced.
    std::exception_ptr worker_error;
    bool worker_output=false;
    std::thread worker([&] {
        try { nx::CPU local;invoke(local,one,objects);worker_output=!std::memcmp(&local,&expected,sizeof local); }
        catch (...) { worker_error=std::current_exception(); }
    });
    worker.join();if(worker_error)std::rethrow_exception(worker_error);
    check(worker_output&&calls==6+extra&&leaves==5+extra);
    invoke(cpu,one,objects+32);check(calls==7+extra&&leaves==6+extra); // Global cap preserves original call.
    nx::g_frame=1;invoke(cpu,one,objects);check(calls==8+extra&&leaves==7+extra); // Outside window.
    std::cout<<"native worker inventory checks="<<checks<<" original_calls="<<calls<<" leaves="<<leaves
             <<" expected_roots="<<(invalid_context?0:filtered?6:5)<<" PASS\n";
    return 0;
}
} // namespace authored_worker_inventory
