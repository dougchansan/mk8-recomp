#include "native_measurement.h"
#include "native_frame_context.h"
// NVN queues, command buffers, windows and syncs (docs/NVN.md, N3). Synchronously every command completes at
// submit: fences are signaled right away, the window hands out its textures in turn, and presents are counted. With
// NX_ASYNC_GPU a fence is the submit it follows, and waiting for it waits for that submit (nvn_frames.cpp). With
// NX_PIPELINED the GPU work is in flight when a submit returns but its compute results are in guest memory, so
// syncs and nvnQueueFinish have nothing to wait for, as synchronously (gpu_serial() is 0). Return
// values follow the SDK driver (nvnSyncWait sdk+45a960: 0 once the fence has passed; nvnWindowAcquireTexture
// sdk+45e050: 0 on success).
#include <algorithm>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <array>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <atomic>
#include <vector>
#include <map>
#include <set>
#include <memory>
#include <stdexcept>
#ifdef __linux__
#include <dirent.h>
#include <unistd.h>
#endif

#include "nvn_tween.h"
#include "../mk8_views.h"
#include "nvn.h"
#include "nvn_vk.h"
#include "native_device.h"
#include "native_guest_span.h"
#include "native_memory_epoch.h"
#include "sdk53_window_builder.h"
#include "nvn_ultrawide.h"
#include "platform.h"
#include "native_frame_attribution.h"
#include "native_cpu_cycles.h"
#include "native_overlay.h"
#include "nvn_plan_fast.h"

