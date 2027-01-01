// SPDX-License-Identifier: GPL-3.0-or-later
// In-between frames (nvn_tween.h): the pictures of a game step are drawn one right after the other, and shown evenly
// spread over the step. gpu_present draws each into its swapchain image and hands it over here; a thread gives it to
// the display when its time has come. The replay goes on meanwhile: it does not wait for a picture's time.
//
// That thread and the replaying one then both use the queue and the swapchain, which Vulkan leaves to us to serialize.
//
// NX_SUBMIT_THREAD=1: vkQueueSubmit goes to a thread too. With many command buffers and a busy GPU the driver holds a
// submit for 1 to 2 ms, four times a step. The callers see it as a slower GPU. Order is kept: one queue, one thread, and a
// present waits until the submits before it went out. So does a wait for a fence, for the submit that signals it: Vulkan
// does not allow a fence to be used elsewhere while it is being submitted. A wait begun before a new fence's first submit
// never ended on AMD's Windows driver: two of three race loads hung.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "nvn_pacer.h"
#include "nvn_tween.h"
#include "platform.h"

namespace nx::nvn::pacer {

using namespace nx::vk;

namespace {
// The queue, for one thread at a time. A present goes before submits that wait too: with a plain mutex the submit thread
// took it again and again, and pictures were shown seconds after they were drawn.
class QueueLock {
public:
    void lock() {
        std::unique_lock lk(m_);
        free_.wait(lk, [&] { return !held_ && !presents_; });
        held_ = true;
    }
    void lock_present() {
        std::unique_lock lk(m_);
        presents_++;
        free_.wait(lk, [&] { return !held_; });
        presents_--, held_ = true;
    }
    void unlock() {
        {
            std::lock_guard lk(m_);
            held_ = false;
        }
        free_.notify_all();
    }

private:
    std::mutex m_;
    std::condition_variable free_;
    bool held_ = false;
    uint32_t presents_ = 0;
} g_queue_lock;
std::mutex g_swapchain_lock;
PFN_vkQueueSubmit real_submit = nullptr;
PFN_vkQueuePresentKHR real_present = nullptr;
PFN_vkQueueWaitIdle real_queue_idle = nullptr;
PFN_vkDeviceWaitIdle real_device_idle = nullptr;
PFN_vkWaitForFences real_wait_fences = nullptr;
PFN_vkGetFenceStatus real_fence_status = nullptr;
PFN_vkDestroyFence real_destroy_fence = nullptr;

// ---- NX_SUBMIT_THREAD ----
struct Submit {
    VkQueue queue;
    VkFence fence;
    bool info;  // false: a fence alone
    std::vector<VkCommandBuffer> cbs;
    std::vector<VkSemaphore> waits, signals;
    std::vector<VkPipelineStageFlags> stages;
};
std::mutex g_submit_lock;
std::condition_variable g_submit_more, g_submit_done;
std::deque<Submit> g_submits;
uint64_t g_submits_given = 0, g_submits_made = 0;  // under g_submit_lock
std::unordered_map<VkFence, uint64_t> g_fence_submit;  // the count given with the fence's last submit; the same lock
VkResult g_submit_result = VK_SUCCESS;             // the first failure, for the callers after it
bool g_submit_started = false;
std::atomic<uint64_t> g_submit_ns{0}, g_acquire_ns{0};  // the log

std::atomic<uint64_t> g_submit_longest{0}, g_submit_buffers{0}, g_submits_long{0};  // since the log before
std::atomic<uint64_t> g_submitting{0}, g_presenting_from{0};
std::atomic<int> g_submit_step{0};
struct Presented {
    uint32_t image;
    int result;
    uint64_t at;
} g_presented[8];  // for the log; under g_lock
uint64_t g_presented_count = 0;

bool submit_thread() {
    static const bool on = [] { const char* e = std::getenv("NX_SUBMIT_THREAD"); return e && e[0] == '1'; }();
    return on;
}

void run_submits() {
    plat::set_thread_name("nvn submit");
    for (;;) {
        Submit job;
        {
            std::unique_lock lk(g_submit_lock);
            g_submit_more.wait(lk, [] { return !g_submits.empty(); });
            job = std::move(g_submits.front()), g_submits.pop_front();
        }
        VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        si.commandBufferCount = uint32_t(job.cbs.size()), si.pCommandBuffers = job.cbs.data();
        si.waitSemaphoreCount = uint32_t(job.waits.size()), si.pWaitSemaphores = job.waits.data();
        si.pWaitDstStageMask = job.stages.data();
        si.signalSemaphoreCount = uint32_t(job.signals.size()), si.pSignalSemaphores = job.signals.data();
        const uint64_t t0 = plat::monotonic_ns();
        VkResult r;
        g_submitting = t0, g_submit_step = 1;
        {
            std::lock_guard lk(g_queue_lock);
            g_submit_step = 2;
            r = real_submit(job.queue, job.info ? 1 : 0, job.info ? &si : nullptr, job.fence);
        }
        g_submitting = 0;
        const uint64_t took = plat::monotonic_ns() - t0;
        g_submit_ns += took, g_submit_buffers += job.cbs.size();
        if (took > 4'000'000) g_submits_long++;
        if (took > g_submit_longest) g_submit_longest = took;  // this thread alone raises it
        if (r != VK_SUCCESS) log("nvn/vk: vkQueueSubmit failed (%d) on its thread", int(r));
        {
            std::lock_guard lk(g_submit_lock);
            g_submits_made++;
            if (r != VK_SUCCESS && g_submit_result == VK_SUCCESS) g_submit_result = r;
        }
        g_submit_done.notify_all();
    }
}

// Until the submits up to `count` went out. One the driver holds for good is said in the log: no fence's time limit runs yet.
void submits_out(uint64_t count) {
    for (;;) {
        {
            std::unique_lock lk(g_submit_lock);
            if (g_submit_done.wait_for(lk, std::chrono::seconds(5), [&] { return g_submits_made >= count; })) return;
        }
        log_state("a submit has not gone out for 5 s");
    }
}
uint64_t submits_given() {
    std::lock_guard lk(g_submit_lock);
    return g_submits_given;
}
void all_submits_out() {
    if (submit_thread()) submits_out(submits_given());
}

VKAPI_ATTR VkResult VKAPI_CALL submit(VkQueue q, uint32_t n, const VkSubmitInfo* s, VkFence f) {
    if (submit_thread() && n <= 1 && !(n && s->pNext)) {
        Submit job{q, f, n == 1, {}, {}, {}, {}};
        if (n) {
            job.cbs.assign(s->pCommandBuffers, s->pCommandBuffers + s->commandBufferCount);
            job.waits.assign(s->pWaitSemaphores, s->pWaitSemaphores + s->waitSemaphoreCount);
            job.stages.assign(s->pWaitDstStageMask, s->pWaitDstStageMask + s->waitSemaphoreCount);
            job.signals.assign(s->pSignalSemaphores, s->pSignalSemaphores + s->signalSemaphoreCount);
        }
        {
            std::lock_guard lk(g_submit_lock);
            if (g_submit_result != VK_SUCCESS) return g_submit_result;
            if (!g_submit_started) g_submit_started = true, std::thread(run_submits).detach();
            g_submits.push_back(std::move(job)), g_submits_given++;
            if (f) g_fence_submit[f] = g_submits_given;
        }
        g_submit_more.notify_one();
        return VK_SUCCESS;
    }
    all_submits_out();
    std::lock_guard lk(g_queue_lock);
    return real_submit(q, n, s, f);
}
// Until the submits that signal these went out.
void fences_out(uint32_t n, const VkFence* fences) {
    if (!submit_thread()) return;
    uint64_t count = 0;
    {
        std::lock_guard lk(g_submit_lock);
        for (uint32_t k = 0; k < n; k++)
            if (const auto f = g_fence_submit.find(fences[k]); f != g_fence_submit.end()) count = std::max(count, f->second);
    }
    submits_out(count);
}
VKAPI_ATTR VkResult VKAPI_CALL wait_fences(VkDevice d, uint32_t n, const VkFence* fences, VkBool32 all, uint64_t timeout) {
    fences_out(n, fences);
    return real_wait_fences(d, n, fences, all, timeout);
}
VKAPI_ATTR VkResult VKAPI_CALL fence_status(VkDevice d, VkFence f) {
    fences_out(1, &f);
    return real_fence_status(d, f);
}
VKAPI_ATTR void VKAPI_CALL destroy_fence(VkDevice d, VkFence f, const VkAllocationCallbacks* a) {
    fences_out(1, &f);
    {
        std::lock_guard lk(g_submit_lock);
        g_fence_submit.erase(f);
    }
    real_destroy_fence(d, f, a);
}
VKAPI_ATTR VkResult VKAPI_CALL queue_idle(VkQueue q) {
    all_submits_out();
    std::lock_guard lk(g_queue_lock);
    return real_queue_idle(q);
}
VKAPI_ATTR VkResult VKAPI_CALL device_idle(VkDevice d) {
    all_submits_out();
    std::lock_guard lk(g_queue_lock);
    return real_device_idle(d);
}

struct Picture {
    VkQueue queue;
    VkSwapchainKHR swapchain;
    uint32_t image;
    VkSemaphore drawn;
    uint64_t step;
    uint64_t after;  // submits given before it: the one that draws it is among them
    uint64_t given;  // when
};
std::mutex g_lock;
std::condition_variable g_more, g_empty, g_shown;
std::deque<Picture> g_pictures;
bool g_busy = false, g_started = false;
std::atomic<int> g_result{VK_SUCCESS};

// A picture up to 4 ms late keeps its time (tween::Schedule): the driver holds the queue that long for a submit, and with
// time begun anew after each such picture 8 players at 4K lost up to 120 ms in 600 of them. NX_PACER_BEHIND=<us>; 0: as before.
uint64_t behind_ns() {
    static const uint64_t n = [] { const char* e = std::getenv("NX_PACER_BEHIND"); return (e ? std::strtoull(e, nullptr, 10) : 4000) * 1000; }();
    return n;
}

void run() {
    plat::set_thread_name("nvn pacer");
    tween::Schedule schedule;
    for (;;) {
        Picture p;
        {
            std::unique_lock lk(g_lock);
            g_busy = false;
            g_shown.notify_all();
            if (g_pictures.empty()) g_empty.notify_all();
            g_more.wait(lk, [] { return !g_pictures.empty(); });
            p = g_pictures.front(), g_pictures.pop_front(), g_busy = true;
        }
        const uint64_t now = plat::monotonic_ns(), planned = schedule.last + p.step - p.step / 256, due = schedule.next(now, p.step, behind_ns());
        static uint64_t slips = 0, slipped = 0, for_submit = 0, for_queue = 0, in_present = 0, close = 0, before = 0;
        if (due > planned && due - planned < 100'000'000) slips++, slipped += due - planned;
        if (due > now) plat::sleep_ns(int64_t(due - now));
        const uint64_t t0 = plat::monotonic_ns();
        submits_out(p.after);
        const uint64_t t1 = plat::monotonic_ns();
        uint64_t t2 = t1;
        VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
        pi.waitSemaphoreCount = 1, pi.pWaitSemaphores = &p.drawn;
        pi.swapchainCount = 1, pi.pSwapchains = &p.swapchain, pi.pImageIndices = &p.image;
        VkResult r;
        {
            g_queue_lock.lock_present();
            std::lock_guard queue(g_queue_lock, std::adopt_lock);
            std::lock_guard lk(g_swapchain_lock);  // the queue first: acquire holds this one only for a call that does not wait
            g_presenting_from = t2 = plat::monotonic_ns();
            r = real_present(p.queue, &pi);
            g_presenting_from = 0;
        }
        if (r != VK_SUCCESS) g_result = r;
        {
            std::lock_guard lk(g_lock);
            g_presented[g_presented_count++ % 8] = {p.image, int(r), plat::monotonic_ns()};
        }
        plat::frame_presented();
        static uint32_t n = 0;
        static uint64_t since = 0, waited = 0, longest = 0;
        const uint64_t shown = plat::monotonic_ns();
        for_submit += t1 - t0, for_queue += t2 - t1, in_present += shown - t2;
        if (t2 - before < 2'000'000) close++;  // so soon after the one before that the screen may skip one
        before = t2;
        waited += shown - p.given, longest = std::max(longest, shown - p.given);
        if (!since) since = shown, n = 0, waited = longest = 0;
        else if (++n % 600 == 0) {
            auto each = [](std::atomic<uint64_t>& ns) { return double(ns.exchange(0)) / 1e6 / 600; };
            const double a = each(g_acquire_ns), s = each(g_submit_ns);
            log("nvn pacer: over 600 pictures: %.1f shown a second, %.1f ms after they were handed over (%.1f at most); each: waited "
                "%.2f ms for a screen image, %.2f ms in vkQueueSubmit on its own thread%s",
                600e9 / double(shown - since), double(waited) / 6e8, double(longest) / 1e6, a, s, submit_thread() ? "" : " (off)");
            log("nvn pacer: of those 600: %llu late, %.1f ms lost in all, %llu close behind another; each: %.2f ms for its submit, %.2f for the "
                "queue, %.2f in the present; submits: %.1f ms at most, %llu over 4 ms, %.0f command buffers a picture",
                (unsigned long long)slips, double(slipped) / 1e6, (unsigned long long)close, double(for_submit) / 6e8, double(for_queue) / 6e8,
                double(in_present) / 6e8, double(g_submit_longest.exchange(0)) / 1e6, (unsigned long long)g_submits_long.exchange(0),
                double(g_submit_buffers.exchange(0)) / 600);
            slips = slipped = for_submit = for_queue = in_present = close = 0;
            since = shown, waited = longest = 0;
        }
    }
}
}  // namespace

void install() {
    if (real_submit) return;
    real_submit = p_vkQueueSubmit, real_present = p_vkQueuePresentKHR;
    real_queue_idle = p_vkQueueWaitIdle, real_device_idle = p_vkDeviceWaitIdle;
    real_wait_fences = p_vkWaitForFences, real_fence_status = p_vkGetFenceStatus, real_destroy_fence = p_vkDestroyFence;
    p_vkWaitForFences = wait_fences, p_vkGetFenceStatus = fence_status, p_vkDestroyFence = destroy_fence;
    p_vkQueueSubmit = submit, p_vkQueueWaitIdle = queue_idle, p_vkDeviceWaitIdle = device_idle;
}

uint32_t most_waiting() {
    static const uint32_t n = [] { const char* e = std::getenv("NX_PICTURES_WAIT"); const int v = e ? std::atoi(e) : 0; return v > 0 && v < 12 ? uint32_t(v) : tween::most(); }();
    return n;
}

VkResult acquire(VkDevice device, VkSwapchainKHR swapchain, VkSemaphore semaphore, uint32_t* image) {
    // Never waiting inside the call: the image it waits for may be freed by a present that needs the swapchain.
    // Nor may the queue wait for the image: it can be on the screen still, and the present that takes it off would come
    // behind that wait on the same queue. Full screen with another window in front stopped so. The fence is waited for
    // here, so what is queued with `semaphore` can run at once. One thread at a time (the GPU lock).
    static VkFence ready = VK_NULL_HANDLE;
    if (!ready) {
        const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (const VkResult r = p_vkCreateFence(device, &fi, nullptr, &ready); r != VK_SUCCESS) return r;
    }
    const uint64_t from = plat::monotonic_ns();
    {
        // A step's pictures may wait to be shown, no more. The driver does not see to it: it gave images again that were
        // still waiting here, hundreds at a time, until one never came free.
        std::unique_lock lk(g_lock);
        while (!g_shown.wait_for(lk, std::chrono::seconds(2), [] { return g_pictures.size() + g_busy < most_waiting(); })) {
            lk.unlock();
            log_state("no picture was shown for 2 s");
            lk.lock();
        }
    }
    for (;;) {
        VkResult r;
        {
            std::lock_guard lk(g_swapchain_lock);
            r = p_vkAcquireNextImageKHR(device, swapchain, 0, semaphore, ready, image);
        }
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR) {
            VkResult w;
            while ((w = p_vkWaitForFences(device, 1, &ready, VK_TRUE, 2'000'000'000ull)) == VK_TIMEOUT)
                log("nvn/vk: screen image %u is not free after %.0f s", *image, double(plat::monotonic_ns() - from) / 1e9), log_state("a screen image is not free");
            if (w == VK_SUCCESS) w = p_vkResetFences(device, 1, &ready);
            g_acquire_ns += plat::monotonic_ns() - from;
            return w == VK_SUCCESS ? r : w;
        }
        if (r != VK_NOT_READY && r != VK_TIMEOUT) return r;
        if (plat::monotonic_ns() - from > 2'000'000'000ull) return r;
        plat::sleep_ns(200'000);
    }
}

void present(VkQueue queue, VkSwapchainKHR swapchain, uint32_t image, VkSemaphore drawn, uint64_t step) {
    const uint64_t after = submits_given();
    {
        std::lock_guard lk(g_lock);
        if (!g_started) g_started = true, std::thread(run).detach();
        g_pictures.push_back({queue, swapchain, image, drawn, step, after, plat::monotonic_ns()});
    }
    g_more.notify_one();
}

void drain() {
    std::unique_lock lk(g_lock);
    if (g_started) g_empty.wait(lk, [] { return g_pictures.empty() && !g_busy; });
}

// Image and result of the presents made last, and how long ago.
std::string last_presents() {
    std::string out;
    std::lock_guard lk(g_lock);
    const uint64_t now = plat::monotonic_ns(), n = g_presented_count;
    for (uint64_t k = n < 8 ? 0 : n - 8; k < n; k++) {
        const Presented p = g_presented[k % 8];
        out += "image " + std::to_string(p.image) + " " + std::to_string(p.result) + " " + std::to_string((now - p.at) / 1'000'000) + " ms ago" + (k + 1 < n ? ", " : "");
    }
    return out;
}

void log_state(const char* when) {
    const uint64_t now = plat::monotonic_ns(), s = g_submitting, p = g_presenting_from;
    uint64_t given, made;
    VkResult r;
    {
        std::lock_guard lk(g_submit_lock);
        given = g_submits_given, made = g_submits_made, r = g_submit_result;
    }
    size_t waiting;
    bool busy;
    {
        std::lock_guard lk(g_lock);
        waiting = g_pictures.size(), busy = g_busy;
    }
    log("nvn pacer: %s: %llu submits given, %llu made, result %d; one under way for %.1f ms (%s); a present under way for %.1f ms, "
        "%zu pictures wait, %s; the last presents: %s",
        when, (unsigned long long)given, (unsigned long long)made, int(r), s ? double(now - s) / 1e6 : 0.0,
        g_submit_step == 1 ? "waits for the queue" : "in the driver", p ? double(now - p) / 1e6 : 0.0, waiting,
        busy ? "one in hand" : "none in hand", last_presents().c_str());
}

// The stress test of the rule above. False: with the waits as they are; true: as they were when race loads hung.
uint32_t lost_waits_for_probe(VkDevice device, VkQueue queue, uint32_t rounds, bool unguarded) {
    VkFence f = VK_NULL_HANDLE;
    const VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    uint32_t lost = 0;
    for (uint32_t k = 0; k < rounds && lost < 5; k++) {
        if (k % 4 == 0) {  // its first submit is the one that matters most
            if (f) p_vkDestroyFence(device, f, nullptr);
            if (p_vkCreateFence(device, &fi, nullptr, &f) != VK_SUCCESS) return UINT32_MAX;
        }
        const VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        p_vkResetFences(device, 1, &f);
        if (p_vkQueueSubmit(queue, 1, &si, f) != VK_SUCCESS) return UINT32_MAX;
        for (volatile uint32_t spin = k % 997 * 4; spin; spin = spin - 1) {}  // the wait begins at any point of the submit
        const VkResult r = (unguarded ? real_wait_fences : p_vkWaitForFences)(device, 1, &f, VK_TRUE, 500'000'000ull);
        if (r != VK_SUCCESS) lost++, log("nvn pacer probe: round %u: %d", k, int(r)), p_vkQueueWaitIdle(queue);
    }
    p_vkQueueWaitIdle(queue);
    if (f) p_vkDestroyFence(device, f, nullptr);
    return lost;
}

VkResult take_result() { return VkResult(g_result.exchange(VK_SUCCESS)); }

}  // namespace nx::nvn::pacer
