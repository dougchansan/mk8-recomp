// SPDX-License-Identifier: GPL-3.0-or-later
// Mario Kart 8 tests with a sphere around each racer whether a view sees it: samples counted, nothing written, and with
// none the game skips draws that belong to the racer. The sphere is drawn as points, each one pixel: it counts as seen
// only with one of its 258 points in the view and in front of the scenery. Where a view reaches between them, the racer
// can be seen and its sphere not. The points come in pairs, one of a ring and one of the ring below, along each pair of
// rings: as a triangle strip the same list covers the bands between them (all but the caps at the poles, seen from
// within), without other indices.
#pragma once
#include "nvn_draw_state.h"

namespace nx::nvn {
// A draw of that sphere: its point lists at three levels of detail, as lists of points that write nothing.
inline bool sphere_test(const replay::State& s, uint32_t mode, bool indexed, int32_t indices) {
    if (mode != 0 || !indexed || (indices != 1026 && indices != 258 && indices != 66)) return false;
    for (const uint8_t mask : s.mask.mask)
        if (mask) return false;
    return s.depth.depth_test && !s.depth.depth_write && !s.depth.stencil_test && s.uniforms[0][1].size == 32;
}
// Drawn whole: both sides, for a camera next to it or in it.
inline constexpr uint32_t kSphereTestMode = 5;  // NVN's triangle strip
inline PolygonInfo sphere_test_polygon(PolygonInfo p) { return p.cull = 0, p.mode = 2, p; }
}  // namespace nx::nvn
