#include "native_perf.h"
// Per-submit upload reuse (docs/nvn/DEBUG.md #30). A draw's buffers are copied from guest memory into the upload
// ring when it is replayed; the same camera block, scene constants and vertex buffers were copied again for every
// draw that bound them (~130 KB per draw, 50-70 MB per frame). Within one submit guest memory only changes through
// inline uniform updates (UpdateUniformBuffer, which invalidates what it overlaps) and compute results (ranges a
// dispatch writes are read from their written copy, nvn_written.cpp, and invalidated here): a copy made once can
// serve every later draw of the submit that binds the same bytes.
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#include "nvn_tween.h"
#include "nvn_draw_state.h"
#include "native_upload_dedup_arena.h"
#include "nvn_parallel.h"
#include "nvn_plan_fast.h"

namespace nx::nvn::replay {

namespace {

struct Entry {
    uint64_t size = 0, padded = 0;
    Upload upload;
    int32_t range = -1;  // the slot of g_ranges that repeats it, if one does (kept in the map's entry only)
};
// By host address; several sizes of one address are rare, so the latest one is kept.
UploadDedupArena<Entry> g_copies{[] {
    const char* value = std::getenv("NX_UPLOAD_DEDUP_ARENA");
    return !value || std::strcmp(value, "0") != 0;
}()};
uint64_t g_saved = 0, g_copied = 0;

// The same entries without the tree, whose walk (a dozen nodes no cache holds) was most of a new copy's time. By
// address: a hash table. For dedup_invalidate, which needs what overlaps a range: each entry is in a list for every
// 64 KB region it reaches, and a range's regions' lists hold all that can meet it. Regions share lists by hash, so
// what is found there is compared. An erased entry stays, not live, and is used again when its address comes back;
// everything goes at a reset, by the generation. Entries do not move while they live, as in the map.
class FlatCopies {
    struct Item {
        const uint8_t* p = nullptr;
        const uint8_t* reach = nullptr;  // listed for every region from p to here
        bool live = false;
        Entry entry;
    };
    struct Node {
        Item* item;
        uint32_t next;  // index + 1
    };
    static constexpr uint32_t kRegions = 4096;
    static constexpr int kRegionBits = 16;
    std::deque<Item> items_;
    size_t used_ = 0;
    std::vector<uint32_t> table_ = std::vector<uint32_t>(1024);    // index + 1 of an item; at most half full
    uint32_t regions_[kRegions] = {};                             // index + 1 of a node
    std::vector<Node> nodes_;

