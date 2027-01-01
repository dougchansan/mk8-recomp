// NX_RES_SCALE: the picture's targets hold s times the pixels each way, whatever the number of players. The game keeps
// seeing the sizes it asked for (Texture::width, copies, views, identity); only the host image behind a target is larger
// or smaller, and what the replay takes from the game in pixels (viewports, scissors, copy rectangles, the window crop)
// is mapped on the way in. The shaders read textures by 0..1 coordinates and by the size of the image that is bound, so
// they need no change. This header is the arithmetic alone (tests/native_res_scale_test.cpp).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace nx::nvn::res {

constexpr float kLeast = 0.5f, kMost = 4.0f;

// "1.5", "2x", "0.667", or lines: "720p", "1440p" (of the game's 1080). 1 for nothing, nonsense and 1 itself.
inline float parse(const char* text) {
    if (!text || !*text) return 1.0f;
    char* end = nullptr;
    double v = std::strtod(text, &end);
    if (end == text || !std::isfinite(v) || v <= 0) return 1.0f;
    if (*end == 'p' || *end == 'P') v /= 1080.0, end++;
    else if (*end == 'x' || *end == 'X') end++;
    if (*end) return 1.0f;
    v = std::clamp(v, double(kLeast), double(kMost));
    return std::fabs(v - 1.0) < 0.001 ? 1.0f : float(v);
}
inline float scale() {
    static const float s = parse(std::getenv("NX_RES_SCALE"));
    return s;
}
inline bool on() { return scale() != 1.0f; }

// What every texture sharing one image has in common (nvn_image.cpp StorageKey): the answer may depend on nothing else,
// or a colour and a depth target of one pass could end up with different sizes.
struct Shape {
    uint32_t width = 0, height = 0, depth = 1, levels = 1;
    uint32_t target = 1;   // NVN: 1 is a plain 2D texture
    uint32_t samples = 0;
    bool compressed = false;
};

// The picture and its parts: the screen, a view of a split screen, the stands of the character select (960x473, 960x311),
// their halves and quarters, and smaller 16:9 pictures. All are the screen's 1920 divided by a whole number wide, give or
// take two pixels for a view (639 and 642 of three columns, their halves 318 to 321). One layer, or the two of the light
// buffers. Everything else keeps its size: shadow maps, cube maps, volumes, tables, icons, and the
// bloom chain, whose heights the game rounds up to 8 pixels (270 to 272, 118 to 120) and which it blurs by fractions of
// its own size, so it looks the same and costs nothing more.
inline bool scales(const Shape& s) {
    if (s.compressed || s.samples > 1 || s.levels > 2) return false;
    if (!(s.target == 1 && s.depth <= 1) && !(s.target == 4 && s.depth == 2)) return false;
    if (!s.width || !s.height || s.width > 1920 || s.height > 1080) return false;
    const uint32_t n = (1920 + s.width / 2) / s.width;  // the columns it is one of
    const uint32_t off = n * s.width > 1920 ? n * s.width - 1920 : 1920 - n * s.width;
    const bool view = s.width >= 240 && s.height >= 135 && 1080 % s.height == 0 && off <= 2 * n;
    const bool stand = s.width >= 480 && s.height >= 135 && s.height % 8 && !off;
    return view || stand || (s.height >= 180 && s.width * 9 == s.height * 16);
}

inline uint32_t host_size(uint32_t guest, float s) {
    return std::max(1u, uint32_t(std::lround(double(guest) * s)));
}
inline uint32_t level_size(uint32_t size, uint32_t level) { return std::max(1u, size >> level); }

// A pixel edge of the game's image on the host's: edges, not widths, are rounded, so the views of a split screen that
// touch in the game touch here too, and the whole span is exactly the whole span.
inline int32_t edge(int32_t at, uint32_t guest, uint32_t host) {
    return guest == host || !guest ? at : int32_t(std::lround(double(at) * host / guest));
}
// The span [at, at + size), at least one pixel unless it was empty.
inline void span(int32_t& at, int32_t& size, uint32_t guest, uint32_t host) {
    if (guest == host || !guest) return;
    const int32_t from = edge(at, guest, host), to = edge(at + size, guest, host);
    at = from, size = size > 0 ? std::max(1, to - from) : to - from;
}

}  // namespace nx::nvn::res