// SPDX-License-Identifier: GPL-3.0-or-later
// NX_SLOW_FRAME_LOG=<ms> (1: 20 ms): one line per presentation interval longer than that, splitting the presenting
// thread's interval into its CPU time, waits on the replay worker, pacing sleep, waits on submits and kernel calls,
// next to what the replay worker did meanwhile (replay, encode, fence waits, presents, pipelines, ASTC, uploads).
// Diagnostic only: no wait, submission or synchronization changes. Off: nothing below is updated.
#pragma once
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace nx {

inline bool frame_attribution_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_SLOW_FRAME_LOG");
        return e && *e && std::strcmp(e, "0") != 0;
    }();
    return on;
}

// Cumulative replay-worker work since start (relaxed: read as deltas between two presents).
struct WorkerTotals {
    std::atomic<uint64_t> submits{0}, replay_ns{0}, encode_ns{0}, fence_ns{0}, submit_ns{0}, present_ns{0};
    std::atomic<uint64_t> upload_bytes{0}, pipelines{0}, pipeline_ns{0}, astc{0}, astc_ns{0};
};
inline WorkerTotals& worker_totals() {
    static WorkerTotals totals;
    return totals;
}
inline void attribution_add(std::atomic<uint64_t>& total, uint64_t value) {
    total.fetch_add(value, std::memory_order_relaxed);
}

uint64_t svc_thread_wall_ns();  // kernel.cpp: this thread's wall time in kernel calls (presenting thread only)

// kernel.cpp. The presenting thread's blocked time in mutex, condition-variable, address and object waits since the
// last call, by the guest thread whose action woke it (kWakerHost: a host thread; kWakerTimeout: nobody, it timed
// out or was woken without a record; kWakerEvent | id: an object wait, charged to the last thread that signalled
// any object, an approximation). Cleared by the call.
constexpr uint64_t kWakerHost = 0, kWakerTimeout = ~0ull, kWakerEvent = 1ull << 62;
void take_presenter_waits(std::vector<std::pair<uint64_t, uint64_t>>& out);
// Every live guest thread's CPU cycles so far (QueryThreadCycleTime: cycles, never converted to time).
struct GuestCycles {
    uint64_t id = 0, cycles = 0;
};
void guest_thread_cycles(std::vector<GuestCycles>& out);
std::string guest_thread_label(uint64_t id);  // "g<id> <entry symbol>"

}  // namespace nx
