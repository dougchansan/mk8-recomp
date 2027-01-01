// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn_tween.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>
#include <unordered_map>

#include "nvn_vk.h"
#include "platform.h"

namespace nx {
uint64_t display_period_ns();
}

namespace nx::nvn::tween {

uint32_t most() {
    static const uint32_t n = [] {
        const char* rate = std::getenv("NX_FRAME_RATE");
        const char* twice = std::getenv("NX_FRAME_DOUBLE");
        const uint32_t n = rate ? std::clamp(uint32_t(std::max(std::atoi(rate), 60)) / 60, 1u, kMostPictures)
                                : twice && (twice[0] == '1' || twice[0] == '2') ? 2u : 1u;
        if (n > 1 && !pipelined()) return log("tween: no in-between frames: submits are waited for (NX_PIPELINED=0)"), 1u;
        if (n > 1) log("tween: up to %u pictures per game frame (NX_FRAME_RATE)", n);
        return n;
    }();
    return n;
}

bool g_active = false, g_reading = false, g_presenting = false;
uint64_t g_picture_step = 0;

namespace {

bool g_cut = false;
uint32_t g_step = 0;        // in-between replays begun
struct Kept {
    uint32_t step = 0;
    uint64_t owner = 0;  // the first draw that read it
    std::vector<uint8_t> bytes;
};
struct Address {
    uint32_t step = 0, version = 0;  // how often the address was read with other contents in this step
};
std::unordered_map<uint64_t, Kept> g_kept;        // address + version: what it held when last read
std::unordered_map<uint64_t, Address> g_address;
// The recorded submit's blocks that are not the same in each picture, in the order they were read.
struct Block {
    uint8_t* to;
    size_t old, now;  // in g_bytes
    uint32_t size, gap;  // submits between the two; 0: nothing to blend with
    bool camera, copies;
};
struct Written {
    uint8_t* to;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
};
std::vector<Block> g_blocks;
std::vector<Written> g_written;
std::vector<uint8_t> g_bytes;
uint64_t g_patch_size = 0;
double g_back = 0.5;  // the first picture's time, in steps before the game's own
struct Totals {
    uint64_t blocks = 0, blended = 0, bytes = 0, ns = 0, cuts = 0, passes = 0, pictures = 0, lost = 0, record_ns = 0, runs_ns = 0;
} g_totals;

// A word that is a number of a size a game uses, or zero: small integers and packed bits mostly are not.
bool number(uint32_t u) {
    const uint32_t e = u >> 23 & 0xFF;
    return !(u << 1) || (e >= 127 - 40 && e <= 127 + 40);
}
}  // namespace

bool blend_words(uint8_t* to, const uint8_t* old, const uint8_t* now, uint64_t size, double at_old, bool lengths) {
    const float t = float(at_old);
    bool turned = false;
    uint64_t at = 0;
    for (; at + 16 <= size; at += 16) {
        if (std::memcmp(old + at, now + at, 16) == 0) {
            std::memcpy(to + at, now + at, 16);
            continue;
        }
        uint32_t ua[4], ub[4];
        float a[4], b[4], out[4];
        std::memcpy(ua, old + at, 16), std::memcpy(ub, now + at, 16), std::memcpy(a, ua, 16), std::memcpy(b, ub, 16);
        bool ok[4];
        for (int k = 0; k < 4; k++) ok[k] = number(ua[k]) && number(ub[k]);
        // A matrix row (direction and offset). The straight line between two directions is shorter than both: past ~14
        // degrees its length is restored (a spinning wheel would shrink), but not in a camera, where a row scaled
        // without its offset moves the view. Past 45 degrees the direction stays the new one, only the offset moves.
        bool keep = false;
        float scale = 1;
        if (ok[0] && ok[1] && ok[2]) {
            const float aa = a[0] * a[0] + a[1] * a[1] + a[2] * a[2], bb = b[0] * b[0] + b[1] * b[1] + b[2] * b[2],
                        ab = a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
            if (aa > 1e-8f && bb > 1e-8f && aa < bb * 1.5f && bb < aa * 1.5f) {
                keep = ab <= 0 || ab * ab < 0.5f * aa * bb;
                if (lengths && !keep && ab * ab < 0.94f * aa * bb) {
                    const float want = std::sqrt(bb) + (std::sqrt(aa) - std::sqrt(bb)) * t;
                    scale = want / std::sqrt((1 - t) * (1 - t) * bb + 2 * t * (1 - t) * ab + t * t * aa);
                }
            }
        }
        turned |= keep;
        for (int k = 0; k < 4; k++) {
            if (ok[k] && !(keep && k < 3)) out[k] = (b[k] + (a[k] - b[k]) * t) * (k < 3 ? scale : 1.0f);
            else std::memcpy(&out[k], &ub[k], 4);
        }
        std::memcpy(to + at, out, 16);
    }
    if (at < size) std::memcpy(to + at, now + at, size - at);
    return turned;
}

// A camera block (kCameraSize bytes), found in recorded frames. Rows of four floats: 0-2 world to view, 3-6 world to
// screen, 7-10 view to screen, 11-13 view to world, 21-37 the same of the frame before, 42-49 world to the two shadow
// maps. A straight mix of each would no longer fit together (a mixed inverse is not the inverse of the mix, and the
// passes that find a pixel's place in the world use it): the camera's turn, place and lens are mixed, and the rest is
// computed from them. A shadow camera (placed at the origin) is fitted anew by the game each frame, in jumps: it stays
// the current one, as do the matrices that read its map. Still objects are right in it, moving ones are drawn into it
// where they are half a step ago. True: the camera jumped.
bool blend_camera(uint8_t* to, const uint8_t* old, const uint8_t* now, double t) {
    constexpr int kRows = int(kCameraSize / 16);
    float a[kRows][4], b[kRows][4], out[kRows][4];
    std::memcpy(a, old, sizeof a), std::memcpy(b, now, sizeof b);
    if (std::fabs(b[0][3]) + std::fabs(b[1][3]) + std::fabs(b[2][3]) < 1e-3f) {
        std::memcpy(to, now, kCameraSize);
        return false;
    }
    blend_words(reinterpret_cast<uint8_t*>(out), old, now, kCameraSize, t, false);
    double axis[3][3], eye[3], moved = 0;
    bool jumped = false;
    for (int r = 0; r < 3; r++) {
        double turn = 0;
        for (int k = 0; k < 3; k++) axis[r][k] = b[r][k] + (double(a[r][k]) - b[r][k]) * t, turn += double(a[r][k]) * b[r][k];
        jumped |= !(turn > 0.7);
        eye[r] = b[11 + r][3] + (double(a[11 + r][3]) - b[11 + r][3]) * t;
        moved += (double(a[11 + r][3]) - b[11 + r][3]) * (double(a[11 + r][3]) - b[11 + r][3]);
    }
    jumped |= !(moved < 200.0 * 200.0);
    if (jumped) {
        std::memcpy(to, now, kCameraSize);
        return true;
    }
    for (int r = 0; r < 3; r++) {  // three directions at right angles again
        for (int q = 0; q < r; q++) {
            const double d = axis[r][0] * axis[q][0] + axis[r][1] * axis[q][1] + axis[r][2] * axis[q][2];
            for (int k = 0; k < 3; k++) axis[r][k] -= d * axis[q][k];
        }
        const double n = std::sqrt(axis[r][0] * axis[r][0] + axis[r][1] * axis[r][1] + axis[r][2] * axis[r][2]);
        for (int k = 0; k < 3; k++) axis[r][k] /= n;
    }
    double view[4][4] = {{}, {}, {}, {0, 0, 0, 1}};
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) view[r][k] = axis[r][k], view[r][3] -= axis[r][k] * eye[k], out[11 + r][k] = float(axis[k][r]);
        out[11 + r][3] = float(eye[r]);
        for (int k = 0; k < 4; k++) out[r][k] = float(view[r][k]);
    }
    for (int r = 0; r < 4; r++)
        for (int k = 0; k < 4; k++) {
            double sum = 0;
            for (int q = 0; q < 4; q++) sum += double(out[7 + r][q]) * view[q][k];
            out[3 + r][k] = float(sum);
        }
    std::memcpy(out[42], b[42], 8 * sizeof b[0]);
    std::memcpy(to, out, kCameraSize);
    return false;
}

