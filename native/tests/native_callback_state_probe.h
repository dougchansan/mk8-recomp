// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "kernel.h"
#include "native_call_phase.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>

namespace authored_callback_state {
inline uint64_t object{}, short_object{}, selected{};
inline unsigned originals{}, dispatches{}, caught{};
inline void mutation(nx::CPU& cpu) {
    ++originals;
    const auto base = cpu.x[0], action = cpu.x[1];
    if (base == object) {
        nx::st<uint64_t>(base + 8, nx::ld<uint64_t>(base + 8) + 1);
        nx::st<uint64_t>(base + 16, nx::ld<uint64_t>(base + 16) ^ 1);
    }
    if (action == 1) {
        cpu.x[1] = 2;
        nx::call(cpu, selected);
        cpu.x[0] = base; cpu.x[1] = action;
    }
    if (action == 4) nx::vm_set(base + 8, 16, nx::kMemInaccessible, 0);
    cpu.x[0] = base ^ 0x55; cpu.x[2] = 0xc0ffee;
    if (action == 3) throw std::runtime_error("authored state throw");
}
inline void dispatch(nx::CPU& cpu) {
    ++dispatches;
    const auto scenario = cpu.x[1];
    auto invoke = [&](uint64_t base, uint64_t action = 0) {
        cpu.x[0] = base; cpu.x[1] = action;
        nx::call(cpu, selected);
    };
    if (scenario == 0) {
        invoke(object); invoke(object); invoke(object, 1);
        try { invoke(object, 3); }
        catch (const std::runtime_error& error) {
            if (std::string(error.what()) != "authored state throw") throw;
            ++caught;
            if (cpu.x[0] != (object ^ 0x55) || cpu.x[2] != 0xc0ffee)
                throw std::runtime_error("state observer changed exception output");
        }
        invoke(1); invoke(0x10); invoke(UINT64_MAX - 7); invoke(object + 1); invoke(short_object);
        invoke(object, 4);
        nx::vm_set(object + 8, 16, nx::kMemHeap, 3);
        cpu.x[1] = 0;
    } else for (unsigned i = 0; i != (scenario == 1 ? 40u : 1u); ++i) invoke(object);
}
inline int run(const std::string& mode) {
    using namespace nx::call_phase;
    unsigned checks = 0;
    auto check = [&](bool ok) {
        ++checks;
        if (!ok) throw std::runtime_error("callback state assertion " + std::to_string(checks));
    };
    StateSelection selection;
    check(parse_state("200", "8", "16", selection) && selection.target == 0x200 && selection.offset == 8 && selection.bytes == 16);
    for (const auto target : {"", "0", "201", "xyz", "10000000000000000"}) {
        check(!parse_state(target, "8", "16", selection));
        check(selection.target == 0x200 && selection.bytes == 16);
    }
    for (const auto offset : {"", "1", "fff4", "10000", "ffffffffffffffff"}) {
        check(!parse_state("200", offset, "16", selection));
        check(selection.offset == 8);
    }
    for (const auto bytes : {"", "0", "3", "257", "260", "-4", "16x"}) {
        check(!parse_state("200", "8", bytes, selection));
        check(selection.bytes == 16);
    }
    check(parse_state("200", "ff00", "256", selection) && selection.bytes == 256);
    nx::memory_init(); nx::create_main_thread(0x4000);
    object = nx::kernel_alloc(24, 16); nx::vm_set(object, 24, nx::kMemHeap, 3);
    short_object = nx::kernel_alloc(24, 16); nx::vm_set(short_object, 24, nx::kMemHeap, 3);
    nx::vm_set(short_object + 8, 8, nx::kMemHeap, 1);
    nx::vm_set(short_object + 16, 8, nx::kMemInaccessible, 0);
    nx::st<uint64_t>(object, 0x123400); nx::st<uint64_t>(object + 8, 0x1111000000000000ull);
    nx::st<uint64_t>(object + 16, 0x2222000000000000ull); nx::st<uint64_t>(short_object, 0x567800);
    selected = nx::hle_address_or("authoredStateMutation", mutation);
    const auto root = nx::hle_address_or("authoredStateDispatch", dispatch);
    char sites[64], target[32];
    std::snprintf(sites, sizeof sites, "100:%llx", static_cast<unsigned long long>(root));
    std::snprintf(target, sizeof target, "%llx", static_cast<unsigned long long>(selected));
    _putenv_s("NX_CPU_PHASE_PROFILE", "1"); _putenv_s("NX_CPU_PHASE_SITES", sites);
    _putenv_s("NX_CPU_PHASE_START", "0"); _putenv_s("NX_CPU_PHASE_STOP", "2");
    _putenv_s("NX_CPU_PHASE_EVERY", "1"); _putenv_s("NX_CPU_PHASE_LIMIT", "3");
    _putenv_s("NX_CPU_PHASE_CALLBACK_CALLER", mode == "no-callback" ? "" : "100");
    _putenv_s("NX_CPU_PHASE_STATE_TARGET", target); _putenv_s("NX_CPU_PHASE_STATE_OFFSET", "8");
    _putenv_s("NX_CPU_PHASE_STATE_BYTES", mode == "partial" ? "" : mode == "oversized" ? "260" : "16");
    std::array<uint8_t, sizeof(nx::CPU)> input{};
    std::memcpy(input.data(), &nx::current_cpu(), input.size());
    auto invoke = [&](nx::CPU& cpu, unsigned frame, unsigned scenario) {
        std::memcpy(&cpu, input.data(), input.size()); cpu.x[0] = object; cpu.x[1] = scenario; cpu.x[30] = 0x100;
        nx::g_frame = frame;
        nx::call(cpu, root);
        nx::CPU expected; std::memcpy(&expected, input.data(), input.size());
        expected.x[0] = object ^ 0x55; expected.x[1] = 0; expected.x[2] = 0xc0ffee; expected.x[30] = 0x100;
        check(!std::memcmp(&cpu, &expected, sizeof cpu));
    };
    invoke(nx::current_cpu(), 0, 0); invoke(nx::current_cpu(), 1, 1);
    std::exception_ptr worker_error;
    std::thread worker([&] {
        try { nx::CPU cpu; invoke(cpu, 2, 2); }
        catch (...) { worker_error = std::current_exception(); }
    });
    worker.join(); if (worker_error) std::rethrow_exception(worker_error);
    invoke(nx::current_cpu(), 3, 2);
    check(originals == 53 && dispatches == 4 && caught == 1);
    check(nx::ld<uint64_t>(object + 8) == 0x1111000000000030ull);
    check(nx::ld<uint64_t>(object + 16) == 0x2222000000000000ull);
    std::cout << "native callback state checks=" << checks << " original_calls=" << originals
              << " dispatches=" << dispatches << " caught=" << caught << " mode=" << mode << " PASS" << std::endl;
    return 0;
}
} // namespace authored_callback_state
