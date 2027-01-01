// Compute results within a submit (docs/nvn/GLITCH-PLAN.md G5). A storage buffer a compute shader writes is a copy in
// the upload buffer, written back to guest memory once the submit completed. Each binding used to get a copy of its
// own: later draws and dispatches of the submit read the guest bytes from before the dispatch, two dispatches writing
// one buffer overwrote each other at write-back, and indirect dispatch arguments were read before the GPU wrote them.
// Here the submit keeps one copy per written guest range (the ranges are disjoint, keyed by host address). Writers and
// readers of a range bind that copy; ranges that meet are merged into a new copy on the GPU (vkCmdCopyBuffer, so in
// command order); each range is written back once. NX_COMPUTE_SEPARATE=1: the previous behaviour.
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "native_composed_copies.h"
#include "native_counters.h"
#include "nvn_draw_state.h"
#include "nvn_parallel.h"
#include "nvn_tween.h"

namespace nx::nvn::replay {

using namespace nx::vk;

namespace {

constexpr uint64_t kAlign = 256;          // the largest buffer offset alignment Vulkan allows (all descriptor kinds)
constexpr uint64_t kTail = 0x10000 + 16;  // zeros after a range: storage bindings are padded to 64 KB (nvn_draw.cpp)

struct Region {
    uint64_t size = 0;  // guest bytes from the key
    uint64_t cap = 0;   // bytes of the copy from up.offset (size, then zeros)
    Upload up;          // the copy of the key's first byte
    std::shared_ptr<std::vector<uint8_t>> before;  // the guest bytes copied in (what the GPU did not change)
    bool report = false;  // a counter report's record, met by no other range
};
using Regions = std::map<const uint8_t*, Region>;
using It = Regions::iterator;
Regions g_regions;
bool g_read = false;  // a copy was bound for reading since the last write_after_read
uint64_t g_report_binds = 0;  // written_report_bind calls, ever
uint64_t g_binds = 0;  // written_bind calls, ever (nvn_frames.cpp: did a dispatch write storage after the split)
uint64_t g_shared = 0, g_merged = 0, g_composed = 0, g_indirect = 0;  // for written_log
uint64_t g_recomposed = 0;  // reads that found their composed copy again

// Reads partly inside a written range, composed once and found again until their bytes change (the rule is in the
// header). A race composed ~380 times per frame, each one ending the render pass. NX_COMPOSE_CACHE=0: every time.
ComposedCopies<Upload> g_copies_composed;
bool compose_cache_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_COMPOSE_CACHE");
        return !(e && e[0] == '0');
    }();
    return on;
}

// The slots of native_counters.cpp's predicate buffer.
ConvertedConditions g_conditions{kConditionSlots};
bool g_outside = false;  // read_upload_outside
bool g_binding_report = false;

// Among `regions` is a counter report's record: reports not written yet are, before it is read or bound otherwise.
void settle_reports_in(VkCommandBuffer cb, const std::vector<It>& regions) {
    for (const It& it : regions)
        if (it->second.report) return native_counter_settle(cb);
}

// The regions overlapping [p, p + size), in address order.
std::vector<It> overlapping(const uint8_t* p, uint64_t size) {
    std::vector<It> v;
    It it = g_regions.upper_bound(p);
    if (it != g_regions.begin() && std::prev(it)->first + std::prev(it)->second.size > p) v.push_back(std::prev(it));
    for (; it != g_regions.end() && it->first < p + size; ++it) v.push_back(it);
    return v;
}

// `bytes` of upload memory whose byte `anchor` is kAlign aligned (so it can start a binding).
Upload alloc_anchored(uint64_t bytes, uint64_t anchor) {
    Upload u = upload_alloc(bytes + kAlign, kAlign);
    uint64_t shift = (kAlign - anchor % kAlign) % kAlign;
    u.offset += shift, u.ptr += shift;
    return u;
}

