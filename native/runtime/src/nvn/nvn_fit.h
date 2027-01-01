// Where the game's picture goes in a window of another shape: as large as it fits, centred, never stretched.
#pragma once
#include <cstdint>

namespace nx::nvn {

struct PictureRect { int32_t x, y, w, h; };

// A window that differs by a few pixels only (rounding of its borders) is filled: no hairline bars.
inline PictureRect fit_picture(uint32_t pw, uint32_t ph, uint32_t ww, uint32_t wh) {
    PictureRect all{0, 0, int32_t(ww), int32_t(wh)};
    if (!pw || !ph || !ww || !wh) return all;
    const uint32_t w = uint32_t(uint64_t(wh) * pw / ph), h = uint32_t(uint64_t(ww) * ph / pw);
    if (w + 4 < ww) return {int32_t((ww - w) / 2), 0, int32_t(w ? w : 1), int32_t(wh)};
    if (h + 4 < wh) return {0, int32_t((wh - h) / 2), int32_t(ww), int32_t(h ? h : 1)};
    return all;
}

}  // namespace nx::nvn
