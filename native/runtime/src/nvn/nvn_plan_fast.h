// SPDX-License-Identifier: GPL-3.0-or-later
// The shortcuts of the thread that plans a replay (docs: each is explained where it is used). NX_PLAN_SLOW=1 turns
// every one off, for bisecting; letters instead of 1 pick them, as in NX_DRAW_SLOW.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace nx::nvn {

enum : uint32_t {
    kPlanTree = 1,   // t: a submit's lists are not walked where they hold no dispatch and no fence (nvn_cmd.cpp)
    kPlanRuns = 2,   // r: runs of state commands without the steps between commands (nvn_replay.cpp)
    kPlanKey = 4,    // k: the last draw's pipeline key while nothing in it changed (nvn_draw.cpp)
    kPlanViews = 8,  // v: a texture's view and shape check kept with its handle for the submit (nvn_sets.cpp)
    kPlanNulls = 16, // n: an empty handle asked again only when its own slots changed (nvn_sets.cpp)
    kPlanWrites = 32,// w: a planned draw's descriptor writes stored once, in their final form (nvn_sets.cpp)
    kPlanHost = 64,  // h: the uploads of host blocks (support buffer, c[0], zero stream) found without a lookup
    kPlanAhead = 128,// p: memory the next steps read is asked for early (prefetches: they change nothing else)
    kPlanFlat = 256, // d: the upload copies of a submit in a hash table, not a tree (nvn_dedup.cpp; from its next reset)
};
// Written by tests only, with no replay running.
inline uint32_t g_plan_slow = [] {
    const char* e = std::getenv("NX_PLAN_SLOW");
    uint32_t m = 0;
    for (; e && *e; e++) {
        const char* letters = "trkvnwhpd";
        const char* at = std::strchr(letters, *e);
        if (!at) return *e == '0' && !e[1] ? 0u : ~0u;
        m |= 1u << (at - letters);
    }
    return m;
}();
inline bool plan_fast(uint32_t what) { return !(g_plan_slow & what); }

}  // namespace nx::nvn