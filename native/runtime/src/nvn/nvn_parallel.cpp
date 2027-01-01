// SPDX-License-Identifier: GPL-3.0-or-later
// The jobs, workers and stored commands of NX_PARALLEL_REPLAY (nvn_parallel.h).
//
// Shared state, and why each part is safe:
//   - upload memory, dedup, written ranges, image layouts, passes, conditions, counters: only the planner touches them,
//     in the submit's order. A worker writes only the bytes of copies handed to it, each to a place of its own.
//   - guest memory: a planned copy reads it later than the serial replay does. Whatever changes guest bytes during a
//     submit (inline uniform updates, write-backs of an earlier submit retired half way) calls before_guest_write first.
//     It compares host addresses, so the same memory under two GPU addresses is one range.
//   - descriptor sets, command buffers: from pools of the worker's own, one per slot, reset when the slot is retired.
//   - pipelines, shader modules: pipeline_mutex. Program layouts are never freed and only made by the planner.
#include "nvn_parallel.h"
#include "nvn_plan_fast.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <memory>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

#include "nvn_tween.h"
#include "nvn_ultrawide.h"
#include "platform.h"

namespace nx::nvn::parallel {

using namespace nx::vk;

namespace {

constexpr uint32_t kSlots = kFrameSlots, kParts = 8;  // as nvn_frames.cpp
constexpr uint32_t kMostWorkers = 16;
constexpr uint32_t kJobDraws = 64, kJobCommands = 1500;  // a job ends at the first gap between passes after either
constexpr uint64_t kSmallCopy = 512;                     // smaller copies are made at once: handing them over costs more

// ---- the driver's functions behind the storing ones ---------------------------------------------------------------
#define NX_PARALLEL_COMMANDS(X)                                                                                       \
    X(BeginConditionalRenderingEXT) X(EndConditionalRenderingEXT) X(BeginQuery) X(EndQuery) X(BeginRendering)          \
    X(EndRendering) X(BeginRenderPass) X(EndRenderPass) X(BindDescriptorSets) X(BindIndexBuffer) X(BindPipeline)       \
    X(BindVertexBuffers) X(BlitImage) X(ClearAttachments) X(ClearColorImage) X(ClearDepthStencilImage) X(CopyBuffer)   \
    X(CopyBufferToImage) X(CopyImage) X(CopyImageToBuffer) X(CopyQueryPoolResults) X(Dispatch) X(DispatchIndirect)     \
    X(Draw) X(DrawIndexed) X(FillBuffer) X(PipelineBarrier) X(PushConstants) X(ResetQueryPool) X(SetBlendConstants)    \
    X(SetDepthBias) X(SetScissor) X(SetStencilCompareMask) X(SetStencilReference) X(SetStencilWriteMask)               \
    X(SetViewport) X(UpdateBuffer) X(WriteTimestamp)
struct Real {
#define X(name) PFN_vkCmd##name name = nullptr;
    NX_PARALLEL_COMMANDS(X)
#undef X
} real;

// ---- jobs ----------------------------------------------------------------------------------------------------------
struct Copy {
    uint8_t* to;
    const uint8_t* from;
    uint32_t size, padded;
};
void make(const Copy& c) {
    std::memcpy(c.to, c.from, c.size);
    if (c.padded > c.size) std::memset(c.to + c.size, 0, c.padded - c.size);
}
// Upload memory may be write-combined: the bytes leave this core before another one queues the commands that read them.
void copies_visible() {
#if defined(__x86_64__) || defined(_M_X64)
    _mm_sfence();
#elif defined(__aarch64__)
    __asm__ volatile("dmb st" ::: "memory");
#endif
}

struct Op {
    Op* next;
    RunFn run;
};

struct Job {
    std::vector<std::unique_ptr<uint64_t[]>> blocks;
    std::vector<size_t> block_size;
    size_t block = 0, used = 0;
    Op *first = nullptr, *last = nullptr;
    std::vector<Copy> copies;
    const PipelineKey* key = nullptr;  // the last draw's
    uint32_t draws = 0, commands = 0;
    bool first_run = false;  // first_run_only
    // What a worker leaves behind, read after `done`.
    VkCommandBuffer cb = VK_NULL_HANDLE;
    uint32_t failed = 0;
    std::exception_ptr error;
    std::atomic<uint32_t> copying{0};  // 0 not begun, 1 someone makes them, 2 made
    std::atomic<bool> done{false};