namespace {
uint64_t g_owner = 0;
int g_stage = 0, g_slot = 0;

// What passes over the whole picture compute from the camera and keep in blocks of their own: view, projection, their
// inverses, and view to shadow map. Of the last camera read, as the game has it and half a step ago.
struct Matrix {
    double m[4][4];
    int rows;
};
struct CameraCopies {
    Matrix now[6], then[6];
    bool set = false;
} g_copies;

Matrix rows_of(const float (*block)[4], int at, int rows) {
    Matrix r{{{}, {}, {}, {0, 0, 0, 1}}, rows};
    for (int i = 0; i < rows; i++)
        for (int k = 0; k < 4; k++) r.m[i][k] = block[at + i][k];
    return r;
}
Matrix product(const Matrix& a, const Matrix& b) {
    Matrix r{{}, 4};
    for (int i = 0; i < 4; i++)
        for (int k = 0; k < 4; k++)
            for (int q = 0; q < 4; q++) r.m[i][k] += a.m[i][q] * b.m[q][k];
    return r;
}
Matrix lens_inverse(const Matrix& p) {  // of a perspective centred on the picture: x, y, depth from z, w = -z
    Matrix r{{}, 4};
    if (p.m[0][0] == 0 || p.m[1][1] == 0 || p.m[2][3] == 0) return r;
    r.m[0][0] = 1 / p.m[0][0], r.m[1][1] = 1 / p.m[1][1], r.m[2][3] = -1;
    r.m[3][2] = 1 / p.m[2][3], r.m[3][3] = p.m[2][2] / p.m[2][3];
    return r;
}
void copies_of(const float (*block)[4], Matrix (&to)[6]) {
    const Matrix inverse = rows_of(block, 11, 3);
    to[0] = rows_of(block, 0, 3), to[1] = rows_of(block, 3, 4), to[2] = inverse, to[3] = lens_inverse(rows_of(block, 7, 4));
    to[4] = product(rows_of(block, 42, 4), inverse), to[5] = product(rows_of(block, 46, 4), inverse);
}
}  // namespace

