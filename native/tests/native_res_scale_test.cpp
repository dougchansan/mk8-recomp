// NX_RES_SCALE: which targets scale, where pixel edges go, and the one shader patch.
#include "nvn/nvn_res_frag_coord.h"
#include "nvn/nvn_res_scale.h"
#include <cstdio>

using namespace nx::nvn::res;

int main() {
    int bad = 0;
    auto expect = [&](bool ok, const char* what) { if (!ok) std::printf("wrong: %s\n", what), bad++; };
    auto near_ = [](float a, float b) { return std::fabs(a - b) < 1e-3f; };

    expect(parse(nullptr) == 1 && parse("") == 1 && parse("1") == 1 && parse("1080p") == 1 && parse("1.0x") == 1, "off");
    expect(parse("fast") == 1 && parse("2k") == 1 && parse("-2") == 1 && parse("0") == 1 && parse("nan") == 1, "nonsense is off");
    expect(near_(parse("1440p"), 4 / 3.f) && near_(parse("720p"), 2 / 3.f) && near_(parse("2x"), 2) && near_(parse("0.75"), .75f), "values");
    expect(parse("0.1") == kLeast && parse("9") == kMost, "limits");

    auto flat = [](uint32_t w, uint32_t h, uint32_t levels = 1) { return Shape{w, h, 1, levels, 1, 0, false}; };
    for (auto [w, h] : {std::pair<uint32_t, uint32_t>{1920, 1080}, {960, 1080}, {960, 540}, {640, 540}, {480, 540}, {480, 270},
                        {240, 270}, {639, 540}, {642, 540}, {318, 270}, {321, 270}, {960, 473}, {480, 236}, {960, 311}, {480, 154}, {1280, 720}, {640, 360}, {320, 180}})
        expect(scales(flat(w, h)), "a picture target scales");
    for (auto [w, h] : {std::pair<uint32_t, uint32_t>{2048, 2048}, {1024, 1024}, {256, 256}, {192, 192}, {128, 128}, {480, 272},
                        {240, 272}, {240, 156}, {160, 136}, {480, 480}, {1000, 1080}, {240, 120}, {120, 136}, {60, 34}, {512, 608}, {510, 80}, {8, 8}, {1, 1}, {0, 0}})
        expect(!scales(flat(w, h)), "another target does not");
    expect(scales({1920, 1080, 2, 1, 4}) && !scales({1920, 1080, 6, 1, 4}) && !scales({1024, 1024, 2, 1, 4}), "layers");
    expect(!scales({1920, 1080, 1, 1, 2}) && !scales({480, 540, 6, 1, 8}) && !scales({1920, 1080, 1, 1, 1, 4}), "kinds");
    expect(!scales({1920, 1080, 1, 1, 1, 0, true}) && scales(flat(960, 540, 2)) && !scales(flat(960, 540, 5)), "blocks, levels");

    for (float s : {0.5f, 0.6667f, 0.75f, 4 / 3.f, 1.5f, 2.0f, 3.1f, 4.0f})
        for (uint32_t size : {1920u, 1080u, 640u, 540u, 270u, 135u}) {
            const uint32_t host = host_size(size, s);
            int32_t at = 0, span_ = int32_t(size);
            span(at, span_, size, host);
            expect(at == 0 && uint32_t(span_) == host, "the whole span stays whole");
            for (uint32_t parts : {2u, 3u, 4u}) {  // neighbours touch, nothing is lost
                int32_t end = 0;
                for (uint32_t k = 0; k < parts; k++) {
                    int32_t x = int32_t(size * k / parts), w = int32_t(size * (k + 1) / parts) - x;
                    span(x, w, size, host);
                    expect(x == end && w >= 1, "views touch"), end = x + w;
                }
                expect(uint32_t(end) == host, "views cover the picture");
            }
        }
    int32_t x = 7, w = 1;
    span(x, w, 1080, 540);
    expect(w == 1, "a pixel stays a pixel");
    x = 5, w = 0, span(x, w, 1080, 2160);
    expect(x == 10 && w == 0, "nothing stays nothing");
    x = 5, w = 9, span(x, w, 1080, 1080);
    expect(x == 5 && w == 9, "same size: untouched");

    // Two loads, of x and of w; constants 0 and 3; ids below 20.
    const std::vector<uint32_t> code{0x07230203, 0x10000, 0, 20, 0, 4u << 16 | 71, 1, 11, 15, 3u << 16 | 22, 2, 32,
        4u << 16 | 43, 3, 4, 0, 4u << 16 | 43, 3, 5, 3, 5u << 16 | 54, 6, 7, 0, 8, 5u << 16 | 65, 9, 10, 1, 4,
        4u << 16 | 61, 2, 11, 10, 5u << 16 | 65, 9, 12, 1, 5, 4u << 16 | 61, 2, 13, 12, 1u << 16 | 253, 1u << 16 | 56};
    std::vector<uint32_t> out;
    expect(patch_frag_coord(code, 0.5f, 0.25f, out) && out.size() == code.size() + 13 && out[3] == 23, "patched");
    size_t products = 0;
    for (size_t at = 5; at < out.size(); at += out[at] >> 16)
        if ((out[at] & 0xffff) == 133) products++, expect(out[at + 2] == 11 && out[at + 3] == 22 && out[at + 4] == 20, "x times its factor");
    expect(products == 1, "w is left alone");
    std::vector<uint32_t> only_w = code;
    only_w[15] = 3;
    expect(!patch_frag_coord(only_w, 0.5f, 0.5f, out) && out.empty(), "a shader that reads only w is not touched");
    std::printf(bad ? "FAIL\n" : "PASS\n");
    return bad != 0;
}