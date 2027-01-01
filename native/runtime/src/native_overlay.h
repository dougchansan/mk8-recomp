// SPDX-License-Identifier: GPL-3.0-or-later
// NX_OVERLAY=1: a small metrics panel copied into the top-left corner of each displayed frame (nvn_overlay.cpp).
// FPS: frames the game submitted per second; VPS: frames shown per second (equal unless a frame is dropped or
// repeated); frame time average and worst over the last half second; frames over 20 ms; render size; FG: frame
// generation (none exists here, always OFF). Text is drawn on the CPU and copied, so no shader or pipeline is added.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace nx {

bool overlay_on();
// Rasterizes `lines` (upper case, digits, . : / - % x and space) with a 5x7 font at `scale` into BGRA pixels on a
// dark panel. Returns false when a character has no glyph (drawn as a box). Width and height are set.
bool overlay_raster(const std::vector<std::string>& lines, uint32_t scale, std::vector<uint32_t>& pixels,
                    uint32_t& width, uint32_t& height);
// The game's present calls (nvn_queue.cpp) and the frames shown (gpu_present), for the rates above.
void overlay_note_game_present(uint64_t now_ns);
void overlay_note_shown(uint64_t now_ns, uint32_t render_width, uint32_t render_height);
// The panel's current lines (refreshed twice a second).
std::vector<std::string> overlay_lines();

}  // namespace nx
