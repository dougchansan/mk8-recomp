// NX_ULTRAWIDE=auto|W:H|WxH: a wider view on a display wider than 16:9. Every picture inside the game keeps its size and
// its 16:9 shape; its cameras see k = (display shape) / (16:9) more to the sides, squeezed, and the present stretches
// the finished picture over the display, which puts the shapes right again. auto: the shape of the window, followed
// while it changes. Off (the default) nothing here runs.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace nx::wide {

enum class Mode { Off, Auto, Fixed };
struct Setting { Mode mode = Mode::Off; float factor = 1; };

// How much wider than 16:9. A display that is narrower, or wider by less than 2%, is 16:9.
inline float factor_of(double w, double h) {
    const double k = w > 0 && h > 0 ? w / h * 9 / 16 : 1;
    return k < 1.02 ? 1.0f : k > 4 ? 4.0f : float(k);
}

inline Setting parse(const char* e) {
    unsigned w = 0, h = 0;
    if (!e || !*e || !std::strcmp(e, "0")) return {};
    if (!std::strcmp(e, "1") || !std::strcmp(e, "auto")) return {Mode::Auto, 1};
    if (std::sscanf(e, "%ux%u", &w, &h) == 2 || std::sscanf(e, "%u:%u", &w, &h) == 2) return {Mode::Fixed, factor_of(w, h)};
    return {};
}

// What is squeezed about the middle of a part [a, b] of the picture (0..1) moves by this (-1..1 across the part) to be
// squeezed about the middle of the picture.
inline float part_shift(float a, float b, float k) { return (a + b - 1) / (b - a) * (1 / k - 1); }

// The middle (-1..1) of player 5 + n's part in the lower row: thirds with 5 or 6 players, quarters with 7 or 8.
inline float lower_middle(uint32_t n, uint32_t players) { return players >= 7 ? (float(n) * 2 - 3) / 4 : float(n) * 2 / 3; }

// Is a flat picture (middle and width as drawn, scale within its layout) meant to cover the view from side to side? Not one that
// is scaled up to that size for a moment, such as the start signal.
inline bool fills_view(float middle, float width, float scale, float view) {
    return std::fabs(width) >= view - 1.5f && std::fabs(middle) < 8 && std::fabs(scale) < 1.5f;
}

// Is a place (0: the middle) in a layout `half` wide each way near one of its sides?
inline bool near_side(float place, float half) { return std::fabs(place) >= half * 0.55f; }

// Where that place comes to when the layout shows k times more: near a side as far from the edge as before, else where it was. The
// battle timer starts near a side and is put between the views after that.
inline float moved_out(float place, float half, float k) { return near_side(place, half) ? place + std::copysign(half * (k - 1), place) : place; }

float factor();                                   // k now; 1: off, or not wider than 16:9
void shown_in(uint32_t width, uint32_t height, bool between);  // the present: size of the window's picture; an in-between one
void page(uint64_t page, uint64_t matrix);             // a page of flat pictures is about to use this projection
void install();                                   // after the modules are loaded

}  // namespace nx::wide