    void* take(size_t bytes) {
        bytes = (bytes + 7) & ~size_t(7);
        while (block < blocks.size() && used + bytes > block_size[block]) block++, used = 0;
        if (block == blocks.size()) {
            const size_t size = std::max<size_t>(bytes, 256 * 1024);
            blocks.emplace_back(new uint64_t[size / 8]), block_size.push_back(size), used = 0;
        }
        void* p = reinterpret_cast<uint8_t*>(blocks[block].get()) + used;
        used += bytes;
        return p;
    }
    void clear() {
        block = used = 0, first = last = nullptr, copies.clear(), key = nullptr, draws = commands = 0;
        cb = VK_NULL_HANDLE, failed = 0, error = nullptr;
        copying.store(0, std::memory_order_relaxed), done.store(false, std::memory_order_relaxed);
    }
    bool empty() const { return !first && copies.empty(); }
    // Made by whoever comes first, a worker or the planner before it changes guest memory; the other waits.
    void make_copies() {
        uint32_t none = 0;
        if (copying.compare_exchange_strong(none, 1, std::memory_order_acquire)) {
            for (const Copy& c : copies) make(c);
            copies_visible();
            copying.store(2, std::memory_order_release);
        }
        while (copying.load(std::memory_order_acquire) != 2) plat::yield();
    }
};

// ---- workers -------------------------------------------------------------------------------------------------------
struct SlotPools {
    VkCommandPool commands = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> cbs;
    size_t cbs_used = 0;
    std::vector<VkDescriptorPool> sets;
    size_t sets_used = 0;  // pools with sets in them
};
struct Worker {
    std::unique_ptr<replay::DrawContext> ctx = std::make_unique<replay::DrawContext>();
    SlotPools slots[kSlots];
    uint64_t serial = 0;  // the submit its set cache is for
    using Key = ByteKey<sizeof(PipelineKey)>;
    std::unordered_map<Key, VkPipeline, ByteKeyHash> pipelines;
    const std::pair<const Key, VkPipeline>* last_pipeline = nullptr;
    uint64_t busy_ns = 0;
};

// Never freed: the threads outlive static destructors, as the janitor's (nvn_janitor.cpp).
struct Pool {
    std::mutex lock;
    std::condition_variable work, done;
    std::vector<Job*> jobs;  // this submit's, in order; workers read entries below `published`
    size_t published = 0, taken = 0;
    uint32_t idle = 0, active = 0, threads = 0;
    bool waiting = false;    // the planner sleeps until a job is done
    std::unique_ptr<Worker> workers[kMostWorkers + 1];  // the last one: the planner, helping while it waits
} & g_pool = *new Pool;

// The planner's.
std::vector<std::unique_ptr<Job>> g_free;
size_t g_free_used = 0;
Job* g_open = nullptr;
bool g_active = false, g_installed = false, g_off = false;
bool g_first_run = false;
int g_scopes = 0;  // passes, queries and conditional ranges begun and not ended
size_t g_part_end[kParts] = {};
uint32_t g_slot = 0, g_family = 0;
uint64_t g_serial = 0;
std::mutex g_pipelines;
std::mutex g_workers_lock;  // g_pool.workers' pointers: new ones, and reset_slot on the janitor thread
uint8_t g_handles[kSlots][kParts];

struct Counts {
    uint64_t submits = 0, jobs = 0, draws = 0, commands = 0, copies = 0, copy_bytes = 0, forced = 0, wait_ns = 0;
} g_counts;

// Pages (4 KB, hashed) some planned copy of this submit reads: a guest write that meets none need not look further.
uint64_t g_pages[1024];
template <typename F>
void each_page(const uint8_t* p, uint64_t size, F&& f) {
    for (uint64_t page = uintptr_t(p) >> 12, end = (uintptr_t(p) + size - 1) >> 12; page <= end; page++)
        if (f(uint32_t(page * 0x9E3779B97F4A7C15ull >> 48))) return;
}
struct Hot {
    const uint8_t* p;
    uint64_t size, serial;
};
std::vector<Hot> g_hot;  // ranges inline updates wrote in the last submits

VkDescriptorPool small_descriptor_pool() {
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16384},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4096},
                                    {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 16384},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 256},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 128},
                                    {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 128},
                                    {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 16384}};
    VkDescriptorPoolCreateInfo ci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    ci.maxSets = 4096, ci.poolSizeCount = uint32_t(std::size(sizes)), ci.pPoolSizes = sizes;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    if (p_vkCreateDescriptorPool(vk_device(), &ci, nullptr, &pool) != VK_SUCCESS)
        throw std::runtime_error("parallel replay: no descriptor pool");
    return pool;
}

VkDescriptorSet worker_set(void* worker, VkDescriptorSetLayout layout) {
    SlotPools& s = static_cast<Worker*>(worker)->slots[g_slot];
    if (!s.sets_used) s.sets_used = 1;
    for (bool fresh = false;;) {
        if (s.sets.size() < s.sets_used) s.sets.push_back(small_descriptor_pool()), fresh = true;
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = s.sets[s.sets_used - 1], ai.descriptorSetCount = 1, ai.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        if (p_vkAllocateDescriptorSets(vk_device(), &ai, &set) == VK_SUCCESS) return set;
        if (fresh) throw std::runtime_error("parallel replay: a new descriptor pool gave no set");
        s.sets_used++;  // that pool is full: the next one, made if there is none
    }
}

