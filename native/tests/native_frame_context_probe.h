// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstring>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>
#include <atomic>
#include <chrono>
#include <algorithm>
#include "kernel.h"
#include "kernel_state.h"
#include "native_frame_context.h"

namespace authored_frame_context {
inline int run() {
    using namespace nx::frame_context;
    unsigned checks = 0;
    auto check = [&](bool ok) {
        ++checks;
        if (!ok) throw std::runtime_error("frame context assertion " + std::to_string(checks));
    };
    std::map<uint64_t, std::array<uint64_t, 2>> records{{0x1010, {0x1030, 0xaaaa}}, {0x1030, {0, 0xbbbb}}};
    unsigned reads = 0;
    auto read = [&](uint64_t address, std::array<uint64_t, 2>& value) {
        ++reads;
        const auto found = records.find(address);
        if (found == records.end()) return false;
        value = found->second;
        return true;
    };
    const auto good = capture(0xcccc, 0x1010, 0x1000, 0x1100, read);
    check(good.stop == Stop::Complete && good.count == 3 && reads == 2);
    check(good.pcs[0] == 0xcccc && good.pcs[1] == 0xaaaa && good.pcs[2] == 0xbbbb);
    records[0x1010][1] = 0xffff;
    check(good.pcs[1] == 0xaaaa);  // The snapshot owns values after the source changes.
    records[0x1010][1] = 0xaaaa;
    reads = 0;
    check(capture(0, 0x1010, 0x1000, 0x1100, read).stop == Stop::ZeroLr && !reads);
    check(capture(1, 0x1010, 0x1100, 0x1000, read).stop == Stop::UnboundStack && !reads);
    check(capture(1, 0x1010, 0, 0x1100, read).stop == Stop::UnboundStack && !reads);
    check(capture(1, 0x1011, 0x1000, 0x1100, read).stop == Stop::Alignment && !reads);
    check(capture(1, 0xff0, 0x1000, 0x1100, read).stop == Stop::OutsideStack && !reads);
    check(capture(1, 0x10f8, 0x1000, 0x1100, read).stop == Stop::OutsideStack && !reads);
    const auto empty = capture(1, 0, 0x1000, 0x1100, read);
    check(empty.stop == Stop::Complete && empty.count == 1 && !reads);
    auto revoked = capture(1, 0x1020, 0x1000, 0x1100, read);
    check(revoked.stop == Stop::Unreadable && revoked.count == 1);
    records[0x1030][1] = 0;
    auto zero = capture(1, 0x1010, 0x1000, 0x1100, read);
    check(zero.stop == Stop::Complete && zero.count == 2 && zero.pcs[1] == 0xaaaa);
    records[0x1030][0] = 0x1040;
    check(capture(1, 0x1010, 0x1000, 0x1100, read).stop == Stop::ZeroLr);
    records[0x1030][0] = 0;
    records[0x1030][1] = 0xbbbb;
    records[0x1010][0] = 0x1010;
    auto cycle = capture(1, 0x1010, 0x1000, 0x1100, read);
    check(cycle.stop == Stop::NonIncreasing && cycle.count == 2);
    records[0x1010][0] = 0x1000;
    check(capture(1, 0x1010, 0x1000, 0x1100, read).stop == Stop::NonIncreasing);
    records[0x1010][0] = UINT64_MAX - 7;
    check(capture(1, 0x1010, 0x1000, 0x1100, read).stop == Stop::OutsideStack);
    records[0x1010][0] = 0x1030;
    records.erase(0x1030);
    revoked = capture(1, 0x1010, 0x1000, 0x1100, read);
    check(revoked.stop == Stop::Unreadable && revoked.count == 2 && revoked.pcs[1] == 0xaaaa);
    for (unsigned i = 0; i < 17; ++i) records[0x1000 + i * 16] = {0x1010 + i * 16, 0xd000 + i};
    const auto capped = capture(1, 0x1000, 0x1000, 0x1200, read);
    check(capped.stop == Stop::Limit && capped.count == 17 && capped.pcs[16] == 0xd00f);

    // Exercise the production stream without guest modules or a GPU. The
    // CTest configuration reserves exactly six lines across frames 0..2.
    check(enabled());
    nx::memory_init();
    nx::create_main_thread(0x4000);
    auto& cpu = nx::current_cpu();
    const auto top = cpu.x[31];
    cpu.x[31] = top - 0x100;
    cpu.x[29] = top - 0x80;
    cpu.x[30] = 0x1111;
    nx::st<uint64_t>(top - 0x80, 0);
    nx::st<uint64_t>(top - 0x78, 0x2222);
    std::array<uint8_t, sizeof(nx::CPU)> before{};
    std::memcpy(before.data(), &cpu, before.size());
    nx::g_frame = 0;
    present(cpu);  // id 1
    present(cpu);  // Same completed-frame ID is not emitted twice.
    const auto first = wait_begin(cpu, 0x100, 0x200);  // ids 2/3
    check(first.id == 2);
    auto forged = first;
    ++forged.started;
    wait_end(cpu, forged, 0);
    forged = first;
    forged.svc = 0x1a;
    wait_end(cpu, forged, 0);
    wait_end(cpu, first, 0x1234);
    wait_end(cpu, first, 0);
    check(!wait_begin(cpu, 0x100, 0x200).id);
    nx::g_frame = 1;
    const auto crossing = wait_begin(cpu, 0x300, 0x400);  // ids 4/5
    check(crossing.id == 4);
    nx::g_frame = 2;
    present(cpu);  // id 6
    nx::g_frame = 100;
    wait_end(cpu, crossing, 0x5678);  // Reserved completion survives the window/cap.
    present(cpu);
    check(nx::g_frame.load() == 100);
    nx::g_frame = 2;
    check(!wait_begin(cpu, 0x500, 0x600).id);  // Explicit global cap.
    check(!std::memcmp(before.data(), &cpu, before.size()));
    std::cout << "native frame context checks=" << checks << " guest_modules=0 PASS\n";
    return 0;
}

inline int run_mutex() {
    unsigned checks = 0;
    auto check = [&](bool ok) {
        ++checks;
        if (!ok) throw std::runtime_error("frame mutex assertion " + std::to_string(checks));
    };
    check(nx::frame_context::enabled());
    nx::memory_init();
    nx::create_main_thread(0x4000);
    auto* main = nx::self_thread();
    auto& cpu = nx::current_cpu();
    const auto top = cpu.x[31];
    cpu.x[31] = top - 0x100;
    cpu.x[29] = top - 0x80;
    cpu.x[30] = 0x1111;
    nx::st<uint64_t>(top - 0x80, 0);
    nx::st<uint64_t>(top - 0x78, 0x2222);
    const auto mutex = nx::kernel_alloc(32, 16);
    nx::vm_set(mutex, 32, nx::kMemHeap, 3);
    auto holder = std::make_shared<nx::KThread>();
    holder->self = holder;
    holder->id = nx::kstate::g_next_thread_id.fetch_add(1);
    holder->handle = nx::handle_add(holder);
    auto acquire = [&](uint64_t address) {
        cpu.x[0] = holder->handle;
        cpu.x[1] = address;
        cpu.x[2] = main->handle;
        std::array<uint8_t, sizeof(nx::CPU)> before{};
        std::memcpy(before.data(), &cpu, before.size());
        nx::svc(cpu, 0x1a, 0);
        const bool success = cpu.x[0] == 0;
        cpu.x[0] = holder->handle;
        const bool preserved = !std::memcmp(before.data(), &cpu, before.size());
        cpu.x[0] = 0;
        return std::pair{success, preserved};
    };
    nx::g_frame = 0;
    nx::st<uint32_t>(mutex, 0);
    const auto fast = acquire(mutex);  // Original owner-word mismatch fast return; no blocking path.
    check(fast.first);
    check(fast.second);
    check(nx::ld<uint32_t>(mutex) == 0);

    const auto blocked_mutex = mutex + 16;
    nx::st<uint32_t>(blocked_mutex, holder->handle | nx::kstate::kHandleWaitMask);
    std::atomic<bool> observed_queue{false};
    std::thread releaser([&] {
        nx::kstate::t_self = holder.get();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (std::chrono::steady_clock::now() < deadline) {
            bool queued;
            {
                std::lock_guard lock(nx::kstate::g_k);
                queued = std::find(nx::kstate::g_mutex_waiters.begin(), nx::kstate::g_mutex_waiters.end(), main)
                    != nx::kstate::g_mutex_waiters.end();
            }
            if (queued) { observed_queue = true; break; }
            std::this_thread::yield();
        }
        // Release even on timeout so a failing queue assertion cannot strand the caller.
        nx::CPU release{};
        release.x[0] = blocked_mutex;
        nx::svc(release, 0x1b, 0);
        nx::kstate::t_self = nullptr;
    });
    const auto waited = acquire(blocked_mutex);
    releaser.join();
    check(waited.first);
    check(waited.second);
    check(observed_queue.load());
    check(nx::ld<uint32_t>(blocked_mutex) == main->handle);
    cpu.x[0] = blocked_mutex;
    nx::svc(cpu, 0x1b, 0);
    check(cpu.x[0] == 0 && nx::ld<uint32_t>(blocked_mutex) == 0);
    check(nx::g_frame.load() == 0);
    nx::handle_close(holder->handle);
    std::cout << "native frame mutex checks=" << checks << " guest_modules=0 PASS\n";
    return 0;
}
}  // namespace authored_frame_context
