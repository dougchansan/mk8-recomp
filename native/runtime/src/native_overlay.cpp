// SPDX-License-Identifier: GPL-3.0-or-later
// The metrics overlay's text and rates (native_overlay.h). No Vulkan here: nvn_vk.cpp copies the pixels.
#include "native_overlay.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace nx {

namespace {

// 5x7 glyphs, one string of 35 cells per character ('#' set), rows top to bottom.
struct Glyph {
    char c;
    const char* rows;
};
constexpr Glyph kFont[] = {
    {'0', ".###.#...##..###.#.###..##...#.###."}, {'1', "..#...##....#....#....#....#...###."},
    {'2', ".###.#...#....#...#...#...#...#####"}, {'3', "#####...#...#.....#.....##...#.###."},
    {'4', "...#...##..#.#.#..#.#####...#....#."}, {'5', "######....####.....#....##...#.###."},
    {'6', "..##..#...#....####.#...##...#.###."}, {'7', "#####....#...#...#...#....#....#..."},
    {'8', ".###.#...##...#.###.#...##...#.###."}, {'9', ".###.#...##...#.####....#...#..##.."},
    {'A', ".###.#...##...#######...##...##...#"}, {'B', "####.#...##...#####.#...##...#####."},
    {'C', ".###.#...##....#....#....#...#.###."}, {'D', "###..#..#.#...##...##...##..#.###.."},
    {'E', "######....#....####.#....#....#####"}, {'F', "######....#....####.#....#....#...."},
    {'G', ".###.#...##....#.####...##...#.####"}, {'H', "#...##...##...#######...##...##...#"},
    {'I', ".###...#....#....#....#....#...###."}, {'J', "..###...#....#....#....##..#..##..."},
    {'K', "#...##..#.#.#..##...#.#..#..#.#...#"}, {'L', "#....#....#....#....#....#....#####"},
    {'M', "#...###.###.#.##.#.##...##...##...#"}, {'N', "#...##...###..##.#.##..###...##...#"},
    {'O', ".###.#...##...##...##...##...#.###."}, {'P', "####.#...##...#####.#....#....#...."},
    {'Q', ".###.#...##...##...##.#.##..#..##.#"}, {'R', "####.#...##...#####.#.#..#..#.#...#"},
    {'S', ".####.....#.....###.....#....#####."}, {'T', "#####..#....#....#....#....#....#.."},
    {'U', "#...##...##...##...##...##...#.###."}, {'V', "#...##...##...##...##...#.#.#...#.."},
    {'W', "#...##...##...##.#.##.#.##.#.#.#.#."}, {'X', "#...##...#.#.#...#...#.#.#...##...#"},
    {'Y', "#...##...#.#.#...#....#....#....#.."}, {'Z', "#####....#...#...#...#...#....#####"},
    {'.', "..............................##..."}, {':', ".......##..##.......##..##........."},
    {'/', ".........#...#...#...#...#........."}, {'-', "...............###................."},
    {'%', "##...##..#...#...#...#...#..##...##"}, {' ', "..................................."},
    {'(', "...#...#...#....#....#.....#.....#."}, {')', ".#.....#.....#....#....#...#...#..."},
};

const char* glyph(char c) {
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    for (const Glyph& g : kFont)
        if (g.c == c) return g.rows;
    return nullptr;
}

std::mutex g_lock;
uint64_t g_window_start = 0, g_game = 0, g_shown = 0, g_last_shown = 0, g_worst = 0, g_late = 0, g_sum = 0;
uint32_t g_w = 0, g_h = 0;
std::vector<std::string> g_lines{"FPS -", "VPS -", "FT -", "MAX -", "LATE -", "RES -", "FG OFF"};

}  // namespace

bool overlay_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_OVERLAY");
        return e && e[0] == '1';
    }();
    return on;
}

bool overlay_raster(const std::vector<std::string>& lines, uint32_t scale, std::vector<uint32_t>& pixels,
                    uint32_t& width, uint32_t& height) {
    scale = std::clamp<uint32_t>(scale, 1, 8);
    size_t columns = 1;
    for (const auto& l : lines) columns = std::max(columns, l.size());
    const uint32_t pad = 2 * scale, cell_w = 6 * scale, cell_h = 9 * scale;
    width = uint32_t(columns) * cell_w + 2 * pad;
    height = uint32_t(std::max<size_t>(1, lines.size())) * cell_h + 2 * pad;
    pixels.assign(size_t(width) * height, 0xFF101010u);  // BGRA: dark grey panel, opaque
    bool all = true;
    for (size_t row = 0; row < lines.size(); row++)
        for (size_t col = 0; col < lines[row].size(); col++) {
            const char* g = glyph(lines[row][col]);
            if (!g) all = false;
            for (uint32_t gy = 0; gy < 7; gy++)
                for (uint32_t gx = 0; gx < 5; gx++) {
                    const bool on = g ? g[gy * 5 + gx] == '#' : (gx == 0 || gx == 4 || gy == 0 || gy == 6);
                    if (!on) continue;
                    for (uint32_t sy = 0; sy < scale; sy++)
                        for (uint32_t sx = 0; sx < scale; sx++) {
                            const uint32_t x = pad + uint32_t(col) * cell_w + gx * scale + sx;
                            const uint32_t y = pad + uint32_t(row) * cell_h + gy * scale + sy;
                            pixels[size_t(y) * width + x] = 0xFF40FF40u;  // green text
                        }
                }
        }
    return all;
}

void overlay_note_game_present(uint64_t) {
    std::lock_guard lk(g_lock);
    g_game++;
}

void overlay_note_shown(uint64_t now, uint32_t render_width, uint32_t render_height) {
    std::lock_guard lk(g_lock);
    if (!g_window_start) g_window_start = now;
    if (g_last_shown) {
        const uint64_t dt = now - g_last_shown;
        g_sum += dt, g_worst = std::max(g_worst, dt), g_late += dt > 20'000'000;
    }
    g_last_shown = now, g_shown++, g_w = render_width, g_h = render_height;
    const uint64_t span = now - g_window_start;
    if (span < 500'000'000 || g_shown < 2) return;
    char b[64];
    std::vector<std::string> lines;
    std::snprintf(b, sizeof b, "FPS %.1f", double(g_game) * 1e9 / double(span)), lines.push_back(b);
    std::snprintf(b, sizeof b, "VPS %.1f", double(g_shown) * 1e9 / double(span)), lines.push_back(b);
    std::snprintf(b, sizeof b, "FT %.2f MS", double(g_sum) / 1e6 / double(g_shown - 1 ? g_shown - 1 : 1)),
        lines.push_back(b);
    std::snprintf(b, sizeof b, "MAX %.2f MS", double(g_worst) / 1e6), lines.push_back(b);
    std::snprintf(b, sizeof b, "LATE %llu", (unsigned long long)g_late), lines.push_back(b);
    std::snprintf(b, sizeof b, "RES %uX%u", g_w, g_h), lines.push_back(b);
    lines.push_back("FG OFF");
    g_lines = lines;
    g_window_start = now, g_game = 0, g_shown = 0, g_worst = 0, g_late = 0, g_sum = 0;
}

std::vector<std::string> overlay_lines() {
    std::lock_guard lk(g_lock);
    return g_lines;
}

}  // namespace nx