VkCommandBuffer worker_commands(Worker& w) {
    SlotPools& s = w.slots[g_slot];
    if (!s.commands) {
        VkCommandPoolCreateInfo ci{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        ci.queueFamilyIndex = g_family;
        if (p_vkCreateCommandPool(vk_device(), &ci, nullptr, &s.commands) != VK_SUCCESS)
            throw std::runtime_error("parallel replay: no command pool");
    }
    if (s.cbs_used == s.cbs.size()) {
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = s.commands, ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, ai.commandBufferCount = 1;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        if (p_vkAllocateCommandBuffers(vk_device(), &ai, &cb) != VK_SUCCESS)
            throw std::runtime_error("parallel replay: no command buffer");
        s.cbs.push_back(cb);
    }
    VkCommandBuffer cb = s.cbs[s.cbs_used++];
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = tween::g_active ? VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT : VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (p_vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) throw std::runtime_error("parallel replay: vkBeginCommandBuffer");
    return cb;
}

void forget(replay::DrawContext& ctx) { ctx.bound = replay::Bound{}, replay::sets_unbound(ctx); }

void execute(Job& job, Worker& w) {
    const uint64_t t0 = plat::monotonic_ns();
    try {
        job.make_copies();
        replay::DrawContext& ctx = *w.ctx;
        if (w.serial != g_serial) {  // the sets of its last submit are not this one's
            w.serial = g_serial;
            ctx.sets.generation++, ctx.sets.used = 0, ctx.sets.arena.clear();
            ctx.sets.allocate = worker_set, ctx.sets.allocator = &w;
        }
        forget(ctx);
        const VkCommandBuffer cb = worker_commands(w);
        Exec x{cb, ctx};
        for (const Op* op = job.first; op; op = op->next) op->run(x, op + 1);
        if (p_vkEndCommandBuffer(cb) != VK_SUCCESS) throw std::runtime_error("parallel replay: vkEndCommandBuffer");
        job.cb = cb, job.failed = x.failed;
    } catch (...) {
        job.error = std::current_exception();
    }
    w.busy_ns += plat::monotonic_ns() - t0;
}

void finish(Job& job) {
    bool wake;
    {
        std::lock_guard lk(g_pool.lock);
        job.done.store(true, std::memory_order_release);
        wake = g_pool.waiting;
    }
    if (wake) g_pool.done.notify_one();
}

void run_worker(uint32_t index) {
    plat::set_thread_name("nvn replay worker");
    Pool& p = g_pool;
    for (;;) {
        Job* job;
        {
            std::unique_lock lk(p.lock);
            while (index >= p.active || p.taken >= p.published) p.idle++, p.work.wait(lk), p.idle--;
            job = p.jobs[p.taken++];
        }
        execute(*job, *p.workers[index]);
        finish(*job);
    }
}

Job& open_job() {
    if (g_open) return *g_open;
    if (g_free_used == g_free.size()) g_free.push_back(std::make_unique<Job>());
    g_open = g_free[g_free_used++].get();
    g_open->clear();
    g_open->first_run = g_first_run;
    return *g_open;
}

void cut() {
    if (!g_open || g_open->empty()) return;
    if (g_scopes) throw std::logic_error("parallel replay: a job ends inside a pass, query or condition");
    g_counts.jobs++, g_counts.draws += g_open->draws, g_counts.commands += g_open->commands;
    bool wake;
    {
        std::lock_guard lk(g_pool.lock);
        g_pool.jobs.push_back(g_open), g_pool.published++;
        wake = g_pool.idle != 0;
    }
    g_open = nullptr;
    if (wake) g_pool.work.notify_all();  // some of the sleepers may be out of use (set_workers)
}

// Until `job` is done, replaying the oldest jobs nobody took meanwhile.
void wait_for(const Job& job) {
    Pool& p = g_pool;
    if (job.done.load(std::memory_order_acquire)) return;
    const uint64_t t0 = plat::monotonic_ns();
    while (!job.done.load(std::memory_order_acquire)) {
        Job* mine = nullptr;
        {
            std::unique_lock lk(p.lock);
            if (p.taken < p.published) {
                mine = p.jobs[p.taken++];
            } else {
                p.waiting = true;
                p.done.wait(lk, [&] { return job.done.load(std::memory_order_acquire); });
                p.waiting = false;
            }
        }
        if (mine) execute(*mine, *p.workers[kMostWorkers]), mine->done.store(true, std::memory_order_release);
    }
    g_counts.wait_ns += plat::monotonic_ns() - t0;
}

void wait_all() {
    for (const Job* job : g_pool.jobs) wait_for(*job);
}

// The first job in order that failed, thrown on the planner once nothing runs any more.
void rethrow(size_t from, size_t to) {
    for (size_t k = from; k < to; k++)
        if (g_pool.jobs[k]->error) {
            wait_all();
            g_off = true;
            log("nvn/vk: parallel replay: job %zu failed", k);
            std::rethrow_exception(g_pool.jobs[k]->error);
        }
}

bool meets(const Copy& c, const uint8_t* p, uint64_t size) { return c.from < p + size && p < c.from + c.size; }

}  // namespace

// ---- storing commands ----------------------------------------------------------------------------------------------

