// NX_ULTRAWIDE: the setting, how much wider, and where the stretched picture goes.
#include "mk8_wide.h"
#include "nvn/nvn_fit.h"

#include <initializer_list>

using namespace nx;

int main() {
    int bad = 0;
    auto check = [&](bool ok, const char* what) { if (!ok) std::printf("wrong: %s\n", what), bad++; };
    auto near_to = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    using wide::Mode;
    for (const char* off : {(const char*)nullptr, "", "0", "wide", "16", "0:9", "16x0"}) {
        const wide::Setting s = wide::parse(off);
        check(s.mode != Mode::Auto && s.factor == 1, off ? off : "unset");
    }
    check(wide::parse("auto").mode == Mode::Auto && wide::parse("1").mode == Mode::Auto, "auto");
    check(near_to(wide::parse("32:9").factor, 2), "32:9");
    check(near_to(wide::parse("21:9").factor, 1.3125f), "21:9");
    check(near_to(wide::parse("5120x1440").factor, 2), "5120x1440");
    check(near_to(wide::parse("3440x1440").factor, 1.34375f), "3440x1440");
    check(wide::parse("16:9").factor == 1 && wide::parse("4:3").factor == 1 && wide::parse("1366x768").factor == 1, "16:9 and narrower");
    check(wide::parse("100:9").factor == 4, "the widest");
    check(wide::factor_of(0, 0) == 1, "no window yet");
    check(wide::part_shift(0, 1, 2) == 0, "one kart in the middle");
    for (float k : {1.3125f, 2.0f}) {  // the right half: its middle, 0.5 of the picture, comes to 0.5 / k
        const float in_part = wide::part_shift(0.5f, 1, k);
        check(near_to(0.5f + in_part * 0.5f, 0.5f / k), "right half");
        check(near_to(wide::part_shift(0, 0.5f, k), -in_part), "left half");
    }
    check(near_to(wide::lower_middle(0, 8), -0.75f) && near_to(wide::lower_middle(3, 7), 0.75f), "quarters");
    check(wide::lower_middle(0, 5) == 0 && near_to(wide::lower_middle(1, 6), 2 / 3.0f), "thirds");
    check(wide::fills_view(0, 1280, 1, 1280) && wide::fills_view(0, 1440, 1, 1280) && wide::fills_view(0, -1280, -1, 1280), "a veil, a bar, a mirrored one");
    check(!wide::fills_view(0, 2484, 3.6f, 1280) && !wide::fills_view(0, 1100, 1, 1280) && !wide::fills_view(-640, 1280, 1, 1280), "a signal, a window, aside");
    check(wide::moved_out(-235, 320, 2) == -555 && wide::moved_out(235, 320, 2) == 555, "85 from the edge of a view twice as wide");
    check(wide::moved_out(494, 640, 2) + wide::moved_out(-494, 640, 2) == 0, "the time of a lap, held by the timer, stays in the middle");
    check(wide::moved_out(0, 640, 2) == 0 && wide::moved_out(-169, 640, 2) == -169, "what is not near a side stays");
    check(wide::near_side(-235, 320) && wide::near_side(424, 640) && !wide::near_side(0, 640), "near a side");
    check(wide::moved_out(-235, 320, 1) == -235, "16:9: where the game has it");
    struct Case { uint32_t w, h; };
    for (const Case& c : {Case{5120, 1440}, Case{3440, 1440}, Case{2560, 1080}, Case{1920, 1080}, Case{1600, 1200}}) {
        const float k = wide::factor_of(c.w, c.h);  // auto: no bars at the sides on any of them
        const nvn::PictureRect r = nvn::fit_picture(uint32_t(1920 * k + 0.5f), 1080, c.w, c.h);
        check(r.x == 0 && r.w == int32_t(c.w), "as wide as the window");
        check(k == 1 || (r.y == 0 && r.h == int32_t(c.h)), "as high as the window");
    }
    const nvn::PictureRect r = nvn::fit_picture(3840, 1080, 1920, 1080);  // 32:9 on a 16:9 window: bars above and below
    check(r.x == 0 && r.y == 270 && r.w == 1920 && r.h == 540, "a fixed shape in another window");
    std::printf(bad ? "FAIL\n" : "PASS\n");
    return bad != 0;
}