// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_pool_lineage.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <thread>

unsigned checks = 0;
void check(bool value) {
    ++checks;
    if (!value) { std::fprintf(stderr, "pool lineage check %u failed\n", checks); std::exit(1); }
}
int main() {
    using namespace nx::diagnostic;
    for (const char* flag : std::array<const char*, 6>{nullptr, "", "0", "true", "1x", " 1"})
        check(!pool_lineage_options(flag, nullptr, nullptr).on);
    const auto state_only = pool_lineage_options("1", nullptr, nullptr);
    check(state_only.on && !state_only.includes_io(0) && !state_only.includes_io(UINT64_MAX));
    const auto bounded = pool_lineage_options("1", "100", "102");
    check(bounded.on && !bounded.includes_io(99) && bounded.includes_io(100) &&
          bounded.includes_io(102) && !bounded.includes_io(103));
    check(!pool_lineage_options("1", "100", nullptr).on);
    check(!pool_lineage_options("1", nullptr, "100").on);
    for (const char* bad : {"", "-1", "+1", " 1", "1x", "18446744073709551616"})
        check(!pool_lineage_options("1", bad, "102").on);
    check(!pool_lineage_options("1", "103", "102").on);
    check(!pool_lineage_options("1", "0", "100001").on);
    std::atomic<uint64_t> counter{0};
    check(pool_lineage_reserve(counter, 2) == 1);
    check(pool_lineage_reserve(counter, 2) == 2);
    check(pool_lineage_reserve(counter, 2) == 3);
    check(pool_lineage_reserve(counter, 2) == 0 && counter == 3);
    counter = 0;
    check(pool_lineage_reserve(counter, 0) == 1 && pool_lineage_reserve(counter, 0) == 0 && counter == 1);
    counter = UINT64_MAX;
    check(pool_lineage_reserve(counter, UINT64_MAX) == 0 && counter == UINT64_MAX);
    check(pool_lineage_reserve(counter, 32) == 0 && counter == UINT64_MAX);
    counter = 0;
    std::array<std::atomic<unsigned>, 34> counts{};
    std::array<std::thread, 4> workers;
    for (auto& worker : workers) worker = std::thread([&] {
        for (unsigned i = 0; i < 250; ++i) ++counts[pool_lineage_reserve(counter, 32)];
    });
    for (auto& worker : workers) worker.join();
    check(counter == 33 && counts[0] == 967);
    for (unsigned i = 1; i <= 33; ++i) check(counts[i] == 1);
    const auto selected = pool_lineage_options("1", "100", "102", "0,19,20,31");
    check(selected.on && selected.register_count == 4 && selected.registers == std::array<uint8_t,4>{0,19,20,31});
    const auto one_register = pool_lineage_options("1", "100", "102", "31");
    check(one_register.on && one_register.register_count == 1 && one_register.registers[0] == 31);
    for (const char* bad : {"", "32", "-1", "+1", " 1", "1 ", "1x", "1,", ",1", "1,,2", "1,1", "1,01", "0,1,2,3,4", "4294967296"}) {
        const auto invalid = pool_lineage_options("1", "100", "102", bad);
        check(!invalid.on && invalid.register_count == 0 && !invalid.io_window);
    }
    check(!pool_lineage_options("0", "100", "102", "19").on);
    const auto state_registers = pool_lineage_options("1", nullptr, nullptr, "19");
    check(state_registers.on && state_registers.register_count == 1 && !state_registers.includes_io(100));
    std::array<uint64_t,32> registers{};
    registers[0] = 0x1234; registers[19] = 0x5678; registers[20] = 0; registers[31] = UINT64_MAX;
    const auto before = registers;
    const auto text = pool_lineage_registers(selected, registers);
    check(std::strcmp(text.data(), "0:1234,19:5678,20:0,31:ffffffffffffffff") == 0);
    check(registers == before);
    check(std::strcmp(pool_lineage_registers(bounded, registers).data(), "-") == 0);
    auto disabled = selected; disabled.on = false;
    check(std::strcmp(pool_lineage_registers(disabled, registers).data(), "-") == 0);
    auto invalid_register = selected; invalid_register.registers[1] = 32;
    check(std::strcmp(pool_lineage_registers(invalid_register, registers).data(), "-") == 0);
    auto invalid_count = selected; invalid_count.register_count = 5;
    check(std::strcmp(pool_lineage_registers(invalid_count, registers).data(), "-") == 0);
    registers.fill(UINT64_MAX);
    const auto widest = pool_lineage_options("1", "0", "0", "28,29,30,31");
    const auto maximum = pool_lineage_registers(widest, registers);
    check(std::strlen(maximum.data()) == 79 && maximum.back() == 0);
    check(std::strcmp(maximum.data(), "28:ffffffffffffffff,29:ffffffffffffffff,30:ffffffffffffffff,31:ffffffffffffffff") == 0);
    std::printf("pool_lineage checks=%u enable/range/concurrent-cap/one-truncation/no-wrap PASS\n", checks);
}