    static uint64_t hash(uint64_t v) { return v * 0x9E3779B97F4A7C15ull; }
    uint32_t& place(const uint8_t* p) {  // where p is, or the empty place it would take
        const size_t mask = table_.size() - 1;
        for (size_t k = hash(uintptr_t(p) >> 2) >> 40;; k++)
            if (uint32_t& at = table_[k & mask]; !at || items_[at - 1].p == p) return at;
    }
    static uint32_t region(uint64_t number) { return uint32_t(hash(number) >> 52); }

public:
    void clear() {
        if (used_) std::fill(table_.begin(), table_.end(), 0u);
        std::memset(regions_, 0, sizeof regions_);
        used_ = 0, nodes_.clear();
    }
    Entry* find(const uint8_t* p) {
        const uint32_t at = place(p);
        return at && items_[at - 1].live ? &items_[at - 1].entry : nullptr;
    }
    Entry& put(const uint8_t* p, uint64_t size) {  // p's entry, made if there is none, reaching `size` bytes
        if (used_ * 2 >= table_.size()) {
            table_.assign(table_.size() * 2, 0u);
            for (size_t k = 0; k < used_; k++) place(items_[k].p) = uint32_t(k + 1);
        }
        uint32_t& at = place(p);
        if (!at) {
            if (used_ == items_.size()) items_.emplace_back();
            items_[used_] = Item{p, p};
            at = uint32_t(++used_);
        }
        Item& item = items_[at - 1];
        if (!item.live) item.live = true, item.entry = Entry{};
        const uint8_t* end = p + size;
        if (end > item.reach) {
            const uint64_t from = item.reach == p ? uintptr_t(p) >> kRegionBits : (uintptr_t(item.reach - 1) >> kRegionBits) + 1;
            for (uint64_t r = from; r <= uintptr_t(end - 1) >> kRegionBits; r++) {
                uint32_t& head = regions_[region(r)];
                nodes_.push_back({&item, head}), head = uint32_t(nodes_.size());
            }
            item.reach = end;
        }
        return item.entry;
    }
    template <typename F>
    void erase_over(const uint8_t* p, uint64_t size, F&& erased) {
        if (!used_ || !size) return;
        const uint64_t first = uintptr_t(p) >> kRegionBits, last = uintptr_t(p + size - 1) >> kRegionBits;
        auto look = [&](uint32_t n) {
            for (; n; n = nodes_[n - 1].next)
                if (Item& i = *nodes_[n - 1].item; i.live && i.p < p + size && p < i.p + i.entry.size)
                    i.live = false, erased(i.p, i.entry);
        };
        if (last - first >= kRegions) {
            for (const uint32_t n : regions_) look(n);
        } else {
            for (uint64_t r = first; r <= last; r++) look(regions_[region(r)]);
        }
    }
};
FlatCopies g_flat_copies;
bool g_flat = plan_fast(kPlanFlat);  // which of the two is used: chosen when both are empty

// In front of the map (a tree walk per bound buffer of every draw, and most are hits): a slot per address hash with a
// copy of that address's entry in g_copies. A slot of the current generation always equals the map's entry: both are
// written together, dedup_invalidate clears the slot of each entry it erases, dedup_reset starts a new generation.
struct Front {
    const uint8_t* p = nullptr;
    uint64_t generation = 0;
    Entry entry;
    Entry* in_map = nullptr;  // a map's entry stays where it is until it is erased
};
// 4096 slots: an 8-player submit names thousands of addresses, and a slot lost to another address is a tree walk.
constexpr size_t kFrontSlots = 4096;
Front g_front[kFrontSlots];
uint64_t g_generation = 1;
Front& front_of(const uint8_t* p) { return g_front[(uintptr_t(p) >> 4 ^ uintptr_t(p) >> 14) & (kFrontSlots - 1)]; }
// The largest size any entry of g_copies had since the last reset: how far before an address one can start and reach it.
uint64_t g_largest = 0;

// In front of both, for reads by GPU address (range_find): finding the pool, its host memory (a lock, for a virtual
// pool), the written ranges the bytes might meet and then the copy took most of a repeated binding's time. A slot
// answers while all of these hold, so what it returns is what those steps would:
//   - its copy is still g_copies' entry for the same bytes: an entry names the one slot repeating it, and whatever
//     erases or replaces the entry empties that slot (dedup_reset: the generation);
//   - the bytes meet no written range: read_upload found none, and a range made since erased the entries under it
//     (written_bind ends in dedup_invalidate over the whole range);
//   - the address names the same host memory: pools_generation().
// NX_RANGE_CACHE=0: off. Off with NX_NO_DEDUP too.
struct alignas(64) RangeSlot {
    uint64_t gpu = 0;
    uint32_t size = 0, padded = 0;
    Upload upload;
    const uint8_t* p = nullptr;
    uint64_t generation = 0, pools = 0;
};
constexpr uint32_t kRangeBits = 13;
RangeSlot g_ranges[1u << kRangeBits];
uint32_t range_slot(uint64_t gpu) { return uint32_t((gpu >> 4) * 0x9E3779B97F4A7C15ull >> (64 - kRangeBits)); }
Entry* g_last = nullptr;  // what the last dedup_upload returned, as the map has it
const uint8_t* g_last_p = nullptr;
bool ranges_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_RANGE_CACHE");
        return !(e && e[0] == '0') && !std::getenv("NX_NO_DEDUP");
    }();
    return on;
}
// The entry of `p` is erased or gets another copy.
void entry_changes(const uint8_t* p, Entry& e) {
    if (e.range >= 0 && g_ranges[e.range].p == p) g_ranges[e.range].generation = 0;
    e.range = -1;
}

}  // namespace

void range_ahead(uint64_t gpu) { __builtin_prefetch(&g_ranges[range_slot(gpu)]); }

bool range_find(uint64_t gpu, uint64_t size, uint64_t padded, uint64_t align, Upload& out) {
    const RangeSlot& r = g_ranges[range_slot(gpu)];
    if (r.gpu != gpu || r.size != size || r.padded != padded || r.generation != g_generation ||
        r.upload.offset % align || r.pools != pools_generation())
        return false;
    g_saved += padded;
    out = r.upload;
    return true;
}

void range_keep(uint64_t gpu, uint64_t size, uint64_t padded, const uint8_t* p, uint64_t pools) {
    Entry* e = g_last;
    g_last = nullptr;
    if (!e || g_last_p != p || !p || e->size != size || e->padded != padded || !ranges_on()) return;
    if (size > UINT32_MAX || padded > UINT32_MAX) return;
    const uint32_t at = range_slot(gpu);
    // One slot per entry: another address of the same bytes takes its place. The entry whose slot is taken over here
    // keeps the number; the host address tells that it is no longer its own.
    if (e->range != int32_t(at)) entry_changes(p, *e);
    g_ranges[at] = {gpu, uint32_t(size), uint32_t(padded), e->upload, p, g_generation, pools};
    e->range = int32_t(at);
}

void dedup_forget_last() { g_last = nullptr; }

