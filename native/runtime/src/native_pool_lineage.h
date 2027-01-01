// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_capture_window.h"
#include <array>
#include <atomic>
#include <cstring>
#include <span>

namespace nx::diagnostic {
struct PoolLineageOptions {
    bool on = false;
    std::optional<CaptureWindow> io_window;
    std::array<uint8_t, 4> registers{};
    size_t register_count = 0;
    bool includes_io(uint64_t frame) const {
        return on && io_window && io_window->contains(frame);
    }
};
inline PoolLineageOptions pool_lineage_options(const char* flag, const char* first, const char* last,
                                               const char* registers = nullptr) {
    PoolLineageOptions result;
    if (!flag || std::strcmp(flag, "1")) return result;
    if (first || last) {
        const auto window = capture_window(first, last);
        if (!window) return result;
        result.io_window = window;
    }
    if (registers) {
        const std::string_view input(registers);
        const auto* cursor = input.data();
        const auto* end = cursor + input.size();
        if (cursor == end) return {};
        while (cursor < end) {
            if (result.register_count == result.registers.size()) return {};
            unsigned value = 0;
            const auto parsed = std::from_chars(cursor, end, value);
            if (parsed.ec != std::errc{} || parsed.ptr == cursor || value >= 32) return {};
            for (size_t i = 0; i < result.register_count; ++i)
                if (result.registers[i] == value) return {};
            result.registers[result.register_count++] = uint8_t(value);
            cursor = parsed.ptr;
            if (cursor == end) break;
            if (*cursor != ',' || ++cursor == end) return {};
        }
    }
    result.on = true;
    return result;
}
// Decimal register indices, hexadecimal raw values. No guest-pointer dereference.
// Four maximum-width pairs require79bytes plus a terminator.
inline std::array<char, 80> pool_lineage_registers(const PoolLineageOptions& options,
                                                 std::span<const uint64_t, 32> values) {
    std::array<char, 80> text{};
    text[0] = '-';
    if (!options.on || !options.register_count || options.register_count > options.registers.size()) return text;
    for (size_t i = 0; i < options.register_count; ++i)
        if (options.registers[i] >= values.size()) return text;
    auto* cursor = text.data();
    auto* end = text.data() + text.size() - 1;
    for (size_t i = 0; i < options.register_count; ++i) {
        if (i) *cursor++ = ',';
        cursor = std::to_chars(cursor, end, options.registers[i]).ptr;
        *cursor++ = ':';
        cursor = std::to_chars(cursor, end, values[options.registers[i]], 16).ptr;
    }
    *cursor = 0;
    return text;
}
// 1..limit are records; limit+1 is the single truncation notice, then0.
// Saturation prevents wrap from admitting new records after truncation.
inline uint64_t pool_lineage_reserve(std::atomic<uint64_t>& used, uint64_t limit) {
    if (limit == UINT64_MAX) return 0;
    auto previous = used.load(std::memory_order_relaxed);
    while (previous <= limit) {
        if (used.compare_exchange_weak(previous, previous + 1, std::memory_order_relaxed)) return previous + 1;
    }
    return 0;
}
}