namespace nx {
void svc_profile_mark(int role);
void svc_profile_report(uint64_t frames, int role);
uint64_t display_period_ns();
extern std::atomic<uint64_t> g_tick_calls, g_yield_calls, g_sleep_calls;
}
namespace nx::nvn {
VkQueue vk_queue(); // Existing backend queue accessor.

// Submits the game made and submits whose replay (and GPU work, write-backs) finished. The game records the next frame
// on one thread while another submits the last one, and our replay runs inside nvnQueueSubmitCommands: a fence the
// game waits on must not pass before the submits it follows were replayed, or the game rewrites the next frame's
// vertex and uniform data while this one is still read (the horizon band, exploded meshes, DEBUG.md #59).
// NX_SYNC_LOOSE=1: the old behaviour (fences passed at once).
namespace {
// NX_TRACE_TIMELINE=<present>: from that present on, the queue events (submit, replay, sync wait, present) of 8 frames
// with their times and threads are logged (where a frame's wall clock goes).
struct TlEvent { uint64_t ns; int64_t tid; const char* what; uint64_t arg; };
TlEvent g_tl[2048];
std::atomic<uint64_t> g_tl_n{0}, g_presents{0};
uint64_t g_tl_from = UINT64_MAX;
void tl(const char* what, uint64_t arg = 0) {
    static const bool init = [] {
        if (const char* e = std::getenv("NX_TRACE_TIMELINE")) g_tl_from = uint64_t(std::atoll(e));
        return true;
    }();
    (void)init;
    if (g_tl_from == UINT64_MAX || g_presents < g_tl_from) return;
    uint64_t n = g_tl_n.fetch_add(1);
    if (n < 2048) g_tl[n] = {plat::monotonic_ns(), plat::current_thread_id(), what, arg};
}
std::mutex g_sub_lock;
std::condition_variable g_sub_cv;
uint64_t g_sub_called = 0, g_sub_done = 0;
std::atomic<uint64_t> g_sub_blocked{0};

bool sync_loose() {
    static const bool on = std::getenv("NX_SYNC_LOOSE") != nullptr;
    return on;
}

void submit_done() {
    {
        std::lock_guard lk(g_sub_lock);
        g_sub_done++;
    }
    g_sub_cv.notify_all();
}

// Where the game waits for the replay (docs/nvn/android-perf/PHASE3.md I1): calls, the ones that blocked and for how
// long, per 600 presents; frame_ns is this main-thread frame's blocked time, for the hitch lines (frame_time_probe).
thread_local uint64_t t_submit_wait_ns = 0;  // NX_SLOW_FRAME_LOG: wait_submits blocked time of this thread
struct WaitSite {
    const char* name;
    std::atomic<uint64_t> calls{0}, blocked{0}, ns{0}, frame_ns{0};
};
WaitSite g_wait_sites[kWaitSites] = {{"sync wait"}, {"queue finish"}, {"pool invalidate"}, {"pool finalize"}};

// Waits until the submits up to `seq` were replayed (2 s at most: a hung replay is logged, not waited forever).
void wait_submits(uint64_t seq, int site) {
    if (sync_loose() || !seq) return;
    WaitSite& w = g_wait_sites[site];
    w.calls++;
    std::unique_lock lk(g_sub_lock);
    if (g_sub_done >= seq) return;
    uint64_t n = ++g_sub_blocked;
    if (n == 1 || n % 1000 == 0) log("nvn: %llu CPU waits blocked on a submit still being replayed", (unsigned long long)n);
    uint64_t t0 = plat::monotonic_ns();
    if (!g_sub_cv.wait_for(lk, std::chrono::seconds(2), [seq] { return g_sub_done >= seq; }))
        log("nvn: a CPU wait gave up after 2 s on submit %llu (%llu done)", (unsigned long long)seq,
            (unsigned long long)g_sub_done);
    uint64_t dt = plat::monotonic_ns() - t0;
    w.blocked++, w.ns += dt, w.frame_ns += dt;
    if (frame_attribution_on()) t_submit_wait_ns += dt;
}

void log_wait_sites() {
    std::string line;
    for (WaitSite& w : g_wait_sites) {
        char b[128];
        std::snprintf(b, sizeof b, "; %s %llu calls, %llu blocked %.1f ms", w.name, (unsigned long long)w.calls.exchange(0),
                      (unsigned long long)w.blocked.exchange(0), double(w.ns.exchange(0)) / 1e6);
        line += b;
    }
    log("nvn: game waits on the replay over 600 presents%s", line.c_str());
}

uint64_t submits_called() {
    std::lock_guard lk(g_sub_lock);
    return g_sub_called;
}
}  // namespace

// MemoryPoolInvalidateMappedRange / Finalize (nvn_objects.cpp): the CPU reads or frees what submits made so far use.
void wait_submits_so_far(int site) { wait_submits(submits_called(), site); }

namespace {

// ---- syncs ------------------------------------------------------------------------------------------------------

// Pipelined, a sync passes once the submits before it are replayed: nothing the game can observe needs the GPU after
// that (gpu_serial, nvn_frames.cpp). Waiting for the GPU itself put every in-between picture of the step before into
// the game's own time, and making the fence waited for the replay under way. The replay thread keeps the game from
// running ahead: two submits in flight at most. NX_SYNC_GPU=1: a fence of the GPU, as without NX_PIPELINED.
bool sync_after_replay() {
    static const bool on = [] { const char* e = std::getenv("NX_SYNC_GPU"); return pipelined() && !(e && e[0] == '1'); }();
    return on;
}

struct NativeFenceCompletion {
    VkDevice device=VK_NULL_HANDLE;VkFence fence=VK_NULL_HANDLE;std::mutex mutex;std::condition_variable cv;bool submitted=false,failed=false,passed=false;
    NativeFenceCompletion(){if(sync_after_replay())return;std::lock_guard lock(gpu_lock());device=vk_device();if(!device)throw std::invalid_argument("native sync requires Vulkan device");VkFenceCreateInfo info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};if(vk::p_vkCreateFence(device,&info,nullptr,&fence)!=VK_SUCCESS)throw std::runtime_error("native sync fence creation failed");}
    ~NativeFenceCompletion(){if(!fence)return;std::lock_guard lock(gpu_lock());if(submitted)vk::p_vkWaitForFences(device,1,&fence,VK_TRUE,30'000'000'000ull);vk::p_vkDestroyFence(device,fence,nullptr);}
};
struct Sync : Object {
    std::mutex completion_mutex;std::shared_ptr<NativeFenceCompletion> completion;

    std::atomic<bool> signaled{false};
    std::atomic<uint64_t> serial{0};  // NX_ASYNC_GPU: the submit it waits for (0: none; always 0 otherwise)
    std::atomic<uint64_t> job{0};     // the replay-thread job that fences it (0: none)
    std::atomic<uint64_t> seq{0};     // the submits it follows (wait_submits); 0: none
};

void SyncInitialize(CPU& c) {  // NVNboolean (NVNsync*, NVNdevice*)
    make<Sync>(c.x[0]);
    c.x[0] = 1;
}

void SyncFinalize(CPU& c) { destroy(c.x[0]); }

void signal_sync(uint64_t guest) {
    if(auto* s=get<Sync>(guest)){std::shared_ptr<NativeFenceCompletion> previous;{std::lock_guard lock(s->completion_mutex);previous.swap(s->completion);s->serial=0;s->job=0;s->seq=0;s->signaled=true;}}
}

// NVNsyncWaitResult (const NVNsync*, u64 timeout). Always 0 (already signaled), as before: a fenced submit is waited
// for whatever the timeout, 2 s at most (then the GPU hung and the process ends). Correct results before latency.
uint32_t wait_native_fence(const std::shared_ptr<NativeFenceCompletion>& state,uint64_t timeout){
    const bool infinite=timeout==UINT64_MAX;const auto budget=std::min<uint64_t>(timeout,30'000'000'000ull);const auto started=std::chrono::steady_clock::now();
    {std::unique_lock lock(state->mutex);if(!state->submitted&&!state->failed){if(!timeout)return 2;if(!state->cv.wait_for(lock,std::chrono::nanoseconds(budget),[&]{return state->submitted||state->failed;})){if(infinite)throw std::runtime_error("native fence replay watchdog");return 2;}}if(state->failed)return 3;if(state->passed)return 0;}
    const auto status=vk::p_vkGetFenceStatus(state->device,state->fence);if(status==VK_SUCCESS)return 0;if(status!=VK_NOT_READY)return 3;if(!timeout)return 2;
    const auto spent=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-started).count());const auto remaining=spent<budget?budget-spent:0;
    const auto waited=vk::p_vkWaitForFences(state->device,1,&state->fence,VK_TRUE,remaining);if(waited==VK_SUCCESS)return 1;if(waited==VK_TIMEOUT){if(infinite)throw std::runtime_error("native GPU fence watchdog");return 2;}return 3;
}
void SyncWait(CPU& c) {
    auto* sync=get<Sync>(c.x[0]);if(!sync){c.x[0]=3;return;}std::shared_ptr<NativeFenceCompletion> completion;{std::lock_guard lock(sync->completion_mutex);completion=sync->completion;}
    if(completion){c.x[0]=wait_native_fence(completion,c.x[1]);return;}
    c.x[0]=sync->signaled.load(std::memory_order_acquire)?0:3;
}
std::shared_ptr<NativeFenceCompletion> arm_native_sync(uint64_t key){
    auto* sync=get<Sync>(key);if(!sync)throw std::invalid_argument("native fence requires live sync");auto state=std::make_shared<NativeFenceCompletion>();std::shared_ptr<NativeFenceCompletion> previous;
    {std::lock_guard lock(sync->completion_mutex);previous.swap(sync->completion);sync->completion=state;sync->signaled=false;}
    return state;
}
void submit_native_fence(const std::shared_ptr<NativeFenceCompletion>& state){
    if(sync_after_replay()){{std::lock_guard lock(state->mutex);state->submitted=state->passed=true;}state->cv.notify_all();return;}
    std::lock_guard gpu(gpu_lock());VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};const auto result=vk::p_vkQueueSubmit(vk_queue(),1,&submit,state->fence);{std::lock_guard lock(state->mutex);state->submitted=result==VK_SUCCESS;state->failed=result!=VK_SUCCESS;}state->cv.notify_all();if(result!=VK_SUCCESS)throw std::runtime_error("native fence queue submission failed");
}
void collect_recorded_syncs(const CmdList& list,std::set<uint64_t>& keys,std::set<const CmdList*>& visited,unsigned depth){
    if(depth>8||!visited.insert(&list).second)return;for(const auto key:list.syncs)keys.insert(key);
    // The calls that may have a fence below them, or every call. So a callee that is gone from the handle table, but was
    // known to hold no fence when this list was recorded, is skipped, where the walk of every call throws "missing".
    const bool summed=list.summed&&plan_fast(kPlanTree);
    for(size_t k=0;k<(summed?list.sync_calls.size():list.callees.size());++k){const size_t call=summed?list.sync_calls[k]:k;
     // Through the call link when it holds (nvn.h): no table lock and hash per call.
     if(const auto* linked=linked_list(list,call)){collect_recorded_syncs(*linked,keys,visited,depth+1);continue;}
     auto child=command_list(list.callees[call]);if(!child)throw std::invalid_argument("native fence command-list dependency missing");collect_recorded_syncs(*child,keys,visited,depth+1);}
}
void CommandBufferFenceSync(CPU& c){
    if(!command_buffer_recording_thread(c.x[0])||!get<Sync>(c.x[1])||c.x[2]>1||(c.x[3]&~1ull))throw std::invalid_argument("native command fence arguments");
    Cmd command{Cmd::FenceSync};command.a[0]=c.x[1];command.n=uint32_t(c.x[2]);command.mask=uint32_t(c.x[3]);record(c.x[0],command);
}

// ---- queues -----------------------------------------------------------------------------------------------------


// Flag1 disables fragment interlock; this backend never enables fragment-interlock Vulkan features.
// Other queue flags remain unsupported.
struct Queue final:Object{uint32_t flags{};uint64_t device{};VkQueue physical=VK_NULL_HANDLE;};
Queue* require_queue(uint64_t key){auto* q=get<Queue>(key);if(!q||!native_device_alive(q->device)||q->physical!=vk_queue()||!q->physical)fatal("native queue identity is invalid");return q;}
void QueueInitialize(CPU& c){
 const auto key=c.x[0],builder=c.x[1];if(!native_guest_span(key,8,3)||!native_guest_span(builder,12,1)){c.x[0]=0;return;}
 const auto device=ld<uint64_t>(builder);const auto flags=ld<uint32_t>(builder+8);log("nvn: queue request key=%llx builder=%llx device=%llx flags=%u live=%u",(unsigned long long)key,(unsigned long long)builder,(unsigned long long)device,flags,unsigned(native_device_alive(device)));if((flags&~1u)||!native_device_alive(device)||!vk_queue()){c.x[0]=0;return;}
 auto pending=std::make_unique<Queue>();pending->device=device;pending->flags=flags;pending->physical=vk_queue();{std::lock_guard guard(objects_lock());if(objects().contains(key)){c.x[0]=0;return;}objects().emplace(key,std::move(pending));}
 log("nvn: native queue initialized guest=%llx",(unsigned long long)key);c.x[0]=1;
}
void finish_queue(uint64_t key){auto* before=require_queue(key);wait_submits(submits_called(),kWaitFinish);worker_finish();gpu_wait(gpu_serial());{std::lock_guard guard(gpu_lock());if(!vk::p_vkQueueWaitIdle||vk::p_vkQueueWaitIdle(before->physical)!=VK_SUCCESS)fatal("native Vulkan queue drain failed");}if(require_queue(key)!=before)fatal("native queue identity changed while draining");}
void QueueFinalize(CPU& c){finish_queue(c.x[0]);destroy(c.x[0]);}

// NX_FRAME_DOUBLE (nvn_tween.h). The window texture the frame under way will be presented from, as acquired; its
// submits so far, and presents in a row that had one submit each (a frame drawn in several is not doubled).
struct UpcomingFrame {
    std::atomic<uint64_t> texture{0};
    std::array<std::atomic<int32_t>, 4> crop{};
    std::atomic<uint32_t> submits{0}, alone{0};
} g_upcoming;

// The submit, recorded once and run once per picture (nvn_tween.h). All but the last picture are presented here, the
// last, the game's own, when the game presents. `replayed`: once the commands are queued the first time, whose compute
// results are the game's; nothing of the game's is read after that, but where the runs fail.
template <typename F>
void submit_pictures(const std::vector<std::shared_ptr<CmdList>>& lists, const std::shared_ptr<const DeferredValues>& deferred,
                     F&& replayed) {
    const bool first = g_upcoming.submits.fetch_add(1) == 0;
    const uint64_t texture = g_upcoming.texture, from = plat::monotonic_ns();
    const uint32_t pictures = tween::wanted(first && texture && g_upcoming.alone >= 3);
    if (pictures == 1) {
        tween::g_picture_step = 0;
        gpu_submit(lists, deferred);
        const uint64_t took = plat::monotonic_ns() - from;
        tween::recorded(took, 0, 1);
        if (first) views::replayed(took);
        return replayed();
    }
    tween::begin_pass(pictures);
    gpu_submit(lists, deferred);
    const bool show = tween::end_pass();
    replayed();
    const uint64_t recorded = plat::monotonic_ns();
    tween::g_picture_step = display_period_ns() / (show ? pictures : 1);
    const int32_t crop[4] = {g_upcoming.crop[0], g_upcoming.crop[1], g_upcoming.crop[2], g_upcoming.crop[3]};
    bool ran = true;
    for (uint32_t k = 1; show && k < pictures; k++) {
        if (k > 1) ran = gpu_run_again(double(pictures - k) / pictures);
        if (!ran) break;
        tween::g_presenting = true;
        gpu_present(texture, crop);
        tween::g_presenting = false;
    }
    if (!ran || !gpu_run_again(0)) tween::run_lost(), gpu_submit(lists, deferred);
    tween::recorded(recorded - from, plat::monotonic_ns() - recorded, pictures);
    if (first) views::replayed(recorded - from);
}

void QueueSubmitCommands(CPU& c) {  // (NVNqueue*, int count, const NVNcommandHandle*)
    measurement::Scope measured_call("queue-submit-call");
    require_queue(c.x[0]);
    plat::perf_hint_thread();  // this thread replays: part of every frame (perf_hint.cpp)
    std::vector<std::shared_ptr<CmdList>> lists;
    static uint64_t submitted = 0, missing = 0;
    for (uint32_t k = 0; k < uint32_t(c.x[1]); k++) {
        submitted++;
        if (auto l = command_list(ld<uint64_t>(c.x[2] + 8 * k)))
            lists.push_back(std::move(l));
        else if (++missing <= 5)
            log("nvn: submitted handle %llx is unknown", (unsigned long long)ld<uint64_t>(c.x[2] + 8 * k));
    }
    static const bool trace_lists = std::getenv("NX_NVN_LISTS") != nullptr;
    if (trace_lists && g_presents > 900 && g_presents < 905)
        for (uint32_t k = 0; k < uint32_t(c.x[1]); k++) {
            auto l = command_list(ld<uint64_t>(c.x[2] + 8 * k));
            log("nvn list: submit %llx handle %llu (%zu cmds)", (unsigned long long)c.x[0],
                (unsigned long long)ld<uint64_t>(c.x[2] + 8 * k), l ? l->cmds.size() : 0);
        }
    if ((submitted & 1023) == 0) log("nvn: %llu handles submitted, %llu unknown", (unsigned long long)submitted, (unsigned long long)missing);
    // NX_DEFERRED_SNAPSHOT=1: read the Deferred arrays here; by default they are read when the submit is replayed.
    static const bool snap = std::getenv("NX_DEFERRED_SNAPSHOT") != nullptr;
    auto deferred = snap ? std::make_shared<const DeferredValues>(deferred_snapshot(lists)) : nullptr;
    uint64_t measurement_submit=0;
    {
        std::lock_guard lk(g_sub_lock);
        measurement_submit=++g_sub_called;
    }
    std::vector<std::shared_ptr<NativeFenceCompletion>> completions;
    {
        measurement::Scope measured("queue-sync-arm",measurement_submit);
        std::set<uint64_t> sync_keys;std::set<const CmdList*> visited;
        for(const auto& list:lists)collect_recorded_syncs(*list,sync_keys,visited,0);
        for(auto key:sync_keys)completions.push_back(arm_native_sync(key));
    }
    tl("submit-call");
    worker_run([lists = std::move(lists), deferred, completions=std::move(completions), measurement_submit] {
        measurement::Context context(measurement_submit,0);
        measurement::Scope measured("replay-job",measurement_submit);
        tl("replay>");
        auto replayed = [&] { for(const auto& completion:completions)submit_native_fence(completion); };
        if (tween::enabled()) submit_pictures(lists, deferred, replayed);
        else gpu_submit(lists, deferred), replayed();
        tl("replay<");
        submit_done();
    });
}
void QueueFlush(CPU&) {}
void QueueFinish(CPU& c){finish_queue(c.x[0]);}
// (NVNqueue*, NVNsync*, NVNsyncCondition, int flags): every condition taken as "all previous work complete".
void QueueFenceSync(CPU& c) {
    require_queue(c.x[0]);if(c.x[2]>1||(c.x[3]&~1ull))throw std::invalid_argument("native queue fence arguments");auto completion=arm_native_sync(c.x[1]);worker_run([completion]{submit_native_fence(completion);});
}
void QueueWaitSync(CPU& c) { c.x[0] = 1; }  // NVNboolean (NVNqueue*, const NVNsync*): one queue, in order

// ---- windows ----------------------------------------------------------------------------------------------------

void WindowInitialize(CPU& c) {
    const auto guest=c.x[0],builder=c.x[1];
    if(!native_guest_span(guest,8,3)||!native_guest_span(builder,0x24,1)){c.x[0]=0;return;}
    const auto input=sdk53_window_builder({reinterpret_cast<const uint8_t*>(builder),0x24});
    if(!native_device_alive(input.device)||input.count<1||input.count>16||input.interval<0||input.interval>4||!native_guest_span(input.textures,uint64_t(input.count)*8,1)||input.native_window!=uint64_t(plat::create_window())){c.x[0]=0;return;}
    auto pending=std::make_unique<Window>();pending->active=input.count;pending->interval=input.interval;
    for(int i=0;i<input.count;++i){const auto texture=ld<uint64_t>(input.textures+uint64_t(i)*8);if(!get<Texture>(texture)){c.x[0]=0;return;}pending->textures.push_back(texture);}
    {std::lock_guard guard(objects_lock());if(objects().contains(guest)){c.x[0]=0;return;}objects().emplace(guest,std::move(pending));}
    log("nvn: native SDK53 window initialized textures=%d active=%d interval=%d",input.count,input.count,input.interval);c.x[0]=1;
}

void WindowFinalize(CPU& c) { destroy(c.x[0]); }

// NVNwindowAcquireTextureResult (NVNwindow*, NVNsync* textureAvailableSync, int* textureIndex)
void WindowAcquireTexture(CPU& c) {
    auto* w = get<Window>(c.x[0]);
    int index = 0;
    if (w && w->active > 0) {
        index = w->next;
        w->next = (w->next + 1) % w->active;
    }
    if (c.x[2]) st<int32_t>(c.x[2], index);
    if (w && size_t(index) < w->textures.size()) {
        for (size_t k = 0; k < 4; k++) g_upcoming.crop[k] = w->crop[k];
        g_upcoming.texture = w->textures[size_t(index)];
    }
    signal_sync(c.x[1]);
    c.x[0] = 0;
}

void QueueAcquireTexture(CPU& c){
 const auto queue=c.x[0],window=c.x[1],output=c.x[2];if(!native_guest_span(output,4,2))fatal("native texture index output is not writable");
 finish_queue(queue);
 std::lock_guard guard(objects_lock());const auto found=objects().find(window);auto* w=found==objects().end()?nullptr:dynamic_cast<Window*>(found->second.get());
 if(!w||w->active<1||size_t(w->active)>w->textures.size())fatal("native acquire requires initialized window textures");
 const auto index=w->next%w->active;st<int32_t>(output,index);w->next=(index+1)%w->active;log("nvn: native queue acquired texture index=%d",index);c.x[0]=0;
}

void WindowGetNumTextures(CPU& c) {
    auto* w = get<Window>(c.x[0]);
    c.x[0] = w ? w->textures.size() : 0;
}

void WindowGetNumActiveTextures(CPU& c) {
    auto* w = get<Window>(c.x[0]);
    c.x[0] = w ? uint64_t(w->active) : 0;
}

void WindowSetNumActiveTextures(CPU& c) {
    if (auto* w = get<Window>(c.x[0])) w->active = std::max(1, std::min(int(c.x[1]), int(w->textures.size())));
}

void WindowGetPresentInterval(CPU& c) {
    auto* w = get<Window>(c.x[0]);
    c.x[0] = w ? uint64_t(w->interval) : 1;
}

// Our governor over the game's (NX_GOVERNOR; on by default on Android unless NX_MAX_INTERVAL is set). The game's own
// rule (below) locks 30 fps after 3 frames over 15.83 ms; at 30 fps a phone lowers its clocks, every frame then takes
// longer, and it never leaves 30 (a Galaxy S23 sat at 30 fps in course with frames that run at 60 when allowed).
// This one holds 60 (the game's maximum clamped to 1) while it is kept: it watches the main thread's loop period over
// 120-frame windows, and when two windows in a row had over 20% of their frames past 20 ms (the game would run
// visibly slow; one window is a scene load), it hands the choice back to the game (30 fps at the right speed) for a
// while, then tries 60 again, skipping the first 90 frames of a try (the clocks ramp up from the 30-fps level). The
// wait doubles after each failed try (10 s, 20 s, ... 80 s) and resets once a try holds. Returns 1 (clamp) or 0.
uint32_t governor_max(uint64_t now) {
    static const bool on = [] {
        const char* e = std::getenv("NX_GOVERNOR");
#if defined(__ANDROID__)
        return !(e && e[0] == '0');
#else
        return e && e[0] == '1';
#endif
    }();
    if (!on) return 0;
    static uint64_t last = 0, frames = 0, slow = 0, game_until = 0, warm_until = 0, backoff = 600, n = 0;
    static int bad_windows = 0, held_windows = 0;
    uint64_t period = last ? now - last : 0;
    last = now;
    n++;
    if (n < game_until) return 0;
    if (n == game_until) frames = slow = 0, bad_windows = 0, warm_until = n + 90;
    if (n < warm_until) return 1;
    frames++, slow += period > 20'000'000ull;
    if (frames < 120) return 1;
    bool held = slow * 5 <= frames;
    if (!held || held_windows++ % 30 == 0)
        log("nvn: governor: %llu of %llu frames over 20 ms%s", (unsigned long long)slow, (unsigned long long)frames,
            held ? ": 60 fps holds" : bad_windows ? ": back to the game's choice" : " (once: still 60)");
    frames = slow = 0;
    if (held) {
        bad_windows = 0, backoff = 600;
        return 1;
    }
    held_windows = 0;
    if (++bad_windows < 2) return 1;
    game_until = n + backoff;
    backoff = std::min<uint64_t>(backoff * 2, 4800);
    return 0;
}


#ifdef __linux__
// One line per 300 main-thread frames: wall time, CPU seconds used since the last line, % of one core, per thread.
static std::map<std::string, uint64_t> g_runq_wait, g_runq_prev;
static void cpu_log_tick() {
    static int n = 0;
    static uint64_t wall0 = 0;
    static std::map<std::string, uint64_t> prev, prev_sys;
    if (++n % 300) return;
    uint64_t now = plat::monotonic_ns();
    std::map<std::string, uint64_t> cur, cur_sys;
    if (DIR* d = opendir("/proc/self/task")) {
        while (dirent* e = readdir(d)) {
            if (e->d_name[0] == '.') continue;
            char path[96], buf[512];
            snprintf(path, sizeof path, "/proc/self/task/%s/stat", e->d_name);
            FILE* f = fopen(path, "r");
            if (!f) continue;
            size_t r = fread(buf, 1, sizeof buf - 1, f);
            fclose(f);
            buf[r] = 0;
            char* lp = strchr(buf, '(');
            char* rp = strrchr(buf, ')');
            if (!lp || !rp) continue;
            std::string name(lp + 1, rp);
            unsigned long ut = 0, st = 0;
            sscanf(rp + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &ut, &st);
            cur[name + "/" + e->d_name] = ut + st;
            cur_sys[name + "/" + e->d_name] = st;
            {  // schedstat: ns on a CPU, ns waiting on a run queue (ready but no CPU free), timeslices
                snprintf(path, sizeof path, "/proc/self/task/%s/schedstat", e->d_name);
                if (FILE* sf = fopen(path, "r")) {
                    unsigned long long run = 0, wait = 0, slices = 0;
                    if (fscanf(sf, "%llu %llu %llu", &run, &wait, &slices) == 3) g_runq_wait[name + "/" + e->d_name] = wait;
                    fclose(sf);
                }
            }
        }
        closedir(d);
    }
    double tick = 1.0 / double(sysconf(_SC_CLK_TCK));
    double dt = wall0 ? double(now - wall0) / 1e9 : 0;
    std::string line;
    double sum = 0;
    for (auto& [k, v] : cur) {
        double used = double(v - (prev.count(k) ? prev[k] : 0)) * tick;
        sum += used;
        if (dt > 0 && used / dt > 0.03) {
            char b[96];
            double sys = double(cur_sys[k] - (prev_sys.count(k) ? prev_sys[k] : 0)) * tick;
            double wq = double(g_runq_wait[k] - g_runq_prev[k]) / 1e9;
            snprintf(b, sizeof b, " %s=%.0f%%(sys %.0f, runq wait %.0f)", k.substr(0, k.find('/')).c_str(), 100 * used / dt, 100 * sys / dt, 100 * wq / dt);
            line += b;
        }
    }
    static uint64_t pt = 0, py = 0, ps = 0;
    uint64_t t_ = g_tick_calls, y_ = g_yield_calls, s_ = g_sleep_calls;
    if (dt > 0) log("cpu: per second: GetSystemTick %.0f, yield %.0f, SleepThread(ns>0) %.0f", double(t_ - pt) / dt, double(y_ - py) / dt, double(s_ - ps) / dt);
    pt = t_, py = y_, ps = s_;
    if (dt > 0) log("cpu: %.1f s wall, process %.0f%% of one core (%.2f cores);%s", dt, 100 * sum / dt, sum / dt, line.c_str());
    prev = cur;
    prev_sys = cur_sys;
    g_runq_prev = g_runq_wait;
    wall0 = now;
}
#else
static void cpu_log_tick() {}
#endif

// Wonder's sead::GameFramework::procFrame_ override (main+e15ec) picks the interval every frame from the main
// thread's last frame time, fw[0x118] (GetSystemTick ticks from the end of the previous present wait to the end of
// this frame's calc and draw recording): 2 when it reaches 15.83 ms, locked after 3 slow frames, back to 1 after 15
// fast ones (docs/nvn/DEBUG.md #43). From that call site (lr main+e16ac, x19 = the framework): a histogram of that
// time every 600 frames, and NX_MAX_INTERVAL=1 clamps the game's own maximum to 1 (fields 0x24c/0x264/0x268).
void frame_time_probe(CPU& c) {
    const LoadedModule* m = module_at(c.x[30]);
    if (!m || c.x[30] - m->base != 0xe16ac || !c.x[19]) return;
    plat::perf_hint_thread();  // the game's main thread makes the frame too (ADPF, PLAN.md R2)
    plat::frame_thread_tick(1);
    {
        static thread_local bool marked = false;
        if (!marked) marked = true, svc_profile_mark(1);
        static uint64_t n = 0;
        if (++n % 600 == 0) svc_profile_report(600, 1);
    }
    // NX_FPS_CAP=30 (the launcher's "FPS limit"): the game is held at its own 30 fps mode, interval 2, always. The
    // game's logic steps by the interval it asked for, so the speed stays right; only the governors below are off.
    // 60 or unset: the game's own behaviour (60 when it can, 30 when heavy) plus our governor.
    static const bool cap30 = [] {
        const char* e = std::getenv("NX_FPS_CAP");
        bool on = e && std::atoi(e) > 0 && std::atoi(e) <= 30;
        if (on) log("nvn: NX_FPS_CAP=%s: present interval held at 2 (30 fps)", e);
        return on;
    }();
    if (cap30) {
        c.x[1] = 2;
        st<uint32_t>(c.x[19] + 0x264, 2);
        st<uint32_t>(c.x[19] + 0x268, 2);
    }
    static const char* max_env = std::getenv("NX_MAX_INTERVAL");
    static uint32_t game_max = 0;  // the game's own maximum (fw[0x24c]), restored when the governor lets go
    if (!game_max) game_max = ld<uint32_t>(c.x[19] + 0x24c);
    uint32_t max = cap30 ? 0 : max_env && std::atoi(max_env) >= 1 ? uint32_t(std::atoi(max_env)) : governor_max(plat::monotonic_ns());
    if (!max && !max_env && game_max) st<uint32_t>(c.x[19] + 0x24c, game_max);
    if (max >= 1) {
        st<uint32_t>(c.x[19] + 0x24c, max);
        if (ld<uint32_t>(c.x[19] + 0x268) > max) st<uint32_t>(c.x[19] + 0x268, max);
        if (ld<uint32_t>(c.x[19] + 0x264) > max) st<uint32_t>(c.x[19] + 0x264, max);
        if (int(c.x[1]) > int(max)) c.x[1] = max;
    }
    // NX_FW_PROBE=1: which words of the framework object count with the frames (study fps-unlock-1710).
    static const bool fwprobe = std::getenv("NX_FW_PROBE") != nullptr;
    if (fwprobe) {
        static uint32_t prev[0xc0] = {};
        static uint32_t changed[0xc0] = {}, sum[0xc0] = {};
        static int n = 0;
        for (int k = 0; k < 0xc0; k++) {
            uint32_t v = ld<uint32_t>(c.x[19] + 4 * k);
            if (v != prev[k]) changed[k]++, sum[k] += v - prev[k];
            prev[k] = v;
        }
        if (++n % 300 == 0) {
            for (int k = 0; k < 0xc0; k++)
                if (changed[k] > 150 && sum[k] < 100000)
                    log("fwprobe: fw[0x%x] changed %u/300, sum of deltas %u, now %u", 4 * k, changed[k], sum[k], prev[k]);
            memset(changed, 0, sizeof changed), memset(sum, 0, sizeof sum);
        }
        static uint64_t t0 = 0, ivsum = 0;
        if (!t0) t0 = plat::monotonic_ns();
        ivsum += uint32_t(c.x[1]);
        if (n % 300 == 0)
            log("fwprobe: %.2f s wall, %d frames, interval sum %llu, step %u", double(plat::monotonic_ns() - t0) / 1e9, n,
                (unsigned long long)ivsum, ld<uint32_t>(c.x[19] + 0x260));
    }
    // NX_CPU_LOG=1: process CPU use per 300 frames, total and by thread (Linux /proc), for the low-end study.
    static const bool cpulog = std::getenv("NX_CPU_LOG") != nullptr;
    if (cpulog) cpu_log_tick();
    static uint64_t bins[5] = {}, frames = 0;
    double ms = double(ld<uint64_t>(c.x[19] + 0x118)) / 19200.0;
    // A main-thread frame over 33 ms: what it waited on (PHASE3.md I1), its CPU time, faults and switches since the
    // last call, and how much of it a memory-guard read covered (PHASE4.md H0). NX_HITCH_LINES lines at most (300).
    static int hitches = 0;
    static const int max_hitches = std::getenv("NX_HITCH_LINES") ? std::atoi(std::getenv("NX_HITCH_LINES")) : 300;
    static uint64_t cpu_prev = 0;
    static long faults_prev[2] = {}, switches_prev[2] = {};
    uint64_t cpu = 0, now = plat::monotonic_ns();
    long faults[2], switches[2];
    plat::thread_counters(cpu, faults, switches);
    if (ms >= 33 && hitches < max_hitches && cpu_prev) {
        hitches++;
        uint64_t span = uint64_t(ms * 1e6);
        log("hitch: frame %llu, main thread %.1f ms (cpu %.1f), blocked: sync %.1f, finish %.1f, invalidate %.1f, "
            "finalize %.1f ms; faults %ld/%ld, switches %ld/%ld; guard read %.1f ms",
            (unsigned long long)g_frame.load(), ms, double(cpu - cpu_prev) / 1e6,
            double(g_wait_sites[0].frame_ns) / 1e6, double(g_wait_sites[1].frame_ns) / 1e6,
            double(g_wait_sites[2].frame_ns) / 1e6, double(g_wait_sites[3].frame_ns) / 1e6, faults[0] - faults_prev[0],
            faults[1] - faults_prev[1], switches[0] - switches_prev[0], switches[1] - switches_prev[1],
            double(plat::memguard_overlap_ns(now > span ? now - span : 0, now)) / 1e6);
    }
    cpu_prev = cpu;
    for (int k = 0; k < 2; k++) faults_prev[k] = faults[k], switches_prev[k] = switches[k];
    for (WaitSite& w : g_wait_sites) w.frame_ns = 0;
    bins[ms < 12 ? 0 : ms < 15.83 ? 1 : ms < 20 ? 2 : ms < 33 ? 3 : 4]++;
    if (++frames % 600 == 0) {
        log("nvn: main-thread frame time over 600 frames: <12 ms %llu, <15.8 %llu, <20 %llu, <33 %llu, more %llu",
            (unsigned long long)bins[0], (unsigned long long)bins[1], (unsigned long long)bins[2],
            (unsigned long long)bins[3], (unsigned long long)bins[4]);
        for (auto& b : bins) b = 0;
    }
}

void WindowSetPresentInterval(CPU& c) {
    frame_time_probe(c);
    if (auto* w = get<Window>(c.x[0])) {
        static int logged = 0;
        if (w->interval != int(c.x[1]) && logged++ < 50)
            log("nvn: window present interval %d -> %d (frame %llu)", w->interval, int(c.x[1]), (unsigned long long)g_frame.load());
        w->interval = int(c.x[1]);
    }
}

// (NVNqueue*, NVNwindow*, int textureIndex)
// Frame pacing: a present returns no earlier than the window's present interval (in 60 Hz vsyncs) after the previous
// one. On the Switch the texture-available sync of the next acquire does this; ours is signaled at once, so without
// it the game runs as fast as it can once it is faster than 60 fps. A late frame is not snapped to the next vsync
// (an 18 ms frame stays 18 ms, not 33). NX_NO_FRAME_LIMIT=1: unpaced.
// Opt-in attribution on the actual presentation caller. Unlike Wonder's
// frame_time_probe, this does not depend on a title-specific SDK call address.
struct DeliveryStats {
    bool enabled = [] { const char* e = std::getenv("NX_FRAME_PACING_STATS"); return e && e[0] == '1'; }();
    uint64_t previous_wall{}, previous_cpu{}, intervals{}, wall{}, cpu{}, peak{}, late{};
    uint64_t minimum=~uint64_t(0);
    uint64_t worker{}, requested{}, slept{}, overshoot{}, sleeps{}, interval2{};
    void begin() {
        if (!enabled) return;
        uint64_t current_cpu{}; long faults[2]{}, switches[2]{};
        plat::thread_counters(current_cpu, faults, switches);
        const auto now = plat::monotonic_ns();
        if (previous_wall) {
            const auto elapsed = now - previous_wall;
            wall += elapsed; peak = std::max(peak, elapsed); late += elapsed > 20'000'000;
            minimum = std::min(minimum, elapsed);
            if (current_cpu >= previous_cpu) cpu += current_cpu - previous_cpu;
            if (++intervals == 60) {
                log("native delivery over 60: wall %.3f ms/frame, caller CPU %.3f, peak %.3f, over20ms %llu, worker %.3f, pace-request %.3f, pace-sleep %.3f, overshoot %.3f, sleeps %llu, interval>=2 %llu, min %.3f ms",
                    double(wall)/60e6, double(cpu)/60e6, double(peak)/1e6,
                    (unsigned long long)late, double(worker)/60e6, double(requested)/60e6,
                    double(slept)/60e6, double(overshoot)/60e6,
                    (unsigned long long)sleeps, (unsigned long long)interval2, double(minimum)/1e6);
                intervals=wall=cpu=peak=late=worker=requested=slept=overshoot=sleeps=interval2=0;
                minimum=~uint64_t(0);
            }
        }
        previous_wall=now; previous_cpu=current_cpu;
    }
};
thread_local DeliveryStats delivery;
// NX_SLOW_FRAME_LOG (native_frame_attribution.h): the presenting thread's intervals over the threshold, split into
// where that thread spent them and what the replay worker did meanwhile. Waits measured below in this file; the
// interval runs from one present call's entry to the next.
struct SlowFrames {
    bool on = frame_attribution_on();
    uint64_t threshold = [] {
        const char* e = std::getenv("NX_SLOW_FRAME_LOG");
        const double ms = e ? std::atof(e) : 0.0;
        return uint64_t((ms <= 1.0 ? 20.0 : ms) * 1e6);
    }();
    uint64_t lines_left = std::getenv("NX_SLOW_FRAME_LINES") ? std::strtoull(std::getenv("NX_SLOW_FRAME_LINES"), nullptr, 10) : 5000;
    uint64_t prev_wall = 0, prev_cpu = 0, prev_svc = 0, prev_sync = 0;
    uint64_t worker_wait = 0, pace = 0;  // this interval's waits inside the present call
    uint64_t prev_w[11] = {};
    uint64_t intervals = 0, slow = 0;
    double sums[6] = {};  // slow intervals: cpu, worker-wait, pace, submit-wait, kernel, other (ms)
    // R250: guest thread cycles at the start of this interval, and over slow intervals: blocked time by waker and
    // cycles by thread (reported every 600 intervals).
    std::map<uint64_t, uint64_t> prev_cycles;
    uint64_t prev_self_cycles = 0;
    uint64_t prev_span[4]{};  // guest range walks, their ns, guest map edits (two steps each), object registry edits
    std::map<uint64_t, uint64_t> slow_waits, slow_cycles;
    std::vector<GuestCycles> cycles_now;
    std::vector<std::pair<uint64_t, uint64_t>> waits;