void keep_camera(const uint8_t* now, const uint8_t* then) {
    float a[kCameraSize / 16][4], b[kCameraSize / 16][4];
    std::memcpy(a, now, sizeof a), std::memcpy(b, then, sizeof b);
    if (std::fabs(a[0][3]) + std::fabs(a[1][3]) + std::fabs(a[2][3]) < 1e-3f) return;  // a shadow camera
    copies_of(a, g_copies.now), copies_of(b, g_copies.then);
    g_copies.set = true;
}

void follow_camera(uint8_t* to, const uint8_t* now, uint64_t size) {
    if (!g_copies.set) return;
    const int rows = int(size / 16);
    for (int at = 0; at < rows; at++)
        for (int c = 0; c < 6; c++) {
            const Matrix& m = g_copies.now[c];
            if (at + m.rows > rows) continue;
            bool equal = true, any = false;
            for (int i = 0; i < m.rows && equal; i++) {
                float row[4];
                std::memcpy(row, now + (at + i) * 16, 16);
                double most = 0, off = 0;
                for (int k = 0; k < 4; k++) most = std::max(most, std::fabs(m.m[i][k])), off = std::max(off, std::fabs(row[k] - m.m[i][k]));
                equal = off <= most * 2e-3 + 1e-6, any |= most > 1e-3;
            }
            if (!equal || !any) continue;
            for (int i = 0; i < m.rows; i++) {
                float row[4];
                for (int k = 0; k < 4; k++) row[k] = float(g_copies.then[c].m[i][k]);
                std::memcpy(to + (at + i) * 16, row, 16);
            }
            at += m.rows - 1;
            break;
        }
}

UniformRead::UniformRead(uint64_t program, uint64_t vertices, int stage, int slot) : on(g_active) {
    if (on) g_reading = true, g_owner = program * 0x9E3779B97F4A7C15ull ^ vertices, g_stage = stage, g_slot = slot;
}

