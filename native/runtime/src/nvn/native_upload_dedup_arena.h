// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory_resource>
#include <new>
#include <optional>
#include <utility>

namespace nx::nvn {
// An explicit upstream avoids an extra platform CRT default-resource dependency.
class UploadDedupHeap final : public std::pmr::memory_resource {
    void* do_allocate(size_t bytes, size_t alignment) override {
        if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) return ::operator new(bytes, std::align_val_t{alignment});
        return ::operator new(bytes);
    }
    void do_deallocate(void* pointer, size_t, size_t alignment) override {
        if (alignment > __STDCPP_DEFAULT_NEW_ALIGNMENT__) ::operator delete(pointer, std::align_val_t{alignment});
        else ::operator delete(pointer);
    }
    bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override { return this == &other; }
};

// Existing replay serialization applies. Reset destroys all map nodes and its
// sentinel before releasing their storage. No map reference survives allocation.
template<class Entry>
class UploadDedupArena {
    using Map = std::pmr::map<const uint8_t*, Entry>;
    alignas(std::max_align_t) std::array<std::byte, 256 * 1024> initial_{};
    UploadDedupHeap heap_;
    std::optional<std::pmr::monotonic_buffer_resource> arena_;
    std::pmr::memory_resource* upstream_;
    std::pmr::memory_resource* resource_;
    bool enabled_;
    std::optional<Map> entries_;
public:
    using iterator = typename Map::iterator;
    explicit UploadDedupArena(bool enabled, std::pmr::memory_resource* upstream = nullptr)
        : arena_(std::in_place, initial_.data(), initial_.size(), upstream ? upstream : &heap_),
          upstream_(upstream ? upstream : &heap_),
          resource_(enabled ? static_cast<std::pmr::memory_resource*>(&*arena_) : upstream_),
          enabled_(enabled), entries_(std::in_place, typename Map::allocator_type{resource_}) {}
    iterator begin() { return entries_->begin(); }
    iterator end() { return entries_->end(); }
    auto size() const { return entries_->size(); }
    iterator find(const uint8_t* key) { return entries_->find(key); }
    iterator lower_bound(const uint8_t* key) { return entries_->lower_bound(key); }
    Entry& operator[](const uint8_t* key) { return (*entries_)[key]; }
    // operator[] with `hint` from lower_bound(key), nothing cleared or erased since.
    Entry& at(iterator hint, const uint8_t* key) { return entries_->try_emplace(hint, key)->second; }
    iterator erase(iterator position) { return entries_->erase(position); }
    void clear() {
        if (!enabled_) { entries_->clear(); return; }
        entries_.reset();
        // Reconstruct as well as release: release() need not rewind a caller's
        // initial buffer on every library implementation.
        arena_.reset();
        arena_.emplace(initial_.data(), initial_.size(), upstream_);
        resource_ = &*arena_;
        entries_.emplace(typename Map::allocator_type{resource_});
    }
};
}  // namespace nx::nvn
