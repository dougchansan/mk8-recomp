// SPDX-License-Identifier: GPL-3.0-or-later
// What decides whether the replay can be spread over cores (PARALLEL-REPLAY.md, section 6), counted in one submit of
// 16: draws per pass, inline uniform updates and the draws that read them, conditional draws, and where a draw's time
// goes. On with NX_NATIVE_PERF=1 or NX_SLOW_FRAME_LOG; NX_REPLAY_COUNTS=<n> samples one submit of n (0: never).
// Everything here runs on the replay thread under the GPU lock.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nx::nvn::counts {

enum Kind : uint8_t { kUniform, kStorage, kVertex, kIndex, kKinds };

struct Update {
    uint64_t at = 0, size = 0;
    uint32_t order = 0;  // its number among the submit's updates
};
struct Read {
    uint64_t at = 0, size = 0;
    uint32_t draw = 0, before = 0;  // updates replayed before this read
    Kind kind = kUniform;
};
struct Overlaps {
    std::array<uint64_t, kKinds> reads{}, any{}, later{};  // reads; those meeting an update; meeting a later one
    uint64_t draws_any = 0, draws_later = 0, ranges = 0;   // draws with such a read; distinct updated ranges
};

// Reads against the updates of the same submit. Only an update that comes after a read makes it unsafe to do that
// read late on another thread; one before it is already in guest memory. Sorts `updates`; `reads` are in draw order.
inline Overlaps count_overlaps(std::vector<Update>& updates, const std::vector<Read>& reads) {
    Overlaps out;
    std::sort(updates.begin(), updates.end(), [](const Update& a, const Update& b) {
        return a.at != b.at ? a.at < b.at : a.size < b.size;
    });
    struct Merged {
        uint64_t at, end;
        uint32_t last;       // the highest order in it
        size_t first, count;  // its updates
    };
    std::vector<Merged> merged;
    for (size_t k = 0; k < updates.size(); k++) {
        const Update& u = updates[k];
        if (!k || u.at != updates[k - 1].at || u.size != updates[k - 1].size) out.ranges++;
        if (!merged.empty() && u.at < merged.back().end) {
            Merged& m = merged.back();
            m.end = std::max(m.end, u.at + u.size), m.last = std::max(m.last, u.order), m.count++;
        } else {
            merged.push_back({u.at, u.at + u.size, u.order, k, 1});
        }
    }
    uint32_t any_draw = UINT32_MAX, later_draw = UINT32_MAX;  // the last draw counted
    for (const Read& r : reads) {
        out.reads[r.kind]++;
        const uint64_t end = r.at + r.size;
        auto m = std::upper_bound(merged.begin(), merged.end(), r.at, [](uint64_t at, const Merged& x) { return at < x.end; });
        bool any = false, later = false;
        for (; m != merged.end() && m->at < end && !later; ++m) {
            any = true;
            if (m->last < r.before) continue;
            for (size_t k = m->first; k < m->first + m->count && updates[k].at < end && !later; k++)
                later = updates[k].order >= r.before && updates[k].at + updates[k].size > r.at;
        }
        // A merged run has no holes, so meeting it is meeting one of its updates.
        out.any[r.kind] += any, out.later[r.kind] += later;
        if (any && any_draw != r.draw) out.draws_any++, any_draw = r.draw;
        if (later && later_draw != r.draw) out.draws_later++, later_draw = r.draw;
    }
    return out;
}

constexpr size_t kBuckets = 9;  // draws in a pass: 0, 1, 2-4, 5-9, 10-19, 20-49, 50-99, 100-199, 200 and more
inline size_t bucket(uint64_t draws) {
    constexpr uint64_t from[kBuckets] = {0, 1, 2, 5, 10, 20, 50, 100, 200};
    size_t k = kBuckets - 1;
    while (draws < from[k]) k--;
    return k;
}

extern bool sampling;  // this submit is counted: test it before any call below

enum Lap : uint8_t { kTextures, kSets, kRecord, kLaps };  // gather_textures; sets and inputs; pipeline to the draw call
enum : uint32_t { kConditional = 1, kStorageImage = 2, kMaskedClear = 4 };  // what keeps a pass on one thread

void begin_submit();
void end_submit();
void pass_begin();
void pass_end();
void mark_pass(uint32_t what);  // the open pass has one
void draw_begin();              // or a dispatch: the reads that follow are its
void draw_done(uint32_t what);
void read(Kind kind, uint64_t gpu, uint64_t size);
void update(uint64_t gpu, uint64_t size);
void lap(Lap what, uint64_t ns);
void textures(uint64_t program, uint64_t pools, const std::vector<uint64_t>& handles);
void conditional(uint64_t address, uint32_t mode, bool ended_pass, uint64_t ns);
void log_counts();

// NX_PRIMARIES_PROBE=<n>: after each submit, n more primary command buffers of one barrier each go to the queue in one
// vkQueueSubmit, timed: what cutting a frame into that many costs this driver.
void primaries_probe();

}  // namespace nx::nvn::counts