// One block at `back` steps before `now`; `to` is written once, in order. True: the camera jumped.
bool make_block(uint8_t* to, const uint8_t* old, const uint8_t* now, uint64_t size, uint32_t gap, bool camera, bool copies,
                double back) {
    bool cut = false;
    if (!old) std::memcpy(to, now, size);
    else if (camera) cut = blend_camera(to, old, now, back / gap);
    else blend_words(to, old, now, size, back / gap, true);
    if (camera) keep_camera(now, to);
    if (copies) follow_camera(to, now, size);
    return cut;
}
uint8_t g_made[kCameraSize];  // upload memory is slow to read: blocks that are read again are made here first

// The spheres (centre and radius) drawn around the racers, which decide where those are lit. They are drawn in an order
// that changes as racers pass each other, so an address holds another racer's sphere from one step to the next: mixed
// with that one, a sphere left its kart, and the kart was black. Each goes with the nearest one of two steps ago. Where
// that is another racer's, it is nearer than the right one, and the sphere is as good as where the game has it.
struct Spheres {
    uint32_t step = 0;
    std::vector<std::array<float, 8>> all;
} g_spheres[4];
std::array<float, 8> g_sphere;
const uint8_t* sphere_before(const uint8_t* now, uint32_t& gap) {
    std::array<float, 8> s;
    std::memcpy(s.data(), now, kSphereSize);
    Spheres& here = g_spheres[g_step % 4];
    if (here.step != g_step) here.step = g_step, here.all.clear();
    here.all.push_back(s);
    for (const uint32_t back : {2u, 1u}) {
        const Spheres& then = g_spheres[(g_step - back) % 4];
        if (g_step <= back || then.step != g_step - back) continue;
        float nearest = 60.0f * 60.0f * float(back * back);  // farther than any racer drives
        const std::array<float, 8>* found = nullptr;
        for (const auto& t : then.all) {
            const float x = t[0] - s[0], y = t[1] - s[1], z = t[2] - s[2], d = x * x + y * y + z * z;
            if (d < nearest) nearest = d, found = &t;
        }
        if (found) return g_sphere = *found, gap = back, reinterpret_cast<const uint8_t*>(g_sphere.data());
    }
    return nullptr;
}

// NX_TWEEN_KEEP=<file>, to find which data a fault comes from: blocks listed in it as size:slot (0:0: all but the camera)
// stay current. Read again every 30 submits, so one race can try several.
std::vector<std::pair<uint32_t, int>> g_stay;
void read_stay() {
    static const char* path = std::getenv("NX_TWEEN_KEEP");
    static uint32_t n = 0;
    if (!path || n++ % 30) return;
    g_stay.clear();
    if (FILE* f = std::fopen(path, "rb")) {
        uint32_t size;
        int slot;
        while (std::fscanf(f, "%u:%d", &size, &slot) == 2) g_stay.push_back({size, slot});
        std::fclose(f);
    }
}
bool stays(uint64_t size) {
    for (const auto& [s, slot] : g_stay)
        if (s == 0 ? size != kCameraSize : s == size && slot == g_slot) return true;
    return false;
}

