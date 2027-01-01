// SPDX-License-Identifier: GPL-3.0-or-later
// The sphere Mario Kart 8 tests with (nvn_sphere_test.h): which draws are taken for it, and that its list of points, drawn
// as a strip of triangles, is hit wherever a point would be seen and also between them.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>
#include <vector>

#include "nvn/nvn_sphere_test.h"

using namespace nx::nvn;

namespace {
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void picks() {
    replay::State s;
    s.depth.depth_test = 1, s.uniforms[0][1].size = 32;
    for (int n : {1026, 258, 66}) check(sphere_test(s, 0, true, n), "the sphere at each level of detail");
    check(!sphere_test(s, 0, true, 260), "another list of points");
    check(!sphere_test(s, 4, true, 258), "triangles");
    check(!sphere_test(s, 0, false, 258), "points without indices");
    auto no = [&](auto change, const char* what) {
        replay::State other = s;
        change(other);
        check(!sphere_test(other, 0, true, 258), what);
    };
    no([](auto& o) { o.mask.mask[0] = 1; }, "it writes a colour");
    no([](auto& o) { o.mask.mask[7] = 8; }, "it writes a colour to the last target");
    no([](auto& o) { o.depth.depth_write = 1; }, "it writes depth");
    no([](auto& o) { o.depth.stencil_test = 1; }, "it may write stencil");
    no([](auto& o) { o.depth.depth_test = 0; }, "it is not hidden by anything");
    no([](auto& o) { o.uniforms[0][1].size = 64; }, "no sphere's block");
    PolygonInfo p;
    p.cull = 2, p.front = 1, p.mode = 0;
    const PolygonInfo whole = sphere_test_polygon(p);
    check(whole.cull == 0 && whole.mode == 2 && whole.front == 1, "filled, both sides");
}

using Vec = std::array<double, 3>;
Vec minus(const Vec& a, const Vec& b) { return {a[0] - b[0], a[1] - b[1], a[2] - b[2]}; }
Vec cross(const Vec& a, const Vec& b) { return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]}; }
double dot(const Vec& a, const Vec& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The game's list for 32 x 16 points and two poles, every `step`-th of them.
std::vector<Vec> points(int step) {
    std::vector<Vec> all, list;
    const double pi = std::acos(-1.0);
    for (int ring = 0; ring < 16; ring++)
        for (int k = 0; k < 32; k++) {
            const double t = pi * (ring + 1) / 17, a = 2 * pi * k / 32;
            all.push_back({std::sin(t) * std::cos(a), std::cos(t), std::sin(t) * std::sin(a)});
        }
    all.push_back({0, 1, 0}), all.push_back({0, -1, 0});
    for (int ring = 0; ring < 16; ring += step)
        for (int k = 0; k < 32; k += step) {
            list.push_back(all[size_t((k + step) % 32 + ring * 32)]);
            list.push_back(all[size_t(std::min(ring + step, 15) * 32 + k)]);
        }
    list.push_back(all[512]), list.push_back(all[513]);
    return list;
}

bool hit(const Vec& from, const Vec& along, const Vec& a, const Vec& b, const Vec& c) {
    const Vec u = minus(b, a), v = minus(c, a), p = cross(along, v);
    const double det = dot(u, p);
    if (std::fabs(det) < 1e-12) return false;
    const Vec s = minus(from, a), q = cross(s, u);
    const double x = dot(s, p) / det, y = dot(along, q) / det;
    return x >= 0 && y >= 0 && x + y <= 1 && dot(v, q) / det > 0;
}

void covers() {
    for (const auto& [step, count] : {std::pair{1, 1026}, {2, 258}, {4, 66}}) {
        const std::vector<Vec> list = points(step);
        check(int(list.size()) == count, "as many indices as the game draws");
        int inside = 0, missed = 0;
        // From outside and from within, through places all over a sphere a little smaller than the flat sides leave. The
        // strip is open around the poles, which only shows from within.
        const double reach = std::cos(std::acos(-1.0) * step / 32) * std::cos(std::acos(-1.0) * step / 34) * 0.95;
        for (const double away : {3.0, 1.05, 0.5})
            for (int i = 0; i < 400; i++) {
                const double y = 1 - 2 * (i + 0.5) / 400, a = i * 2.399963, h = std::sqrt(1 - y * y);
                if (away < 1 && std::fabs(y) > 0.95) continue;
                const Vec side{h * std::cos(a), y, h * std::sin(a)}, from{0.1 * away, 0.2 * away, away};
                const Vec along = minus({side[0] * reach, side[1] * reach, side[2] * reach}, from);
                bool found = false;
                for (size_t k = 0; k + 2 < list.size() && !found; k++) found = hit(from, along, list[k], list[k + 1], list[k + 2]);
                inside++, missed += !found;
            }
        check(inside > 1000 && missed == 0, "a line through the sphere meets the strip");
    }
}
}  // namespace

int main() {
    try {
        picks(), covers();
    } catch (const std::exception& e) {
        std::printf("FAILED: %s\n", e.what());
        return 1;
    }
    std::printf("ok\n");
}