// The parts of `regions` inside [p, p + size) copied on the GPU into `to` (whose first byte is p's), then made
// visible to everything after. What the dispatches recorded so far wrote is there when the copy runs: dispatch()
// ends each one with a barrier to all later commands. Outside render passes.
void copy_regions(VkCommandBuffer cb, const std::vector<It>& regions, const uint8_t* p, uint64_t size, const Upload& to) {
    for (It it : regions) {
        const uint8_t* lo = std::max(it->first, p);
        const uint8_t* hi = std::min(it->first + it->second.size, p + size);
        if (lo >= hi) continue;
        VkBufferCopy c{it->second.up.offset + uint64_t(lo - it->first), to.offset + uint64_t(lo - p), uint64_t(hi - lo)};
        p_vkCmdCopyBuffer(cb, it->second.up.buffer, to.buffer, 1, &c);
    }
    VkMemoryBarrier mb{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    mb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr,
                           0, nullptr);
}

// A dispatch about to write a copy that earlier commands of the submit read (draws binding it as vertices, uniforms,
// storage): they finish first. Earlier writes are already ordered by dispatch()'s barrier.
void write_after_read(VkCommandBuffer cb) {
    if (!g_read) return;
    g_read = false;
    p_vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0,
                           nullptr, 0, nullptr);
}

// The device's buffer descriptor offset alignment (kAlign at most, by the Vulkan spec).
uint64_t bind_align() {
    static const uint64_t a = [] {
        VkPhysicalDeviceProperties props{};
        p_vkGetPhysicalDeviceProperties(vk_physical(), &props);
        return std::max<uint64_t>({props.limits.minStorageBufferOffsetAlignment,
                                   props.limits.minUniformBufferOffsetAlignment, 16});
    }();
    return a;
}

Upload at(const It& it, uint64_t off) { return {it->second.up.buffer, it->second.up.offset + off, it->second.up.ptr + off}; }

// [p, p + size) as a sub-range of one region, bindable at `align` (at most the device's descriptor alignment; the
// callers ask 256 for descriptors) with `padded` bytes behind it: else end(). A copy is anchored at its first writer,
// so two pointers aligned in guest memory are aligned in the copy.
It containing(const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align, const std::vector<It>& regions) {
    if (regions.size() != 1) return g_regions.end();
    It it = regions[0];
    uint64_t off = uint64_t(p - it->first);
    if (p < it->first || off + size > it->second.size || off + padded > it->second.cap) return g_regions.end();
    if ((it->second.up.offset + off) % std::clamp<uint64_t>(align, 1, bind_align())) return g_regions.end();
    return it;
}

}  // namespace

bool written_separate() {
    static const bool on = std::getenv("NX_COMPUTE_SEPARATE") != nullptr;
    return on;
}

uint64_t written_bind_count() { return g_binds; }
uint64_t written_report_bind_count() { return g_report_binds; }
void written_count_bind() { g_binds++; }

ConvertedConditions& conditions() { return g_conditions; }

void written_next_operation() { g_copies_composed.begin_operation(), g_conditions.begin_operation(); }
void written_may_write(const uint8_t* p, uint64_t size) { g_copies_composed.writes(p, size), g_conditions.writes(p, size); }
void written_copies_changed(const uint8_t* p, uint64_t size) { g_copies_composed.changed(p, size), g_conditions.changed(p, size); }
void written_copies_forget() { g_copies_composed.clear(); }

