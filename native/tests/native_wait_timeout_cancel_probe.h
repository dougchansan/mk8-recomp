// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "kernel_state.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

inline int native_wait_timeout_cancel_probe() {
    using namespace nx;
    using namespace nx::kstate;
    unsigned checks=0;
    auto require=[&](bool value) {
        ++checks;
        if(!value)throw std::runtime_error("timed cancellation assertion "+std::to_string(checks));
    };
    memory_init();
    const auto prior=t_self;
    auto caller=std::make_shared<KThread>();caller->self=caller;caller->handle=handle_add(caller);t_self=caller.get();
    struct Restore {
        KThread* prior;uint32_t handle;
        ~Restore(){t_self=prior;handle_close(handle);}
    } restore{prior,caller->handle};
    for(unsigned mode=0;mode<4;++mode) {
        const bool cancel=mode&1,signal=mode&2;
        auto thread=std::make_shared<KThread>();thread->self=thread;thread->handle=handle_add(thread);
        auto event=std::make_shared<KEvent>();event->state=std::make_shared<EventState>();
        const auto event_handle=handle_add(event);
        const auto handles=kernel_alloc(4,16);
        vm_set(handles,4,kMemHeap,3);st<uint32_t>(handles,event_handle);
        std::atomic<uint32_t> result{0xffffffffu},index{0xffffffffu};
        std::thread waiter([&] {
            t_self=thread.get();CPU c{};c.x[1]=handles;c.x[2]=1;c.x[3]=10'000'000;
            svc(c,0x18,0);result=uint32_t(c.x[0]);index=uint32_t(c.x[1]);t_self=nullptr;
        });
        bool entered=false;
        std::unique_lock<std::recursive_mutex> held(g_k,std::defer_lock);
        const auto admission_deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
        while(std::chrono::steady_clock::now()<admission_deadline) {
            held.lock();
            entered=std::find(g_sync_waiters.begin(),g_sync_waiters.end(),thread.get())!=g_sync_waiters.end();
            if(entered)break;
            held.unlock();std::this_thread::yield();
        }
        if(!entered) {
            if(held.owns_lock())held.unlock();
            waiter.join();handle_close(event_handle);handle_close(thread->handle);require(entered);
        }
        // Hold the actual kernel lock past the host deadline. The pending
        // synchronization call cannot leave before the real SVCs below run.
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
        uint32_t signaled=0,cancelled=0;
        if(signal){CPU c{};c.x[0]=event_handle;svc(c,0x11,0);signaled=uint32_t(c.x[0]);}
        if(cancel){CPU c{};c.x[0]=thread->handle;svc(c,0x19,0);cancelled=uint32_t(c.x[0]);}
        held.unlock();waiter.join();
        const auto expected=signal?0u:cancel?0xec01u:0xea01u;
        std::cout<<"timed cancellation mode="<<mode<<" entered="<<entered<<" signal_result="<<signaled
                 <<" cancel_result="<<cancelled<<" returned="<<result.load()<<" pending="<<thread->cancel<<"\n";
        require(signaled==0&&cancelled==0);
        require(result.load()==expected);
        if(signal)require(index.load()==0);
        require(thread->cancel==(signal&&cancel));
        if(signal&&cancel) {
            t_self=thread.get();CPU c{};c.x[3]=1'000'000;svc(c,0x18,0);t_self=caller.get();
            require(c.x[0]==0xec01&&!thread->cancel);
        }
        handle_close(event_handle);handle_close(thread->handle);
    }
    std::cout<<"native timed cancellation modes=4 checks="<<checks
             <<" timeout/cancel/ready/ready-with-sticky-cancel PASS\n";
    return 0;
}