void blend(uint8_t* to, const uint8_t* now, uint64_t size, uint64_t padded) {
    // Blocks without a fixed place. Bound to its largest size: a pool the game fills anew each frame. The two blocks of
    // a flat picture (menus, the race display): they lie in drawing order, so one more or less on the screen moves all
    // that follow, and all share a shader and a square: nothing tells whose the bytes were. These step with the game.
    // Blocks of the fragment stage are colours, light and material: mixed they flicker, and they need no motion.
    const bool camera = size == kCameraSize, copies = !camera && size <= 608 && (g_slot == 0 || size == 320);
    // The karts' own lights are meshes the game builds where the kart is now. Karts move with the camera: drawn with the
    // camera as it is now, the lights fall under the kart as it stands in the picture half a step ago.
    const bool kart_lights = size == kKartLightsSize && g_slot == 0;
    if (size >= 65536 || kart_lights || size == kPictureVertexSize || size == kPictureColorSize || (g_stage != 0 && !camera && !copies) || (!g_stay.empty() && stays(size))) {
        std::memcpy(to, now, size);
        if (padded > size) std::memset(to + size, 0, padded - size);
        return;
    }
    const uint64_t t0 = plat::monotonic_ns();
    g_totals.blocks++, g_totals.bytes += size;
    Address& where = g_address[uint64_t(uintptr_t(now))];
    if (where.step != g_step) where = {g_step, 0};
    else where.version++;
    Kept& kept = g_kept[uint64_t(uintptr_t(now)) + std::min<uint32_t>(where.version, 15)];
    uint32_t gap = g_step - kept.step;
    // The same object as then: a camera is read by many, the first of them changes.
    const bool same = kept.owner == g_owner || camera;
    const uint8_t* old = kept.step && gap >= 1 && gap <= 3 && kept.bytes.size() == size && same ? kept.bytes.data() : nullptr;
    if (size == kSphereSize && g_stage == 0 && g_slot == 1) old = sphere_before(now, gap);
    uint8_t* const made = camera || copies ? g_made : to;
    g_cut |= make_block(made, old, now, size, gap, camera, copies, g_back);
    g_totals.blended += old != nullptr;
    if (made != to) std::memcpy(to, made, size);
    if (padded > size) std::memset(to + size, 0, padded - size);
    // Every camera is kept, moved or not: the copies read after it are its own.
    if (camera || (copies ? std::memcmp(made, now, size) : old && std::memcmp(old, now, size))) {
        Block b{to, g_bytes.size(), 0, uint32_t(size), old ? gap : 0, camera, copies};
        if (old) g_bytes.insert(g_bytes.end(), old, old + size);
        b.now = g_bytes.size();
        g_bytes.insert(g_bytes.end(), now, now + size);
        g_blocks.push_back(b), g_patch_size += (size + 15) & ~uint64_t(15);
    }
    kept.step = g_step, kept.owner = g_owner, kept.bytes.assign(now, now + size);
    g_totals.ns += plat::monotonic_ns() - t0;
}

bool g_reports_once = false;
uint32_t g_trial = 0;
void next_trial(bool planned) {
    static const bool trial = std::getenv("NX_GPU_TRIAL") != nullptr;
    static const bool once = [] { const char* e = std::getenv("NX_REPORTS_ONCE"); return e && e[0] == '1'; }();
    static uint32_t n = 0;
    if (trial) g_trial = n++ / 30 % 5;
    g_reports_once = planned && g_active && (once || g_trial == 1 || g_trial == 3);
}

void note_written(uint8_t* to, std::shared_ptr<const std::vector<uint8_t>> bytes) {
    if (!g_active || !bytes || bytes->empty()) return;
    g_patch_size += (bytes->size() + 15) & ~uint64_t(15);
    g_written.push_back({to, std::move(bytes)});
}

uint64_t patch_size() { return g_patch_size; }

void patch(double back, uint8_t* memory, std::vector<Patch>& out) {
    const uint64_t t0 = plat::monotonic_ns();
    uint64_t at = 0;
    auto add = [&](uint8_t* to, uint64_t size) {
        // Neighbours in upload memory go in one piece.
        if (!out.empty() && out.back().to + out.back().size == to && out.back().from + out.back().size == at) out.back().size += size;
        else out.push_back({to, at, size});
        at += (size + 15) & ~uint64_t(15);
    };
    g_copies.set = false;
    for (const Block& b : g_blocks) {
        const uint8_t* now = g_bytes.data() + b.now;
        if (back <= 0) {
            std::memcpy(memory + at, now, b.size);
        } else {
            uint8_t* const made = b.camera || b.copies ? g_made : memory + at;
            make_block(made, b.gap ? g_bytes.data() + b.old : nullptr, now, b.size, b.gap, b.camera, b.copies, back);
            if (made == g_made) std::memcpy(memory + at, made, b.size);
        }
        add(b.to, b.size);
    }
    for (const Written& w : g_written) std::memcpy(memory + at, w.bytes->data(), w.bytes->size()), add(w.to, w.bytes->size());
    g_totals.ns += plat::monotonic_ns() - t0;
}

void begin_pass(uint32_t pictures) {
    g_active = true, g_cut = false, g_copies.set = false, g_totals.passes++;
    g_back = double(pictures - 1) / pictures;
    g_blocks.clear(), g_written.clear(), g_bytes.clear(), g_patch_size = 0;
    read_stay();
    ++g_step;
    if (g_step % 600 == 0) {  // memory the game no longer uses
        std::erase_if(g_kept, [](const auto& k) { return g_step - k.second.step > 300; });
        std::erase_if(g_address, [](const auto& k) { return g_step - k.second.step > 300; });
    }
}

