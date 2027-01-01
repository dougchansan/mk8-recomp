// Eight controllers: who gets which player, and every button and stick through SDL's simulated controllers.
#include "pads_sdl.h"
#include <nx/runtime.h>

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#ifdef NX_SDL_PADS
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#endif

using namespace nx::plat;

namespace nx {
void log(const char* f, ...) {
    va_list a;
    va_start(a, f), std::vprintf(f, a), va_end(a), std::puts("");
}
}  // namespace nx

static int bad = 0;
static void check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL: %s\n", what), bad++;
}

static void seats() {
    PadSeats s;
    auto v = s.update({"a", "b", "c"});
    check(v[0] == "a" && v[1] == "b" && v[2] == "c" && v[3].empty(), "in the order found");
    v = s.update({"a", "c"});
    check(v[0] == "a" && v[1].empty() && v[2] == "c", "the others stay when one goes");
    v = s.update({"a", "c", "b"});
    check(v[1] == "b", "back to the same player");
    s.update({"c"});
    v = s.update({"b", "a", "c"});
    check(v[0] == "a" && v[1] == "b" && v[2] == "c", "two back at once, in any order");
    s.update({"a", "c"});
    v = s.update({"a", "c", "new"});
    check(v[1] == "new", "a new one takes the free place");
    v = s.update({"a", "c", "new", "b"});
    check(v[3] == "b" && v[1] == "new", "nobody is moved");
    PadSeats o;
    o.order("x|y|z");
    v = o.update({"z"});
    check(v[2] == "z" && v[0].empty(), "the order asked for, found late");
    v = o.update({"z", "y", "x"});
    check(v[0] == "x" && v[1] == "y", "the order asked for");
    PadSeats n;
    v = n.update({"1", "2", "3", "4", "5", "6", "7", "8", "9"});
    check(v[7] == "8" && v.size() == 8, "a ninth waits");
    v = n.update({"2", "3", "4", "5", "6", "7", "8", "9"});
    check(v[0] == "9" && v[1] == "2", "and takes a place that comes free");
}

#ifdef NX_SDL_PADS
static bool wait_for(unsigned player, uint64_t buttons, int lx, int ly, int rx, int ry) {
    for (int k = 0; k < 400; k++, SDL_Delay(5)) {
        PadState p;
        if (sdl_pad_read(player, p) && p.buttons == buttons && p.lx == lx && p.ly == ly && p.rx == rx && p.ry == ry) return true;
    }
    return false;
}

static void through_sdl() {
    PadState p;
    sdl_pad_read(0, p);  // starts the reader
    for (int k = 0; k < 1000 && !SDL_WasInit(SDL_INIT_GAMEPAD); k++) SDL_Delay(5);
    int real = 0;  // controllers of the person running this come first: leave them alone
    SDL_Delay(600);
    SDL_free(SDL_GetGamepads(&real));
    if (real) { std::printf("%d real controller(s) connected: the simulated ones are skipped\n", real); return; }
    SDL_JoystickID ids[8];
    SDL_Joystick* j[8];
    for (int n = 0; n < 8; n++) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD, d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        ids[n] = SDL_AttachVirtualJoystick(&d), j[n] = SDL_OpenJoystick(ids[n]);
        check(j[n] != nullptr, "simulated controller");
        SDL_SetJoystickVirtualAxis(j[n], 4, -32768), SDL_SetJoystickVirtualAxis(j[n], 5, -32768);
    }
    for (unsigned n = 0; n < 8; n++) check(wait_for(n, 0, 0, 0, 0, 0), "all eight at rest");
    const struct { int button; uint64_t bit; } want[] = {
        {SDL_GAMEPAD_BUTTON_SOUTH, 1u << 1}, {SDL_GAMEPAD_BUTTON_EAST, 1u << 0}, {SDL_GAMEPAD_BUTTON_WEST, 1u << 3}, {SDL_GAMEPAD_BUTTON_NORTH, 1u << 2},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 1u << 6}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 1u << 7}, {SDL_GAMEPAD_BUTTON_START, 1u << 10}, {SDL_GAMEPAD_BUTTON_BACK, 1u << 11},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, 1u << 4}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 1u << 5},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 1u << 12}, {SDL_GAMEPAD_BUTTON_DPAD_UP, 1u << 13}, {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 1u << 14}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 1u << 15}};
    int turn = 0;
    for (const auto& w : want) {
        const unsigned n = turn++ % 8;
        SDL_SetJoystickVirtualButton(j[n], w.button, true);
        check(wait_for(n, w.bit, 0, 0, 0, 0), "button");
        for (unsigned o = 0; o < 8; o++)
            if (o != n) check(sdl_pad_read(o, p) && !p.buttons, "only that player's");
        SDL_SetJoystickVirtualButton(j[n], w.button, false);
        check(wait_for(n, 0, 0, 0, 0, 0), "released");
    }
    SDL_SetJoystickVirtualAxis(j[7], 0, -32768), SDL_SetJoystickVirtualAxis(j[7], 1, -32768);
    SDL_SetJoystickVirtualAxis(j[7], 2, 20000), SDL_SetJoystickVirtualAxis(j[7], 3, 5000);
    check(wait_for(7, 0, -32767, 32767, 20000, 0), "player 8: left and up, right stick right, dead zone");
    SDL_SetJoystickVirtualAxis(j[4], 4, 32767);
    check(wait_for(4, 1u << 8, 0, 0, 0, 0), "player 5: ZL");
    SDL_SetJoystickVirtualAxis(j[4], 4, -32768), SDL_SetJoystickVirtualAxis(j[4], 5, 32767);
    check(wait_for(4, 1u << 9, 0, 0, 0, 0), "player 5: ZR");
    SDL_CloseJoystick(j[2]), SDL_DetachVirtualJoystick(ids[2]);
    int k = 0;
    for (; k < 400 && sdl_pad_read(2, p); k++) SDL_Delay(5);
    check(k < 400, "player 3 unplugged");
    check(wait_for(4, 1u << 9, 0, 0, 0, 0), "player 5 stays player 5");
}
#endif

int main() {
    seats();
#ifdef NX_SDL_PADS
    through_sdl();
#endif
    std::puts(bad ? "FAIL" : "PASS");
    std::fflush(stdout);
    std::_Exit(bad != 0);  // the reader thread never ends
}
