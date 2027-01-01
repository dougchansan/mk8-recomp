// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <utility>
#include <vector>

namespace nx::nvn {

constexpr uint32_t kConditionSlots = 4096;  // words in native_counters.cpp's predicate buffer

// The conditions of conditional draws, converted for Vulkan. NVN compares two counter records in guest memory; Vulkan
// wants one word in a buffer, which a compute dispatch makes from them, outside the render pass. Each converted word
// has a slot of its own, and stays right until one of the condition's bytes is written. Within a submit that happens
// in the ways below, each told here by its address range:
//   - the replay writes guest memory (an inline uniform update), or a retired submit's results reach it: changed();
//   - an operation (a draw, a dispatch, a counter report) binds the range to write it: writes();
//   - a counter reset, or the next submit: clear().
// An operation's writes happen after what is converted while it is set up, so until the next operation begins (or this
// one is known to be recorded) a condition meeting them is converted but not kept.
// Slots are given out in turn. The caller orders a slot's new word after every earlier use of the slot on the queue.
class ConvertedConditions {
public:
    static constexpr uint64_t kBytes = 24;  // two records of {counter, time}: the second one's time is not read
    static constexpr uint32_t kNone = UINT32_MAX;
    explicit ConvertedConditions(uint32_t slots) : slots_(slots) {}

    bool look_ahead = true;  // something changed since the conditions ahead were last converted

    void begin_operation() { writing_.clear(); }
    size_t clear() {
        const size_t n = entries_.size();
        entries_.clear(), used_ = 0, look_ahead = true;
        return n;
    }
    uint32_t room() const { return slots_ - used_; }  // slots left before store() starts over
    uint32_t find(const uint8_t* p, uint32_t mode) const {
        const auto e = entries_.find(p);
        return e == entries_.end() ? kNone : e->second[mode & 1];
    }
    // The slot to convert (p, mode) into now.
    uint32_t store(const uint8_t* p, uint32_t mode) {
        if (used_ == slots_) clear();  // the slots about to be given out again hold the oldest words
        const uint32_t slot = next_;
        next_ = (next_ + 1) % slots_, used_++;
        for (const auto& [from, to] : writing_)
            if (from < p + kBytes && p < to) return slot;
        entries_.try_emplace(p, std::array<uint32_t, 2>{kNone, kNone}).first->second[mode & 1] = slot;
        return slot;
    }
    void changed(const uint8_t* p, uint64_t size) {
        if (entries_.empty() || !size) return;
        auto e = entries_.lower_bound(p);
        while (e != entries_.begin() && std::prev(e)->first + kBytes > p) --e;
        while (e != entries_.end() && e->first < p + size) e = entries_.erase(e), look_ahead = true;
    }
    void writes(const uint8_t* p, uint64_t size) {
        if (!size) return;
        changed(p, size);
        writing_.push_back({p, p + size});
    }
    size_t size() const { return entries_.size(); }

private:
    std::map<const uint8_t*, std::array<uint32_t, 2>> entries_;  // slots by mode
    std::vector<std::pair<const uint8_t*, const uint8_t*>> writing_;
    uint32_t slots_, next_ = 0, used_ = 0;
};

// What a recorded list holds that matters to converting conditions early, noted when its recording ends.
struct ConditionEvent {
    enum Kind : uint8_t { Condition, Call, Counter } kind;  // Counter: a report or a reset
    uint32_t at;    // the command
    uint32_t call;  // Call: its number among the list's calls
};
template <typename List>
void note_condition_events(List& list) {
    using C = typename decltype(list.cmds)::value_type;
    uint32_t calls = 0;
    for (uint32_t k = 0; k < list.cmds.size(); k++) {
        const auto op = list.cmds[k].op;
        if (op == C::CallList) list.condition_events.push_back({ConditionEvent::Call, k, calls++});
        else if (op == C::SetRenderEnableConditional) list.condition_events.push_back({ConditionEvent::Condition, k, 0});
        else if (op == C::ReportCounter || op == C::ResetCounter)
            list.condition_events.push_back({ConditionEvent::Counter, k, 0});
    }
}
// Calls found(command) for each condition set from command `from` of the list on, up to the next counter report or reset
// or a call that has no usable link. False when it stopped at one, or found() said so.
template <typename List, typename F>
bool conditions_ahead(const List& list, size_t from, int depth, F&& found) {
    const auto& events = list.condition_events;
    auto e = std::lower_bound(events.begin(), events.end(), from, [](const ConditionEvent& x, size_t at) { return x.at < at; });
    for (; e != events.end(); ++e) {
        if (e->kind == ConditionEvent::Counter) return false;
        if (e->kind == ConditionEvent::Condition) {
            if (!found(list.cmds[e->at])) return false;
        } else if (depth < 8) {
            const auto* callee = e->call < list.links.size() ? list.links[e->call].get() : nullptr;
            if (!callee || callee->dropped.load(std::memory_order_acquire)) return false;
            if (!conditions_ahead(*callee, 0, depth + 1, found)) return false;
        }
    }
    return true;
}

// The next counter command from command `from` of the list on that reads or resets the samples (a report of type 1; the
// others are timestamps). Whether what is drawn now is ever reported depends on it.
enum class NextCounter : uint8_t { None, Report, Reset, Unknown };  // None: not in this list. Unknown: a call without a usable link
template <typename List>
NextCounter next_counter(const List& list, size_t from, int depth) {
    using C = typename decltype(list.cmds)::value_type;
    const auto& events = list.condition_events;
    auto e = std::lower_bound(events.begin(), events.end(), from, [](const ConditionEvent& x, size_t at) { return x.at < at; });
    for (; e != events.end(); ++e) {
        if (e->kind == ConditionEvent::Counter) {
            const auto& c = list.cmds[e->at];
            if (c.op == C::ResetCounter) return NextCounter::Reset;
            if (c.n == 1) return NextCounter::Report;
            continue;
        }
        if (e->kind != ConditionEvent::Call || depth >= 8) continue;
        const auto* callee = e->call < list.links.size() ? list.links[e->call].get() : nullptr;
        if (!callee || callee->dropped.load(std::memory_order_acquire)) return NextCounter::Unknown;
        if (const NextCounter n = next_counter(*callee, 0, depth + 1); n != NextCounter::None) return n;
    }
    return NextCounter::None;
}

}  // namespace nx::nvn
