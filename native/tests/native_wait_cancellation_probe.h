// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "kernel_state.h"
#include <thread>
#include <chrono>
#include <atomic>
#include <algorithm>
template<class Check> void native_wait_cancellation_probe(Check check){
 using namespace nx;using namespace nx::kstate;
 const auto prior=t_self;auto current=std::make_shared<KThread>();current->self=current;current->handle=handle_add(current);t_self=current.get();struct Restore{KThread* old;uint32_t handle;~Restore(){t_self=old;handle_close(handle);}}restore{prior,current->handle};
 auto cancel=[&](uint32_t handle){CPU call{};call.x[0]=handle;svc(call,0x19,0);return uint32_t(call.x[0]);};
 auto wait=[&](uint64_t handles,int count,int64_t timeout){CPU call{};call.x[1]=handles;call.x[2]=uint32_t(count);call.x[3]=uint64_t(timeout);svc(call,0x18,0);return std::pair{uint32_t(call.x[0]),uint32_t(call.x[1])};};
 // Cancel delivered before entry must survive until a blocking wait consumes it.
 check(cancel(current->handle)==0);check(current->cancel);check(wait(0,0,1'000'000).first==0xec01);check(!current->cancel);check(wait(0,0,0).first==0xea01);
 // Ready-object and zero-timeout fast paths preserve pending cancellation.
 auto event=std::make_shared<KEvent>();event->state=std::make_shared<EventState>();event->state->signaled=true;const auto event_handle=handle_add(event);const auto handles=kernel_alloc(4,16);vm_set(handles,4,kMemHeap,3);st<uint32_t>(handles,event_handle);
 check(cancel(current->handle)==0);const auto ready=wait(handles,1,1'000'000);check(ready.first==0&&ready.second==0);check(current->cancel);event->state->signaled=false;check(wait(handles,1,0).first==0xea01);check(current->cancel);check(wait(handles,1,1'000'000).first==0xec01);check(!current->cancel);handle_close(event_handle);
 check(cancel(current->handle)==0);check(cancel(current->handle)==0);check(wait(0,0,1'000'000).first==0xec01);check(wait(0,0,0).first==0xea01);
 // An already-blocked host thread is also cancelled through the actual SVC path.
 auto blocked=std::make_shared<KThread>();blocked->self=blocked;blocked->handle=handle_add(blocked);std::atomic<uint32_t> returned{0xffffffffu};
 std::thread worker([&]{t_self=blocked.get();CPU call{};call.x[1]=0;call.x[2]=0;call.x[3]=1'000'000'000;svc(call,0x18,0);returned.store(uint32_t(call.x[0]));t_self=nullptr;});
 bool entered=false;const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(1);
 while(std::chrono::steady_clock::now()<deadline){{std::lock_guard lock(g_k);entered=std::find(g_sync_waiters.begin(),g_sync_waiters.end(),blocked.get())!=g_sync_waiters.end();}if(entered)break;std::this_thread::yield();}
 const auto cancel_result=cancel(blocked->handle);worker.join();check(entered);check(cancel_result==0);check(returned.load()==0xec01);check(!blocked->cancel);handle_close(blocked->handle);
 check(cancel(0)==0xe401);const auto process_handle=handle_add(current_process());check(cancel(process_handle)==0xe401);handle_close(process_handle);
}
