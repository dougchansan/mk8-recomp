// SPDX-License-Identifier: GPL-3.0-or-later
// The bytes a replayed draw or dispatch reads, through the real nvn_dedup.cpp and nvn_written.cpp, against a plain model
// of guest memory: random submits of draws, dispatches that write ranges, inline updates and upload memory wraps. The
// GPU is played by the host: a recorded copy runs at once, a dispatch's writes land in the copies it bound.
// Links with those two objects only. Run it with the caches on (default) and off (NX_COMPOSE_CACHE=0, NX_RANGE_CACHE=0).
#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "nvn/nvn_draw_state.h"
#include "nvn/nvn_vk.h"

namespace {
constexpr uint64_t kRing = 256ull << 20, kGuest = 96 * 1024, kGpu = 0x500000000ull, kGpu2 = 0x600000000ull;
// Guest memory has a 64 KB boundary (nvn_dedup.cpp lists copies by such regions) at kBoundary, amid the places read.
constexpr uint64_t kRegion = 65536, kBoundary = 0x5000;
template <typename T>
struct Straddling {
    using value_type = T;
    T* allocate(size_t n) {
        return reinterpret_cast<T*>(static_cast<uint8_t*>(::operator new(n * sizeof(T) + kRegion, std::align_val_t{kRegion})) +
                                    kRegion - kBoundary);
    }
    void deallocate(T* p, size_t) {
        ::operator delete(reinterpret_cast<uint8_t*>(p) - (kRegion - kBoundary), std::align_val_t{kRegion});
    }
    bool operator==(const Straddling&) const { return true; }
};
using Guest = std::vector<uint8_t, Straddling<uint8_t>>;
std::vector<uint8_t> ring(kRing);
Guest guest(kGuest), model(kGuest);
uint64_t shift = 0;  // what the second GPU range is mapped to
uint64_t head = 0, wraps = 0, copies = 0, breaks = 0;
const auto kBuffer = reinterpret_cast<VkBuffer>(uintptr_t(0x1234));
void test_copy(VkCommandBuffer, VkBuffer, VkBuffer, uint32_t n, const VkBufferCopy* c) {
    for (uint32_t k = 0; k < n; k++) std::memmove(&ring[c[k].dstOffset], &ring[c[k].srcOffset], c[k].size);
    copies++;
}
void test_barrier(VkCommandBuffer, VkPipelineStageFlags, VkPipelineStageFlags, VkDependencyFlags, uint32_t, const VkMemoryBarrier*,
             uint32_t, const VkBufferMemoryBarrier*, uint32_t, const VkImageMemoryBarrier*) {}
void test_properties(VkPhysicalDevice, VkPhysicalDeviceProperties* p) {
    p->limits.minStorageBufferOffsetAlignment = 16, p->limits.minUniformBufferOffsetAlignment = 256;
}
}  // namespace

namespace nx::vk {
PFN_vkCmdCopyBuffer p_vkCmdCopyBuffer = test_copy;
PFN_vkCmdPipelineBarrier p_vkCmdPipelineBarrier = test_barrier;
PFN_vkCmdDispatchIndirect p_vkCmdDispatchIndirect = nullptr;
PFN_vkGetPhysicalDeviceProperties p_vkGetPhysicalDeviceProperties = test_properties;
}  // namespace nx::vk
namespace nx {
void log(const char*, ...) {}
uint64_t display_period_ns() { return 16'666'667; }
namespace plat {  // nvn_tween.cpp
uint64_t monotonic_ns() { return 0; }
void sleep_ns(int64_t) {}
}  // namespace plat
}  // namespace nx
namespace nx::nvn {
Upload upload_alloc(uint64_t size, uint64_t align) {
    uint64_t at = (head + align - 1) & ~(align - 1);
    if (at + size > kRing) throw std::runtime_error("test ring too small");
    head = at + size;
    std::memset(&ring[at], 0xCD, size);
    return {kBuffer, at, &ring[at]};
}
Upload upload(const void* p, uint64_t size, uint64_t align) {
    Upload u = upload_alloc(size, align);
    std::memcpy(u.ptr, p, size);
    return u;
}
VkPhysicalDevice vk_physical() { return nullptr; }
bool pipelined() { return true; }
void native_counter_settle(VkCommandBuffer) {}  // no report waits here
uint64_t gpu_replay_ns() { return 0; }
VkFormat vk_vertex_format(uint32_t) { return VK_FORMAT_UNDEFINED; }
VkIndexType vk_index_type(uint32_t t) { return t == 2 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16; }
uint32_t index_size(uint32_t t) { return t == 2 ? 4 : 2; }
uint32_t vk_block_bytes(VkFormat) { return 4; }
void draw_end_rendering(VkCommandBuffer, int) { breaks++; }
std::atomic<uint64_t> test_pools{1};
uint64_t pools_generation() { return test_pools.load(); }
namespace parallel {  // the serial replay
bool defer_copy(uint8_t*, const uint8_t*, uint64_t, uint64_t) { return false; }
void before_guest_write(const uint8_t*, uint64_t, bool) {}
}  // namespace parallel
namespace replay {
const uint8_t* guest_bytes(uint64_t gpu) {
    if (gpu - kGpu2 < kGuest / 2) return &guest[(gpu - kGpu2 + shift) % (kGuest / 2)];
    return gpu - kGpu < guest.size() ? &guest[gpu - kGpu] : nullptr;
}
}  // namespace replay
}  // namespace nx::nvn