Upload written_bind(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded) {
    g_binds++;
    written_may_write(p, size);
    std::vector<It> old = overlapping(p, size);
    settle_reports_in(cb, old);
    if (It it = containing(p, size, padded, bind_align(), old); it != g_regions.end()) {
        write_after_read(cb);
        g_shared++;
        return at(it, uint64_t(p - it->first));
    }
    // A new range, or one meeting others (or misaligned in its copy): one copy covering all of them, anchored at p.
    const uint8_t* lo = p;
    const uint8_t* hi = p + size;
    for (It it : old) lo = std::min(lo, it->first), hi = std::max(hi, it->first + it->second.size);
    uint64_t n = uint64_t(hi - lo), off = uint64_t(p - lo);
    Region r;
    r.size = n;
    // Native counter records request exactly16 bytes. Reserve only their
    // requested extent; a later larger reader composes its padded copy through
    // written_read, preserving the GPU result and zero tail. Storage callers
    // requesting64KB padding retain the existing allocation policy.
    static const bool compact = [] {const char* e=std::getenv("NX_COMPACT_COUNTER_WRITES");return !e||e[0]!='0';}();
    const uint64_t tail = compact && size==16 && padded==16 ? 0 : kTail;
    r.cap = std::max(n + tail, off + padded);
    r.up = alloc_anchored(r.cap, off);
    std::memcpy(r.up.ptr, lo, n);
    std::memset(r.up.ptr + n, 0, r.cap - n);
    r.before = std::make_shared<std::vector<uint8_t>>(r.up.ptr, r.up.ptr + n);
    // A record that only the first run writes stays for the runs after it.
    if (tween::g_active && !(g_binding_report && tween::g_reports_once)) tween::note_written(r.up.ptr, old.empty() ? r.before : std::make_shared<std::vector<uint8_t>>(*r.before));
    for (It it : old)  // their parts: as they were before their own GPU writes
        if (it->second.before)
            std::memcpy(r.before->data() + (it->first - lo), it->second.before->data(), it->second.before->size());
    if (!old.empty()) {
        copy_regions(cb, old, lo, n, r.up);  // dispatch(): no render pass is open
        for (It it : old) g_regions.erase(it);
        g_merged++;
    }
    dedup_invalidate(lo, n);  // copies of these bytes made earlier in the submit are not what later work reads
    It it = g_regions.emplace(lo, r).first;
    return at(it, off);
}

bool written_read(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align, Upload& out) {
    if (!p || !size || g_regions.empty() || written_separate()) return false;
    std::vector<It> regions = overlapping(p, size);
    if (regions.empty()) return false;
    settle_reports_in(cb, regions);
    if (It it = containing(p, size, padded, align, regions); it != g_regions.end()) {
        g_shared++, g_read = true;
        out = at(it, uint64_t(p - it->first));
        return true;
    }
    if (compose_cache_on())
        if (const Upload* kept = g_copies_composed.find(p, size, padded, align)) {
            out = *kept;
            g_recomposed++;
            return true;
        }
    // Partly written, or not bindable in place: a copy of its own, the written parts copied in on the GPU. This is
    // what the range holds at this point of the submit (later dispatches do not change it).
    if (!g_outside) draw_end_rendering(cb, 2);
    out = upload_alloc(std::max(padded, size), std::max<uint64_t>(align, 16));
    std::memcpy(out.ptr, p, size);
    if (padded > size) std::memset(out.ptr + size, 0, padded - size);
    copy_regions(cb, regions, p, size, out);
    g_composed++;
    if (compose_cache_on()) g_copies_composed.store(p, size, padded, align, out);
    return true;
}

Upload read_upload(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    Upload u;
    dedup_forget_last();
    if (written_read(cb, p, size, padded, align, u)) return u;
    return dedup_upload(p, size, padded, align);
}

Upload read_upload_outside(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded, uint64_t align) {
    // Never the submit's earlier copy (dedup_upload): getting upload memory may wait for a submit in flight, whose
    // deferred reports then reach these bytes. They are read after that.
    Upload u;
    g_outside = true;
    const bool written = written_read(cb, p, size, padded, align, u);
    g_outside = false;
    if (written) return u;
    u = upload_alloc(std::max(padded, size), align);
    if (p && size) std::memcpy(u.ptr, p, size);
    const uint64_t filled = p ? size : 0;
    if (padded > filled) std::memset(u.ptr + filled, 0, padded - filled);
    return u;
}

