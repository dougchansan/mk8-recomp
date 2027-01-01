// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <charconv>
#include <cstdint>
#include <limits>
#include <optional>
#include <string_view>

namespace nx::diagnostic {
// An observation filter only; it does not establish frame ownership.
struct CaptureWindow {
    uint64_t first = 0, last = std::numeric_limits<uint64_t>::max();
    constexpr bool contains(uint64_t observed) const { return first <= observed && observed <= last; }
};
inline std::optional<CaptureWindow> capture_window(const char* first, const char* last) {
    if (!first && !last) return CaptureWindow{};
    if (!first || !last) return std::nullopt;
    auto number = [](const char* text, uint64_t& value) {
        const std::string_view input(text);
        if (input.empty()) return false;
        const auto result = std::from_chars(input.data(), input.data() + input.size(), value);
        return result.ec == std::errc{} && result.ptr == input.data() + input.size();
    };
    CaptureWindow window;
    if (!number(first, window.first) || !number(last, window.last) ||
        window.last < window.first || window.last - window.first > 100000) return std::nullopt;
    return window;
}
}