using namespace nx::nvn;
using namespace nx::nvn::replay;

namespace {
struct Read {
    uint64_t at, size;
    Upload u;
};
std::mt19937_64 rng(0);
uint64_t pick(uint64_t n) { return rng() % n; }
// A few places and sizes, so reads repeat and overlap.
uint64_t place() { return pick(24) * 0x700 / 256 * 256; }
uint64_t extent() {
    static const uint64_t sizes[] = {16, 64, 256, 0x300, 0x1000, 0x2400};
    return sizes[pick(6)];
}
void check(const Read& r, const char* what) {
    if (std::memcmp(r.u.ptr, &model[r.at], r.size) != 0 || r.u.ptr != &ring[r.u.offset])
        throw std::runtime_error(std::string(what) + ": stale bytes at " + std::to_string(r.at) + " size " + std::to_string(r.size));
}
Read read_range(uint64_t at, uint64_t size) {
    const uint64_t padded = std::max<uint64_t>((size + 15) & ~15ull, 16);
    if (pick(2)) return {at, size, read_upload(nullptr, &guest[at], size, padded, 256)};
    // By GPU address; sometimes through the second one, which maps elsewhere once it is remapped.
    if (pick(4)) return {at, size, range_upload(nullptr, kGpu + at, size, padded, 256)};
    const uint64_t to = (at + shift) % (kGuest / 2);
    return {to, size, range_upload(nullptr, kGpu2 + at, size, padded, 256)};
}

void fresh_memory(uint64_t seed) {
    rng.seed(seed);
    head = 0;
    dedup_reset(), written_reset();
    for (auto& b : guest) b = uint8_t(rng());
    model = guest;
}
void update(uint64_t at, uint64_t size) {  // inline
    for (uint64_t k = 0; k < size; k++) guest[at + k] = model[at + k] = uint8_t(guest[at + k] + 1 + pick(200));
    dedup_invalidate(&guest[at], size);
}
Read read_at(uint64_t at, uint64_t size) { return {at, size, read_upload(nullptr, &guest[at], size, (size + 15) & ~15ull, 16)}; }

// More addresses in a submit than the table of copies begins with room for, some written between, all read again.
void many_addresses() {
    constexpr uint64_t step = 48, count = kGuest / step - 2;
    static_assert(count > 1000);
    for (uint64_t seed = 1; seed <= 20; seed++) {
        fresh_memory(seed);
        std::vector<uint64_t> order(count);
        for (uint64_t k = 0; k < count; k++) order[k] = k * step;
        std::shuffle(order.begin(), order.end(), rng);
        // Nothing is written yet: no copy is made twice, so none was lost as the table grew.
        for (uint64_t at : order) check(read_at(at, 16 + 16 * (at / step % 6)), "many addresses");
        const uint64_t used = head;
        for (uint64_t at : order) check(read_at(at, 16 + 16 * (at / step % 6)), "many addresses again");
        if (head != used) throw std::runtime_error("a copy kept in the submit was made again");
        for (int round = 0; round < 3; round++)
            for (uint64_t at : order) {
                if (pick(16) == 0) update(pick(kGuest / 4 - 32) * 4, 4 + 4 * pick(15));
                check(read_at(at, 16 + 16 * (at / step % 6)), "many addresses, some written");
            }
    }
}

// An address read again with a larger size, reaching into the next region: writes there are writes to it too.
void larger_across_boundary() {
    for (const bool erased : {true, false}) {
        fresh_memory(7);
        const uint64_t at = kBoundary - 256;
        check(read_at(at, 64), "small");
        if (erased) update(at + 16, 16);
        check(read_at(at, 4096), "larger");
        update(kBoundary + 512, 16);
        check(read_at(at, 4096), "larger, written past the boundary");
        update(at + 4, 4);
        check(read_at(at, 4096), "larger, written before the boundary");
        update(kBoundary + 2048, 64);
        check(read_at(at, 4096), "larger, written past the boundary again");
    }
}

// "bench": a frame's worth of repeated reads by GPU address, 5000 draws of 10 (six of 48 shared blocks, four of 4000
// own ones, each read by three draws), with 24 written ranges in the submit. Resolving an address is one subtraction
// here; the real one looks through the pools and, for a virtual pool, takes a lock.
void bench() {
    std::vector<uint64_t> order;
    for (uint64_t draw = 0; draw < 5000; draw++) {
        for (int k = 0; k < 6; k++) order.push_back(pick(48) * 512);
        for (uint64_t k = 0; k < 4; k++) order.push_back((48 + (draw / 3 * 4 + k) % 4000) * 512);
    }
    guest.assign(8ull << 20, 1);
    double best = 1e9;
    for (int round = 0; round < 60; round++) {
        head = 0, dedup_reset(), written_reset();
        for (uint64_t k = 0; k < 24; k++) written_bind(nullptr, &guest[(6ull << 20) + k * 0x4000], 0x1000, 0x1000);
        for (uint64_t at : order) range_upload(nullptr, kGpu + at, 512, 4096, 256);  // the first copies
        uint64_t sum = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (uint64_t at : order) sum += range_upload(nullptr, kGpu + at, 512, 4096, 256).offset;
        const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
        if (sum) best = std::min(best, ns / double(order.size()));
    }
    std::printf("repeated read: %.1f ns, %zu reads per round, best of 60\n", best, order.size());
}
}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "bench") == 0) return bench(), 0;
    try {
        if (uintptr_t(&guest[kBoundary]) % kRegion) throw std::runtime_error("the boundary is elsewhere");
        many_addresses(), larger_across_boundary();
        uint64_t reads = 0, operations = 0;
        for (uint64_t seed = 1; seed <= 3000; seed++) {
            rng.seed(seed);
            head = 0;
            dedup_reset(), written_reset();
            for (auto& b : guest) b = uint8_t(rng());
            model = guest;
            bool written = false;
            const bool compute = seed % 4 != 0;
            for (int step = 0; step < 60; step++, operations++) {
                const uint64_t kind = pick(10);
                if (kind == 0) {  // an inline update (one into a written range is lost, as documented: not made here)
                    const uint64_t at = pick(kGuest - 64) & ~3ull, size = 4 + 4 * pick(15);
                    if (written_overlaps(&guest[at], size)) continue;
                    for (uint64_t k = 0; k < size; k++) guest[at + k] = model[at + k] = uint8_t(rng());
                    dedup_invalidate(&guest[at], size);
                } else if (kind == 1 && !written) {  // the upload memory wraps
                    std::memset(ring.data(), 0xEE, head);
                    head = 0, wraps++;
                    dedup_reset();
                } else if (kind == 3 && pick(3) == 0) {  // the second range is mapped to other memory
                    shift = pick(8) * 0x700 / 256 * 256, test_pools++;
                } else if (kind == 2 && compute) {  // a dispatch: its writable bindings first, or among its reads
                    written = true;
                    written_next_operation();
                    std::vector<Read> in, out;
                    const bool early = pick(2);
                    if (early) for (uint64_t n = pick(3); n--;) in.push_back(read_range(place(), extent()));
                    for (uint64_t n = 1 + pick(2); n--;) {
                        const uint64_t at = place(), size = extent();
                        out.push_back({at, size, written_bind(nullptr, &guest[at], size, size)});
                    }
                    for (Read& w : out) w.u = written_bind(nullptr, &guest[w.at], w.size, w.size);
                    for (uint64_t n = pick(4); n--;) in.push_back(read_range(place(), extent()));
                    for (const Read& r : in) check(r, "dispatch"), reads++;
                    for (const Read& w : out)
                        for (uint64_t k = 0; k < w.size; k += 1 + pick(40)) w.u.ptr[k] = model[w.at + k] = uint8_t(rng());
                    // Two bindings that meet are one copy, so each write shows in the other.
                } else {  // a draw
                    written_next_operation();
                    std::vector<Read> in;
                    for (uint64_t n = 1 + pick(6); n--;) in.push_back(read_range(place(), extent()));
                    for (const Read& r : in) check(r, "draw"), reads++;
                }
            }
            for (const WriteBack& w : written_take()) apply_write_back(w);
            if (guest != model) throw std::runtime_error("write-back differs from the model");
        }
        std::printf("replay reads: %llu operations, %llu reads equal to the model; %llu GPU copies, %llu pass breaks, %llu wraps\n",
                    (unsigned long long)operations, (unsigned long long)reads, (unsigned long long)copies,
                    (unsigned long long)breaks, (unsigned long long)wraps);
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAILED: %s\n", e.what());
        return 1;
    }
}