Upload range_upload(VkCommandBuffer cb, uint64_t gpu, uint64_t size, uint64_t padded, uint64_t align) {
    Upload u;
    if (range_find(gpu, size, padded, align, u)) return u;
    const uint64_t pools = pools_generation();
    const uint8_t* p = gpu ? guest_bytes(gpu) : nullptr;
    u = read_upload(cb, p, p ? size : 0, padded, align);
    range_keep(gpu, size, padded, p, pools);
    return u;
}

bool written_overlaps(const uint8_t* p, uint64_t size) {
    return p && size && !g_regions.empty() && !overlapping(p, size).empty();
}

bool written_indirect(VkCommandBuffer cb, const uint8_t* p) {
    Upload u;
    if (!written_read(cb, p, 12, 16, 4, u)) return false;
    p_vkCmdDispatchIndirect(cb, u.buffer, u.offset);  // {x, y, z} as the earlier dispatches left them
    g_indirect++;
    return true;
}

bool draw_inputs(VkCommandBuffer cb, const State& state, const ShaderInfo* vs, bool indexed, const Cmd& c, DrawInputs& in) {
    // Vertex buffers: the bound ranges of the streams the vertex shader reads (the pipeline declares no others).
    for (const ShaderIo& io : vs->refl.inputs)
        if (io.location < state.attribs.size() && state.attribs[io.location].stream < 15)
            in.used |= 1u << state.attribs[io.location].stream;
    for (uint32_t s = 0; s < 15; s++) {
        if (!(in.used >> s & 1)) continue;
        const Range& r = state.vertex_buffers[s];
        const uint64_t bound = std::min<uint64_t>(r.size, 64ull << 20);
        if (range_find(r.address, bound, std::max<uint64_t>((bound + 15) & ~15ull, 16), 16, in.vertex[s])) continue;
        const uint64_t pools = pools_generation();
        const uint8_t* p = r.address ? guest_bytes(r.address) : nullptr;
        uint64_t size = p ? bound : 0;
        const uint64_t padded = std::max<uint64_t>((size + 15) & ~15ull, 16);
        in.vertex[s] = read_upload(cb, p, size, padded, 16);
        range_keep(r.address, size, padded, p, pools);
    }
    if (!indexed) return true;
    uint32_t count = uint32_t(c.i[0]);
    const uint8_t* p = guest_bytes(c.a[0]);
    if (!p) return false;
    in.index_type = vk_index_type(c.mask);
    if (in.index_type == VK_INDEX_TYPE_UINT8_EXT) {
        // 8-bit indices: Metal has none, and MoltenVK converts them on the GPU at every draw (that was most of the
        // frame's GPU time), so they are widened here, from guest memory (a dispatch writing them is only logged).
        static int logs = 0;
        if (written_overlaps(p, count) && logs++ < 16) log("nvn: 8-bit indices written by a dispatch: stale");
        in.index = upload_alloc(uint64_t(count) * 2, 16);
        auto* d = reinterpret_cast<uint16_t*>(in.index.ptr);
        for (uint32_t k = 0; k < count; k++) d[k] = p[k];
        in.index_type = VK_INDEX_TYPE_UINT16;
        return true;
    }
    uint64_t bytes = uint64_t(count) * index_size(c.mask);
    if (!written_read(cb, p, bytes, bytes, index_size(c.mask), in.index)) in.index = upload(p, bytes, 16);
    return true;
}

