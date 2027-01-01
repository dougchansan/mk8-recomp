#include "pads_sdl.h"

#include <algorithm>
#include <sstream>

namespace nx::plat {

void PadSeats::order(const std::string& paths) {
    std::istringstream in(paths);
    std::string path;
    for (unsigned n = 0; n < kPads && std::getline(in, path, '|'); n++) last_[n] = path;
}

const std::vector<std::string>& PadSeats::update(const std::vector<std::string>& present) {
    auto among = [](const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); };
    for (auto& s : seated_)
        if (!among(present, s)) s.clear();
    for (const bool returning : {true, false})
        for (const auto& path : present) {
            if (path.empty() || among(seated_, path)) continue;
            for (unsigned n = 0; n < kPads; n++) {
                if (!seated_[n].empty() || (returning && last_[n] != path)) continue;
                std::replace(last_.begin(), last_.end(), path, std::string());  // one player per controller
                seated_[n] = last_[n] = path;
                break;
            }
        }
    return seated_;
}

}  // namespace nx::plat

#ifdef NX_SDL_PADS
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <nx/runtime.h>

#include <array>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace nx::plat {
namespace {

struct Reading {
    bool connected = false;
    PadState state;
};
std::mutex g_lock;
std::array<Reading, kPads> g_readings;
std::atomic<bool> g_failed{false};
void (*g_virtual_source)(unsigned, PadState&) = nullptr;

struct Button {
    SDL_GamepadButton sdl;
    uint64_t npad;
};
// By place, as the XInput reader does: the right face button is A, the bottom one B, whatever is printed on them.
constexpr Button kButtons[] = {
    {SDL_GAMEPAD_BUTTON_EAST, kA}, {SDL_GAMEPAD_BUTTON_SOUTH, kB}, {SDL_GAMEPAD_BUTTON_NORTH, kX}, {SDL_GAMEPAD_BUTTON_WEST, kY},
    {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, kL}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, kR},
    {SDL_GAMEPAD_BUTTON_START, kPlus}, {SDL_GAMEPAD_BUTTON_BACK, kMinus},
    {SDL_GAMEPAD_BUTTON_LEFT_STICK, kStickL}, {SDL_GAMEPAD_BUTTON_RIGHT_STICK, kStickR},
    {SDL_GAMEPAD_BUTTON_DPAD_LEFT, kLeft}, {SDL_GAMEPAD_BUTTON_DPAD_UP, kUp},
    {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, kRight}, {SDL_GAMEPAD_BUTTON_DPAD_DOWN, kDown}};
constexpr int kTrigger = 12850, kDeadZone = 7849;  // XInput's 100 of 255, and its dead zone

PadState state_of(SDL_Gamepad* pad) {
    PadState p;
    for (const Button& b : kButtons)
        if (SDL_GetGamepadButton(pad, b.sdl)) p.buttons |= b.npad;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > kTrigger) p.buttons |= kZL;
    if (SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > kTrigger) p.buttons |= kZR;
    auto stick = [pad](SDL_GamepadAxis a, int sign) {  // SDL's y grows downwards
        const int v = SDL_GetGamepadAxis(pad, a);
        return v > -kDeadZone && v < kDeadZone ? 0 : std::clamp(sign * v, -kStickMax, kStickMax);
    };
    p.lx = stick(SDL_GAMEPAD_AXIS_LEFTX, 1), p.ly = stick(SDL_GAMEPAD_AXIS_LEFTY, -1);
    p.rx = stick(SDL_GAMEPAD_AXIS_RIGHTX, 1), p.ry = stick(SDL_GAMEPAD_AXIS_RIGHTY, -1);
    return p;
}

// NX_VIRTUAL_PADS: controllers without hardware, so a whole run can be driven through SDL.
std::vector<SDL_Joystick*> attach_virtual() {
    std::vector<SDL_Joystick*> all;
    const char* e = std::getenv("NX_VIRTUAL_PADS");
    for (int n = 0; g_virtual_source && e && n < std::min(int(kPads), std::atoi(e)); n++) {
        SDL_VirtualJoystickDesc d;
        SDL_INIT_INTERFACE(&d);
        d.type = SDL_JOYSTICK_TYPE_GAMEPAD, d.naxes = SDL_GAMEPAD_AXIS_COUNT, d.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        d.name = "simulated controller";
        SDL_Joystick* j = SDL_OpenJoystick(SDL_AttachVirtualJoystick(&d));
        if (!j) { log("input: no simulated controller: %s", SDL_GetError()); break; }
        for (auto t : {SDL_GAMEPAD_AXIS_LEFT_TRIGGER, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER}) SDL_SetJoystickVirtualAxis(j, t, -32768);
        all.push_back(j);
    }
    return all;
}