bool end_pass() {
    g_active = false;
    g_totals.cuts += g_cut;
    return !g_cut;
}

// ---- pacing ------------------------------------------------------------------------------------------------------
namespace {
uint64_t g_frame_at = 0;  // the thread that presents
Pace g_pace;                        // the thread that presents
std::atomic<uint32_t> g_pictures{1};  // g_pace.pictures, for the thread that replays
std::atomic<uint64_t> g_replay{0}, g_run{0};  // what the last replay and a picture after it took, ns
}

uint32_t Pace::above() const { return pictures >= most ? pictures : most == 4 ? pictures * 2 : most; }
uint32_t Pace::below() const { return pictures == 4 ? 2 : 1; }

void Pace::frame(uint64_t took, uint64_t idle, uint64_t replay, uint64_t run, uint64_t gpu, uint64_t period) {
    if (settle) {
        settle--;
        return;
    }
    if (pictures > 1) {
        lost += int64_t(std::min(took, 2 * period)) - int64_t(period);  // a load's long frame counts as one
        if (lost > int64_t(6 * period)) {
            pictures = below(), wait = backoff, backoff = std::min(backoff * 2, 960u);
            ready = good = frames = 0, lost = 0, settle = pictures > 1 ? 30 : 0;
            return;
        }
        if (++frames == 120) {
            frames = 0, lost = 0;
            if (++good == 5) backoff = 120;  // ten good seconds
        }
    }
    if (wait) wait--;
    const uint64_t to = above();
    if (to == pictures) return;
    // The GPU lowers its clock when it has little to do: what a picture takes it then says too much.
    if (idle > 2'000'000 && replay + run * (to - 1) + 2'000'000 < period && gpu * to < period * 3 / 2) ready++;
    else ready -= std::min(ready, 2u);
    if (ready >= 30 && !wait) pictures = uint32_t(to), ready = frames = 0, lost = 0, settle = 30;
}

uint64_t Schedule::next(uint64_t now, uint64_t step, uint64_t behind) {
    uint64_t due = step ? last + step - step / 256 : now;
    if (due + behind < now || due > now + (kMostPictures + 2) * step) due = now;
    return last = due;
}

// One picture until there is time for more (Pace). Trying costs the game its pace, so where there is no time it is not
// tried. NX_FRAME_FORCE=1, or NX_FRAME_DOUBLE=2: always, whatever it costs (measuring).
uint32_t wanted(bool alone) {
    if (!enabled()) return 1;
    static const bool always = [] {
        const char *force = std::getenv("NX_FRAME_FORCE"), *twice = std::getenv("NX_FRAME_DOUBLE");
        return (force && force[0] == '1') || (twice && twice[0] == '2');
    }();
    const uint32_t n = always ? most() : g_pictures.load();
    if (alone && n > 1) return n;
    g_step += 4;  // this submit's data is not kept: what is kept is too old for the next one
    return 1;
}

void recorded(uint64_t record, uint64_t runs, uint32_t pictures) {
    g_replay = record;
    // The last picture before a drop to one a step is often the slow one that caused it. Kept, it said for the rest of the
    // race that there was no time for another.
    if (pictures == 1) g_run = 0;
    if (pictures > 1) g_run = runs / (pictures - 1), g_totals.pictures += pictures, g_totals.record_ns += record, g_totals.runs_ns += runs;
    static uint32_t n = 0;
    if (++n % 300 == 0 && g_totals.passes) {
        const double passes = double(g_totals.passes);
        log("tween: over 300 submits: %llu run more than once, %.2f pictures each, %llu camera cuts, %llu replayed again; each "
            "%.0f blocks (%.0f blended), %.0f KB, %.2f ms; the replay %.2f ms, the pictures after it %.2f ms",
            (unsigned long long)g_totals.passes, double(g_totals.pictures) / passes, (unsigned long long)g_totals.cuts,
            (unsigned long long)g_totals.lost, double(g_totals.blocks) / passes, double(g_totals.blended) / passes,
            double(g_totals.bytes) / 1024 / passes, double(g_totals.ns) / 1e6 / passes, double(g_totals.record_ns) / 1e6 / passes,
            double(g_totals.runs_ns) / 1e6 / passes);
        g_totals = {};
    }
}
void run_lost() { g_totals.lost++; }