void check_vertex_ranges(const State& state, const ShaderInfo* vs, const ShaderInfo* fs, bool indexed, const Cmd& c,
                         const DrawInputs& in) {
    static const bool on = std::getenv("NX_CHECK_VERTS") != nullptr;
    static uint64_t found = 0;
    if (!on || !vs) return;
    // The vertices and instances the draw fetches.
    uint64_t lo = 0, hi = 0;  // vertex indices [lo, hi]
    uint32_t count = uint32_t(indexed ? c.i[0] : c.i[1]);
    if (!count) return;
    if (indexed) {
        const uint8_t* p = guest_bytes(c.a[0]);
        if (!p) return;
        uint32_t isz = index_size(c.mask), restart = isz == 1 ? 0xFF : isz == 2 ? 0xFFFF : 0xFFFFFFFFu;
        uint32_t mn = UINT32_MAX, mx = 0;
        for (uint32_t k = 0; k < count; k++) {
            uint32_t v = isz == 1 ? p[k] : isz == 2 ? reinterpret_cast<const uint16_t*>(p)[k] : reinterpret_cast<const uint32_t*>(p)[k];
            if (v == restart) continue;
            mn = std::min(mn, v), mx = std::max(mx, v);
        }
        if (mn == UINT32_MAX) return;
        lo = uint64_t(int64_t(mn) + c.i[1]), hi = uint64_t(int64_t(mx) + c.i[1]);
    } else {
        lo = uint32_t(c.i[0]), hi = uint64_t(uint32_t(c.i[0])) + count - 1;
    }
    uint64_t inst_hi = uint64_t(uint32_t(c.i[2])) + uint32_t(std::max(1, c.i[3])) - 1;
    for (const ShaderIo& io : vs->refl.inputs) {
        if (io.location >= state.attribs.size()) continue;
        const VertexAttrib& va = state.attribs[io.location];
        if (va.stream >= 15 || va.stream >= state.streams.size() || !(in.used >> va.stream & 1)) continue;
        const VertexStream& st = state.streams[va.stream];
        const Range& r = state.vertex_buffers[va.stream];
        uint64_t last = st.divisor ? inst_hi / st.divisor : hi;
        uint64_t end = last * st.stride + va.offset + vk_block_bytes(vk_vertex_format(va.format));
        uint64_t copied = r.address && guest_bytes(r.address) ? std::min<uint64_t>(r.size, 64ull << 20) : 0;
        if (end <= copied) continue;
        found++;
        static std::map<std::string, uint64_t> seen;
        std::string key = vs->hash + (fs ? fs->hash : std::string("-")) + char('a' + va.stream);
        uint64_t n = ++seen[key];
        if (n <= 3 || (n & (n - 1)) == 0)
            log("nvn: vertex fetch past the bound range (%llu so far; #%llu of vs %s fs %s): stream %u loc %u fmt %#x off %u "
                "stride %u div %u, vertices %llu..%llu instances ..%llu, needs %llu bytes, bound %llu at %llx (copied %llu)",
                (unsigned long long)found, (unsigned long long)n, vs->hash.c_str(), fs ? fs->hash.c_str() : "-", va.stream,
                io.location, va.format, va.offset, st.stride, st.divisor, (unsigned long long)lo, (unsigned long long)hi,
                (unsigned long long)inst_hi, (unsigned long long)end, (unsigned long long)r.size,
                (unsigned long long)r.address, (unsigned long long)copied);
        break;
    }
}

void written_cpu_write(const uint8_t* p, uint64_t size) {
    // UpdateUniformBuffer / ReportCounter into a range a dispatch of this submit writes: the copy misses the bytes
    // (they reach guest memory at replay time) and the write-back replaces them. Not handled: logged.
    static int logs = 0;
    if (written_overlaps(p, size) && logs++ < 16)
        log("nvn: guest write into a compute-written range (%llu bytes): lost at write-back", (unsigned long long)size);
}

std::vector<WriteBack> written_take() {
    std::vector<WriteBack> v;
    v.reserve(g_regions.size());
    for (auto& [p, r] : g_regions) v.push_back({r.up.ptr, const_cast<uint8_t*>(p), r.size, r.before, r.report});
    g_regions.clear();
    written_copies_forget();
    return v;
}