void* arena(size_t size) { return open_job().take(size); }
void* push_raw(RunFn run, size_t size) {
    Job& job = open_job();
    Op* op = static_cast<Op*>(job.take(sizeof(Op) + size));
    *op = {nullptr, run};
    (job.last ? job.last->next : job.first) = op;
    job.last = op, job.commands++;
    return op + 1;
}
uint32_t* late_command(void (*run)(Exec&, uint32_t)) {
    auto* on = static_cast<uint32_t*>(arena(sizeof(uint32_t)));
    *on = 0;
    push([on, run](Exec& x) { if (*on) run(x, *on); });
    return on;
}
void count_draw() { open_job().draws++; }
const PipelineKey* last_key() { return open_job().key; }
const PipelineKey* keep_key(const PipelineKey& key) {
    Job& job = open_job();
    if (!job.key || std::memcmp(job.key, &key, sizeof key) != 0) {
        auto* copy = static_cast<PipelineKey*>(job.take(sizeof key));
        std::memcpy(copy, &key, sizeof key);  // padding too: it is compared byte for byte
        job.key = copy;
    }
    return job.key;
}

namespace {

void plain_structs(const void* next) {
    if (next) throw std::logic_error("parallel replay: a command with an extension chain");
}

// Commands whose arguments are all values. Forget: it changes graphics state that draws keep track of.
template <auto Member, bool Forget = false, typename... A>
VKAPI_ATTR void VKAPI_CALL values(VkCommandBuffer cb, A... a) {
    if (!is_virtual(cb)) return (real.*Member)(cb, a...);
    push([=](Exec& x) {
        (real.*Member)(x.cb, a...);
        if constexpr (Forget) forget(x.ctx);
    });
}
// The same outside passes, for commands that may touch what a pass wrote or read: passes that ended without a barrier get
// it first (nvn_draw_state.h).
template <auto Member, typename... A>
VKAPI_ATTR void VKAPI_CALL settled(VkCommandBuffer cb, A... a) {
    if (is_virtual(cb)) replay::pass_settle(cb);
    values<Member>(cb, a...);
}
// The same, opening or closing a scope no job may end in.
template <auto Member, int Scope, typename... A>
VKAPI_ATTR void VKAPI_CALL scope(VkCommandBuffer cb, A... a) {
    if (is_virtual(cb)) g_scopes += Scope;
    values<Member>(cb, a...);
}

VKAPI_ATTR void VKAPI_CALL begin_conditional(VkCommandBuffer cb, const VkConditionalRenderingBeginInfoEXT* i) {
    if (!is_virtual(cb)) return real.BeginConditionalRenderingEXT(cb, i);
    plain_structs(i->pNext), g_scopes++;
    push([i = *i](Exec& x) { real.BeginConditionalRenderingEXT(x.cb, &i); });
}
VKAPI_ATTR void VKAPI_CALL begin_rendering(VkCommandBuffer cb, const VkRenderingInfo* i) {
    if (!is_virtual(cb)) return real.BeginRendering(cb, i);
    plain_structs(i->pNext), g_scopes++;
    VkRenderingInfo r = *i;
    r.pColorAttachments = keep(i->pColorAttachments, i->colorAttachmentCount);
    r.pDepthAttachment = keep(i->pDepthAttachment, 1), r.pStencilAttachment = keep(i->pStencilAttachment, 1);
    push([r](Exec& x) { real.BeginRendering(x.cb, &r); });
}
VKAPI_ATTR void VKAPI_CALL begin_render_pass(VkCommandBuffer cb, const VkRenderPassBeginInfo* i, VkSubpassContents c) {
    if (!is_virtual(cb)) return real.BeginRenderPass(cb, i, c);
    plain_structs(i->pNext), g_scopes++;
    VkRenderPassBeginInfo r = *i;
    r.pClearValues = keep(i->pClearValues, i->clearValueCount);
    push([r, c](Exec& x) { real.BeginRenderPass(x.cb, &r, c); });
}
VKAPI_ATTR void VKAPI_CALL bind_sets(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipelineLayout layout, uint32_t first,
                                     uint32_t n, const VkDescriptorSet* sets, uint32_t noff, const uint32_t* offsets) {
    if (!is_virtual(cb)) return real.BindDescriptorSets(cb, point, layout, first, n, sets, noff, offsets);
    sets = keep(sets, n), offsets = keep(offsets, noff);
    push([=](Exec& x) {
        real.BindDescriptorSets(x.cb, point, layout, first, n, sets, noff, offsets);
        if (point == VK_PIPELINE_BIND_POINT_GRAPHICS) forget(x.ctx);
    });
}
VKAPI_ATTR void VKAPI_CALL bind_pipeline(VkCommandBuffer cb, VkPipelineBindPoint point, VkPipeline pipeline) {
    if (!is_virtual(cb)) return real.BindPipeline(cb, point, pipeline);
    push([=](Exec& x) {
        real.BindPipeline(x.cb, point, pipeline);
        if (point == VK_PIPELINE_BIND_POINT_GRAPHICS) forget(x.ctx);
    });
}
VKAPI_ATTR void VKAPI_CALL bind_vertex(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkBuffer* b, const VkDeviceSize* o) {
    if (!is_virtual(cb)) return real.BindVertexBuffers(cb, first, n, b, o);
    b = keep(b, n), o = keep(o, n);
    push([=](Exec& x) { real.BindVertexBuffers(x.cb, first, n, b, o), forget(x.ctx); });
}
VKAPI_ATTR void VKAPI_CALL set_viewport(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkViewport* v) {
    if (!is_virtual(cb)) return real.SetViewport(cb, first, n, v);
    v = keep(v, n);
    push([=](Exec& x) { real.SetViewport(x.cb, first, n, v), forget(x.ctx); });
}
VKAPI_ATTR void VKAPI_CALL set_scissor(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkRect2D* v) {
    if (!is_virtual(cb)) return real.SetScissor(cb, first, n, v);
    v = keep(v, n);
    push([=](Exec& x) { real.SetScissor(x.cb, first, n, v), forget(x.ctx); });
}
VKAPI_ATTR void VKAPI_CALL set_blend(VkCommandBuffer cb, const float v[4]) {
    if (!is_virtual(cb)) return real.SetBlendConstants(cb, v);
    v = keep(v, 4);
    push([v](Exec& x) { real.SetBlendConstants(x.cb, v), forget(x.ctx); });
}
VKAPI_ATTR void VKAPI_CALL blit(VkCommandBuffer cb, VkImage a, VkImageLayout la, VkImage b, VkImageLayout lb, uint32_t n,
                                const VkImageBlit* r, VkFilter f) {
    if (!is_virtual(cb)) return real.BlitImage(cb, a, la, b, lb, n, r, f);
    replay::pass_settle(cb);
    r = keep(r, n);
    push([=](Exec& x) { real.BlitImage(x.cb, a, la, b, lb, n, r, f); });
}
VKAPI_ATTR void VKAPI_CALL clear_attachments(VkCommandBuffer cb, uint32_t n, const VkClearAttachment* a, uint32_t m,
                                             const VkClearRect* r) {
    if (!is_virtual(cb)) return real.ClearAttachments(cb, n, a, m, r);
    a = keep(a, n), r = keep(r, m);
    push([=](Exec& x) { real.ClearAttachments(x.cb, n, a, m, r); });
}
VKAPI_ATTR void VKAPI_CALL clear_color(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearColorValue* v, uint32_t n,
                                       const VkImageSubresourceRange* r) {
    if (!is_virtual(cb)) return real.ClearColorImage(cb, i, l, v, n, r);
    replay::pass_settle(cb);
    v = keep(v, 1), r = keep(r, n);
    push([=](Exec& x) { real.ClearColorImage(x.cb, i, l, v, n, r); });
}
VKAPI_ATTR void VKAPI_CALL clear_depth(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearDepthStencilValue* v,
                                       uint32_t n, const VkImageSubresourceRange* r) {
    if (!is_virtual(cb)) return real.ClearDepthStencilImage(cb, i, l, v, n, r);
    replay::pass_settle(cb);
    v = keep(v, 1), r = keep(r, n);
    push([=](Exec& x) { real.ClearDepthStencilImage(x.cb, i, l, v, n, r); });
}
VKAPI_ATTR void VKAPI_CALL copy_buffer(VkCommandBuffer cb, VkBuffer a, VkBuffer b, uint32_t n, const VkBufferCopy* r) {
    if (!is_virtual(cb)) return real.CopyBuffer(cb, a, b, n, r);
    replay::pass_settle(cb);
    r = keep(r, n);
    push([=](Exec& x) { real.CopyBuffer(x.cb, a, b, n, r); });
}
VKAPI_ATTR void VKAPI_CALL copy_to_image(VkCommandBuffer cb, VkBuffer a, VkImage b, VkImageLayout l, uint32_t n,
                                         const VkBufferImageCopy* r) {
    if (!is_virtual(cb)) return real.CopyBufferToImage(cb, a, b, l, n, r);
    replay::pass_settle(cb);
    r = keep(r, n);
    push([=](Exec& x) { real.CopyBufferToImage(x.cb, a, b, l, n, r); });
}
VKAPI_ATTR void VKAPI_CALL copy_image(VkCommandBuffer cb, VkImage a, VkImageLayout la, VkImage b, VkImageLayout lb, uint32_t n,
                                      const VkImageCopy* r) {
    if (!is_virtual(cb)) return real.CopyImage(cb, a, la, b, lb, n, r);
    replay::pass_settle(cb);
    r = keep(r, n);
    push([=](Exec& x) { real.CopyImage(x.cb, a, la, b, lb, n, r); });
}
VKAPI_ATTR void VKAPI_CALL copy_from_image(VkCommandBuffer cb, VkImage a, VkImageLayout l, VkBuffer b, uint32_t n,
                                           const VkBufferImageCopy* r) {
    if (!is_virtual(cb)) return real.CopyImageToBuffer(cb, a, l, b, n, r);
    replay::pass_settle(cb);
    r = keep(r, n);
    push([=](Exec& x) { real.CopyImageToBuffer(x.cb, a, l, b, n, r); });
}
VKAPI_ATTR void VKAPI_CALL draw(VkCommandBuffer cb, uint32_t n, uint32_t instances, uint32_t first, uint32_t base) {
    if (!is_virtual(cb)) return real.Draw(cb, n, instances, first, base);
    push([=](Exec& x) {
        if (!x.skip_draw) real.Draw(x.cb, n, instances, first, base);
        x.skip_draw = false;
    });
}
VKAPI_ATTR void VKAPI_CALL draw_indexed(VkCommandBuffer cb, uint32_t n, uint32_t instances, uint32_t first, int32_t vertex,
                                        uint32_t base) {
    if (!is_virtual(cb)) return real.DrawIndexed(cb, n, instances, first, vertex, base);
    push([=](Exec& x) {
        if (!x.skip_draw) real.DrawIndexed(x.cb, n, instances, first, vertex, base);
        x.skip_draw = false;
    });
}
VKAPI_ATTR void VKAPI_CALL barrier(VkCommandBuffer cb, VkPipelineStageFlags from, VkPipelineStageFlags to, VkDependencyFlags f,
                                   uint32_t n, const VkMemoryBarrier* m, uint32_t nb, const VkBufferMemoryBarrier* b,
                                   uint32_t ni, const VkImageMemoryBarrier* i) {
    if (!is_virtual(cb)) return real.PipelineBarrier(cb, from, to, f, n, m, nb, b, ni, i);
    replay::pass_settle(cb);
    for (uint32_t k = 0; k < n; k++) plain_structs(m[k].pNext);
    for (uint32_t k = 0; k < nb; k++) plain_structs(b[k].pNext);
    for (uint32_t k = 0; k < ni; k++) plain_structs(i[k].pNext);
    m = keep(m, n), b = keep(b, nb), i = keep(i, ni);
    push([=](Exec& x) { real.PipelineBarrier(x.cb, from, to, f, n, m, nb, b, ni, i); });
}
VKAPI_ATTR void VKAPI_CALL push_constants(VkCommandBuffer cb, VkPipelineLayout l, VkShaderStageFlags s, uint32_t at, uint32_t n,
                                          const void* v) {
    if (!is_virtual(cb)) return real.PushConstants(cb, l, s, at, n, v);
    v = keep(static_cast<const uint8_t*>(v), n);
    push([=](Exec& x) { real.PushConstants(x.cb, l, s, at, n, v); });
}
VKAPI_ATTR void VKAPI_CALL update_buffer(VkCommandBuffer cb, VkBuffer b, VkDeviceSize at, VkDeviceSize n, const void* v) {
    if (!is_virtual(cb)) return real.UpdateBuffer(cb, b, at, n, v);
    replay::pass_settle(cb);
    v = keep(static_cast<const uint8_t*>(v), n);
    push([=](Exec& x) { real.UpdateBuffer(x.cb, b, at, n, v); });
}

void install() {
    if (g_installed) return;
    g_installed = true;
#define X(name) real.name = p_vkCmd##name;
    NX_PARALLEL_COMMANDS(X)
#undef X
    p_vkCmdBeginConditionalRenderingEXT = begin_conditional;
    p_vkCmdEndConditionalRenderingEXT = scope<&Real::EndConditionalRenderingEXT, -1>;
    p_vkCmdBeginQuery = scope<&Real::BeginQuery, 1>;
    p_vkCmdEndQuery = scope<&Real::EndQuery, -1>;
    p_vkCmdBeginRendering = begin_rendering;
    p_vkCmdEndRendering = scope<&Real::EndRendering, -1>;
    p_vkCmdBeginRenderPass = begin_render_pass;
    p_vkCmdEndRenderPass = scope<&Real::EndRenderPass, -1>;
    p_vkCmdBindDescriptorSets = bind_sets;
    p_vkCmdBindIndexBuffer = values<&Real::BindIndexBuffer, true>;
    p_vkCmdBindPipeline = bind_pipeline;
    p_vkCmdBindVertexBuffers = bind_vertex;
    p_vkCmdBlitImage = blit;
    p_vkCmdClearAttachments = clear_attachments;
    p_vkCmdClearColorImage = clear_color;
    p_vkCmdClearDepthStencilImage = clear_depth;
    p_vkCmdCopyBuffer = copy_buffer;
    p_vkCmdCopyBufferToImage = copy_to_image;
    p_vkCmdCopyImage = copy_image;
    p_vkCmdCopyImageToBuffer = copy_from_image;
    p_vkCmdCopyQueryPoolResults = settled<&Real::CopyQueryPoolResults>;
    p_vkCmdDispatch = settled<&Real::Dispatch>;
    p_vkCmdDispatchIndirect = settled<&Real::DispatchIndirect>;
    p_vkCmdDraw = draw;
    p_vkCmdDrawIndexed = draw_indexed;
    p_vkCmdFillBuffer = settled<&Real::FillBuffer>;
    p_vkCmdPipelineBarrier = barrier;
    p_vkCmdPushConstants = push_constants;
    p_vkCmdResetQueryPool = values<&Real::ResetQueryPool>;
    p_vkCmdSetBlendConstants = set_blend;
    p_vkCmdSetDepthBias = values<&Real::SetDepthBias, true>;
    p_vkCmdSetScissor = set_scissor;
    p_vkCmdSetStencilCompareMask = values<&Real::SetStencilCompareMask, true>;
    p_vkCmdSetStencilReference = values<&Real::SetStencilReference, true>;
    p_vkCmdSetStencilWriteMask = values<&Real::SetStencilWriteMask, true>;
    p_vkCmdSetViewport = set_viewport;
    p_vkCmdUpdateBuffer = update_buffer;
    p_vkCmdWriteTimestamp = values<&Real::WriteTimestamp>;
}

uint32_t wanted() {
    const char* e = std::getenv("NX_PARALLEL_REPLAY");
    const uint32_t n = e ? uint32_t(std::clamp(std::atoi(e), 0, int(kMostWorkers))) : 0;
    if (!n) return 0;
    const char* why = nullptr;
    const char* cache = std::getenv("NX_SET_CACHE");
    if (!pipelined()) why = "submits are waited for (NX_PIPELINED=0)";
    else if (replay::draw_slow(~0u)) why = "NX_DRAW_SLOW";
    else if (cache && cache[0] == '0') why = "NX_SET_CACHE=0";
    else if (replay::written_separate()) why = "NX_COMPUTE_SEPARATE";
    else if (std::getenv("NX_CB_RESET")) why = "NX_CB_RESET";
    else if (uw_on()) why = "NX_ULTRAWIDE";
    if (why) log("nvn/vk: parallel replay off: %s", why);
    else log("nvn/vk: parallel replay with %u workers (NX_PARALLEL_REPLAY)", n);
    return why ? 0 : n;
}
uint32_t& worker_setting() {
    static uint32_t count = wanted();
    return count;
}

}  // namespace