void frame_done(uint64_t idle) {
    if (!enabled()) return;
    const uint64_t now = plat::monotonic_ns(), took = g_frame_at ? now - g_frame_at : 0;
    g_frame_at = now;
    const uint64_t replay = g_replay, run = g_run ? g_run.load() : 1'500'000, gpu = gpu_replay_ns();
    g_pace.most = most();
    g_pace.frame(took, idle, replay, run, gpu, display_period_ns());
    if (const uint32_t was = g_pictures; g_pace.pictures != was) {
        g_pictures = g_pace.pictures;
        log("tween: %s: %u pictures per step (idle %.1f ms, replay %.1f, a picture %.1f, on the GPU %.1f)%s",
            g_pace.pictures > was ? "time to spare" : "the game loses time", g_pace.pictures, double(idle) / 1e6,
            double(replay) / 1e6, double(run) / 1e6, double(gpu) / 1e6,
            g_pace.pictures > was ? "" : (", no more for " + std::to_string(g_pace.wait) + " frames").c_str());
    }
}

bool g_probing = false;

namespace {
FILE* g_file = nullptr;
uint32_t g_submit = 0, g_draw = 0;
std::set<uint64_t> g_seen;
struct Record {
    uint32_t submit, draw;
    uint64_t program, vertex, vertex_size, index, address, size;
    uint32_t stage, slot, count, bytes;  // `bytes` of data follow
};
}  // namespace

void probe_submit() {
    static const char* path = std::getenv("NX_TWEEN_PROBE");
    static uint32_t left = 0;
    if (!path) return;
    if (g_probing && ++g_submit >= left) {
        std::fclose(g_file), g_file = nullptr, g_probing = false, left = 0;
        log("tween probe: written");
    }
    static uint32_t n = 0;
    if (!g_probing && ++n % 30 == 0) {
        const std::string go = std::string(path) + ".go";
        if (FILE* f = std::fopen(go.c_str(), "rb")) {
            std::fclose(f), std::remove(go.c_str());
            g_file = std::fopen(path, "wb");
            g_probing = g_file != nullptr, left = 8, g_submit = 0;
        }
    }
    g_draw = 0, g_seen.clear();
}

void probe_draw(const replay::State& state, const std::vector<const ShaderInfo*>& shaders, bool indexed, const Cmd& c) {
    g_draw++;
    for (const ShaderInfo* s : shaders) {
        const int stage = s->stage == ShaderStage::Vertex ? 0 : s->stage == ShaderStage::Fragment ? 1 : 2;
        if (stage == 2) continue;
        for (const DescriptorBinding& b : s->refl.bindings) {
            const bool uniform = b.nvn.source == NvnSource::UniformBlock || b.nvn.source == NvnSource::UniformAsStorage;
            const bool storage = b.nvn.source == NvnSource::StorageBuffer;
            if (b.set >= 2 || (!uniform && !storage) || b.nvn.index < 0 || b.nvn.index >= (uniform ? 18 : 16)) continue;
            const replay::Range& r = uniform ? state.uniforms[stage][b.nvn.index] : state.storage[stage][b.nvn.index];
            const uint8_t* p = r.address ? replay::guest_bytes(r.address) : nullptr;
            Record rec{g_submit, g_draw, state.program, state.vertex_buffers[0].address, state.vertex_buffers[0].size,
                       indexed ? c.a[0] : 0, r.address, r.size, uint32_t(stage), uint32_t(b.nvn.index) + (storage ? 100u : 0u),
                       uint32_t(indexed ? c.i[0] : c.i[1]), 0};
            if (p && g_seen.insert(r.address).second) rec.bytes = uint32_t(std::min<uint64_t>(r.size, 0x10000));
            std::fwrite(&rec, sizeof rec, 1, g_file);
            if (rec.bytes) std::fwrite(p, 1, rec.bytes, g_file);
        }
    }
}

}  // namespace nx::nvn::tween