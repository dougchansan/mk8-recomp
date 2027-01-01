// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_capture_window.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>

static unsigned checks = 0;
static void check(bool value) {
    ++checks;
    if (!value) { std::fprintf(stderr, "capture window check %u failed\n", checks); std::exit(1); }
}
int main() {
    using nx::diagnostic::capture_window;
    const auto full = capture_window(nullptr, nullptr);
    check(full.has_value());
    check(full->contains(0));
    check(full->contains(std::numeric_limits<uint64_t>::max()));
    const auto range = capture_window("100", "102");
    check(range.has_value());
    check(!range->contains(99));
    check(range->contains(100));
    check(range->contains(101));
    check(range->contains(102));
    check(!range->contains(103));
    const auto zero = capture_window("0", "0");
    check(zero && zero->contains(0) && !zero->contains(1));
    const auto maximum = capture_window("18446744073709551615", "18446744073709551615");
    check(maximum && maximum->contains(std::numeric_limits<uint64_t>::max()) && !maximum->contains(0));
    const auto bound = capture_window("5", "100005");
    check(bound && bound->contains(5) && bound->contains(100005));
    check(!capture_window("5", "100006"));
    check(!capture_window("2", "1"));
    check(!capture_window("0", nullptr));
    check(!capture_window(nullptr, "0"));
    for (const char* bad : {"", "-1", "+1", " 1", "1 ", "1x", "0x1", "18446744073709551616"}) {
        check(!capture_window(bad, "100"));
        check(!capture_window("0", bad));
    }
    std::printf("capture_window checks=%u inclusive/default/partial/malformed/overflow/span PASS\n", checks);
}
