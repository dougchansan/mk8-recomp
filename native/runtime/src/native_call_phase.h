// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <charconv>
#include <cstdint>
#include <string_view>

namespace nx::call_phase {
struct Site { uint64_t caller{}, target{}; bool any_target{}; };
struct Sites { std::array<Site, 8> values{}; size_t count{}; };
inline bool matches(const Site& site, uint64_t caller, uint64_t target) {
    return site.caller == caller && (site.any_target || site.target == target);
}
inline bool number(std::string_view text, uint64_t& value, int base = 10) {
    if (base == 16 && text.starts_with("0x")) text.remove_prefix(2);
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value, base);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}
struct StateSelection { uint64_t target{}, offset{}, bytes{}; };
inline bool parse_state(std::string_view target, std::string_view offset,
                        std::string_view bytes, StateSelection& out) {
    StateSelection result;
    if (!number(target, result.target, 16) || !result.target || (result.target & 3) ||
        !number(offset, result.offset, 16) || (result.offset & 3) ||
        !number(bytes, result.bytes) || !result.bytes || result.bytes > 256 ||
        (result.bytes & 3) || result.offset > 65536 - result.bytes) return false;
    out = result;
    return true;
}
struct ContextFilter {
    uint64_t reg{}, offset{};
    std::array<uint64_t, 8> values{};
    size_t count{};
    bool contains(uint64_t value) const {
        for (size_t i = 0; i < count; ++i) if (values[i] == value) return true;
        return false;
    }
};
inline bool parse_context(std::string_view reg, std::string_view offset,
                          std::string_view values, ContextFilter& out) {
    ContextFilter result;
    if (!number(reg, result.reg) || result.reg > 31 || !number(offset, result.offset, 16) ||
        result.offset > 65528 || (result.offset & 7) || values.empty()) return false;
    while (!values.empty()) {
        if (result.count == result.values.size()) return false;
        const auto comma = values.find(',');
        uint64_t value = 0;
        if (!number(values.substr(0, comma), value, 16) || result.contains(value)) return false;
        result.values[result.count++] = value;
        if (comma == values.npos) break;
        values.remove_prefix(comma + 1);
        if (values.empty()) return false;
    }
    out = result;
    return true;
}
// Private caller:target pairs, root first; only the root may use caller:*.
// Never infer a title ABI or
// symbol offset in generic code. An invalid list disables the entire observer.
inline bool parse(std::string_view text, Sites& out) {
    Sites result;
    while (!text.empty()) {
        if (result.count == result.values.size()) return false;
        const auto comma = text.find(',');
        const auto item = text.substr(0, comma);
        const auto colon = item.find(':');
        Site site;
        if (colon == item.npos || !number(item.substr(0, colon), site.caller, 16)) return false;
        const auto destination = item.substr(colon + 1);
        if (destination == "*") {
            if (result.count) return false;
            site.any_target = true;
        } else if (!number(destination, site.target, 16) || !site.target) return false;
        if (!site.caller || (site.caller & 3) || (site.target & 3)) return false;
        for (size_t i = 0; i < result.count; ++i)
            if (result.values[i].caller == site.caller) return false;
        result.values[result.count++] = site;
        if (comma == text.npos) break;
        text.remove_prefix(comma + 1);
        if (text.empty()) return false;
    }
    if (!result.count) return false;
    out = result;
    return true;
}
inline bool sampled(uint64_t frame, uint64_t first, uint64_t last, uint64_t every) {
    return every && frame >= first && frame <= last && (frame - first) % every == 0;
}
}  // namespace nx::call_phase
