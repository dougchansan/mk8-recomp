// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace nx::nvn {
inline bool native_bc3_block_candidate(uint32_t format, uint32_t target, uint32_t samples) {
    return (format == 0x44 || format == 0x48) && samples <= 1 &&
        (target == 1 || target == 4 || target == 8 || target == 9);
}
inline bool native_bc3_integer_view(uint32_t format, uint32_t view) {
    return (format == 0x44 || format == 0x48) && view == 0x2f;
}
inline uint32_t native_bc3_block_extent(uint32_t texels) {
    return texels / 4 + (texels % 4 != 0);
}
}