uint32_t workers() { return worker_setting(); }
void set_workers(uint32_t count) { worker_setting() = std::min(count, kMostWorkers), g_off = false; }

VkCommandBuffer handle(uint32_t slot, uint32_t part) { return reinterpret_cast<VkCommandBuffer>(&g_handles[slot][part]); }
bool is_virtual(VkCommandBuffer cb) { return uintptr_t(cb) - uintptr_t(&g_handles[0][0]) < sizeof g_handles; }

std::mutex& pipeline_mutex() { return g_pipelines; }
VkPipeline pipeline(Exec& x, const PipelineKey& key, const ProgramLayout& layout) {
    Worker& w = *static_cast<Worker*>(x.ctx.sets.allocator);
    if (w.last_pipeline && std::memcmp(w.last_pipeline->first.b, &key, sizeof key) == 0) return w.last_pipeline->second;
    Worker::Key k;
    std::memcpy(k.b, &key, sizeof key);
    auto it = w.pipelines.find(k);
    if (it == w.pipelines.end()) {
        std::lock_guard lk(g_pipelines);
        const VkPipeline made = graphics_pipeline(key, layout);
        if (!made) return VK_NULL_HANDLE;
        it = w.pipelines.emplace(k, made).first;
    }
    return (w.last_pipeline = &*it)->second;
}