    static void snapshot(uint64_t (&out)[11]) {
        const WorkerTotals& w = worker_totals();
        const std::atomic<uint64_t>* all[11] = {&w.submits, &w.replay_ns, &w.encode_ns, &w.fence_ns, &w.submit_ns,
                                                &w.present_ns, &w.upload_bytes, &w.pipelines, &w.pipeline_ns,
                                                &w.astc, &w.astc_ns};
        for (int k = 0; k < 11; k++) out[k] = all[k]->load(std::memory_order_relaxed);
    }

    void begin(uint64_t present) {
        if (!on) return;
        uint64_t cpu = 0;
        long faults[2]{}, switches[2]{};
        plat::thread_counters(cpu, faults, switches);
        const uint64_t now = plat::monotonic_ns(), svc = svc_thread_wall_ns(), sync = t_submit_wait_ns;
        uint64_t w[11];
        snapshot(w);
        uint64_t self_cycles = 0;
        read_thread_cycles(self_cycles);
        guest_thread_cycles(cycles_now);
        take_presenter_waits(waits);
        uint64_t span[4]{};
        span_walk_totals(span[0], span[1]);
        span[2] = memory_epoch::generation.load(std::memory_order_relaxed);
        span[3] = objects_lock().generation.load(std::memory_order_relaxed);
        if (prev_wall) {
            const uint64_t interval = now - prev_wall;
            intervals++;
            if (interval > threshold) {
                slow++;
                auto ms = [](uint64_t ns) { return double(ns) / 1e6; };
                const double parts[5] = {ms(cpu >= prev_cpu ? cpu - prev_cpu : 0), ms(worker_wait), ms(pace),
                                         ms(sync - prev_sync), ms(svc - prev_svc)};
                const double other = ms(interval) - parts[0] - parts[1] - parts[2] - parts[3] - parts[4];
                for (int k = 0; k < 5; k++) sums[k] += parts[k];
                sums[5] += other;
                uint64_t d[11];
                for (int k = 0; k < 11; k++) d[k] = w[k] - prev_w[k];
                const uint64_t known = d[1] + d[2] + d[3];
                if (lines_left) {
                    lines_left--;
                    log("slow frame: present %llu interval %.2f ms: cpu %.2f, worker-wait %.2f, pace %.2f, "
                        "submit-wait %.2f, kernel %.2f, other %.2f | worker: submits %llu, replay %.2f, encode %.2f, "
                        "fence %.2f, submit-other %.2f, present %.2f, pipelines %llu (%.2f ms), astc %llu (%.2f ms), "
                        "upload %.2f MB",
                        (unsigned long long)present, ms(interval), parts[0], parts[1], parts[2], parts[3], parts[4],
                        other, (unsigned long long)d[0], ms(d[1]), ms(d[2]), ms(d[3]),
                        ms(d[4] > known ? d[4] - known : 0), ms(d[5]), (unsigned long long)d[7], ms(d[8]),
                        (unsigned long long)d[9], ms(d[10]), double(d[6]) / 1e6);
                }
                // Who woke the presenting thread, and which guest threads ran, during this interval.
                std::vector<std::pair<uint64_t, uint64_t>> busy;  // cycles, thread
                for (const GuestCycles& g : cycles_now)
                    if (auto it = prev_cycles.find(g.id); it != prev_cycles.end() && g.cycles > it->second)
                        busy.push_back({g.cycles - it->second, g.id});
                std::sort(busy.rbegin(), busy.rend());
                std::sort(waits.begin(), waits.end(), [](auto& a, auto& b) { return a.second > b.second; });
                for (const auto& [waker, ns] : waits) slow_waits[waker] += ns;
                for (const auto& [c, id] : busy) slow_cycles[id] += c;
                if (lines_left) {
                    std::string woken, ran;
                    for (size_t k = 0; k < waits.size() && k < 4; k++) {
                        char b[32];
                        std::snprintf(b, sizeof b, " %.2f ms", ms(waits[k].second));
                        woken += (k ? " | " : "") + guest_thread_label(waits[k].first) + b;
                    }
                    for (size_t k = 0; k < busy.size() && k < 5; k++) {
                        char b[32];
                        std::snprintf(b, sizeof b, " %.2f Mcyc", double(busy[k].first) / 1e6);
                        ran += (k ? " | " : "") + guest_thread_label(busy[k].second) + b;
                    }
                    log("slow frame threads: present %llu: self %.2f Mcyc; memory checks %llu (%.2f ms), map edits %llu, "
                        "object edits %llu; woken by: %s; busiest: %s",
                        (unsigned long long)present, double(self_cycles - prev_self_cycles) / 1e6,
                        (unsigned long long)(span[0] - prev_span[0]), ms(span[1] - prev_span[1]),
                        (unsigned long long)(span[2] - prev_span[2]) / 2, (unsigned long long)(span[3] - prev_span[3]),
                        woken.empty() ? "-" : woken.c_str(), ran.empty() ? "-" : ran.c_str());
                }
            }
            if (intervals == 600) {
                log("slow frames over 600: %llu over %.1f ms; their totals: cpu %.1f, worker-wait %.1f, pace %.1f, "
                    "submit-wait %.1f, kernel %.1f, other %.1f ms",
                    (unsigned long long)slow, double(threshold) / 1e6, sums[0], sums[1], sums[2], sums[3], sums[4],
                    sums[5]);
                auto top = [](const std::map<uint64_t, uint64_t>& m, double scale, const char* unit) {
                    std::vector<std::pair<uint64_t, uint64_t>> v;
                    for (const auto& [id, value] : m) v.push_back({value, id});
                    std::sort(v.rbegin(), v.rend());
                    std::string out;
                    for (size_t k = 0; k < v.size() && k < 6; k++) {
                        char b[40];
                        std::snprintf(b, sizeof b, " %.1f %s", double(v[k].first) / scale, unit);
                        out += (k ? " | " : "") + guest_thread_label(v[k].second) + b;
                    }
                    return out.empty() ? std::string("-") : out;
                };
                log("slow frames over 600: woken by: %s", top(slow_waits, 1e6, "ms").c_str());
                log("slow frames over 600: busiest: %s", top(slow_cycles, 1e6, "Mcyc").c_str());
                slow_waits.clear(), slow_cycles.clear();
                intervals = slow = 0;
                for (double& s : sums) s = 0;
            }
        }
        prev_wall = now, prev_cpu = cpu, prev_svc = svc, prev_sync = sync, prev_self_cycles = self_cycles;
        std::copy(std::begin(span), std::end(span), prev_span);
        prev_cycles.clear();
        for (const GuestCycles& g : cycles_now) prev_cycles[g.id] = g.cycles;
        std::memcpy(prev_w, w, sizeof w);
        worker_wait = pace = 0;
    }
};
thread_local SlowFrames slow_frames;


void pace_present(int interval) {
    static const bool off = std::getenv("NX_NO_FRAME_LIMIT") != nullptr;
    static uint64_t next = 0;
    if (off || interval <= 0) return;
    uint64_t now = plat::monotonic_ns();
    if (next > now) {
        const auto before = now, requested = next - now;
        plat::sleep_ns(requested);
        now = plat::monotonic_ns();
        if (slow_frames.on) slow_frames.pace += now - before;
        if (delivery.enabled) {
            delivery.requested += requested; delivery.slept += now-before;
            delivery.overshoot += now > next ? now-next : 0; ++delivery.sleeps;
        }
    }
    if (delivery.enabled) delivery.interval2 += interval >= 2;
    static uint64_t presents = 0, at2 = 0;  // how often the game asks for 30 fps (interval 2), per 600 presents
    at2 += interval >= 2;
    if (++presents % 600 == 0)
        log("nvn: %llu of the last 600 presents at interval >= 2", (unsigned long long)at2), at2 = 0, log_wait_sites();
    uint64_t period = uint64_t(interval) * display_period_ns();
    next = (next > now || now - next < period ? next : now) + period;
}

void QueuePresentTexture(CPU& c) {
    if (frame_context::enabled()) frame_context::present(c);
    if(measurement::frames_on()) {
        static thread_local uint64_t previous=0,previous_cpu=0;
        uint64_t cpu=0;long faults[2]{},switches[2]{};
        plat::thread_counters(cpu,faults,switches);
        const auto now=plat::monotonic_ns();
        const auto id=g_presents.load()+1;
        measurement::present_epoch.store(id,std::memory_order_relaxed);
        if(previous&&measurement::admit())
            log("measure frame: present %llu submit-through %llu start %llu end %llu cpu %llu tid %lld",
                (unsigned long long)id,(unsigned long long)submits_called(),(unsigned long long)previous,
                (unsigned long long)now,(unsigned long long)(cpu>=previous_cpu?cpu-previous_cpu:0),
                (long long)plat::current_thread_id());
        previous=now;previous_cpu=cpu;
    }
    delivery.begin();
    slow_frames.begin(g_presents);
    if (overlay_on()) overlay_note_game_present(plat::monotonic_ns());
    require_queue(c.x[0]);
    const auto* owned_window=get<Window>(c.x[1]);if(!owned_window||int64_t(c.x[2])<0||c.x[2]>=owned_window->textures.size())fatal("native present requires valid window texture index");
    // The frame's work, from the end of the last present's pacing to now (perf_hint.cpp: ADPF on Android).
    static uint64_t work_from = 0;
    uint64_t t_in = plat::monotonic_ns();
    tl("present>");
    {
        static thread_local bool marked = false;
        if (!marked) marked = true, svc_profile_mark(2);
        static uint64_t n = 0;
        if (++n % 600 == 0) svc_profile_report(600, 2);
    }
    plat::perf_hint_thread();
    if (work_from) plat::perf_hint_frame(int64_t(t_in - work_from));
    if (auto* w = get<Window>(c.x[1])) {
        // At most two presents queued: the game runs at most two frames ahead of the replay.
        static uint64_t queued[2] = {};
        static int next_slot = 0;
        const auto wait_from = delivery.enabled || slow_frames.on ? plat::monotonic_ns() : 0;
        worker_wait(queued[next_slot]);
        if (delivery.enabled) delivery.worker += plat::monotonic_ns()-wait_from;
        if (slow_frames.on) slow_frames.worker_wait += plat::monotonic_ns() - wait_from;
        if (int(c.x[2]) >= 0 && size_t(c.x[2]) < w->textures.size()) {
            uint64_t texture = w->textures[size_t(c.x[2])];
            std::array<int32_t, 4> crop{w->crop[0], w->crop[1], w->crop[2], w->crop[3]};
            const auto measurement_present=g_presents.load()+1;
            queued[next_slot] = worker_run([texture, crop, measurement_present] {
                measurement::Context context(0,measurement_present);
                measurement::Scope measured("present-job",measurement_present);
                gpu_present(texture, crop.data());
            });
            next_slot ^= 1;
        }
        g_upcoming.alone = g_upcoming.submits == 1 ? g_upcoming.alone + 1 : 0, g_upcoming.submits = 0;
        g_upcoming.texture = 0;  // until the next acquire
        const uint64_t paced_from = tween::enabled() ? plat::monotonic_ns() : 0;
        pace_present(w->interval);
        if (paced_from) tween::frame_done(plat::monotonic_ns() - paced_from);
    }
    work_from = plat::monotonic_ns();
    uint64_t n = ++g_presents;
    uw_scan(n);
    uw_cameras(n);
    tl("present<", n);
    if (g_tl_from != UINT64_MAX && n == g_tl_from + 8) {
        uint64_t cnt = std::min<uint64_t>(g_tl_n.load(), 2048), t0 = g_tl[0].ns;
        for (uint64_t k = 0; k < cnt; k++)
            log("timeline: %9.3f ms  t%lld  %s %llu", double(g_tl[k].ns - t0) / 1e6, (long long)g_tl[k].tid, g_tl[k].what,
                (unsigned long long)g_tl[k].arg);
    }
    if (n == 1 || (n & (n - 1)) == 0) log("nvn: present #%llu (texture %d)", (unsigned long long)n, int(c.x[2]));
    g_frame++;
}

// (NVNwindow*, int x, int y, int width, int height): the part of the window textures shown. In handheld mode
// (NX_HANDHELD) the game renders 1280x720 into its 1920x1080 window textures and crops to it.
void WindowSetCrop(CPU& c) {
    if (auto* w = get<Window>(c.x[0])) {
        int32_t v[4] = {int32_t(c.x[1]), int32_t(c.x[2]), int32_t(c.x[3]), int32_t(c.x[4])};
        uw_crop(v);  // NX_ULTRAWIDE
        if (std::memcmp(v, w->crop, sizeof v) != 0) {
            static int logged = 0;
            if (logged++ < 20) log("nvn: window crop %d,%d %dx%d", v[0], v[1], v[2], v[3]);
            std::memcpy(w->crop, v, sizeof v);
        }
    }
}

}  // namespace

