// SPDX-License-Identifier: GPL-3.0-or-later
// With three or more players the game draws its first four views in turns, two in each step, so each of them moves 30
// times a second. NX_ALL_VIEWS=1 has all of them drawn in every step while there is time for it, 2: always.
#pragma once
#include <algorithm>
#include <cstdint>
namespace nx::views {
// Whether there is time to draw them all, from what the replay of each step took. In turns once it takes more than 13 ms
// on average (of 16.7, and the pictures in between and the game's own waits want some too): the game slows down
// otherwise. All again under 3 ms less, and only where they would fit: how many times as long as turns they took is kept
// from the last changes. On a track where turns took 9.5 ms and all of them 17, the game went back and forth all race
// without it. What is kept fades over some minutes, so a wrong one is found out. Five seconds at least between changes.
// Only a jump past 15 ms goes to turns sooner, within half a second: before the pictures in between are given up for want
// of time (tween::Pace, once 100 ms are lost), which shows far more.
// NX_ALL_VIEWS_MS: that limit.
class Time {
public:
    explicit Time(double most = 13) : most_(most) {}
    bool step(double ms) {
        mean_ += (std::min(ms, 33.0) - mean_) / 60;  // one long step (a pipeline made) is no reason
        soon_ += (std::min(ms, 33.0) - soon_) / 15;
        if (!all_) ratio_ -= (ratio_ - 1) / kFade;
        if (++since_ == kHold && before_ > 0) {  // the mean is that of the new way by now
            const double now = all_ ? mean_ / before_ : before_ / std::max(mean_, 0.1);
            ratio_ = std::max(ratio_, std::min(now, 2.0));
        }
        if (since_ >= kHold && (all_ ? mean_ > most_ : mean_ < most_ - 3 && mean_ * ratio_ < most_)) all_ = !all_, since_ = 0, before_ = mean_;
        if (all_ && since_ >= 60 && soon_ > most_ + 2) all_ = false, since_ = 0, before_ = soon_;
        since_ = std::min(since_, kHold);
        return all_;
    }
    double mean() const { return mean_; }

private:
    static constexpr uint32_t kHold = 300, kFade = 5 * 60 * 60;
    double most_;
    bool all_ = true;
    double mean_ = 0, soon_ = 0;
    double before_ = 0;  // the mean when the last change was made
    double ratio_ = 1;   // what all took, in turns' time
    uint32_t since_ = 0;
};
void replayed(uint64_t ns);  // what the replay of a step took
void every_step();           // once a step, from the thread that presents
}  // namespace nx::views
