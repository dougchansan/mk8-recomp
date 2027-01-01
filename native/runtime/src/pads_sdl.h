// Real controllers for up to eight local players on Windows, through SDL (Xbox, PlayStation, Switch and others).
// XInput alone stops at four. Built when SDL3 is found (NX_SDL_PADS); without it platform_win.cpp reads XInput.
#pragma once
#include <cstddef>
#include <string>
#include <vector>

#include "platform.h"

namespace nx::plat {

constexpr unsigned kPads = 8;

// Which player a newly found controller gets. A controller keeps its player while it is connected. One that was seen
// before, or is named in NX_PAD_ORDER, gets the same player back; any other one gets the first free player.
class PadSeats {
public:
    void order(const std::string& paths);  // NX_PAD_ORDER: device paths, player 1 first, separated by '|'
    // `present`: the paths of all connected controllers. Returns the path of each player, empty when there is none.
    const std::vector<std::string>& update(const std::vector<std::string>& present);

private:
    std::vector<std::string> seated_ = std::vector<std::string>(kPads), last_ = std::vector<std::string>(kPads);
};

// The state of a player's controller; false when they have none. The first call starts the reader thread.
bool sdl_pad_read(unsigned player, PadState& p);
bool sdl_pads_failed();  // SDL did not start: read XInput instead

// NX_VIRTUAL_PADS=<n>: n simulated controllers go the whole way through SDL; `source` presses their buttons.
void sdl_pads_virtual_source(void (*source)(unsigned player, PadState& p));

}  // namespace nx::plat