// A counter report's record: a written range that is a report's alone stays marked (a range met by another is not).
Upload written_report_bind(VkCommandBuffer cb, const uint8_t* p, uint64_t size, uint64_t padded) {
    const bool alone = overlapping(p, size).empty();
    g_binding_report = alone;
    Upload u = written_bind(cb, p, size, padded);
    g_binding_report = false;
    if (It it = g_regions.find(p); alone && it != g_regions.end() && it->second.size == size) it->second.report = true, g_report_binds++;
    return u;
}

Upload written_report_bind_later(VkCommandBuffer cb, const uint8_t* p) {
    const std::vector<It> old = overlapping(p, 16);
    if (old.empty()) return written_report_bind(cb, p, 16, 16);  // a new range: records nothing
    if (old.size() != 1 || old[0]->first != p || old[0]->second.size != 16 || !old[0]->second.report) return {};
    // The record of an earlier report. Its earlier readers finish before settle_reports() writes it.
    g_binds++, g_report_binds++, g_shared++;
    written_may_write(p, 16);
    return at(old[0], 0);
}

void written_reset() { g_regions.clear(), g_read = false, written_copies_forget(), g_conditions.clear(), written_next_operation(); }

void written_log() {
    if (g_shared + g_merged + g_composed + g_indirect + g_recomposed)
        log("nvn: compute ranges: %llu bindings of written copies, %llu merged, %llu reads composed on the GPU, %llu indirect, "
            "%llu composed copies found again",
            (unsigned long long)g_shared, (unsigned long long)g_merged, (unsigned long long)g_composed,
            (unsigned long long)g_indirect, (unsigned long long)g_recomposed);
    g_shared = g_merged = g_composed = g_indirect = g_recomposed = 0;
}

}  // namespace nx::nvn::replay

namespace nx::nvn {

// A bound storage range is often larger than what the shader writes, and the game's recording thread writes the
// rest of those buffers while the submit is replayed. Copying the whole range back put stale bytes over them: meshes
// exploded into beams and a band of stretched triangles at the horizon, for the rest of the run (DEBUG.md #56). Only
// the words the GPU changed go back. NX_WRITE_BACK_WHOLE=1: the old whole-range copy.
void apply_write_back(const WriteBack& w) {
    replay::written_copies_changed(w.to, w.size);  // composed copies and converted conditions
    parallel::before_guest_write(w.to, w.size, false);
    static const bool whole = std::getenv("NX_WRITE_BACK_WHOLE") != nullptr;
    // A report's record goes back whole: the GPU writes all of it, and with reports in flight "unchanged since the copy
    // was made" can mean an older report reached the guest in between, which this one has to replace.
    // NX_COUNTER_VALUES=1: the records as the game gets them, to compare ways of counting.
    static const bool values = std::getenv("NX_COUNTER_VALUES") != nullptr;
    if (values && w.report && w.size == 16) {
        uint64_t v[2];
        std::memcpy(v, w.from, 16);
        log("counter record %llx: %llu at %llu", (unsigned long long)uintptr_t(w.to), (unsigned long long)v[0], (unsigned long long)v[1]);
    }
    if (whole || w.report || !w.before || w.before->size() < w.size) {
        std::memcpy(w.to, w.from, w.size);
        return;
    }
    const uint8_t* was = w.before->data();
    // The ring is not cached, and with NX_RING_DEVICE it lies across the bus: read once, in one piece.
    static thread_local std::vector<uint8_t> read;
    read.assign(w.from, w.from + w.size);
    const uint8_t* from = read.data();
    uint64_t k = 0;
    for (; k + 8 <= w.size; k += 8) {
        if (std::memcmp(from + k, was + k, 8) == 0) continue;
        for (uint64_t b = k; b < k + 8; b += 4)
            if (std::memcmp(from + b, was + b, 4) != 0) std::memcpy(w.to + b, from + b, 4);
    }
    for (; k < w.size; k++)
        if (from[k] != was[k]) w.to[k] = from[k];
}

}  // namespace nx::nvn