// ---- a submit ------------------------------------------------------------------------------------------------------

void abandon() {
    if (!g_active) return;
    wait_all();
    g_active = false;
}

bool begin_submit(uint32_t slot, uint32_t queue_family) {
    const uint32_t count = workers();
    if (!count || g_off || slot >= kSlots || gpu_profile_on() || zero_draws_on()) return false;
    install();
    Pool& p = g_pool;
    {
        std::scoped_lock lk(g_workers_lock, p.lock);
        p.jobs.clear(), p.published = p.taken = 0, p.active = count;
        if (!p.workers[kMostWorkers]) p.workers[kMostWorkers] = std::make_unique<Worker>();
        for (; p.threads < count; p.threads++) {
            p.workers[p.threads] = std::make_unique<Worker>();
            std::thread(run_worker, p.threads).detach();
        }
    }
    g_slot = slot, g_family = queue_family, g_serial++;
    g_open = nullptr, g_free_used = 0, g_scopes = 0, g_first_run = false;
    std::fill_n(g_part_end, kParts, size_t(0));
    std::memset(g_pages, 0, sizeof g_pages);
    std::erase_if(g_hot, [](const Hot& h) { return h.serial + 16 < g_serial; });
    g_active = true;
    g_counts.submits++;
    return true;
}

