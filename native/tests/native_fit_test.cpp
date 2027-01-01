#include "nvn/nvn_fit.h"
#include <cstdio>
#include <initializer_list>

using namespace nx::nvn;

int main() {
    struct Case { uint32_t pw, ph, ww, wh; PictureRect want; };
    int bad = 0;
    for (const Case& c : std::initializer_list<Case>{
             {1920, 1080, 5120, 1440, {1280, 0, 2560, 1440}},   // ultra-wide: bars at the sides
             {1920, 1080, 1920, 1200, {0, 60, 1920, 1080}},     // 16:10: bars above and below
             {1920, 1080, 2560, 1440, {0, 0, 2560, 1440}},      // same shape
             {1920, 1080, 2047, 1152, {0, 0, 2047, 1152}},      // a pixel off: filled
             {1280, 720, 1000, 2000, {0, 719, 1000, 562}},
             {1920, 1080, 3840, 1, {1919, 0, 1, 1}},
             {0, 0, 800, 600, {0, 0, 800, 600}}}) {
        const PictureRect r = fit_picture(c.pw, c.ph, c.ww, c.wh);
        if (r.x != c.want.x || r.y != c.want.y || r.w != c.want.w || r.h != c.want.h)
            std::printf("%ux%u in %ux%u: got %d %d %d %d\n", c.pw, c.ph, c.ww, c.wh, r.x, r.y, r.w, r.h), bad++;
        if (r.x < 0 || r.y < 0 || uint32_t(r.x + r.w) > c.ww || uint32_t(r.y + r.h) > c.wh) std::printf("outside the window\n"), bad++;
    }
    std::printf(bad ? "FAIL\n" : "PASS\n");
    return bad != 0;
}
