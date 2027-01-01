// SPDX-License-Identifier: GPL-3.0-or-later
// NX_PARALLEL_REPLAY=<workers>: a submit is still replayed in order by one thread (the planner), which decides
// everything that depends on order: textures, uploads and their places, dedup, written ranges, image layouts, passes,
// conditions, counters. What it would record into Vulkan goes into a job instead, and worker threads turn each job into
// a primary command buffer of its own: descriptor sets, pipeline lookup, the commands, and the copies into upload
// memory. The jobs of a part are queued in the order they were planned, so the GPU sees the same commands in the same
// order whatever the workers' timing. 0 or unset: none of this runs (PARALLEL-REPLAY.md).
//
// The planner records through the same p_vkCmd pointers as always: with the switch on they point to functions that
// store the command when they are given a planned part's handle (is_virtual) and call the driver otherwise.
#pragma once

#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <type_traits>
#include <vector>

#include "nvn_draw_context.h"

namespace nx::nvn::parallel {

uint32_t workers();                 // NX_PARALLEL_REPLAY, 0 where a debug switch needs the serial path
void set_workers(uint32_t count);   // tests: between submits

// The handle standing for part `part` of a slot's submit, and whether a handle is one.
VkCommandBuffer handle(uint32_t slot, uint32_t part);
bool is_virtual(VkCommandBuffer cb);

// ---- the planner's side (one submit at a time) -------------------------------------------------------------------
bool begin_submit(uint32_t slot, uint32_t queue_family);  // false: replay this submit serially
void maybe_cut();                 // between passes: the job ends here if it holds enough draws
void end_part(uint32_t part);     // the part's last job ends
// The command buffers of an ended part, in order, once all its jobs are done. Waits for them (and helps) if `wait`.
// `again`: added to it, those a further run of the submit records too (not first_run_only's).
bool part_ready(uint32_t part, bool wait, std::vector<VkCommandBuffer>& out, std::vector<VkCommandBuffer>* again = nullptr);
// What is planned from here on goes into jobs that only the first run has. Between passes.
void first_run_only(bool on);
void drain();                     // everything planned so far is recorded and copied
void end_submit();                // all parts are queued
void abandon();                   // a submit whose replay ended in an exception: nothing of it runs any more
void reset_slot(uint32_t slot);   // its submit retired: the workers' pools for it

// A copy into upload memory made by the job being planned. `from` must hold these bytes until the submit is replayed;
// before_guest_write is told of the exceptions. False: the caller copies now.
bool defer_copy(uint8_t* to, const uint8_t* from, uint64_t size, uint64_t padded);
// Guest bytes are about to change: planned copies that read them are made first. `inline_update`: by a command of the
// submit, so the range is likely written again and is not deferred for a while.
void before_guest_write(const uint8_t* p, uint64_t size, bool inline_update);
void run_copies();                // all planned copies are made (the upload memory wraps)

void log_stats();

// ---- commands ----------------------------------------------------------------------------------------------------
struct Exec {
    VkCommandBuffer cb;
    replay::DrawContext& ctx;  // the worker's
    bool skip_draw = false;    // the draw whose pipeline could not be made
    uint32_t failed = 0;       // such draws
};
using RunFn = void (*)(Exec&, const void*);
void* arena(size_t size);  // 8-aligned memory of the job being planned
void* push_raw(RunFn run, size_t size);
template <typename F>
void push(const F& f) {
    static_assert(std::is_trivially_copyable_v<F> && std::is_trivially_destructible_v<F> && alignof(F) <= 8);
    new (push_raw([](Exec& x, const void* p) { (*static_cast<const F*>(p))(x); }, sizeof(F))) F(f);
}
template <typename T>
const T* keep(const T* from, size_t count) {
    static_assert(std::is_trivially_copyable_v<T> && alignof(T) <= 8);
    if (!from || !count) return nullptr;
    void* to = arena(count * sizeof(T));
    std::memcpy(to, from, count * sizeof(T));
    return static_cast<const T*>(to);
}
// A command decided on later, at the latest before the job it is in ends: run with *(the result), if that was set. The planner
// may not end the job before that (an open pass keeps it).
uint32_t* late_command(void (*run)(Exec&, uint32_t));
void count_draw();  // the job being planned got a draw
const PipelineKey* keep_key(const PipelineKey& key);  // the last draw's copy when it is the same
const PipelineKey* last_key();  // what keep_key returned last in the open job; null in a new one

// graphics_pipeline for a worker: its own copy of the lookups in front of the shared caches, which are locked by
// pipeline_mutex (compute_pipeline shares the shader modules).
VkPipeline pipeline(Exec& x, const PipelineKey& key, const ProgramLayout& layout);
std::mutex& pipeline_mutex();

}  // namespace nx::nvn::parallel
