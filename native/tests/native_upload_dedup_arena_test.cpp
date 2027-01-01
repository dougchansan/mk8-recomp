// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/native_upload_dedup_arena.h"
#include <iostream>
#include <stdexcept>
#include <string>
#include <source_location>
#include <vector>

struct CountingHeap final : std::pmr::memory_resource {
    nx::nvn::UploadDedupHeap heap;
    size_t bytes = 0, allocations = 0, deallocations = 0;
    void* do_allocate(size_t n, size_t alignment) override {
        void* result = heap.allocate(n, alignment); bytes += n; ++allocations; return result;
    }
    void do_deallocate(void* pointer, size_t n, size_t alignment) override {
        bytes -= n; ++deallocations; heap.deallocate(pointer, n, alignment);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
};

int main() { try {
    unsigned checks = 0;
    auto check = [&](bool ok, const std::source_location site = std::source_location::current()) {
        ++checks;
        if (!ok) throw std::runtime_error("dedup arena check " + std::to_string(checks) + " at " + std::to_string(site.line()));
    };
    using Value = std::array<uint8_t, 40>;
    std::vector<uint8_t> keys(20000 * 64);
    for (bool enabled : {false, true}) {
        CountingHeap upstream;
        {
            nx::nvn::UploadDedupArena<Value> map(enabled, &upstream);
            const auto before = upstream.allocations;
            for (unsigned frame = 0; frame < 3; ++frame) {
                for (unsigned i = 0; i < 1536; ++i) {
                    Value value{}; value[0] = uint8_t(i); value[39] = uint8_t(frame + 7);
                    map[keys.data() + i * 64] = value;
                }
                check(map.size() == 1536);
                check(map.find(keys.data() + 64)->second[0] == 1);
                check(map.find(keys.data() + 1535 * 64)->second[39] == frame + 7);
                Value replacement{}; replacement[17] = 0xa5;
                map[keys.data() + 64] = replacement;
                check(map.size() == 1536 && map.find(keys.data() + 64)->second[17] == 0xa5);
                auto it = map.lower_bound(keys.data() + 128);
                check(it != map.end() && it->first == keys.data() + 128);
                map.erase(it);
                check(map.size() == 1535 && map.find(keys.data() + 128) == map.end());
                if (enabled) check(upstream.allocations == before && upstream.bytes == 0);
                map.clear();
                check(map.size() == 0 && map.begin() == map.end());
                if (enabled) check(upstream.bytes == 0);
            }
            map.clear(); check(map.size() == 0);
            for (unsigned i = 0; i < 20000; ++i) map[keys.data() + i * 64] = {};
            check(map.size() == 20000 && upstream.bytes > 0);
            map.clear(); check(map.size() == 0);
            if (enabled) check(upstream.bytes == 0);
            map[keys.data() + 32] = {}; check(map.size() == 1);
        }
        check(upstream.bytes == 0 && upstream.allocations == upstream.deallocations);
    }
    std::cout << "native upload dedup arena checks=" << checks << " PASS\n";
} catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; } }
