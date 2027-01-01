// SPDX-License-Identifier: GPL-3.0-or-later
// When a converted condition may be used again (native_conditions.h), against a model of the condition records: random
// draws, counter reports, inline updates, storage writes, counter resets and new submits. A condition that is found
// must hold what converting it now would give, and one whose record nobody wrote must be found.
#include <atomic>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "nvn/native_conditions.h"

using namespace nx::nvn;

namespace {
void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

void rules() {
    std::vector<uint8_t> memory(256);
    const uint8_t* a = memory.data() + 64;
    ConvertedConditions c(16);
    constexpr uint32_t none = ConvertedConditions::kNone;
    c.begin_operation();
    const uint32_t first = c.store(a, 0);
    check(c.find(a, 0) == first, "a condition is found again");
    check(c.find(a, 1) == none, "the other mode is another condition");
    check(c.find(a + 16, 0) == none, "another address is another condition");
    c.changed(a - 16, 16), c.changed(a + 24, 16), c.changed(a, 0);
    check(c.find(a, 0) == first, "writes next to the records leave it");
    for (int byte : {0, 7, 16, 23}) {
        c.store(a, 0);
        c.changed(a + byte, 1);
        check(c.find(a, 0) == none, "a write to the records drops it");
    }
    c.store(a, 0), c.store(a, 1);
    c.writes(a + 16, 16);  // a report into the second record
    check(c.find(a, 0) == none && c.find(a, 1) == none, "a report drops both modes");
    c.store(a, 0);
    check(c.find(a, 0) == none, "converted before the operation's own write: not kept");
    c.begin_operation();
    const uint32_t after = c.store(a, 0);
    check(c.find(a, 0) == after && after != first, "converted after the report: kept, in a slot of its own");
    c.look_ahead = false;
    c.changed(a + 100, 4);
    check(!c.look_ahead, "nothing dropped, nothing to look for");
    c.changed(a, 4);
    check(c.look_ahead, "a dropped condition is looked for ahead again");
    c.store(a, 0);
    check(c.clear() == 1 && c.find(a, 0) == none && c.room() == 16, "a reset or a new submit drops all");
}

void against_model() {
    std::mt19937_64 rng(11);
    auto pick = [&](uint64_t n) { return size_t(rng() % n); };
    uint64_t found = 0, converted = 0;
    for (int round = 0; round < 600; round++) {
        const uint32_t slots = round % 3 ? 4096 : 5;  // few: they are given out again within a submit
        ConvertedConditions c(slots);
        std::vector<uint8_t> memory(512);
        std::vector<uint32_t> version(memory.size());  // what each byte holds, as the GPU reaches this point
        uint32_t clock = 0;
        struct Word {
            const uint8_t* p = nullptr;
            uint32_t mode = 0;
            std::vector<uint32_t> source;
        };
        std::vector<Word> words(slots);
        std::vector<std::pair<size_t, size_t>> writing;  // of the operation being set up
        std::map<std::pair<size_t, uint32_t>, bool> valid;
        auto write = [&](size_t from, size_t n) {
            for (size_t k = from; k < from + n; k++) version[k] = ++clock;
        };
        auto drop = [&](size_t from, size_t n) {
            for (auto& [key, ok] : valid)
                if (key.first < from + n && from < key.first + 24) ok = false;
        };
        for (int step = 0; step < 400; step++) {
            const size_t kind = pick(100);
            const size_t n = 1 + pick(40), from = pick(memory.size() - n);
            if (kind < 80) {  // a conditional draw
                const size_t at = pick(30) * 16;
                const uint32_t mode = uint32_t(pick(2));
                const uint8_t* p = memory.data() + at;
                const std::vector<uint32_t> now(version.begin() + at, version.begin() + at + 24);
                const uint32_t slot = c.find(p, mode);
                if (slot != ConvertedConditions::kNone) {
                    found++;
                    check(words[slot].p == p && words[slot].mode == mode, "the slot was given to another condition");
                    check(words[slot].source == now, "a condition was used again after its record changed");
                } else {
                    check(slots == 5 || !valid[{at, mode}], "a condition nobody wrote was converted again");
                    const bool wraps = c.room() == 0;
                    words[c.store(p, mode)] = {p, mode, now};
                    if (wraps) valid.clear();
                    bool own = false;
                    for (auto& [f, m] : writing) own |= at < f + m && f < at + 24;
                    if (!own) valid[{at, mode}] = true;
                    converted++;
                }
            } else if (kind < 91) {  // the next operation: the last one's writes are done
                for (auto& [f, m] : writing) write(f, m);
                writing.clear();
                c.begin_operation();
            } else if (kind < 95) {  // a report or a storage write
                c.writes(memory.data() + from, n);
                writing.push_back({from, n}), drop(from, n);
            } else if (kind < 99) {  // an inline update, or an earlier submit's results
                c.changed(memory.data() + from, n);
                write(from, n), drop(from, n);
            } else {  // a new submit
                for (auto& v : version) v = ++clock;
                c.clear(), valid.clear();
            }
        }
    }
    check(found > converted / 4, "the model found too few conditions again to mean anything");
    std::printf("native conditions: %llu converted, %llu found again, as the model\n", (unsigned long long)converted,
                (unsigned long long)found);
}

struct FakeCmd {
    enum Op { CallList, SetRenderEnableConditional, ReportCounter, ResetCounter, Draw } op;
    uint64_t address = 0;
    uint32_t n = 1;  // a report's type: 1 is samples
};
struct FakeList {
    std::vector<FakeCmd> cmds;
    std::vector<ConditionEvent> condition_events;
    std::vector<std::shared_ptr<FakeList>> links;
    std::atomic<bool> dropped{false};
};
std::shared_ptr<FakeList> list(std::vector<FakeCmd> cmds, std::vector<std::shared_ptr<FakeList>> links = {}) {
    auto l = std::make_shared<FakeList>();
    l->cmds = std::move(cmds), l->links = std::move(links);
    note_condition_events(*l);
    return l;
}

void looking_ahead() {
    using C = FakeCmd;
    std::string seen;
    auto ahead = [&](const FakeList& l, size_t from) {
        seen.clear();
        return conditions_ahead(l, from, 0, [&](const FakeCmd& c) {
            seen += char('0' + c.address);
            return c.address != 9;
        });
    };
    auto inner = list({{C::Draw}, {C::SetRenderEnableConditional, 2}, {C::Draw}});
    auto outer = list({{C::SetRenderEnableConditional, 1}, {C::CallList}, {C::SetRenderEnableConditional, 3}}, {inner});
    check(ahead(*outer, 0) && seen == "123", "called lists are looked into, in order");
    check(ahead(*outer, 1) && seen == "23", "from the given command on");
    check(ahead(*outer, 2) && seen == "3", "a call that was passed is not counted");
    check(ahead(*outer, 3) && seen.empty(), "the end of a list");
    auto report = list({{C::SetRenderEnableConditional, 1}, {C::ReportCounter}, {C::SetRenderEnableConditional, 2}});
    check(!ahead(*report, 0) && seen == "1", "not past a report");
    check(ahead(*report, 2) && seen == "2", "after the report");
    auto reset = list({{C::CallList}, {C::SetRenderEnableConditional, 2}}, {list({{C::ResetCounter}})});
    check(!ahead(*reset, 0) && seen.empty(), "a reset in a called list ends it for the caller too");
    auto unknown = list({{C::CallList}, {C::SetRenderEnableConditional, 2}}, {nullptr});
    check(!ahead(*unknown, 0) && seen.empty(), "not past a list that is not known");
    inner->dropped = true;
    check(!ahead(*outer, 0) && seen == "1", "not past a list that is gone");
    auto full = list({{C::SetRenderEnableConditional, 9}, {C::SetRenderEnableConditional, 1}});
    check(!ahead(*full, 0) && seen == "9", "the caller has enough");
}

void next_counters() {
    using C = FakeCmd;
    auto draws = list({{C::Draw}, {C::SetRenderEnableConditional, 1}});
    check(next_counter(*draws, 0, 0) == NextCounter::None, "no counter command");
    auto both = list({{C::Draw}, {C::ReportCounter}, {C::Draw}, {C::ResetCounter}});
    check(next_counter(*both, 0, 0) == NextCounter::Report && next_counter(*both, 1, 0) == NextCounter::Report, "a report comes");
    check(next_counter(*both, 2, 0) == NextCounter::Reset, "a reset comes first");
    check(next_counter(*both, 4, 0) == NextCounter::None, "the end of the list");
    auto outer = list({{C::Draw}, {C::CallList}, {C::CallList}, {C::ReportCounter}}, {draws, list({{C::ResetCounter}})});
    check(next_counter(*outer, 0, 0) == NextCounter::Reset, "called lists are looked into, in order");
    check(next_counter(*outer, 3, 0) == NextCounter::Report, "from the given command on");
    auto times = list({{C::ReportCounter, 0, 0}, {C::Draw}, {C::ReportCounter, 0, 16}, {C::ResetCounter}});
    check(next_counter(*times, 0, 0) == NextCounter::Reset, "a timestamp reads no samples");
    draws->dropped = true;
    check(next_counter(*outer, 0, 0) == NextCounter::Unknown, "a list that is gone may hold anything");
    check(next_counter(*list({{C::CallList}, {C::ResetCounter}}, {nullptr}), 0, 0) == NextCounter::Unknown, "so may one that is not known");
}
}  // namespace

int main() {
    try {
        rules(), against_model(), looking_ahead(), next_counters();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "native conditions: %s\n", e.what());
        return 1;
    }
    return 0;
}