void press_virtual(const std::vector<SDL_Joystick*>& pads) {
    for (unsigned n = 0; n < pads.size(); n++) {
        PadState p;
        g_virtual_source(n, p);
        for (const Button& b : kButtons) SDL_SetJoystickVirtualButton(pads[n], b.sdl, (p.buttons & b.npad) != 0);
        SDL_SetJoystickVirtualAxis(pads[n], SDL_GAMEPAD_AXIS_LEFTX, Sint16(p.lx));
        SDL_SetJoystickVirtualAxis(pads[n], SDL_GAMEPAD_AXIS_LEFTY, Sint16(-p.ly));
        SDL_SetJoystickVirtualAxis(pads[n], SDL_GAMEPAD_AXIS_RIGHTX, Sint16(p.rx));
        SDL_SetJoystickVirtualAxis(pads[n], SDL_GAMEPAD_AXIS_RIGHTY, Sint16(-p.ry));
        SDL_SetJoystickVirtualAxis(pads[n], SDL_GAMEPAD_AXIS_LEFT_TRIGGER, p.buttons & kZL ? 32767 : -32768);
        SDL_SetJoystickVirtualAxis(pads[n], SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, p.buttons & kZR ? 32767 : -32768);
    }
}

struct Device {
    SDL_JoystickID id;
    SDL_Gamepad* pad;
    std::string path;
};

// Close what is gone and open what is new. tools/play.pyw names the controllers the same way (path, #2 for a twin).
bool rescan(std::vector<Device>& devices) {
    int count = 0;
    SDL_JoystickID* ids = SDL_GetGamepads(&count);
    if (!ids) return false;
    bool changed = false;
    for (size_t k = devices.size(); k-- > 0;)
        if (std::find(ids, ids + count, devices[k].id) == ids + count || !SDL_GamepadConnected(devices[k].pad)) {
            SDL_CloseGamepad(devices[k].pad);
            devices.erase(devices.begin() + k), changed = true;
        }
    for (int k = 0; k < count; k++) {
        if (std::any_of(devices.begin(), devices.end(), [&](const Device& d) { return d.id == ids[k]; })) continue;
        SDL_Gamepad* pad = SDL_OpenGamepad(ids[k]);
        if (!pad) continue;  // tried again at the next scan
        const char* p = SDL_GetGamepadPath(pad);
        const std::string base = p && *p ? p : "?";
        std::string path = base;
        for (int twin = 2; std::any_of(devices.begin(), devices.end(), [&](const Device& d) { return d.path == path; }); twin++)
            path = base + "#" + std::to_string(twin);
        devices.push_back({ids[k], pad, path}), changed = true;
    }
    SDL_free(ids);
    return changed;
}

void reader() {
    SDL_SetMainReady();
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");  // SDL owns no window, so it never has the focus
    SDL_SetHint(SDL_HINT_JOYSTICK_THREAD, "1");                   // its own message loop for Windows' device messages
    SDL_SetHint(SDL_HINT_JOYSTICK_RAWINPUT, "1");                 // more than four Xbox controllers
    if (!SDL_Init(SDL_INIT_GAMEPAD)) {
        log("input: SDL could not start, XInput it is: %s", SDL_GetError());
        g_failed = true;
        return;
    }
    const auto simulated = attach_virtual();
    PadSeats seats;
    if (const char* order = std::getenv("NX_PAD_ORDER")) seats.order(order);
    std::vector<Device> devices;
    std::array<SDL_Gamepad*, kPads> player{};
    for (unsigned turn = 0;; turn++) {
        if (!simulated.empty()) press_virtual(simulated);
        SDL_UpdateGamepads();
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        if (turn % 128 == 0 && rescan(devices)) {
            std::vector<std::string> present;
            for (const Device& d : devices) present.push_back(d.path);
            const auto& seated = seats.update(present);
            for (unsigned n = 0; n < kPads; n++) {
                SDL_Gamepad* now = nullptr;
                for (const Device& d : devices)
                    if (!seated[n].empty() && d.path == seated[n]) now = d.pad;
                if (now && now != player[n]) log("input: player %u has %s", n + 1, SDL_GetGamepadName(now));
                if (!now && player[n]) log("input: player %u's controller is gone", n + 1);
                player[n] = now;
            }
        }
        std::array<Reading, kPads> next;
        for (unsigned n = 0; n < kPads; n++)
            if (player[n]) next[n] = {true, state_of(player[n])};
        {
            std::lock_guard guard(g_lock);
            g_readings = next;
        }
        SDL_Delay(2);
    }
}

}  // namespace

void sdl_pads_virtual_source(void (*source)(unsigned, PadState&)) { g_virtual_source = source; }

bool sdl_pads_failed() { return g_failed; }

bool sdl_pad_read(unsigned player, PadState& p) {
    static std::once_flag once;
    std::call_once(once, [] { std::thread(reader).detach(); });
    if (player >= kPads) return false;
    std::lock_guard guard(g_lock);
    if (!g_readings[player].connected) return false;
    p = g_readings[player].state;
    return true;
}

}  // namespace nx::plat
#endif
