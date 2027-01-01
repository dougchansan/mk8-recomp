// SPDX-License-Identifier: GPL-3.0-or-later
// The counts that decide the parallel replay (nvn_replay_counts.h): reads against inline updates, compared with every
// pair tested, over random submits; and the draws-per-pass buckets.
#include <cstdio>
#include <random>
#include <set>
#include <stdexcept>
#include <string>

#include "nvn/nvn_replay_counts.h"

using namespace nx::nvn::counts;

int main() {
    try {
        std::mt19937_64 rng(7);
        auto pick = [&](uint64_t n) { return rng() % n; };
        uint64_t met = 0, unsafe = 0;
        for (int round = 0; round < 4000; round++) {
            std::vector<Update> updates;
            std::vector<Read> reads;
            const uint64_t space = 64 + pick(6000);
            for (uint64_t draw = 1, n = pick(40); draw <= n; draw++) {
                for (uint64_t k = pick(3); k--;) updates.push_back({4096 + pick(space), 1 + pick(200), uint32_t(updates.size())});
                for (uint64_t k = pick(5); k--;)
                    reads.push_back({4096 + pick(space), 1 + pick(pick(2) ? 900 : 60), uint32_t(draw), uint32_t(updates.size()), Kind(pick(kKinds))});
            }
            Overlaps want;
            std::set<std::pair<uint64_t, uint64_t>> ranges;
            std::set<uint32_t> any_draws, later_draws;
            for (const Update& u : updates) ranges.insert({u.at, u.size});
            for (const Read& r : reads) {
                bool any = false, later = false;
                for (const Update& u : updates)
                    if (u.at < r.at + r.size && r.at < u.at + u.size) any = true, later |= u.order >= r.before;
                want.reads[r.kind]++, want.any[r.kind] += any, want.later[r.kind] += later;
                if (any) any_draws.insert(r.draw), met++;
                if (later) later_draws.insert(r.draw), unsafe++;
            }
            const Overlaps got = count_overlaps(updates, reads);
            if (got.reads != want.reads || got.any != want.any || got.later != want.later || got.ranges != ranges.size() ||
                got.draws_any != any_draws.size() || got.draws_later != later_draws.size())
                throw std::runtime_error("overlaps differ from the pairwise count in round " + std::to_string(round));
        }
        if (!met || !unsafe) throw std::runtime_error("no overlap was made");
        const uint64_t draws[] = {0, 1, 2, 4, 5, 9, 10, 19, 20, 49, 50, 99, 100, 199, 200, 100000};
        for (size_t k = 0; k < std::size(draws); k++) {
            const size_t want = k == 0 ? 0 : k == 1 ? 1 : k / 2 + 1;
            if (bucket(draws[k]) != want) throw std::runtime_error("wrong bucket for " + std::to_string(draws[k]));
        }
        std::printf("replay counts: %llu reads of updated ranges, %llu updated later, as counted pairwise\n",
                    (unsigned long long)met, (unsigned long long)unsafe);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAILED: %s\n", e.what());
        return 1;
    }
}
