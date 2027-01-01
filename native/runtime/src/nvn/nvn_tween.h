// SPDX-License-Identifier: GPL-3.0-or-later
// In-between frames, NX_FRAME_RATE=120, 180 or 240 (NX_FRAME_DOUBLE=1: 120; IN-BETWEEN-FRAMES.md). The game steps 60
// times a second. Each of its submits is recorded once, with every uniform block moved back towards the frame before,
// and those commands are run once per picture: before each further run the blocks are written again in upload memory
// (frame_run_again), a little later in the step each time, the last time as the game has them.
//
// The game keeps each object's uniform data in two copies used in turn, so an address holds the same object as two
// submits ago: half a step back is now + (then - now) * 0.5 / 2. No pairing of the two copies is needed. Everything
// (camera, objects, bones) is blended over the same two steps, so they stay together.
//
// All of this runs on the thread that replays, frame_done apart (the thread that presents).
//
// NX_TWEEN_PROBE=<file>: a recorder for that data; when <file>.go appears, eight submits in a row go to <file>.
#pragma once
#include "nvn_draw_context.h"

namespace nx::nvn::tween {
inline constexpr uint32_t kMostPictures = 4;
uint32_t most();           // pictures per game step at most, the game's own included; 1: off
inline bool enabled() { return most() > 1; }
extern bool g_active;      // the submit under way is recorded to be run several times
extern bool g_reading;     // it reads a uniform block now (UniformRead)
extern bool g_reports_once;  // of the submit being recorded: the records of counter reports are written by its first run only
extern uint32_t g_trial;    // NX_GPU_TRIAL=1: which way the submit is recorded, in turns of 30: 0 as set, 1 reports once, 2 waits
                            // only where needed, 3 both, 4 no pass barriers
void next_trial(bool planned);
extern bool g_presenting;  // the picture being presented is an in-between one (names of dumped frames)
struct UniformRead {
    bool on;
    UniformRead(uint64_t program, uint64_t vertices, int stage, int slot);
    ~UniformRead() { if (on) g_reading = false; }
};
// [now, now + size) as it was at the first picture's time, `padded` with zeros. `to` is upload memory: written in
// order, not read. Kept for the later pictures.
void blend(uint8_t* to, const uint8_t* now, uint64_t size, uint64_t padded);
// A copy a dispatch of the recorded submit writes, and what it held before: each run begins with those bytes.
void note_written(uint8_t* to, std::shared_ptr<const std::vector<uint8_t>> bytes);
void begin_pass(uint32_t pictures);
bool end_pass();           // false: the camera jumped, no in-between picture is to be shown

// What a further run of the recorded commands reads instead: `size` bytes at `to` are to become those at `from` in
// the memory given to patch(), patch_size() bytes long. `back`: how much of a step before the game's own frame, 0: as
// the game has it.
struct Patch {
    uint8_t* to;
    uint64_t from, size;
};
uint64_t patch_size();
void patch(double back, uint8_t* memory, std::vector<Patch>& out);

// Pacing. wanted: the pictures this submit gets (`alone`: the last presents had one submit each).
uint32_t wanted(bool alone);
void recorded(uint64_t record, uint64_t runs, uint32_t pictures);  // ns: the replay, and what the pictures after it took
void run_lost();                  // a further run was not possible: the submit was replayed again
void frame_done(uint64_t idle);   // after the game's present and pacing, which waited `idle` ns

// How many pictures there is time for, apart from the clock (tests). One level up after 30 frames in which the replay,
// the runs and 2 ms would have fitted a period, and the game had 2 ms left itself; one in which they would not takes
// two back. One level down when the game loses more than 6 frames of 120, its first 30 not counted: single late
// frames, which the next one makes up for, do not count. Then no way up for 120 frames, twice as long each time (960
// at most).
struct Pace {
    uint32_t most = 2, pictures = 1;
    uint32_t frames = 0;                         // since the last change, or of the 120 under way
    int64_t lost = 0;                            // ns behind in those
    uint32_t settle = 0;                         // frames not counted yet to come
    uint32_t ready = 0, wait = 0, backoff = 120;  // frames with time to spare; frames to stay down; the next such stay
    uint32_t good = 0;                           // stretches of 120 without a stop
    uint32_t above() const;                      // the next level: 1, 2, 4 of 4; 1, 3 of 3
    uint32_t below() const;
    // ns: the game's step; its wait in it; a replay; one further picture; the GPU's work for one (0: not known).
    void frame(uint64_t took, uint64_t idle, uint64_t replay, uint64_t run, uint64_t gpu, uint64_t period);
};

// When a picture is shown: `step` ns after the one before, or at once when that has passed. A little earlier than that
// each time, so that a delay is made up for within seconds and pictures wait no longer than the slowest one needs.
// A picture up to `behind` ns late keeps its time: those after it are shown sooner and the delay does not add up.
struct Schedule {
    uint64_t last = 0;
    uint64_t next(uint64_t now, uint64_t step, uint64_t behind = 0);  // step 0: now
};
extern uint64_t g_picture_step;  // for the next present, ns; the thread that replays

// The blend of one block, apart from its bookkeeping (tests). `t`: 0 is `now`, 1 is `old`. True: a direction in it
// turned too far to blend. `lengths`: keep the length of a direction that turned a lot (objects).
bool blend_words(uint8_t* to, const uint8_t* old, const uint8_t* now, uint64_t size, double t, bool lengths);

// The same for a camera's block. True: the camera jumped (the current one is written).
inline constexpr uint64_t kCameraSize = 2336, kPictureVertexSize = 560, kPictureColorSize = 144, kKartLightsSize = 256, kSphereSize = 32;
bool blend_camera(uint8_t* to, const uint8_t* old, const uint8_t* now, double t);
// The camera read last, as it is and as blended; then: matrices in another block that were computed from it are
// written to `to` as they follow from the blended one.
void keep_camera(const uint8_t* now, const uint8_t* then);
void follow_camera(uint8_t* to, const uint8_t* now, uint64_t size);

extern bool g_probing;  // the submit being replayed is recorded
void probe_submit();    // a submit's replay begins
void probe_draw(const replay::State& state, const std::vector<const ShaderInfo*>& shaders, bool indexed, const Cmd& c);
}  // namespace nx::nvn::tween
