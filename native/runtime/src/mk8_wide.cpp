#include "mk8_wide.h"

#include <atomic>
#include <cstdlib>
#include <mutex>
#include <unordered_map>
#include <vector>

#include <nx/cpu.h>
#include <nx/runtime.h>

namespace nx::wide {
namespace {
Fn g_persp, g_shape, g_shift, g_screen, g_effects;
std::atomic<float> g_factor{1.0f};
Setting g_setting;
std::atomic<uint32_t> g_pictures{0}, g_karts_at{0}, g_menu_at{0}, g_again{0};

// The first row of a matrix makes the picture's x...
void squeeze(uint64_t matrix, float by) {
    for (int k = 0; k < 4; k++) st<float>(matrix + 4 * k, ld<float>(matrix + 4 * k) * by);
}
// ... and the last one what x is divided by: moves the picture by `by` (-1..1 across it).
void aside(uint64_t matrix, float by) {
    for (int k = 0; k < 4; k++) st<float>(matrix + 4 * k, ld<float>(matrix + 4 * k) + by * ld<float>(matrix + 48 + 4 * k));
}
// f(projection, layer, its id) for every layer of the picture that has a projection, until it returns true.
template <class F>
bool each_layer(F f) {
    const uint64_t slot = ld<uint64_t>(kModuleBase + 0x12FB5E0), t = slot ? ld<uint64_t>(slot) : 0;
    const uint32_t n = t ? ld<uint32_t>(t + 0x40) : 0;
    const uint64_t a = t ? ld<uint64_t>(t + 0x48) : 0;
    for (uint32_t i = 0; a && i < n && i < 32; i++)
        if (const uint64_t l = ld<uint64_t>(a + 8 * i))
            if (const uint64_t lens = ld<uint64_t>(l + 0x70); lens && f(lens, l, i)) return true;
    return false;
}
// Only the lenses of the layers are widened: shadows, mirrors, thumbnails and filters have others and stay as they are.
bool of_layer(uint64_t p) { return each_layer([&](uint64_t lens, uint64_t, uint32_t) { return lens == p; }); }

// Character select: each player's kart has a part of the picture for itself and stands on a flat panel. The panels are
// squeezed about the middle of the picture, so its karts are too, not about the middle of their parts as in a race.
bool karts_on_panels() { return g_karts_at && g_pictures - g_karts_at < 8; }
// The menus before it have the first kart ready outside a 16:9 picture.
bool karts_waiting() { return g_menu_at && g_pictures - g_menu_at < 8 && !karts_on_panels(); }
// How far a lens moves in its part of the picture (-1..1) for that.
float to_panel(uint64_t p) {
    float by = 0;
    const bool waiting = karts_waiting();
    if (waiting || karts_on_panels()) each_layer([&](uint64_t lens, uint64_t l, uint32_t id) {
        const float a = ld<float>(l + 0x30), b = ld<float>(l + 0x38);
        if (lens != p || b <= a) return false;
        by = !waiting ? part_shift(a / 1280, b / 1280, factor()) : id >= 2 && id <= 5 ? 4 : 0;
        return true;
    });
    return by;
}

// The lens object: its projection matrix, its width / height, and its offset.
void persp(CPU& c) {
    const uint64_t lens = c.x[0], to = c.x[1];
    const bool wide = factor() != 1.0f && of_layer(lens);
    g_persp(c);
    if (!wide) return;
    squeeze(to, 1 / factor());
    if (const float by = to_panel(lens); by != 0) aside(to, by);
}
void shape(CPU& c) {
    const bool wide = factor() != 1.0f && of_layer(c.x[0]);
    g_shape(c);
    if (wide) c.v[0].f32[0] *= factor();
}
void shift(CPU& c) {
    const uint64_t to = c.x[1];
    const bool wide = factor() != 1.0f && of_layer(c.x[0]);
    g_shift(c);
    if (wide) st<float>(to, ld<float>(to) / factor());
}

// Effects on the screen itself (speed lines, ink, drops) hang in front of the camera, as large as a 16:9 view: wider. A
// view's set of them (ten handles from +0x10) is placed and then moved on within one call.
thread_local uint64_t t_screen = 0;
void screen(CPU& c) {
    t_screen = c.x[0];
    g_screen(c);
    t_screen = 0;
}
void effects(CPU& c) {
    const float k = factor();
    if (t_screen && ld<uint64_t>(t_screen + 8) == c.x[0])
        for (uint64_t h = t_screen + 0x10; h < t_screen + 0x2E0; h += 0x48)
            if (const uint64_t set = ld<uint64_t>(h + 8); set && ld<uint32_t>(set + 0x20) == ld<uint32_t>(h + 0x10)) {
                const float x = ld<float>(set + 0xB8) * k;  // the game gives the same size to both
                if (ld<float>(set + 0xB4) == x) continue;
                st<float>(set + 0xB4, x);
                st<uint32_t>(set + 0x180, ld<uint32_t>(set + 0x180) | 8);
            }
    g_effects(c);
}

// The mod's HUD of player 5 + n (page id 0x92 + n) is on a layer as large as the picture, at the player's place in the
// lower row: that place is not squeezed, the HUD is.
struct Lower { uint32_t n = 4, players = 0; };
Lower lower_player(uint64_t page) {
    const uint32_t n = ld<uint32_t>(page + 0xE8) - 0x92;
    uint64_t p = n < 4 ? ld<uint64_t>(kModuleBase + 0x12FC388) : 0;
    for (uint32_t at : {0u, 0x28u, 0x248u, 0x10u}) p = p ? ld<uint64_t>(p + at) : 0;
    return p ? Lower{n, ld<uint32_t>(p + 0x188)} : Lower{};
}

// Pictures as wide as the view (veils, bars, blurred copies of the screen, lines between views) become as wide as the
// wider view. By their scale, as a copy of the screen is made in the size of its pane; those that hold others by their
// size, so that what they hold keeps its shape. The upright lines move out, and so does what a race shows near the sides of
// a player's view (coins and lap, place, items, timers, scores of a battle): as far from the edge as in a 16:9 view.
struct Pane { uint64_t at; uint32_t field; float base, set, half = 0; };  // half: moved out in a layout this wide each way
struct Panes { uint32_t since = 0, seen = 0, walked = 0; std::vector<Pane> list; };
std::mutex g_lock;
std::unordered_map<uint64_t, Panes> g_pages;
uint32_t g_name = 0;  // where a pane has its name
bool named(uint64_t pane, const char* start) {
    for (uint32_t i = 0; start[i]; i++)
        if (ld<char>(pane + g_name + i) != start[i]) return false;
    return true;
}
bool at_side(uint64_t pane, uint64_t parent, float place, float half) {
    static const bool off = std::getenv("NX_WIDE_HUD") && *std::getenv("NX_WIDE_HUD") == '0';
    if (off || !near_side(place, half)) return false;
    // The L_ ones are placed themselves with one player and hang in an N_ one with more, and the map is in the middle then.
    for (const char* n : {"N_LapCoinPos_00", "N_RankPos_00", "N_ItemBoxPos_00", "N_BtScore_MlTeamPos_00", "L_LapCoin_00", "L_Rank_00", "L_TVMap",
                          "L_BtCoinCount_00", "L_BtKeidoroCoin_00", "L_BtScore_00", "L_BtTimer_Ml", "L_BtTeamScore_00", "L_BtKeidoroWantedPos00",
                          "L_ShineScore_00", "L_TimerLap_00"})
        if (named(pane, n)) return true;
    // The timer of time trials. What holds it holds the time of a finished lap too, put back to the middle (L_TimerLap_00): moved
    // back as far, that one stays there.
    return parent && named(parent, "L_Timer_00") && named(pane, "N_All_00");
}
struct Walk { std::vector<Pane>& to; const std::vector<Pane> known; float middle, width; int left = 20000; float half = 0; };  // the pause page has thousands
void walk(Walk& w, uint64_t pane, float x, float scale, float zoom, int depth, uint64_t parent = 0) {
    if (!pane || depth > 16 || w.left-- <= 0) return;
    // What the game gave it, also where an earlier look has changed it.
    auto game = [&](uint32_t field) {
        const float now = ld<float>(pane + field);
        for (const Pane& p : w.known)
            if (p.at == pane && p.field == field && p.set == now) return p.base;
        return now;
    };
    auto keep = [&](uint32_t field, float half = 0) {
        for (const Pane& p : w.to)
            if (p.at == pane) return;
        w.to.push_back({pane, field, game(field), ld<float>(pane + field), half});
    };
    const uint64_t head = pane + 0x20;
    const bool holds = ld<uint64_t>(head) && ld<uint64_t>(head) != head;
    const float own = game(0x48), place = game(0x30);
    if (!depth) w.half = game(0x50) / 2;
    x += place * scale, scale *= own;
    if (depth > 1) zoom *= own;  // not the scale that fits a whole layout into its view
    if (named(pane, "P_Partition_y")) {
        if (place != 0) keep(0x30);
    } else if (at_side(pane, parent, place, w.half)) {
        keep(0x30, w.half);
    } else if ((named(pane, "P_") || named(pane, "W_")) && fills_view(x - w.middle, game(0x50) * scale, zoom, w.width)) {
        keep(holds || named(pane, "W_") ? 0x50 : 0x48);
    }
    int n = 0;
    for (uint64_t node = ld<uint64_t>(head); node && node != head && n < 400; node = ld<uint64_t>(node), n++) walk(w, node - 8, x, scale, zoom, depth + 1, pane);
}
void widen_panes(uint64_t page, const Lower& lower) {
    const uint64_t layout = ld<uint64_t>(page + 0x28), root = layout ? ld<uint64_t>(layout + 0x18) : 0;
    if (!root) return;
    for (uint32_t at = 0x60; !g_name && at < 0x120; at += 4)
        if (ld<uint64_t>(root + at) == 0x656E6150746F6F52ull) g_name = at;  // "RootPane"
    if (!g_name) return;
    const uint32_t now = g_pictures;
    std::lock_guard lk(g_lock);
    Panes& p = g_pages[page];
    const bool fresh = !p.seen || now - p.seen > 8;
    if (fresh || now - p.walked >= (now - p.since < 64 ? 16u : 128u)) {  // again: what comes in may be small at first
        p.walked = now;
        float width = 1280;
        const int id = ld<int8_t>(page + 0xDC);
        each_layer([&](uint64_t, uint64_t l, uint32_t i) {
            const float w = ld<float>(l + 0x38) - ld<float>(l + 0x30), h = ld<float>(l + 0x3C) - ld<float>(l + 0x34);
            if (int(i) != id) return false;
            if (w > 0 && h > 0) width = 720 * w / h;
            return true;
        });
        Walk w{p.list, p.list, 0, width};
        if (fresh) p.list.clear(), p.since = now;
        if (lower.n < 4) w.middle = lower_middle(lower.n, lower.players) * 640, w.width = lower.players >= 7 ? 320 : 426;
        walk(w, root, 0, 1, 1, 0);
    }
    p.seen = now;
    for (Pane& q : p.list) {
        const float is = ld<float>(q.at + q.field);
        if (is != q.set) q.base = is;  // the game changed it
        q.set = q.half ? moved_out(q.base, q.half, factor()) : q.base * factor();
        if (is == q.set) continue;
        st<float>(q.at + q.field, q.set);
        st<uint8_t>(q.at + 0x58, ld<uint8_t>(q.at + 0x58) | 0x10);
    }
}
}  // namespace

float factor() { return g_factor.load(std::memory_order_relaxed); }

void shown_in(uint32_t width, uint32_t height, bool between) {
    if (g_setting.mode == Mode::Off || between) return;  // counted in the game's own steps
    g_pictures++;
    static int karts = 0;
    if (const int now = karts_on_panels() ? 1 : karts_waiting() ? 2 : 0; now != karts) karts = now, g_again = 30;
    if (g_setting.mode == Mode::Auto && height)
        if (const float k = factor_of(width, height); k != g_factor.exchange(k)) g_again = 30;
    if (!g_again) return;
    g_again--;  // the lenses are worked out when something of them changes only: ask for it
    each_layer([](uint64_t lens, uint64_t, uint32_t) { st<uint8_t>(lens + 8, 1); return false; });
}

void page(uint64_t page, uint64_t matrix) {
    if (g_setting.mode == Mode::Off) return;
    const float k = factor();
    switch (ld<uint64_t>(page) - kModuleBase) {
        case 0x127A720: g_menu_at = g_pictures.load(); [[fallthrough]];
        case 0x1279338:                                                     // the patterns behind the menus: larger, not stretched
            squeeze(matrix, k), squeeze(matrix + 16, k); return;
        case 0x127AA18:                                                     // the picture itself, blurred
        case 0x12733D8: case 0x12736E0: squeeze(matrix, k); return;         // fades
        case 0x1270290: return;                                             // the first logo
        case 0x1279040: g_karts_at = g_pictures.load(); break;              // character select
    }
    const Lower lower = ld<uint64_t>(page) - kModuleBase == 0x1289240 ? lower_player(page) : Lower{};
    if (lower.n < 4 && k != 1) aside(matrix, lower_middle(lower.n, lower.players) * (1 - 1 / k));
    widen_panes(page, lower);
}

void install() {
    g_setting = parse(std::getenv("NX_ULTRAWIDE"));
    if (const char* old = std::getenv("NX_ULTRAWIDE_TARGETS"); old && *old && *old != '0' && g_setting.mode != Mode::Off) {
        log("NX_ULTRAWIDE: off, as NX_ULTRAWIDE_TARGETS widens the picture its own way");
        g_setting = {};
    }
    g_factor = g_setting.factor;
    if (g_setting.mode == Mode::Off || (g_setting.mode == Mode::Fixed && g_setting.factor == 1)) { g_setting.mode = Mode::Off; return; }
    g_persp = replace_function(kModuleBase + 0x62C630, persp);
    g_shape = replace_function(kModuleBase + 0x62C614, shape);
    g_shift = replace_function(kModuleBase + 0x62C61C, shift);
    g_screen = replace_function(kModuleBase + 0x14E2E8, screen);
    g_effects = replace_function(kModuleBase + 0x8DB5E4, effects);
}
}  // namespace nx::wide

#ifdef NX_WIDE_FLAT
void game_00629DD4(nx::CPU& c);
void game_0059F4F8(nx::CPU& c);
// Where a point of the world is on the picture, for what is drawn flat at it (names over karts): in units of the flat
// layer, which is squeezed as well.
void main_00629DD4(nx::CPU& c) {
    using namespace nx::wide;
    const uint64_t to = c.x[1], lens = c.x[3];
    game_00629DD4(c);
    if (const float k = factor(); k != 1.0f && of_layer(lens)) nx::st<float>(to, nx::ld<float>(to) * k);
}
// The projection (x1) of a page of flat pictures (x19), once a frame.
void main_0059F4F8(nx::CPU& c) {
    if (c.x[30] == nx::kModuleBase + 0x8CCB2C) nx::wide::page(c.x[19], c.x[1]);
    game_0059F4F8(c);
}
#endif