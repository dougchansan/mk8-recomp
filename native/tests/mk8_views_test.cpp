// SPDX-License-Identifier: GPL-3.0-or-later
// When the views are drawn in turns (runtime/src/mk8_views.h).
#include <cstdio>

#include "../runtime/src/mk8_views.h"

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) std::printf("FAIL %s\n", what), failures++; };
    auto run = [](nx::views::Time& t, double ms, int steps) { bool all = true; while (steps--) all = t.step(ms); return all; };
    nx::views::Time light;
    check(run(light, 9, 3000), "a light race draws all");
    check(run(light, 12.5, 3000), "all are kept while they fit");
    nx::views::Time spikes;
    bool kept = true;
    for (int k = 0; k < 3000; k++) kept &= spikes.step(k % 200 ? 9 : 400);
    check(kept, "single long steps change nothing");
    nx::views::Time heavy;
    check(run(heavy, 9, 600), "a race begins with all");
    check(!run(heavy, 16, 300), "a heavy stretch goes to turns");
    check(!run(heavy, 12, 6000), "turns stay while all would not fit");
    check(run(heavy, 8, 600), "all again once there is time");
    nx::views::Time later(14.5);
    check(run(later, 14, 3000), "a higher limit keeps all longer");
    check(!run(later, 16, 600) && !run(later, 12, 3000) && run(later, 11, 600), "and has them back sooner");
    nx::views::Time between;
    int changes = 0;
    bool last = true;
    for (int k = 0; k < 6000; k++)
        if (const bool all = between.step(last ? 16 : 9); all != last) last = all, changes++;
    check(changes <= 6000 / 300, "no change within five seconds of the last");
    // Turns fit easily and all do not: tried again only once in a while (it was every ten seconds).
    nx::views::Time canyon;
    changes = 0, last = true;
    int turns = 0;
    for (int k = 0; k < 60 * 300; k++) {
        if (const bool all = canyon.step(last ? 17 : 9.5); all != last) last = all, changes++;
        turns += !last;
    }
    check(changes <= 8, "a track too heavy for all stays with turns");
    check(turns > 60 * 270, "nearly all race long");
    check(run(canyon, 6, 600), "a light race after it has all again");
    nx::views::Time jump;
    run(jump, 10, 600);
    check(!run(jump, 18, 25), "a jump goes to turns before 100 ms are lost");
    nx::views::Time pair;
    run(pair, 10, 600);
    check(run(pair, 33, 3) && run(pair, 10, 600), "three long steps in a row do not");
    if (!failures) std::puts("mk8_views_test: ok");
    return failures != 0;
}
