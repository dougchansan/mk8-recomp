// SPDX-License-Identifier: GPL-3.0-or-later
#include "mk8_focus_policy.h"
#include "platform.h"
#include "win_compat.h"
#include <atomic>
#include <thread>
#include <iostream>
#include <stdexcept>
#include <chrono>
#include <string_view>
#include <vector>
namespace nx::plat {uint64_t window_generation(){return 1;}}
namespace nx {void log(const char*,...){}[[noreturn]]void fatal(const char*,...){throw std::runtime_error("fatal");}}
int main(int argc,char** argv){try{
 unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("focus policy assertion");};
 WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"Mk8NativeFocusTest";RegisterClassW(&cls);
 auto window=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"owned focus fixture",WS_POPUP,0,0,16,16,nullptr,nullptr,cls.hInstance,nullptr);check(window!=nullptr);
 nx::mk8_bind_display(window,1);uint8_t flags[4]={0,0,1,0};nx::IpcCtx c;c.cmd=13;c.in=flags;c.in_size=4;
 check(nx::mk8_prepare_focus(c)==0);check(!nx::mk8_focus_snapshot().configured);check(c.validate_reply());c.commit_reply();check(nx::mk8_focus_snapshot().configured);
 std::atomic<bool> resumed=false;std::thread worker([&]{nx::mk8_focus_gate();resumed=true;});Sleep(20);const bool parked=!resumed.load();
 ShowWindow(window,SW_SHOWNOACTIVATE);worker.join();check(parked&&resumed);check(GetForegroundWindow()!=window);
 uint8_t yes[4]={1,0,0,0},no[4]={};nx::IpcCtx out;out.cmd=16;out.in=yes;out.in_size=4;check(nx::mk8_prepare_focus(out)==0);out.commit_reply();check(nx::mk8_focus_snapshot().out_of_focus);
 ShowWindow(window,SW_HIDE);
 resumed=false;std::thread waiter([&]{nx::mk8_focus_gate();resumed=true;});Sleep(20);const bool unfocused_park=!resumed.load();
 nx::IpcCtx restore;restore.cmd=16;restore.in=no;restore.in_size=4;check(nx::mk8_prepare_focus(restore)==0);restore.commit_reply();ShowWindow(window,SW_SHOWNOACTIVATE);waiter.join();check(unfocused_park&&resumed);check(!nx::mk8_focus_snapshot().out_of_focus);
 nx::IpcCtx malformed;malformed.cmd=16;malformed.in=no;malformed.in_size=4;malformed.b.push_back({1,8});check(nx::mk8_prepare_focus(malformed)!=0);check(!malformed.commit_reply);
 std::atomic<unsigned> notifications=0;nx::mk8_focus_notification([&]{++notifications;});uint8_t notify_flags[4]={1,0,1,0};nx::IpcCtx notify_request;notify_request.cmd=13;notify_request.in=notify_flags;notify_request.in_size=4;check(nx::mk8_prepare_focus(notify_request)==0);notify_request.commit_reply();check(nx::mk8_focus_snapshot().notify&&notifications>0);ShowWindow(window,SW_HIDE);nx::mk8_observe_display();check(nx::mk8_logical_focus()==2&&notifications>1);ShowWindow(window,SW_SHOWNOACTIVATE);nx::mk8_observe_display();check(nx::mk8_logical_focus()==1);
 // Closing a system screen reports focus once although the window never changed,
 // and only while the game asks for focus notifications.
 {
  const auto before=notifications.load();nx::mk8_applet_closed();check(notifications.load()==before+1&&nx::mk8_logical_focus()==1);
  uint8_t silent_flags[4]={0,0,1,0};nx::IpcCtx silent;silent.cmd=13;silent.in=silent_flags;silent.in_size=4;check(nx::mk8_prepare_focus(silent)==0);silent.commit_reply();
  const auto quiet=notifications.load();nx::mk8_applet_closed();check(notifications.load()==quiet);
  check(nx::mk8_prepare_focus(notify_request)==0);notify_request.commit_reply();
 }
 if(argc==2&&std::string_view(argv[1])=="--bench-parallel"){
  const auto foreground=GetForegroundWindow();constexpr unsigned threads=16,calls=200000;
  std::atomic<unsigned> ready=0;std::atomic<bool> go=false;std::vector<std::thread> workers;
  for(unsigned index=0;index<threads;++index)workers.emplace_back([&]{++ready;while(!go.load(std::memory_order_acquire))std::this_thread::yield();for(unsigned count=0;count<calls/threads;++count)nx::mk8_focus_gate();});
  while(ready.load()!=threads)std::this_thread::yield();const auto start=std::chrono::steady_clock::now();go.store(true,std::memory_order_release);
  for(auto& worker:workers)worker.join();const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
  const auto after=GetForegroundWindow();check(after!=window);std::cout<<"focus_gate_parallel threads="<<threads<<" calls="<<calls<<" elapsed_ns="<<ns<<" ns_per_call="<<double(ns)/calls<<" foreground_preserved="<<(after==foreground)<<"\n";
 }
 if(argc==2&&std::string_view(argv[1])=="--bench"){
  const auto foreground=GetForegroundWindow();constexpr unsigned calls=200000;
  const auto start=std::chrono::steady_clock::now();
  for(unsigned count=0;count<calls;++count)nx::mk8_focus_gate();
  const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
  const auto foreground_after=GetForegroundWindow();check(foreground_after!=window);
  std::cout<<"focus_gate calls="<<calls<<" elapsed_ns="<<ns<<" ns_per_call="<<double(ns)/calls<<" foreground_preserved="<<(foreground_after==foreground)<<"\n";
 }
 // Readers must not starve policy writers or lose visibility notifications.
 {
  uint8_t concurrent_flags[4]={1,1,1,0};nx::IpcCtx concurrent;concurrent.cmd=13;concurrent.in=concurrent_flags;concurrent.in_size=4;
  check(nx::mk8_prepare_focus(concurrent)==0);concurrent.commit_reply();
  std::atomic<bool> stop=false;std::atomic<unsigned> calls=0;std::vector<std::thread> readers;
  for(unsigned i=0;i<8;++i)readers.emplace_back([&]{while(!stop.load(std::memory_order_acquire)){nx::mk8_focus_gate();++calls;}});
  while(calls.load()<100)std::this_thread::yield();
  const auto notifications_before=notifications.load();
  for(unsigned i=0;i<40;++i){ShowWindow(window,SW_HIDE);nx::mk8_observe_display();ShowWindow(window,SW_SHOWNOACTIVATE);nx::mk8_observe_display();}
  stop.store(true,std::memory_order_release);for(auto& reader:readers)reader.join();
  check(calls.load()>=100);check(notifications.load()>notifications_before);check(nx::mk8_logical_focus()==1);check(GetForegroundWindow()!=window);
  check(nx::mk8_prepare_focus(notify_request)==0);notify_request.commit_reply();
 }
 // A persistent reader must observe policy changes without a visibility transition.
 {
  uint8_t relaxed_flags[4]={0,0,0,0};nx::IpcCtx relaxed;relaxed.cmd=13;relaxed.in=relaxed_flags;relaxed.in_size=4;
  check(nx::mk8_prepare_focus(relaxed)==0);relaxed.commit_reply();
  nx::IpcCtx clear_policy;clear_policy.cmd=16;clear_policy.in=no;clear_policy.in_size=4;
  check(nx::mk8_prepare_focus(clear_policy)==0);clear_policy.commit_reply();
  ShowWindow(window,SW_HIDE);nx::mk8_observe_display();
  std::atomic<bool> reading=true;std::atomic<unsigned> passes=0;
  std::thread persistent([&]{while(reading.load(std::memory_order_acquire)){nx::mk8_focus_gate();++passes;}});
  while(passes.load()<100)std::this_thread::yield();
  nx::IpcCtx block_policy;block_policy.cmd=16;block_policy.in=yes;block_policy.in_size=4;
  const bool valid=nx::mk8_prepare_focus(block_policy)==0;
  if(valid)block_policy.commit_reply();
  Sleep(20);const auto parked_at=passes.load();Sleep(20);const bool stayed_parked=passes.load()==parked_at;
  clear_policy.commit_reply();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
  while(passes.load()==parked_at&&std::chrono::steady_clock::now()<deadline)Sleep(1);
  const bool ran_again=passes.load()>parked_at;
  reading.store(false,std::memory_order_release);persistent.join();
  check(valid&&stayed_parked);check(ran_again);check(GetForegroundWindow()!=window);
  ShowWindow(window,SW_SHOWNOACTIVATE);nx::mk8_observe_display();
  check(nx::mk8_prepare_focus(notify_request)==0);notify_request.commit_reply();
 }
 // A visibility notification may reenter the policy and enable background work.
 // The gate must invoke it outside its lock and use the updated policy.
 bool reentered=false;
 nx::mk8_focus_notification([&]{
  reentered=nx::mk8_focus_snapshot().configured;
  uint8_t background_flags[4]={0,1,1,0};nx::IpcCtx change;change.cmd=13;change.in=background_flags;change.in_size=4;
  check(nx::mk8_prepare_focus(change)==0);change.commit_reply();
 });
 ShowWindow(window,SW_HIDE);nx::mk8_focus_gate();
 check(reentered&&nx::mk8_focus_snapshot().background);ShowWindow(window,SW_SHOWNOACTIVATE);
 // Concurrent readers must survive valid owner rebinding while old HWNDs disappear.
 {
  std::atomic<bool> rebinding=true;std::atomic<unsigned> rebound_calls=0,rebound_failures=0;
  std::vector<std::thread> readers;
  for(unsigned i=0;i<8;++i)readers.emplace_back([&]{while(rebinding.load(std::memory_order_acquire)){
   try{nx::mk8_focus_gate();++rebound_calls;}catch(...){++rebound_failures;}
  }});
  while(rebound_calls.load()<100)std::this_thread::yield();
  bool all_bound=true;
  for(unsigned i=0;i<32;++i){
   auto next=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"concurrent rebound fixture",WS_POPUP,16,16,16,16,nullptr,nullptr,cls.hInstance,nullptr);
   if(!next){all_bound=false;break;}
   try{nx::mk8_bind_display(next,1);}catch(...){DestroyWindow(next);all_bound=false;break;}
   DestroyWindow(window);window=next;
  }
  rebinding.store(false,std::memory_order_release);for(auto& reader:readers)reader.join();
  check(all_bound);check(rebound_calls.load()>=100&&rebound_failures.load()==0);
  check(c.validate_reply());check(GetForegroundWindow()!=window);
 }
 // An admitted thread reuses its probe for a bounded interval only: hiding the
 // window without any policy write must still park a spinning reader promptly,
 // and showing it again must release the reader.
 {
  nx::mk8_focus_notification([]{});uint8_t park_flags[4]={0,0,1,0};nx::IpcCtx park_policy;park_policy.cmd=13;park_policy.in=park_flags;park_policy.in_size=4;
  ShowWindow(window,SW_SHOWNOACTIVATE);check(nx::mk8_prepare_focus(park_policy)==0);park_policy.commit_reply();
  std::atomic<bool> reading=true;std::atomic<uint64_t> passes=0;
  std::thread reader([&]{while(reading.load(std::memory_order_acquire)){nx::mk8_focus_gate();++passes;}});
  while(passes.load()<100000)std::this_thread::yield();
  ShowWindow(window,SW_HIDE);const auto hidden_at=std::chrono::steady_clock::now();
  uint64_t last=passes.load();bool parked_soon=false;
  do{Sleep(20);const auto now=passes.load();if(now==last){parked_soon=true;break;}last=now;}while(std::chrono::steady_clock::now()-hidden_at<std::chrono::milliseconds(500));
  ShowWindow(window,SW_SHOWNOACTIVATE);const auto resume_from=passes.load();const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(2);
  while(passes.load()==resume_from&&std::chrono::steady_clock::now()<deadline)Sleep(1);
  const bool resumed_after=passes.load()>resume_from;
  reading.store(false,std::memory_order_release);reader.join();
  check(parked_soon);check(resumed_after);check(GetForegroundWindow()!=window);
  // Restore the background policy the remaining hidden-window rebinding checks use.
  uint8_t background_again[4]={0,1,1,0};nx::IpcCtx restore_background;restore_background.cmd=13;restore_background.in=background_again;restore_background.in_size=4;
  check(nx::mk8_prepare_focus(restore_background)==0);restore_background.commit_reply();
 }
 // Rebinding must invalidate readers' old HWND, even when the old owner is destroyed.
 auto rebound=CreateWindowExW(WS_EX_NOACTIVATE|WS_EX_TOOLWINDOW,cls.lpszClassName,L"rebound focus fixture",WS_POPUP,16,16,16,16,nullptr,nullptr,cls.hInstance,nullptr);
 check(rebound!=nullptr);nx::mk8_bind_display(rebound,1);DestroyWindow(window);window=rebound;
 nx::mk8_focus_gate();check(c.validate_reply());check(GetForegroundWindow()!=window);
 // A closed owner is rejected within one probe interval of the last passing probe.
 DestroyWindow(window);check(!c.validate_reply());bool rejected=false;const auto closed_at=std::chrono::steady_clock::now();
 do{try{nx::mk8_focus_gate();}catch(const std::exception&){rejected=true;}}while(!rejected&&std::chrono::steady_clock::now()-closed_at<std::chrono::milliseconds(100));
 check(rejected);
 rejected=false;try{c.commit_reply();}catch(const std::exception&){rejected=true;}check(rejected);
 std::cout<<"focus_policy checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
