// SPDX-License-Identifier: GPL-3.0-or-later
#include "mk8_views.h"

#include <atomic>
#include <cstdlib>

#include <nx/cpu.h>
#include <nx/runtime.h>

#include "nvn/native_guest_span.h"

namespace nx::views {
namespace {
int setting() {
    static const int value = [] { const char* e = std::getenv("NX_ALL_VIEWS"); return e ? std::atoi(e) : 0; }();
    return value;
}
std::atomic<bool> g_all{true};
}  // namespace

void replayed(uint64_t ns) {
    if (setting() != 1) return;
    static Time time([] { const char* e = std::getenv("NX_ALL_VIEWS_MS"); const double v = e ? std::atof(e) : 0; return v > 3 ? v : 13; }());
    const bool all = time.step(double(ns) / 1e6);
    if (all != g_all.exchange(all)) log("views: %s (a step's replay takes %.1f ms)", all ? "time to draw all in every step" : "in turns", time.mean());
}

// The race's renderer has a record per view, each with its turn, and the number of turns. The game sets them once, when a
// race begins: two turns with three or more players, else one and no record with a turn. The last is what tells whether
// the number is ours to change. The game may be taking the race down: its memory is looked at only where there is some.
void every_step() {
    if (setting() < 1) return;
    using nvn::native_guest_span;
    const uint64_t slot = ld<uint64_t>(kModuleBase + 0x12FB5E0);
    const uint64_t table = slot && native_guest_span(slot, 8, 1) ? ld<uint64_t>(slot) : 0;
    const uint64_t layers = table && native_guest_span(table, 0x50, 1) && ld<uint32_t>(table + 0x40) > 2 ? ld<uint64_t>(table + 0x48) : 0;
    const uint64_t view = layers && native_guest_span(layers, 8 * 3, 1) ? ld<uint64_t>(layers + 8 * 2) : 0;  // player 1's
    const uint64_t renderer = view && native_guest_span(view, 0x1028, 1) ? ld<uint64_t>(view + 0x1020) : 0;
    if (!renderer || !native_guest_span(renderer, 0x423A, 3)) return;
    const uint8_t turns = ld<uint8_t>(renderer + 0x4239), want = setting() > 1 || g_all ? 1 : 2;
    if (turns == want || (turns != 1 && turns != 2)) return;
    const uint32_t count = ld<uint32_t>(renderer + 0x4228);
    const uint64_t records = ld<uint64_t>(renderer + 0x4230);
    if (count < 4 || count > 16 || !records || !native_guest_span(records, 0x410 * 4, 1)) return;
    for (uint32_t k = 0; k < 4; k++)
        if (ld<uint8_t>(records + 0x410 * k + 0x409) != k / 2) return;
    st<uint8_t>(renderer + 0x4239, want);
    log("views: %s", want == 1 ? "all drawn in every step (NX_ALL_VIEWS)" : "the first four drawn in turns");
}
}  // namespace nx::views