Upload dedup_upload(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    perf::Scope perf_scope(perf::Region::Dedup);
    if (!p || !size) {
        Upload u = upload_alloc(padded, align);
        std::memset(u.ptr, 0, padded);
        return u;
    }
    static const bool off = std::getenv("NX_NO_DEDUP") != nullptr;  // bisecting: a fresh copy every time
    Front& f = front_of(p);
    const Entry* e = nullptr;
    auto hint = g_copies.end();  // where p goes in the map, when it was looked for there
    const uint64_t generation = g_generation;
    if (!off && f.generation == g_generation && f.p == p) {
        e = &f.entry;  // the map's entry for p
    } else if (off) {
    } else if (g_flat) {
        if (Entry* found = g_flat_copies.find(p)) f = {p, g_generation, *found, found}, e = &f.entry;
    } else if (hint = g_copies.lower_bound(p); hint != g_copies.end() && hint->first == p) {
        auto it = hint;
        f = {p, g_generation, it->second, &it->second};
        e = &f.entry;
    }
    g_last_p = p;
    if (e && e->size == size && e->padded == padded && e->upload.offset % align == 0) {
        g_saved += padded;
        g_last = f.in_map;
        return e->upload;
    }
    Upload u = upload_alloc(padded, align);
    if (tween::g_reading) {
        tween::blend(u.ptr, p, size, padded);  // an in-between frame: these bytes half a step ago
    } else if (!parallel::defer_copy(u.ptr, p, size, padded)) {
        std::memcpy(u.ptr, p, size);
        if (padded > size) std::memset(u.ptr + size, 0, padded - size);
    }
    // The place found above still holds unless the allocation wrapped the memory and emptied the map.
    Entry& mine = g_flat ? g_flat_copies.put(p, size) : generation == g_generation ? g_copies.at(hint, p) : g_copies[p];
    entry_changes(p, mine);
    mine = {size, padded, u};
    if (size > g_largest) g_largest = size;
    f = {p, g_generation, mine, &mine};
    g_last = &mine;
    g_copied += padded;
    return u;
}

Upload dedup_host(const uint8_t* p, uint64_t size, uint64_t align, HostUpload& kept) {
    if (kept.generation == g_generation && plan_fast(kPlanHost)) return g_saved += size, kept.upload;
    static const bool off = std::getenv("NX_NO_DEDUP") != nullptr;
    const Upload u = dedup_upload(p, size, size, align);
    if (!off) kept = {g_generation, u};  // the generation after: getting memory may have wrapped it
    return u;
}

// Also at a wrap of the upload memory within a submit: the composed copies (nvn_written.cpp) lie in it too.
void dedup_reset() {
    g_copies.clear(), g_flat_copies.clear(), g_generation++, g_largest = 0, g_last = nullptr, written_copies_forget();
    g_flat = plan_fast(kPlanFlat);
}

void dedup_invalidate(const uint8_t* p, uint64_t size) {
    written_copies_changed(p, size);
    if (g_flat) {
        g_flat_copies.erase_over(p, size, [](const uint8_t* at, Entry& entry) {
            if (Front& f = front_of(at); f.p == at) f.generation = 0;
            entry_changes(at, entry);
            g_last = nullptr;
        });
        return;
    }
    // Entries starting before p may still reach into it: look back over the few that can. The first one at least the
    // largest size away ends the walk (the ones before it are further still); it used to go on for 64 MB, over
    // most of the submit's entries for each inline uniform update.
    auto it = g_copies.lower_bound(p + size);
    while (it != g_copies.begin()) {
        --it;
        if (it->first + it->second.size <= p) {
            const uint64_t back = uint64_t(p - it->first);
            if (back >= g_largest || back > (64ull << 20)) break;  // nothing larger than 64 MB is copied
            continue;
        }
        if (Front& f = front_of(it->first); f.p == it->first) f.generation = 0;
        entry_changes(it->first, it->second);
        g_last = nullptr;
        it = g_copies.erase(it);
    }
}

// c[0], the NVN driver's constants, as far as shaders read them (docs/nvn/TRANSLATOR.md): buffer descriptors
// {u64 GPU address; u32 size} of what is bound, which compute shaders search to find the buffer an address falls in
// (they wrote garbage with a zero table), and the maximum point size.
std::array<uint8_t, 0x1000> driver_constants(const State& state, ShaderStage stage, int st) {
    std::array<uint8_t, 0x1000> c0{};
    auto put = [&](uint32_t at, const Range& r) {
        if (at + 12 > c0.size()) return;
        std::memcpy(c0.data() + at, &r.address, 8);
        uint32_t size = uint32_t(std::min<uint64_t>(r.size, 0xFFFFFFFFu));
        std::memcpy(c0.data() + at + 8, &size, 4);
    };
    if (stage == ShaderStage::Compute) {
        for (int n = 0; n < 16; n++) put(0x210 + 0x10 * n, state.uniforms[st][n]);
        for (int n = 0; n < 16; n++) put(0x310 + 0x10 * n, state.storage[st][n]);
    } else {
        int hw = stage == ShaderStage::Fragment ? 4 : 0;  // Maxwell stage numbers: vertex 0, fragment 4
        for (int n = 0; n < 16; n++) put(0x110 + 0x100 * hw + 0x10 * n, state.storage[st][n]);
        float max_point = 64.0f;
        std::memcpy(c0.data() + 0x610, &max_point, 4);
    }
    return c0;
}

void dedup_log() {
    if (g_copied + g_saved)
        log("nvn: uploads copied %.1f MB, reused %.1f MB", double(g_copied) / 1e6, double(g_saved) / 1e6);
    g_copied = g_saved = 0;
}

}  // namespace nx::nvn::replay