void maybe_cut() {
    if (g_open && !g_scopes && (g_open->draws >= kJobDraws || g_open->commands >= kJobCommands)) cut();
}

void end_part(uint32_t part) {
    cut();
    for (uint32_t k = part; k < kParts; k++) g_part_end[k] = g_pool.jobs.size();
}

void first_run_only(bool on) {
    if (!g_active || g_first_run == on) return;
    replay::pass_settle(handle(g_slot, 0));  // the later runs need that wait too
    cut();
    g_first_run = on;
    if (g_open) g_open->first_run = on;  // nothing is in it
}

bool part_ready(uint32_t part, bool wait, std::vector<VkCommandBuffer>& out, std::vector<VkCommandBuffer>* again) {
    const size_t from = part ? g_part_end[part - 1] : 0, to = g_part_end[part];
    for (size_t k = from; k < to; k++) {
        if (wait) wait_for(*g_pool.jobs[k]);
        else if (!g_pool.jobs[k]->done.load(std::memory_order_acquire)) return false;
    }
    rethrow(from, to);
    out.clear();
    for (size_t k = from; k < to; k++) {
        out.push_back(g_pool.jobs[k]->cb);
        if (again && !g_pool.jobs[k]->first_run) again->push_back(g_pool.jobs[k]->cb);
    }
    return true;
}

