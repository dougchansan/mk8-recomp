// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace nx::nvn {void set_native_origin(uint64_t,uint32_t);uint32_t native_window_origin();
// NVNdepthMode the game set (0 NEAR_IS_MINUS_W, NVN's default; 1 NEAR_IS_ZERO), and whether pipelines follow it
// (NX_IGNORE_DEPTH_MODE=1: they keep clip-space z in -1..1 whatever the mode).
uint32_t native_depth_mode();bool native_clip_z_minus_one_to_one();}
