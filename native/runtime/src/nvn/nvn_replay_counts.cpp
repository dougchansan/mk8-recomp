// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn_replay_counts.h"

#include <cstdlib>
#include <unordered_set>

#include "native_frame_attribution.h"
#include "native_perf.h"
#include "nvn_vk.h"
#include "platform.h"

namespace nx::nvn {
VkQueue vk_queue();
uint32_t vk_queue_family();
}  // namespace nx::nvn

namespace nx::nvn::counts {

using namespace nx::vk;

bool sampling = false;

namespace {

struct Totals {
    uint64_t submits = 0, passes = 0, draws = 0;
    std::array<uint64_t, kBuckets> passes_by{}, draws_by{};
    std::array<uint64_t, 3> marked_passes{}, marked_draws{};  // kConditional, kStorageImage, kMaskedClear
    uint64_t serial_passes = 0, serial_draws = 0;             // passes with any of them, and all their draws
    uint64_t conditional_ended = 0, conditions = 0, conditional_ns = 0;
    uint64_t updates = 0, update_bytes = 0;
    Overlaps overlaps;
    uint64_t readers = 0;
    std::array<uint64_t, kLaps> laps{};
    uint64_t keys = 0, distinct_keys = 0, repeated_keys = 0;
} g_totals;

// The submit being counted.
std::vector<Update> g_updates;
std::vector<Read> g_reads;
std::unordered_set<uint64_t> g_keys, g_conditions;
uint64_t g_last_key = 0;
uint32_t g_draw = 0, g_pass_marks = 0;
uint64_t g_pass_draws = 0;
bool g_pass_open = false;

uint64_t interval() {
    static const uint64_t n = [] {
        if (const char* e = std::getenv("NX_REPLAY_COUNTS")) return uint64_t(std::strtoull(e, nullptr, 10));
        return uint64_t(perf::enabled() || frame_attribution_on() ? 16 : 0);
    }();
    return n;
}

uint64_t mix(uint64_t h, uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}

}  // namespace

void begin_submit() {
    static uint64_t submits = 0;
    sampling = interval() && submits++ % interval() == 0;
    if (!sampling) return;
    g_updates.clear(), g_reads.clear(), g_keys.clear(), g_conditions.clear();
    g_last_key = 0, g_draw = 0, g_pass_open = false;
}

void end_submit() {
    if (!sampling) return;
    sampling = false;
    if (g_pass_open) pass_end();
    Totals& t = g_totals;
    t.submits++;
    t.readers += g_draw;
    t.updates += g_updates.size();
    for (const Update& u : g_updates) t.update_bytes += u.size;
    const Overlaps o = count_overlaps(g_updates, g_reads);
    for (size_t k = 0; k < kKinds; k++)
        t.overlaps.reads[k] += o.reads[k], t.overlaps.any[k] += o.any[k], t.overlaps.later[k] += o.later[k];
    t.overlaps.draws_any += o.draws_any, t.overlaps.draws_later += o.draws_later, t.overlaps.ranges += o.ranges;
    t.distinct_keys += g_keys.size(), t.conditions += g_conditions.size();
}

void pass_begin() { g_pass_open = true, g_pass_draws = 0, g_pass_marks = 0; }

void pass_end() {
    if (!g_pass_open) return;  // begun before the count was
    g_pass_open = false;
    Totals& t = g_totals;
    t.passes++, t.passes_by[bucket(g_pass_draws)]++, t.draws_by[bucket(g_pass_draws)] += g_pass_draws;
    for (uint32_t k = 0; k < 3; k++) t.marked_passes[k] += g_pass_marks >> k & 1;
    if (g_pass_marks) t.serial_passes++, t.serial_draws += g_pass_draws;
}

void mark_pass(uint32_t what) { g_pass_marks |= what; }
void draw_begin() { g_draw++; }

void draw_done(uint32_t what) {
    g_totals.draws++, g_pass_draws++, g_pass_marks |= what;
    for (uint32_t k = 0; k < 3; k++) g_totals.marked_draws[k] += what >> k & 1;
}

void read(Kind kind, uint64_t gpu, uint64_t size) {
    if (gpu && size) g_reads.push_back({gpu, size, g_draw, uint32_t(g_updates.size()), kind});
}
void update(uint64_t gpu, uint64_t size) {
    if (size) g_updates.push_back({gpu, size, uint32_t(g_updates.size())});
}
void lap(Lap what, uint64_t ns) { g_totals.laps[what] += ns; }

void textures(uint64_t program, uint64_t pools, const std::vector<uint64_t>& handles) {
    uint64_t key = mix(mix(1, program), pools);
    for (const uint64_t h : handles) key = mix(key, h);
    g_totals.keys++, g_totals.repeated_keys += key == g_last_key;
    g_last_key = key;
    g_keys.insert(key);
}

void conditional(uint64_t address, uint32_t mode, bool ended_pass, uint64_t ns) {
    g_totals.conditional_ended += ended_pass, g_totals.conditional_ns += ns;
    g_conditions.insert(address << 1 | mode);  // addresses are 16-aligned
}

void log_counts() {
    const Totals& t = g_totals;
    if (!t.submits) return;
    const double n = double(t.submits);
    auto per = [&](uint64_t v) { return double(v) / n; };
    auto ms = [&](uint64_t ns) { return double(ns) / 1e6 / n; };
    log("replay counts: %llu submits sampled, all numbers per submit: %.0f draws, %.0f passes; kept on one thread: %.0f "
        "passes with %.0f draws (conditional %.0f, storage image %.0f, masked clear %.0f passes)",
        (unsigned long long)t.submits, per(t.draws), per(t.passes), per(t.serial_passes), per(t.serial_draws),
        per(t.marked_passes[0]), per(t.marked_passes[1]), per(t.marked_passes[2]));
    log("replay counts: passes by their draws: 0: %.0f, 1: %.0f, 2-4: %.0f, 5-9: %.0f, 10-19: %.0f, 20-49: %.0f, 50-99: "
        "%.1f, 100-199: %.1f, 200+: %.1f; draws in those: %.0f, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f",
        per(t.passes_by[0]), per(t.passes_by[1]), per(t.passes_by[2]), per(t.passes_by[3]), per(t.passes_by[4]),
        per(t.passes_by[5]), per(t.passes_by[6]), per(t.passes_by[7]), per(t.passes_by[8]), per(t.draws_by[1]),
        per(t.draws_by[2]), per(t.draws_by[3]), per(t.draws_by[4]), per(t.draws_by[5]), per(t.draws_by[6]),
        per(t.draws_by[7]), per(t.draws_by[8]));
    log("replay counts: conditional draws %.0f, of %.1f conditions; preparing them ended an open pass %.0f times and took "
        "%.2f ms", per(t.marked_draws[0]), per(t.conditions), per(t.conditional_ended), ms(t.conditional_ns));
    const Overlaps& o = t.overlaps;
    log("replay counts: uniform updates %.0f, %.1f KB, %.0f ranges; draws reading an updated range %.0f of %.0f, updated "
        "after the read %.0f", per(t.updates), per(t.update_bytes) / 1e3, per(o.ranges), per(o.draws_any), per(t.readers),
        per(o.draws_later));
    log("replay counts: reads / of an updated range / updated later: uniform %.0f/%.0f/%.0f, storage %.0f/%.0f/%.0f, vertex "
        "%.0f/%.0f/%.0f, index %.0f/%.0f/%.0f", per(o.reads[0]), per(o.any[0]), per(o.later[0]), per(o.reads[1]),
        per(o.any[1]), per(o.later[1]), per(o.reads[2]), per(o.any[2]), per(o.later[2]), per(o.reads[3]), per(o.any[3]),
        per(o.later[3]));
    log("replay counts: time in draws: textures %.2f ms, sets and inputs %.2f ms, pipeline to draw call %.2f ms; texture "
        "keys %.0f different of %.0f, %.0f the same as the draw before", ms(t.laps[kTextures]), ms(t.laps[kSets]),
        ms(t.laps[kRecord]), per(t.distinct_keys), per(t.keys), per(t.repeated_keys));
    g_totals = {};
}

void primaries_probe() {
    static const uint32_t count = [] {
        const char* e = std::getenv("NX_PRIMARIES_PROBE");
        return e ? uint32_t(std::min<unsigned long>(std::strtoul(e, nullptr, 10), 1024)) : 0u;
    }();
    if (!count) return;
    struct Slot {
        VkCommandPool pool = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        std::vector<VkCommandBuffer> buffers;
        bool used = false;
    };
    static Slot slots[4];
    static uint64_t turn = 0, record_ns = 0, submit_ns = 0, wait_ns = 0;
    static bool failed = false;
    if (failed) return;
    auto ok = [](VkResult r, const char* what) {
        if (r == VK_SUCCESS) return true;
        failed = true, log("primaries probe: stopped, %s gave %d", what, int(r));
        return false;
    };
    Slot& s = slots[turn % 4];
    if (!s.pool) {
        VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pi.queueFamilyIndex = vk_queue_family();
        if (!ok(p_vkCreateCommandPool(vk_device(), &pi, nullptr, &s.pool), "vkCreateCommandPool")) return;
        s.buffers.resize(count);
        VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        ai.commandPool = s.pool, ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, ai.commandBufferCount = count;
        if (!ok(p_vkAllocateCommandBuffers(vk_device(), &ai, s.buffers.data()), "vkAllocateCommandBuffers")) return;
        VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (!ok(p_vkCreateFence(vk_device(), &fi, nullptr, &s.fence), "vkCreateFence")) return;
    }
    const uint64_t t0 = plat::monotonic_ns();
    if (s.used) {
        if (!ok(p_vkWaitForFences(vk_device(), 1, &s.fence, VK_TRUE, 2'000'000'000ull), "vkWaitForFences")) return;
        if (!ok(p_vkResetFences(vk_device(), 1, &s.fence), "vkResetFences")) return;
    }
    const uint64_t t1 = plat::monotonic_ns();
    if (!ok(p_vkResetCommandPool(vk_device(), s.pool, 0), "vkResetCommandPool")) return;
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    for (VkCommandBuffer cb : s.buffers) {
        if (!ok(p_vkBeginCommandBuffer(cb, &bi), "vkBeginCommandBuffer")) return;
        p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0,
                               nullptr, 0, nullptr);
        if (!ok(p_vkEndCommandBuffer(cb), "vkEndCommandBuffer")) return;
    }
    const uint64_t t2 = plat::monotonic_ns();
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.commandBufferCount = count, si.pCommandBuffers = s.buffers.data();
    if (!ok(p_vkQueueSubmit(vk_queue(), 1, &si, s.fence), "vkQueueSubmit")) return;
    s.used = true;
    wait_ns += t1 - t0, record_ns += t2 - t1, submit_ns += plat::monotonic_ns() - t2;
    if (++turn % 300 == 0) {
        log("primaries probe: %u command buffers per submit: recording %.3f ms, vkQueueSubmit %.3f ms, fence %.3f ms",
            count, double(record_ns) / 3e8, double(submit_ns) / 3e8, double(wait_ns) / 3e8);
        record_ns = submit_ns = wait_ns = 0;
    }
}

}  // namespace nx::nvn::counts
