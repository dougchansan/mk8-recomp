// In-between frames: the blend of one uniform block (nvn_tween.cpp, blend_words).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#include "../runtime/src/nvn/nvn_tween.h"

namespace nx {
void log(const char*, ...) {}
uint64_t display_period_ns() { return 16'666'667; }
namespace plat {
uint64_t test_clock = 0;
uint64_t monotonic_ns() { return test_clock; }
void sleep_ns(int64_t) {}
}  // namespace plat
namespace nvn::replay {
const uint8_t* guest_bytes(uint64_t) { return nullptr; }
}
namespace nvn {
bool pipelined() { return true; }
uint64_t gpu_replay_ns() { return 0; }
}  // namespace nvn
}  // namespace nx

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAIL %s\n", what), failures++;
}
bool close_to(float a, float b) { return std::fabs(a - b) <= 1e-4f * (1 + std::fabs(b)); }
bool run(const float (&a)[4], const float (&b)[4], float (&out)[4], double t, bool lengths) {
    return nx::nvn::tween::blend_words(reinterpret_cast<uint8_t*>(out), reinterpret_cast<const uint8_t*>(a),
                                       reinterpret_cast<const uint8_t*>(b), 16, t, lengths);
}
}  // namespace

int main() {
#if defined(_WIN32)
    _putenv_s("NX_FRAME_RATE", "120");
#else
    setenv("NX_FRAME_RATE", "120", 1);
#endif
    float out[4];
    {
        const float a[4] = {1, 0, 0, 100}, b[4] = {1, 0, 0, 104};
        run(a, b, out, 0.25, true);
        check(close_to(out[3], 103), "two submits apart: a quarter of the way back");
        run(a, b, out, 0.5, true);
        check(close_to(out[3], 102), "one submit apart: half of the way back");
        run(b, b, out, 0.25, true);
        check(!std::memcmp(out, b, 16), "unchanged words keep their bits");
    }
    {
        const float r = 0.5235988f;  // 30 degrees
        const float a[4] = {1, 0, 0, 10}, b[4] = {std::cos(r), std::sin(r), 0, 14};
        check(!run(a, b, out, 0.25, true), "30 degrees is blended");
        check(close_to(std::hypot(out[0], out[1]), 1), "an object keeps its size");
        check(close_to(out[3], 13), "and its offset is not scaled");
        run(a, b, out, 0.25, false);
        check(close_to(out[0], b[0] + (a[0] - b[0]) * 0.25f), "a camera row is a plain mix");
    }
    {
        const float a[4] = {1, 0, 0, 10}, b[4] = {0, 1, 0, 14};
        check(run(a, b, out, 0.25, true), "90 degrees is reported");
        check(out[0] == 0 && out[1] == 1 && close_to(out[3], 13), "and keeps the new direction");
    }
    {
        uint32_t a[4] = {3, 0xFFFFFFFF, 0x7FC00000, 0x80808080}, b[4] = {7, 1, 0x7F800000, 0xFF00FF00}, o[4];
        nx::nvn::tween::blend_words(reinterpret_cast<uint8_t*>(o), reinterpret_cast<const uint8_t*>(a),
                                    reinterpret_cast<const uint8_t*>(b), 16, 0.25, true);
        check(!std::memcmp(o, b, 16), "integers, packed bits, NaN and infinity stay current");
    }
    {
        uint8_t a[20] = {}, b[20], o[20];
        for (int k = 0; k < 20; k++) b[k] = uint8_t(k + 1);
        nx::nvn::tween::blend_words(o, a, b, 20, 0.25, true);
        check(!std::memcmp(o + 16, b + 16, 4), "a tail shorter than a row is copied");
    }
    {
        using nx::nvn::tween::kCameraSize;
        float a[kCameraSize / 16][4] = {}, b[kCameraSize / 16][4] = {}, o[kCameraSize / 16][4];
        auto camera = [](float (*m)[4], float turn, float x, float shadow) {
            const float c = std::cos(turn), s = std::sin(turn), eye[3] = {x, 50, 900};
            const float r[3][3] = {{c, 0, s}, {0, 1, 0}, {-s, 0, c}};
            for (int i = 0; i < 3; i++) {
                m[i][3] = 0;
                for (int k = 0; k < 3; k++) m[i][k] = r[i][k], m[i][3] -= r[i][k] * eye[k], m[11 + i][k] = r[k][i];
                m[11 + i][3] = eye[i];
            }
            m[7][0] = 1.5f, m[8][1] = 2.5f, m[9][2] = -1, m[9][3] = -2, m[10][2] = -1;
            for (int i = 42; i < 50; i++) m[i][0] = shadow;
        };
        camera(a, 0.0f, 100, 1), camera(b, 0.4f, 108, 2);
        auto go = [&] { return nx::nvn::tween::blend_camera(reinterpret_cast<uint8_t*>(o), reinterpret_cast<uint8_t*>(a), reinterpret_cast<uint8_t*>(b), 0.25); };
        check(!go(), "a turning camera is blended");
        check(close_to(o[11][3], 106) && close_to(o[12][3], 50), "it stands a quarter of the way back");
        bool inverse = true, screen = true;
        for (int i = 0; i < 3; i++)
            for (int k = 0; k < 4; k++) {
                float v = k == 3 ? o[i][3] : 0;
                for (int q = 0; q < 3; q++) v += o[i][q] * o[11 + q][k];
                inverse &= std::fabs(v - (i == k ? 1.0f : 0.0f)) < 2e-3f;
            }
        for (int k = 0; k < 4; k++) screen &= close_to(o[3][k], 1.5f * o[0][k]) && close_to(o[4][k], 2.5f * o[1][k]);
        check(inverse, "view to world is the inverse of world to view");
        check(screen, "world to screen fits the view");
        check(o[42][0] == 2 && o[49][0] == 2, "shadow matrices stay current");
        {  // a pass's own copies: view to world at row 1, view to shadow map at row 5
            for (int i = 42; i < 46; i++)
                for (int k = 0; k < 4; k++) a[i][k] = i - 42 == k ? 1.0f : 0.3f, b[i][k] = i - 42 == k ? 2.0f : 0.1f;
            go();
            auto shadow = [](const float (*m)[4], float (*r)[4]) {
                for (int i = 0; i < 4; i++)
                    for (int k = 0; k < 4; k++) {
                        r[i][k] = k == 3 ? m[42 + i][3] : 0;
                        for (int q = 0; q < 3; q++) r[i][k] += m[42 + i][q] * m[11 + q][k];
                    }
            };
            float block[10][4] = {{5, 6, 7, 8}}, made[10][4], want[4][4];
            std::memcpy(block[1], b[11], 48), shadow(b, block + 5), std::memcpy(made, block, sizeof made);
            nx::nvn::tween::keep_camera(reinterpret_cast<uint8_t*>(b), reinterpret_cast<uint8_t*>(o));
            nx::nvn::tween::follow_camera(reinterpret_cast<uint8_t*>(made), reinterpret_cast<uint8_t*>(block), sizeof block);
            shadow(o, want);
            bool follows = true;
            for (int i = 0; i < 4; i++)
                for (int k = 0; k < 4; k++) follows &= close_to(made[5 + i][k], want[i][k]);
            check(!std::memcmp(made[1], o[11], 48), "a copy of view to world follows the camera");
            check(follows && std::memcmp(made[5], block[5], 64), "so does view to shadow map");
            check(!std::memcmp(made[0], block[0], 16) && !std::memcmp(made[9], block[9], 16), "other rows are left");
        }
        camera(a, 0.4f, 700, 1);
        check(go() && !std::memcmp(o, b, sizeof b), "a jump is reported and the current camera kept");
    }
    {  // how many pictures there is time for
        constexpr uint64_t ms = 1'000'000, period = 16'666'667;
        using nx::nvn::tween::Pace;
        auto idle = [&](Pace& p, int n, uint64_t replay) { for (int i = 0; i < n; i++) p.frame(period, 9 * ms, replay, 3 * ms / 2, 2 * ms, period); };
        Pace p;
        idle(p, 29, 5 * ms);
        check(p.pictures == 1, "29 frames with time to spare are too few");
        p.frame(period, 1 * ms, 5 * ms, 3 * ms / 2, 2 * ms, period);
        idle(p, 2, 5 * ms);
        check(p.pictures == 1, "one without takes two back");
        idle(p, 1, 5 * ms);
        check(p.pictures == 2, "then it goes up");
        idle(p, 200, 5 * ms);
        check(p.pictures == 2, "and stays at its most");
        Pace slow;
        idle(slow, 600, 14 * ms);
        check(slow.pictures == 1, "a replay that leaves no room is never tried");
        Pace gpu;
        for (int i = 0; i < 600; i++) gpu.frame(period, 9 * ms, 5 * ms, 3 * ms / 2, 14 * ms, period);
        check(gpu.pictures == 1, "nor a picture the GPU has no time to draw twice");
        Pace four;
        four.most = 4;
        idle(four, 30, 5 * ms);
        check(four.pictures == 2, "four begin with two");
        idle(four, 60, 5 * ms);
        check(four.pictures == 4, "and follow after a second");
        for (int i = 0; i < 100; i++) four.frame(18'500'000, 0, 5 * ms, 3 * ms / 2, 2 * ms, period);
        check(four.pictures == 2, "a slower game takes one level");
        Pace three;
        three.most = 3;
        idle(three, 30, 5 * ms);
        check(three.pictures == 3, "three have no level between");
        for (int i = 0; i < 30; i++) p.frame(25 * ms, 0, 5 * ms, 0, 0, period);
        p = Pace{};
        idle(p, 30, 5 * ms);
        for (int i = 0; i < 30; i++) p.frame(25 * ms, 0, 5 * ms, 0, 0, period);
        check(p.pictures == 2, "the first 30 frames are not counted");
        for (int i = 0; i < 600; i++) p.frame(i % 2 ? 12 * ms : 21 * ms, 0, 5 * ms, 0, 0, period);
        check(p.pictures == 2, "late frames made up for change nothing");
        for (int i = 0; i < 5; i++) p.frame(900 * ms, 0, 5 * ms, 0, 0, period);
        check(p.pictures == 2, "nor do five long loads");
        for (int i = 0; i < 115; i++) p.frame(period, 0, 5 * ms, 0, 0, period);
        for (uint32_t stay : {120u, 240u, 480u, 960u, 960u}) {
            uint32_t n = 0;
            while (p.pictures > 1 && n < 5000) p.frame(18'500'000, 0, 5 * ms, 0, 0, period), n++;
            check(n >= 50 && n <= 90, "a tenth slower goes down within two seconds");
            for (n = 0; p.pictures == 1 && n < 5000; n++) idle(p, 1, 5 * ms);
            check(n == stay, "each stay below is twice as long, to 960 frames");
        }
        for (int i = 0; i < 630; i++) p.frame(period, 0, 5 * ms, 0, 0, period);
        check(p.pictures == 2 && p.backoff == 120, "ten good seconds forget the late ones");
    }
    {  // when pictures are shown
        constexpr uint64_t ms = 1'000'000, step = 4'166'666;
        nx::nvn::tween::Schedule s;
        uint64_t frame = 1000 * ms, last = 0, most = 0, least = ~0ull, wait = 0;
        check(s.next(frame, step) == frame, "the first at once");
        last = frame;
        for (int f = 0; f < 600; f++, frame += 4 * step + 2)
            for (int k = 0; k < 4; k++) {  // four, half a millisecond apart, each step a little uneven
                const uint64_t now = frame + 100 + k * ms / 2 + (f * 7 % 5) * ms / 10, due = s.next(now, step);
                if (f > 300) most = std::max(most, due - last), least = std::min(least, due - last), wait = std::max(wait, due - now);
                last = due;
            }
        check(least > step * 9 / 10 && most < step * 11 / 10, "pictures made in a bunch are shown evenly");
        check(wait < 4 * step, "and none waits longer than its step");
        check(s.next(frame + 200 * ms, step) == frame + 200 * ms, "a late one is shown at once");
        check(s.next(frame + 201 * ms, 0) == frame + 201 * ms, "so is one without a step");
        const uint64_t from = frame + 201 * ms, late = from + step + 3 * ms;
        const uint64_t kept = s.next(late, step, 4 * ms);
        check(kept < late && kept > from + step * 9 / 10, "a little late: it keeps its time");
        check(s.next(late, step, 4 * ms) < kept + step + 1, "so the next is not late as well");
        check(s.next(late + 50 * ms, step, 4 * ms) == late + 50 * ms, "too late: time starts anew");
    }
    {  // a drop to one picture does not remember the slow picture that caused it
        using namespace nx::nvn::tween;
        constexpr uint64_t ms = 1'000'000, period = 16'666'667;
        auto step = [&](uint64_t took, uint64_t idle, uint64_t record, uint64_t runs) {
            recorded(record, runs, wanted(true)), nx::plat::test_clock += took, frame_done(idle);
        };
        nx::plat::test_clock = period;
        int up = 0, down = 0, again = 0;
        while (wanted(true) == 1 && up < 100) step(period, 9 * ms, 4 * ms, 0), up++;
        while (wanted(true) > 1 && down < 400) step(2 * period, 0, 10 * ms, 11 * ms * (wanted(true) - 1)), down++;
        while (wanted(true) == 1 && again < 1000) step(period, 5 * ms, 9 * ms, 0), again++;
        check(up < 100 && down < 400, "the pictures go up and down");
        check(again < 1000, "and come back once there is time");
    }
    {  // the blocks of a recorded submit, made again for each picture
        using namespace nx::nvn::tween;
        alignas(16) static float a[4][4], b[4][4];
        std::vector<uint8_t> ring(4096, 0xCD), memory;
        auto fill = [](float (*m)[4], float x) { for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) m[i][k] = i == k ? 1.0f : k == 3 ? x : 0.0f; };
        fill(a, 100), fill(b, 7);
        auto read = [&](float (*m)[4], uint64_t owner, size_t at) {
            UniformRead r(owner, 1, 0, 3);
            blend(ring.data() + at, reinterpret_cast<uint8_t*>(m), 64, 128);
        };
        auto at = [&](size_t k) { float v; std::memcpy(&v, ring.data() + k, 4); return v; };
        for (int n = 0; n < 2; n++) begin_pass(4), read(a, 1, 0), read(b, 2, 256), end_pass();
        fill(a, 108);
        begin_pass(4), read(a, 1, 0), read(b, 2, 256);
        auto held = std::make_shared<std::vector<uint8_t>>(20, uint8_t(9));
        note_written(ring.data() + 512, held);
        check(end_pass(), "no camera, no jump");
        check(close_to(at(12), 102) && at(256 + 12) == 7, "the first picture: three quarters of a step back");
        check(ring[64] == 0 && ring[127] == 0, "padded with zeros");
        std::memset(ring.data() + 512, 1, 20);
        for (int k = 2; k <= 4; k++) {
            const double back = (4 - k) / 4.0;
            memory.assign(patch_size(), 0);
            std::vector<Patch> patches;
            patch(back, memory.data(), patches);
            check(patches.size() == 2, "what did not move is not written again");
            for (const Patch& p : patches) std::memcpy(p.to, memory.data() + p.from, p.size);
            check(close_to(at(12), float(108 - 8 * back)), "each picture a quarter of a step on");
            check(ring[512] == 9 && ring[531] == 9 && ring[532] == 0xCD, "a written copy begins as it was");
        }
        check(!std::memcmp(ring.data(), a, 64), "the last is the game's own, bit for bit");
    }
    {  // two racers' spheres, drawn in the other order from one step to the next
        using namespace nx::nvn::tween;
        static float one[8], two[8];
        std::vector<uint8_t> ring(256);
        auto step = [&](float x, float y) {
            one[0] = x, two[0] = y, one[1] = two[1] = 1000, one[3] = two[3] = 22;
            begin_pass(2);
            for (float* s : {one, two}) {
                UniformRead r(5, 1, 0, 1);
                blend(ring.data() + (s == two ? 64 : 0), reinterpret_cast<uint8_t*>(s), 32, 64);
            }
            end_pass();
        };
        auto at = [&](size_t k) { float v; std::memcpy(&v, ring.data() + k, 4); return v; };
        step(2000, 2300), step(2010, 2310), step(2320, 2020);
        check(close_to(at(0), 2315) && close_to(at(64), 2015), "each sphere stays with its racer");
        step(5000, 2030);
        check(at(0) == 5000 && close_to(at(64), 2025), "one that is nowhere near an earlier one stays");
    }
    if (!failures) std::printf("ok\n");
    return failures != 0;
}