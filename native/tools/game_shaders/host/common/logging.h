// SPDX-License-Identifier: GPL-3.0-or-later
// Logging and failed asserts for a command-line tool: found before suyu's own header.
#pragma once
#include <cstdio>
#include <string>
#include <type_traits>
#include <fmt/format.h>
#include <fmt/ranges.h>
template <typename T>
struct fmt::formatter<T, std::enable_if_t<std::is_enum_v<T>, char>> : formatter<std::underlying_type_t<T>> {
    template <typename Context>
    auto format(const T& value, Context& context) const -> decltype(context.out()) {
        return formatter<std::underlying_type_t<T>>::format(static_cast<std::underlying_type_t<T>>(value), context);
    }
};
namespace Common::Log {
template <typename... Args>
void Ignore(fmt::format_string<Args...>, const Args&...) {}
template <typename... Args>
void Problem(fmt::format_string<Args...> text, const Args&... args) {
    std::fprintf(stderr, "%s\n", fmt::vformat(text.get(), fmt::make_format_args(args...)).c_str());
}
} // namespace Common::Log
#define LOG_TRACE(log_class, ...) (void(0))
#define LOG_DEBUG(log_class, ...) ::Common::Log::Ignore(__VA_ARGS__)
#define LOG_INFO(log_class, ...) ::Common::Log::Ignore(__VA_ARGS__)
#define LOG_WARNING(log_class, ...) ::Common::Log::Ignore(__VA_ARGS__)
#define LOG_ERROR(log_class, ...) ::Common::Log::Ignore(__VA_ARGS__)
#define LOG_CRITICAL(log_class, ...) ::Common::Log::Problem(__VA_ARGS__)