void drain() {
    if (!g_active) return;
    cut();
    wait_all();
    rethrow(0, g_pool.jobs.size());
}

void end_submit() {
    if (!g_active) return;
    g_active = false;
    uint32_t failed = 0;
    for (const Job* job : g_pool.jobs) failed += job->failed;
    if (failed) {
        g_off = true, replay::g_stats.no_pipeline += failed;
        log("nvn/vk: parallel replay off: %u draws had no pipeline", failed);
    }
    replay::DrawContext& total = replay::g_context;
    for (auto& w : g_pool.workers) {
        if (!w) continue;
        replay::DrawContext& c = *w->ctx;
        total.state_set += c.state_set, total.state_kept += c.state_kept, c.state_set = c.state_kept = 0;
        total.sets.hits += c.sets.hits, total.sets.misses += c.sets.misses, total.sets.kept += c.sets.kept;
        total.sets.skipped += c.sets.skipped;
        c.sets.hits = c.sets.misses = c.sets.kept = c.sets.skipped = 0;
    }
}

void reset_slot(uint32_t slot) {
    std::lock_guard lk(g_workers_lock);
    for (auto& w : g_pool.workers) {
        if (!w) continue;
        SlotPools& s = w->slots[slot];
        if (s.cbs_used) p_vkResetCommandPool(vk_device(), s.commands, 0), s.cbs_used = 0;
        for (size_t k = 0; k < std::min(s.sets_used, s.sets.size()); k++)
            p_vkResetDescriptorPool(vk_device(), s.sets[k], 0);
        s.sets_used = 0;
    }
}

// ---- copies --------------------------------------------------------------------------------------------------------

bool defer_copy(uint8_t* to, const uint8_t* from, uint64_t size, uint64_t padded) {
    if (!g_active || size < kSmallCopy || padded > UINT32_MAX) return false;
    for (const Hot& h : g_hot)
        if (from < h.p + h.size && h.p < from + size) return false;
    open_job().copies.push_back({to, from, uint32_t(size), uint32_t(padded)});
    each_page(from, size, [](uint32_t bit) { return g_pages[bit >> 6] |= 1ull << (bit & 63), false; });
    g_counts.copies++, g_counts.copy_bytes += padded;
    return true;
}

void before_guest_write(const uint8_t* p, uint64_t size, bool inline_update) {
    if (!g_active || !p || !size) return;
    if (inline_update) {
        auto same = std::find_if(g_hot.begin(), g_hot.end(), [&](const Hot& h) { return h.p == p && h.size == size; });
        if (same != g_hot.end()) same->serial = g_serial;
        else if (g_hot.size() < 256) g_hot.push_back({p, size, g_serial});  // full: such copies are only forced below
    }
    bool hit = size >= sizeof g_pages * 8 * 4096ull;
    if (!hit) each_page(p, size, [&](uint32_t bit) { return hit = g_pages[bit >> 6] >> (bit & 63) & 1; });
    if (!hit) return;
    if (g_open) {
        for (Copy& c : g_open->copies)
            if (meets(c, p, size)) make(c), c.size = c.padded = 0, g_counts.forced++;
        copies_visible();
    }
    for (Job* job : g_pool.jobs) {
        if (job->copying.load(std::memory_order_acquire) == 2) continue;
        for (const Copy& c : job->copies)
            if (meets(c, p, size)) {
                job->make_copies(), g_counts.forced++;
                break;
            }
    }
}

void run_copies() {
    if (!g_active) return;
    if (g_open) {
        for (const Copy& c : g_open->copies) make(c);
        g_open->copies.clear();
        copies_visible();
    }
    for (Job* job : g_pool.jobs) job->make_copies();
}

void log_stats() {
    const Counts& n = g_counts;
    if (!n.submits) return;
    uint64_t busy = 0;
    for (auto& w : g_pool.workers)
        if (w) busy += w->busy_ns, w->busy_ns = 0;
    const double per = 1.0 / double(n.submits);
    log("nvn/vk: parallel replay over %llu submits, each: %.1f jobs, %.0f draws, %.0f stored commands, %.0f copies (%.2f MB), "
        "workers busy %.2f ms, waited for %.2f ms; %llu copies made early for guest writes",
        (unsigned long long)n.submits, double(n.jobs) * per, double(n.draws) * per, double(n.commands) * per,
        double(n.copies) * per, double(n.copy_bytes) * per / 1e6, double(busy) * per / 1e6, double(n.wait_ns) * per / 1e6,
        (unsigned long long)n.forced);
    g_counts = {};
}

}  // namespace nx::nvn::parallel
