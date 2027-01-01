#include "native_perf.h"
// SPDX-License-Identifier: GPL-3.0-or-later
#include "mk8_focus_policy.h"
#include "platform.h"
#include "win_compat.h"
#include <atomic>
#include <mutex>
#include <shared_mutex>
#include <algorithm>
namespace nx {
namespace {
std::shared_mutex lock;HWND display{};uint64_t generation{};bool configured=false,out_of_focus=false,notify=false,background=false,suspend=true;uint8_t logical_focus=1;std::function<void()> notification;
std::atomic<bool> enabled=false;
// Writers hold lock. Odd revisions force readers onto the locked path.
std::atomic<uint64_t> policy_revision{0};
struct PolicyWrite {
 PolicyWrite(){policy_revision.fetch_add(1,std::memory_order_acq_rel);}
 ~PolicyWrite(){policy_revision.fetch_add(1,std::memory_order_release);}
};
struct GateView {
 HWND display{};uint64_t generation{};
 bool background{},suspend{},out_of_focus{};uint8_t focus{};
};
bool live(HWND window,uint64_t value){DWORD process=0;return window&&GetWindowThreadProcessId(window,&process)&&process==GetCurrentProcessId()&&value==plat::window_generation();}
bool live(){return live(display,generation);}
}
void mk8_bind_display(void* window,uint64_t value){std::lock_guard guard(lock);PolicyWrite update;display=static_cast<HWND>(window);generation=value;if(!live())fatal("focus policy requires an owned live display");}
uint32_t mk8_prepare_focus(IpcCtx& c){
 if(!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty()||!c.in_copy.empty()||!c.in_move.empty()||!c.in_objects.empty()||c.pid)return 0xe401;
 if(c.cmd==13){
  if((c.in_size!=3&&c.in_size!=4)||!c.in||c.in[0]>1||c.in[1]>1||c.in[2]>1||(c.in_size==4&&c.in[3]!=0))
   fatal("unsupported MK8D focus configuration");
 }else if(c.cmd==16){
  if((c.in_size!=1&&c.in_size!=4)||!c.in||c.in[0]>1||std::any_of(c.in+1,c.in+c.in_size,[](uint8_t b){return b!=0;}))return 0xe401;
 }else fatal("unsupported focus command");
 {std::lock_guard guard(lock);if(!live())return 0xe401;}
 const auto command=c.cmd;const bool value=command==16&&c.in[0];const bool next_notify=command==13&&c.in[0],next_background=command==13&&c.in[1],next_suspend=command==13&&c.in[2];
 c.validate_reply=[]{std::lock_guard guard(lock);return live();};
 c.commit_reply=[command,value,next_notify,next_background,next_suspend]{std::function<void()> signal;{
  std::lock_guard guard(lock);if(!live())fatal("display lost after focus response write");PolicyWrite update;if(command==13){configured=true;notify=next_notify;background=next_background;suspend=next_suspend;enabled.store(true,std::memory_order_release);if(notify)signal=notification;}else out_of_focus=value;
  log("am: native focus policy committed command=%u notify=%u background=%u suspend=%u out_of_focus=%u",command,unsigned(notify),unsigned(background),unsigned(suspend),unsigned(out_of_focus));
 }if(signal)signal();};
 return 0;
}
Mk8FocusSnapshot mk8_focus_snapshot(){std::lock_guard guard(lock);return {configured,notify,background,suspend,out_of_focus};}
void mk8_focus_notification(std::function<void()> callback){std::lock_guard guard(lock);notification=std::move(callback);}
void mk8_applet_closed(){std::function<void()> signal;{std::lock_guard guard(lock);if(notify)signal=notification;}if(signal)signal();}
void mk8_observe_display(){std::function<void()> signal;{
 std::lock_guard guard(lock);if(!display||!live())return;const uint8_t next=IsWindowVisible(display)&&!IsIconic(display)?1:2;
 if(next!=logical_focus){PolicyWrite update;logical_focus=next;if(notify)signal=notification;}
 }if(signal)signal();
}
uint8_t mk8_logical_focus(){mk8_observe_display();std::lock_guard guard(lock);return logical_focus;}
namespace {
[[gnu::noinline]] void park_focus_gate() {
 for(;;){std::function<void()> signal;bool park;{
  std::lock_guard guard(lock);if(!live())fatal("owned native display closed");
  const uint8_t next=IsWindowVisible(display)&&!IsIconic(display)?1:2;
  if(next!=logical_focus){PolicyWrite update;logical_focus=next;if(notify)signal=notification;}
  // A visible owned display runs without activating it. Check ownership once
  // under the same lock that observes visibility and evaluates the policy.
  park=!background&&logical_focus!=1&&(suspend||out_of_focus);
 }if(signal){signal();continue;}if(!park)return;Sleep(5);}
}

// Probing the owned window costs a GetWindowThreadProcessId and two visibility
// reads: about 20 ns per call on some Windows 11 hosts but over 1 us on Windows 10
// (issue 7). The gate runs on every indirect dispatch and SVC, about 126 million
// times in MK8D's startup, so a thread whose last probe admitted it reuses that
// result for up to probe_interval_us while the policy revision is unchanged. A
// policy write, a rebind or a visibility change seen by mk8_observe_display bumps
// the revision and forces every thread to probe again on its next call; a window
// that is hidden, minimized or closed without one is seen within one interval
// and at most probe_stride further gate calls on that thread.
constexpr uint32_t probe_stride=64;         // gate calls between clock reads
constexpr uint64_t probe_interval_us=1000;  // longest reuse of an admitting probe
uint64_t probe_now_us(){
 static const uint64_t ticks_per_us=[]{LARGE_INTEGER f;QueryPerformanceFrequency(&f);return std::max<uint64_t>(1,uint64_t(f.QuadPart)/1000000);}();
 LARGE_INTEGER t;QueryPerformanceCounter(&t);return uint64_t(t.QuadPart)/ticks_per_us;
}

void focus_gate_impl() {
 if(!enabled.load(std::memory_order_acquire))return;
 // Cache policy values, and a passing ownership/visibility probe for at most one
 // probe interval. Rejections are never cached.
 static thread_local GateView view;
 static thread_local uint64_t captured=~uint64_t(0);
 static thread_local uint64_t admitted_at=0;
 static thread_local uint32_t since_clock=0;
 static thread_local bool admitted=false;
 const auto revision=policy_revision.load(std::memory_order_acquire);
 if(!(revision&1)){
  if(admitted&&revision==captured){
   if(++since_clock<probe_stride)return;
   since_clock=0;
   if(probe_now_us()-admitted_at<probe_interval_us)return;
  }
  admitted=false;
  if(revision!=captured){
   std::shared_lock guard(lock);
   view={display,generation,background,suspend,out_of_focus,logical_focus};
   captured=policy_revision.load(std::memory_order_relaxed);
  }
  const bool owned=live(view.display,view.generation);
  const uint8_t next=owned&&IsWindowVisible(view.display)&&!IsIconic(view.display)?1:2;
  // Every rejected or stale view is revalidated against current policy under
  // the exclusive lock. A stable closed owner still fails on that path.
  if(owned&&policy_revision.load(std::memory_order_acquire)==captured&&
     next==view.focus&&(view.background||view.focus==1||(!view.suspend&&!view.out_of_focus))){
   admitted=true;since_clock=0;admitted_at=probe_now_us();return;
  }
 }
 admitted=false;
 park_focus_gate();
}

[[gnu::noinline]] void profiled_focus_gate() {
    // This gate can execute millions of times per frame. Sample one in 1024
    // calls so profiling atomics do not become a new contention bottleneck.
    static thread_local uint32_t samples = 0;
    const bool sampled = (++samples & 1023u) == 0;
    perf::Scope perf_scope(perf::Region::Focus, sampled, 1024);
 focus_gate_impl();
}
}  // namespace

void mk8_focus_gate() {
    if (perf::enabled()) profiled_focus_gate();
    else focus_gate_impl();
}
}  // namespace nx