NX_HLE("nvnWindowSetCrop", WindowSetCrop);
NX_HLE("nvnCommandBufferFenceSync", CommandBufferFenceSync);
NX_HLE("nvnSyncInitialize", SyncInitialize);
NX_HLE("nvnSyncFinalize", SyncFinalize);
NX_HLE("nvnSyncWait", SyncWait);
NX_HLE("nvnQueueInitialize", QueueInitialize);
NX_HLE("nvnQueueFinalize", QueueFinalize);
NX_HLE("nvnQueueSubmitCommands", QueueSubmitCommands);
NX_HLE("nvnQueueFlush", QueueFlush);
NX_HLE("nvnQueueFinish", QueueFinish);
NX_HLE("nvnQueueFenceSync", QueueFenceSync);
NX_HLE("nvnQueueWaitSync", QueueWaitSync);
NX_HLE("nvnQueuePresentTexture", QueuePresentTexture);
NX_HLE("nvnQueueAcquireTexture",QueueAcquireTexture);
NX_HLE("nvnWindowInitialize", WindowInitialize);
NX_HLE("nvnWindowFinalize", WindowFinalize);
NX_HLE("nvnWindowAcquireTexture", WindowAcquireTexture);
NX_HLE("nvnWindowGetNumTextures", WindowGetNumTextures);
NX_HLE("nvnWindowGetNumActiveTextures", WindowGetNumActiveTextures);
NX_HLE("nvnWindowSetNumActiveTextures", WindowSetNumActiveTextures);
NX_HLE("nvnWindowGetPresentInterval", WindowGetPresentInterval);
NX_HLE("nvnWindowSetPresentInterval", WindowSetPresentInterval);

}  // namespace nx::nvn
