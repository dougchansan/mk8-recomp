// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace nx::nvn {

// The copies nvn_written.cpp composed on the GPU for reads that are only partly inside compute-written ranges. Each
// one ends the render pass and copies, and the draws after it mostly read the same range again. A copy still holds
// what the range holds until one of its bytes is written, which within a submit happens in three ways only, each
// told here by its address range:
//   - the replay writes guest memory (an inline uniform update);
//   - an operation (a draw, a dispatch, a counter report) binds the range to write it: writes();
//   - the copies' memory is given back (ring wrap, next submit): clear().
// An operation's writes happen after everything it binds was composed, so from its first writable binding to the next
// operation nothing new is kept: a copy composed then holds the bytes from before those writes.
template <typename Copy>
class ComposedCopies {
    struct Entry {
        const uint8_t* p;
        uint64_t size, padded, align;
        Copy copy;
    };
    static constexpr size_t kMost = 128;  // looked through one by one, on the slow path only
    std::vector<Entry> entries_;
    const uint8_t *lo_ = nullptr, *hi_ = nullptr;  // around every entry
    size_t next_ = 0;
    bool writing_ = false;

public:
    void begin_operation() { writing_ = false; }
    void clear() { entries_.clear(), next_ = 0, lo_ = hi_ = nullptr; }
    const Copy* find(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) const {
        for (const Entry& e : entries_)
            if (e.p == p && e.size == size && e.padded == padded && e.align == align) return &e.copy;
        return nullptr;
    }
    void store(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align, const Copy& copy) {
        if (writing_) return;
        if (entries_.empty()) lo_ = p, hi_ = p + size;
        lo_ = std::min(lo_, p), hi_ = std::max(hi_, p + size);
        if (entries_.size() < kMost) entries_.push_back({p, size, padded, align, copy});
        else entries_[next_++ % kMost] = {p, size, padded, align, copy};
    }
    // The bytes [p, p + size) changed.
    void changed(const uint8_t* p, uint64_t size) {
        if (entries_.empty() || p >= hi_ || p + size <= lo_) return;
        std::erase_if(entries_, [&](const Entry& e) { return e.p < p + size && p < e.p + e.size; });
    }
    // The current operation may write [p, p + size).
    void writes(const uint8_t* p, uint64_t size) { writing_ = true, changed(p, size); }
    size_t size() const { return entries_.size(); }
};

}  // namespace nx::nvn
