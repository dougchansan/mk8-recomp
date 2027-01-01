// Memory guard (Windows), as memguard_mac.cpp: the process's private commit (PrivateUsage: the guest heap, host
// allocations and what the GPU driver commits for us; with an integrated GPU that includes its "video" memory) is
// checked every 250 ms; past NX_MEM_LIMIT_GB (default 8) the process ends at once, so a leak can never push the
// machine into swap (one reached 85 GB on the Mac). The footprint is logged every 30 s so growth shows early.
// NX_MEMGUARD_STANDALONE: only the helpers, for tests/memguard_test.cpp.
#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

#ifndef NX_MEMGUARD_STANDALONE
#include <nx/runtime.h>

#include "platform.h"
#endif

namespace nx::plat {

// Bytes of private memory committed by this process (0 if the query fails).
uint64_t memory_footprint() {
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof pmc;
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof pmc))
        return 0;
    return uint64_t(pmc.PrivateUsage);
}

// NX_MEM_LIMIT_GB's value in GB: a positive number, else 8.
double memory_limit_gb(const char* env) {
    double gb = env ? std::atof(env) : 0.0;
    return gb > 0 ? gb : 8.0;
}

// The default limit when the GPU keeps its textures in system memory (an integrated GPU): 16 GB, or three quarters
// of the machine's RAM if that is less, never under 8. MK8D peaked at 9 GB there (the title demo, 2026-12-06) and
// 4.4 GB with a discrete GPU.
double shared_gpu_limit_gb(uint64_t physical_bytes) {
    const double ram = double(physical_bytes) / double(1ull << 30);
    return std::max(8.0, std::min(16.0, ram * 0.75));
}

#ifndef NX_MEMGUARD_STANDALONE

namespace {
std::atomic<uint64_t> g_limit_bytes{0};
}

void memory_guard_shared_gpu_memory() {
    if (const char* e = std::getenv("NX_MEM_LIMIT_GB"); e && *e) return;  // the user's own limit stands
    MEMORYSTATUSEX status{};
    status.dwLength = sizeof status;
    if (!GlobalMemoryStatusEx(&status)) return;
    const double gb = shared_gpu_limit_gb(status.ullTotalPhys);
    const uint64_t bytes = uint64_t(gb * double(1ull << 30));
    if (bytes <= g_limit_bytes.load()) return;
    g_limit_bytes.store(bytes);
    log("memory: integrated GPU (textures in system memory): limit %.1f GB", gb);
}

void start_memory_guard() {
    const double initial = memory_limit_gb(std::getenv("NX_MEM_LIMIT_GB"));
    g_limit_bytes.store(uint64_t(initial * double(1ull << 30)));
    log("memory: guard on, limit %.1f GB (NX_MEM_LIMIT_GB)", initial);
    std::thread([] {
        uint64_t ticks = 0, peak = 0;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
            const uint64_t limit = g_limit_bytes.load();
            const double gb = double(limit) / double(1ull << 30);
            uint64_t f = memory_footprint();
            if (f > peak) peak = f;
            if (++ticks % 120 == 0)
                log("memory: %.2f GB (peak %.2f GB, limit %.1f GB)", double(f) / double(1ull << 30),
                    double(peak) / double(1ull << 30), gb);
            if (f > limit) {
                char msg[160];
                std::snprintf(msg, sizeof msg, "memory: %.2f GB is over the %.1f GB limit (NX_MEM_LIMIT_GB): stopping",
                              double(f) / double(1ull << 30), gb);
                log("%s", msg);
                std::fprintf(stderr, "%s\n", msg);
                std::fflush(nullptr);
                TerminateProcess(GetCurrentProcess(), 3);
            }
        }
    }).detach();
}

#endif

uint64_t memguard_overlap_ns(uint64_t, uint64_t) { return 0; }

}  // namespace nx::plat
