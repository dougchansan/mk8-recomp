// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "kernel.h"
#include "platform.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <string>
#include <vector>
#include <thread>
#include <windows.h>
namespace authored_thread_probe {
struct State{std::atomic<bool> ready=false,stop=false;std::atomic<DWORD> tid=0;};
inline void entry(nx::CPU& c){auto* state=reinterpret_cast<State*>(c.x[0]);state->tid=GetCurrentThreadId();state->ready.store(true,std::memory_order_release);while(!state->stop.load(std::memory_order_acquire))Sleep(1);}
NX_HLE("authoredNativeThreadPolicyEntry",entry);
struct Count{std::atomic<unsigned> done=0,wrong=0;DWORD parent=0;};
inline void count(void* value){auto& state=*static_cast<Count*>(value);if(GetCurrentThreadId()==state.parent)++state.wrong;++state.done;}
inline int run(){
 using namespace nx;unsigned checks=0;std::vector<std::string> failures;
 auto check=[&](bool ok,const char* text){++checks;if(!ok)failures.emplace_back(text);};
 const bool native=[] {const char* e=std::getenv("NX_NATIVE_THREAD_PRIORITY");return e&&e[0]=='1';}();
 const auto process_class=GetPriorityClass(GetCurrentProcess());memory_init();create_main_thread(65536);
 State state;const auto stack=kernel_alloc(65536);vm_set(stack,65536,kMemStack,3);CPU api{};
 api.x[1]=hle_address("authoredNativeThreadPolicyEntry");api.x[2]=reinterpret_cast<uint64_t>(&state);api.x[3]=stack+65536;api.x[4]=44;api.x[5]=0;svc(api,0x08,0);
 check(api.x[0]==0,"create SVC");const auto handle=uint32_t(api.x[1]);auto thread=std::dynamic_pointer_cast<KThread>(handle_get(handle));
 if(!thread){std::fprintf(stderr,"authored thread handle absent\n");return 2;}
 api={};api.x[0]=handle;api.x[1]=56;svc(api,0x0d,0);check(api.x[0]==0&&thread->prio==56&&thread->host_tid==0,"prestart priority stored");
 api={};api.x[0]=handle;svc(api,0x09,0);check(api.x[0]==0,"start SVC");
 const auto limit=GetTickCount64()+3000;while(!state.ready.load(std::memory_order_acquire)&&GetTickCount64()<limit)Sleep(1);
 if(!state.ready.load()){state.stop=true;std::fprintf(stderr,"authored thread did not start\n");return 3;}
 const auto native_handle=OpenThread(SYNCHRONIZE|THREAD_QUERY_LIMITED_INFORMATION,FALSE,state.tid.load());
 if(!native_handle){state.stop=true;std::fprintf(stderr,"cannot open owned authored thread\n");return 4;}
 check(GetProcessIdOfThread(native_handle)==GetCurrentProcessId(),"owned native thread");
 const int initial=GetThreadPriority(native_handle);check(initial==(native?THREAD_PRIORITY_LOWEST:THREAD_PRIORITY_NORMAL),"prestart priority applied on native entry");
 for(const auto values: {std::pair<int,int>{16,THREAD_PRIORITY_HIGHEST},{32,THREAD_PRIORITY_ABOVE_NORMAL},{44,THREAD_PRIORITY_NORMAL},{52,THREAD_PRIORITY_BELOW_NORMAL},{63,THREAD_PRIORITY_LOWEST}}){
  api={};api.x[0]=handle;api.x[1]=values.first;svc(api,0x0d,0);check(api.x[0]==0,"set priority SVC");
  const auto actual=GetThreadPriority(native_handle);check(actual==(native?values.second:THREAD_PRIORITY_NORMAL),"running native priority matches bounded policy");
  api={};api.x[1]=handle;svc(api,0x0c,0);check(api.x[0]==0&&api.x[1]==uint64_t(values.first),"guest priority remains exact");
 }
 // Concurrent setter/getter traffic must complete with exact guest values and
 // the final native state. The target remains an owned sleeping thread.
 api={};api.x[0]=handle;api.x[1]=32;svc(api,0x0d,0);
 std::atomic<bool> entered=false;std::atomic<unsigned> bad=0;
 std::thread setter([&]{entered=true;for(unsigned i=0;i<128;++i){CPU request{};request.x[0]=handle;request.x[1]=(i&1)?44:32;svc(request,0x0d,0);if(request.x[0])++bad;}});
 while(!entered.load())std::this_thread::yield();
 for(unsigned i=0;i<512;++i){CPU request{};request.x[1]=handle;svc(request,0x0c,0);if(request.x[0]||(request.x[1]!=32&&request.x[1]!=44))++bad;}
 setter.join();check(bad.load()==0,"concurrent priority operations complete coherently");
 api={};api.x[1]=handle;svc(api,0x0c,0);check(api.x[1]==44&&GetThreadPriority(native_handle)==THREAD_PRIORITY_NORMAL,"final priority state is coherent");
 using Description=HRESULT(WINAPI*)(HANDLE,PWSTR*);auto description=reinterpret_cast<Description>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"GetThreadDescription"));
 if(description){PWSTR name=nullptr;const auto code=description(native_handle,&name);wchar_t expected[32]{};std::swprintf(expected,32,L"g%llx",(unsigned long long)thread->id);check(SUCCEEDED(code)&&name&&std::wstring(name)==expected,"native guest-thread description");if(name)LocalFree(name);}
 state.stop.store(true,std::memory_order_release);check(WaitForSingleObject(native_handle,3000)==WAIT_OBJECT_0,"owned native thread completes");CloseHandle(native_handle);handle_close(handle);
 DWORD before=0,after=0;check(GetProcessHandleCount(GetCurrentProcess(),&before)!=FALSE,"initial handle count");
 Count counter;counter.parent=GetCurrentThreadId();for(unsigned i=0;i<128;++i)plat::start_thread(count,&counter,65536);
 const auto deadline=GetTickCount64()+3000;while(counter.done.load()<128&&GetTickCount64()<deadline)Sleep(1);
 check(counter.done.load()==128&&counter.wrong.load()==0,"all128 callbacks execute on native workers");
 check(GetProcessHandleCount(GetCurrentProcess(),&after)!=FALSE,"final handle count");check(after<=before+4,"completed native workers release creation handles");
 check(GetPriorityClass(GetCurrentProcess())==process_class,"process priority class unchanged");
 std::printf("native thread policy mode=%s checks=%u initial_priority=%d handles_before=%lu handles_after=%lu callbacks=%u guest_modules=0 GPU=0\n",native?"native":"legacy",checks,initial,before,after,counter.done.load());
 for(const auto& text:failures)std::fprintf(stderr,"native thread policy failure: %s\n",text.c_str());
 if(failures.empty())std::printf("native thread policy PASS\n");return failures.empty()?0:1;
}
}
