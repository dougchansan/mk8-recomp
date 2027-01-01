// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "kernel.h"
#include "nvn/nvn.h"
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace authored_buffer_lineage {
inline void pool_getter(nx::CPU& cpu) { cpu.x[0] = nx::ld<uint64_t>(cpu.x[0]); }
inline void offset_getter(nx::CPU& cpu) { cpu.x[0] = nx::ld<uint64_t>(cpu.x[0] + 8); }
inline void size_getter(nx::CPU& cpu) { cpu.x[0] = nx::ld<uint64_t>(cpu.x[0] + 16); }
inline void bootstrap(nx::CPU& cpu) {
    const std::string_view name(reinterpret_cast<const char*>(cpu.x[0]));
    cpu.x[0] = name == "nvnBufferBuilderGetMemoryPool" ? nx::kModuleBase + 4 :
               name == "nvnBufferBuilderGetMemoryOffset" ? nx::kModuleBase + 8 :
               name == "nvnBufferBuilderGetSize" ? nx::kModuleBase + 12 : 0;
}
inline int run(const char* directory, bool cap) {
    using namespace nx;
    using namespace nx::nvn;
    unsigned checks = 0, maps = 0;
    auto check = [&](bool value) { ++checks; if (!value) throw std::runtime_error("buffer lineage assertion " + std::to_string(checks)); };
    std::cout << std::unitbuf;
    std::cout.exceptions(std::ios::badbit | std::ios::failbit);
    memory_init();
    create_main_thread(0x4000);
    static const FuncEntry functions[]{{0, bootstrap}, {4, pool_getter}, {8, offset_getter}, {12, size_getter}};
    static const Symbol symbols[]{{"nvnBootstrapLoader", 0, 4, 2, 1, 0}};
    static const ModuleInfo module{
        "buffer_lineage_fixture", kModuleBase, 0, 64, 64, 0, 64, 0, 64, 4096 - 64,
        functions, std::size(functions), nullptr, 0, symbols, std::size(symbols), nullptr, 0, nullptr, 0};
    const ModuleInfo* modules[]{&module};
    load_modules(modules, 1, directory); // Only the authored64byte image and four authored functions.
    auto allocation = [&](uint64_t bytes) {
        const auto address = kernel_alloc(bytes, 16);
        vm_set(address, bytes, kMemHeap, 3);
        return address;
    };
    const auto pool_a = allocation(256), pool_b = allocation(256), buffer = allocation(256), builder = allocation(32);
    const auto memory_a = allocation(1024), memory_b = allocation(1024);
    for (const auto key : {pool_a, pool_b}) {
        auto& pool = make<MemoryPool>(key);
        pool.size = 1024;
        pool.memory = key == pool_a ? memory_a : memory_b;
        pool.gpu = key == pool_a ? 0x120000000ull : 0x240000000ull;
    }
    const auto initialize = hle_lookup("nvnBufferInitialize"), map = hle_lookup("nvnBufferMap"), finalize = hle_lookup("nvnBufferFinalize");
    check(initialize && map && finalize);
    auto create = [&](uint64_t pool, uint64_t offset, uint64_t size) {
        st<uint64_t>(builder, pool); st<uint64_t>(builder + 8, offset); st<uint64_t>(builder + 16, size);
        CPU cpu{}; cpu.x[0] = buffer; cpu.x[1] = builder;
        cpu.x[31] = current_cpu().x[31];
        initialize(cpu); check(cpu.x[0] == 1);
    };
    auto observe = [&](const char* label, uint64_t frame, bool found, uint64_t pool, uint64_t offset,
                       uint64_t bytes, uint64_t cpu_address, uint64_t gpu_address, bool emit) {
        CPU cpu; std::memset(&cpu, 0, sizeof cpu);
        for (unsigned i = 0; i < 32; ++i) cpu.x[i] = 0xa100000000000000ull + i;
        for (unsigned i = 0; i < 32; ++i) { cpu.v[i].u64[0] = 0x1234000000000000ull + i; cpu.v[i].u64[1] = ~cpu.v[i].u64[0]; }
        cpu.x[0] = buffer; cpu.nf = cpu.cf = 1; cpu.fpcr = 0x1234; cpu.fpsr = 0x5678;
        cpu.tpidr = 0xdead1234; cpu.tpidrro = 0xabcd9876; cpu.excl_addr = 0x98760; cpu.excl_val = 0x12345;
        CPU expected; std::memcpy(&expected, &cpu, sizeof cpu); expected.x[0] = cpu_address;
        g_frame = frame;
        map(cpu); ++maps;
        check(!std::memcmp(&cpu, &expected, sizeof cpu));
        check(g_frame.load() == frame);
        if (emit) std::cout << "buffer-lineage-expected: label=" << label << " frame=" << frame << " found=" << unsigned(found)
            << std::hex << " buffer=" << buffer << " pool=" << pool << " offset=" << offset << " bytes=" << bytes
            << " cpu=" << cpu_address << " gpu=" << gpu_address << std::dec << '\n';
    };
    create(pool_a, 64, 128);
    observe("before", 99, true, pool_a, 64, 128, memory_a + 64, 0x120000040ull, true);
    observe("old", 100, true, pool_a, 64, 128, memory_a + 64, 0x120000040ull, true);
    CPU retire{}; retire.x[0] = buffer; finalize(retire);
    observe("missing", 101, false, 0, 0, 0, 0, 0, true);
    create(pool_b, 192, 96);
    observe("new", 102, true, pool_b, 192, 96, memory_b + 192, 0x2400000c0ull, true);
    observe("after", 103, true, pool_b, 192, 96, memory_b + 192, 0x2400000c0ull, true);
    if (cap) for (unsigned i = 0; i < 8194; ++i)
        observe("cap", 100, true, pool_b, 192, 96, memory_b + 192, 0x2400000c0ull, false);
    retire.x[0] = buffer; finalize(retire);
    destroy(pool_a); destroy(pool_b);
    std::cout << "native_buffer_lineage checks=" << checks << " maps=" << maps
              << " title_modules=0 authored_modules=1 GPU_initialized=0 PASS\n";
    return 0;
}
}
