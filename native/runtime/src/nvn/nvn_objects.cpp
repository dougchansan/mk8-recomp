#include "native_measurement.h"
#include "native_perf.h"
// NVN objects, CPU side (docs/NVN.md, N3): memory pools and GPU addresses, buffers, textures, samplers, texture and
// sampler pools. Signatures come from the game's call sites (nvn_trace.txt); builder state is read back
// through the SDK driver's getters (nvn.h). The Vulkan side hangs off these objects.
#include <algorithm>
#include <array>
#include <tuple>
#include <atomic>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <deque>
#include <set>

#include "nvn.h"
#include "native_texture_registration.h"
#include "sdk53_texture_builder.h"
#include "sdk53_packaged_texture.h"
#include "sdk53_texture_descriptor.h"
#include "sdk53_texture_wire.h"
#include "native_guest_span.h"
#include "native_pool_lineage.h"
#include "native_volume_profile.h"
#include "nvn_ultrawide.h"
#include "platform.h"

namespace nx { void backtrace(CPU& c); }
// See nvn_sets.cpp: with a patch module, a getter on a texture copy no native texture backs reads 0.
static bool null_missing_textures() { static const bool on = []{const char* e=std::getenv("NX_NULL_MISSING_TEXTURES");
#if NX_PATCH_MODULE
    return !e||e[0]!='0';
#else
    return e&&e[0]=='1';
#endif
}(); return on; }

namespace nx::nvn {
// Requires objects_lock held by the caller.
bool native_device_alive_locked(uint64_t);
bool native_device_alive(uint64_t);

std::recursive_mutex& gpu_lock();  // nvn_vk.cpp

// ---- GPU virtual addresses --------------------------------------------------------------------------------------

namespace {

std::mutex g_gpu_lock;
std::map<uint64_t, MemoryPool*> g_pools_by_gpu;  // gpu start -> pool
std::atomic<uint64_t> g_pools_generation{1};     // bumped with every change of the map, under g_gpu_lock
constexpr uint64_t kPoolLineageLimit = 8192;
std::atomic<uint64_t> g_pool_lineage_events{0};
const diagnostic::PoolLineageOptions& pool_lineage_options() {
    static const auto value = [] {
        const auto* flag = std::getenv("NX_POOL_LINEAGE");
        if (!flag || std::strcmp(flag, "1")) return diagnostic::PoolLineageOptions{};
        return diagnostic::pool_lineage_options(flag, std::getenv("NX_POOL_LINEAGE_FIRST_FRAME"),
                                                std::getenv("NX_POOL_LINEAGE_LAST_FRAME"),
                                                std::getenv("NX_POOL_LINEAGE_REGISTERS"));
    }();
    return value;
}
uint64_t pool_lineage_event(bool io, uint64_t& frame) {
    const auto& options = pool_lineage_options();
    if (!options.on || (io && !options.io_window)) return 0;
    frame = g_frame.load(std::memory_order_relaxed);
    if (io && !options.includes_io(frame)) return 0;
    const auto sequence = diagnostic::pool_lineage_reserve(g_pool_lineage_events, kPoolLineageLimit);
    if (sequence == kPoolLineageLimit + 1) log("pool-lineage: v=1 truncated limit=%llu", (unsigned long long)kPoolLineageLimit);
    return sequence <= kPoolLineageLimit ? sequence : 0;
}
struct RegisteredViewDebug {
    uint64_t source=0,snapshot=0,view=0,memory=0,storage=0;
    uint32_t target=0,width=0,height=0,depth=0,format=0,view_target=0;
    bool target_set=false;
};
std::map<std::pair<uint64_t,uint32_t>,RegisteredViewDebug> g_view_debug; // objects_lock
uint64_t g_gpu_next = 0x100000000ull;  // NVN GPU addresses are 40-bit; keep 0 and low values invalid

}  // namespace

// Textures by memory pool, to find the ones a flushed range covers.
std::map<uint64_t, std::set<uint64_t>>& pool_textures() {
    static std::map<uint64_t, std::set<uint64_t>> m;
    return m;
}

// texture -> the pools whose sets hold it: a finalize walked every pool's set with the registry locked alone,
// and the replay thread waited for it. Under objects_lock, like pool_textures().
std::unordered_map<uint64_t, std::vector<uint64_t>>& pools_of_texture() {
    static std::unordered_map<uint64_t, std::vector<uint64_t>> m;
    return m;
}

void pool_texture_add(uint64_t pool, uint64_t guest) {
    if (pool_textures()[pool].insert(guest).second) pools_of_texture()[guest].push_back(pool);
}

// Takes `guest` out of every pool's set; `heir` (when not 0) takes its place in each.
void pool_texture_drop(uint64_t guest, uint64_t heir = 0) {
    auto it = pools_of_texture().find(guest);
    if (it == pools_of_texture().end()) return;
    const std::vector<uint64_t> pools = std::move(it->second);
    pools_of_texture().erase(it);
    for (uint64_t pool : pools) {
        pool_textures()[pool].erase(guest);
        if (heir) pool_texture_add(pool, heir);
    }
}

uint64_t gpu_alloc(uint64_t size) {
    std::lock_guard lk(g_gpu_lock);
    uint64_t a = g_gpu_next;
    g_gpu_next = (a + size + 0x1FFFF) & ~0xFFFFull;  // 64 KiB aligned, a guard gap between pools
    return a;
}

void pool_register(MemoryPool* p) {
    std::lock_guard lk(g_gpu_lock);
    g_pools_by_gpu[p->gpu] = p, g_pools_generation.fetch_add(1);
}

void pool_unregister(MemoryPool* p) {
    std::lock_guard lk(g_gpu_lock);
    g_pools_by_gpu.erase(p->gpu), g_pools_generation.fetch_add(1);
}

// Asked for every buffer a replayed draw binds, mostly in the same few pools: each thread keeps the last ranges it
// found, good until a pool is registered or unregistered (a pool's address and size are final when it registers).
uint64_t pools_generation() { return g_pools_generation.load(std::memory_order_acquire); }
MemoryPool* pool_at_gpu(uint64_t gpu, uint64_t* offset) {
    thread_local struct { uint64_t generation, start, size; MemoryPool* pool; } hits[8] = {};
    thread_local uint32_t next = 0;
    uint64_t generation = g_pools_generation.load(std::memory_order_acquire);
    for (const auto& h : hits)
        if (h.generation == generation && gpu - h.start < h.size) {
            if (offset) *offset = gpu - h.start;
            return h.pool;
        }
    std::lock_guard lk(g_gpu_lock);
    auto it = g_pools_by_gpu.upper_bound(gpu);
    if (it == g_pools_by_gpu.begin()) return nullptr;
    --it;
    MemoryPool* p = it->second;
    if (gpu - p->gpu >= p->size) return nullptr;
    hits[next++ & 7] = {g_pools_generation.load(std::memory_order_relaxed), p->gpu, p->size, p};
    if (offset) *offset = gpu - p->gpu;
    return p;
}

ViewInfo read_view(CPU& c, uint64_t view) {
    perf::Scope perf_scope(perf::Region::SdkViewRead);
    ViewInfo v;
    if (!view) return v;
    uint64_t tmp = scratch(c, 16);
    // Each getter returns whether the view sets that property.
    if (driver(c, "nvnTextureViewGetLevels", {view, tmp, tmp + 4}) & 1)
        v.base_level = ld<uint32_t>(tmp), v.levels = ld<uint32_t>(tmp + 4);
    if (driver(c, "nvnTextureViewGetLayers", {view, tmp, tmp + 4}) & 1)
        v.min_layer = ld<uint32_t>(tmp), v.layers = ld<uint32_t>(tmp + 4);
    for (int k = 0; k < 4; k++) st<uint32_t>(tmp + 4 * k, 2u + k);
    if (driver(c, "nvnTextureViewGetSwizzle", {view, tmp, tmp + 4, tmp + 8, tmp + 12}) & 1)
        for (int k = 0; k < 4; k++) v.swizzle |= std::min<uint32_t>(ld<uint32_t>(tmp + 4 * k), 5) << (8 * k);
    if (driver(c, "nvnTextureViewGetFormat", {view, tmp}) & 1) v.format = ld<uint32_t>(tmp);
    return v;
}

uint64_t pool_host(const MemoryPool& pool, uint64_t offset) {
    if (pool.memory) return pool.memory + offset;
    // Shared: this only reads. Taken alone it emptied every thread's lookup caches (the lock's generation) and held up
    // the game's threads, for each buffer a draw binds in a virtual pool.
    std::shared_lock lk(objects_lock());
    auto it = pool.mappings.upper_bound(offset);
    if (it == pool.mappings.begin()) return 0;
    --it;
    if (offset - it->first >= it->second.size) return 0;
    const auto found = objects().find(it->second.physical);
    auto* phys = found == objects().end() ? nullptr : dynamic_cast<MemoryPool*>(found->second.get());
    return phys && phys->memory ? phys->memory + it->second.physical_offset + (offset - it->first) : 0;
}

namespace {

// ---- memory pools -----------------------------------------------------------------------------------------------

// NVNboolean nvnMemoryPoolInitialize(NVNmemoryPool*, const NVNmemoryPoolBuilder*)
void MemoryPoolInitialize(CPU& c) {
    measurement::Scope measured("pool-init");
    uint64_t guest = c.x[0], builder = c.x[1];
    auto& p = make<MemoryPool>(guest);
    p.memory = driver(c, "nvnMemoryPoolBuilderGetMemory", {builder});
    p.size = driver(c, "nvnMemoryPoolBuilderGetSize", {builder});
    p.flags = uint32_t(driver(c, "nvnMemoryPoolBuilderGetFlags", {builder}));
    p.gpu = gpu_alloc(p.size);
    pool_register(&p);
    if (g_trace)
        log("nvn: pool %llx: memory %llx size %llx flags %x gpu %llx", (unsigned long long)guest,
            (unsigned long long)p.memory, (unsigned long long)p.size, p.flags, (unsigned long long)p.gpu);
    uint64_t frame = 0;
    if (const auto sequence = pool_lineage_event(false, frame))
        log("pool-lineage: v=1 seq=%llu action=init pool=%llx gpu=%llx cpu=%llx bytes=%llx flags=%x frame=%llu host=%llu tid=%lld lr=%llx",
            (unsigned long long)sequence, (unsigned long long)guest, (unsigned long long)p.gpu,
            (unsigned long long)p.memory, (unsigned long long)p.size, p.flags, (unsigned long long)frame,
            (unsigned long long)plat::monotonic_ns(), (long long)plat::current_thread_id(), (unsigned long long)c.x[30]);
    c.x[0] = 1;
}

template<class T> void SetDebugLabel(CPU& c) {
    std::string label;
    if (c.x[1]) {
        for (uint64_t offset = 0;; ++offset) {
            if (offset >= 4096 || !native_guest_span(c.x[1] + offset, 1, 1))
                fatal("native debug label is unreadable or too long");
            const char ch = ld<char>(c.x[1] + offset);
            if (!ch) break;
            label += ch;
        }
    }
    std::lock_guard guard(objects_lock());
    auto it = objects().find(c.x[0]);
    auto* pool = it == objects().end() ? nullptr : dynamic_cast<T*>(it->second.get());
    if (!pool) fatal("debug label requires a matching live native object");
    pool->debug_label = std::move(label);
    log("nvn: native object %llx label=%s", static_cast<unsigned long long>(c.x[0]), pool->debug_label.c_str());
}

void MemoryPoolSetDebugLabel(CPU& c) { SetDebugLabel<MemoryPool>(c); }
void ObjectSetDebugLabel(CPU& c) { SetDebugLabel<Object>(c); }

void MemoryPoolFinalize(CPU& c) {
    wait_submits_so_far(kWaitInvalidate);  // a submit replayed on another thread may still read it
    worker_finish();                    // the replay thread may still read it
    gpu_wait(gpu_write_back_serial());  // NX_ASYNC_GPU: no compute result lands in freed memory
    if (auto* p = get<MemoryPool>(c.x[0])) {
        uint64_t frame = 0;
        if (const auto sequence = pool_lineage_event(false, frame))
            log("pool-lineage: v=1 seq=%llu action=retire pool=%llx gpu=%llx bytes=%llx frame=%llu host=%llu tid=%lld lr=%llx",
                (unsigned long long)sequence, (unsigned long long)c.x[0], (unsigned long long)p->gpu,
                (unsigned long long)p->size, (unsigned long long)frame,
                (unsigned long long)plat::monotonic_ns(), (long long)plat::current_thread_id(), (unsigned long long)c.x[30]);
        pool_unregister(p), command_memory_released(p->gpu, p->size);
    }
    destroy(c.x[0]);
}

void MemoryPoolMap(CPU& c) {  // void* (const NVNmemoryPool*)
    const uint64_t guest = c.x[0];
    auto* p = get<MemoryPool>(guest);
    c.x[0] = p ? p->memory : 0;
    uint64_t frame = 0;
    if (const auto sequence = pool_lineage_event(true, frame))
        log("pool-lineage: v=1 seq=%llu action=map-cpu pool=%llx cpu=%llx found=%u frame=%llu host=%llu tid=%lld lr=%llx",
            (unsigned long long)sequence, (unsigned long long)guest,
            (unsigned long long)c.x[0], unsigned(p != nullptr), (unsigned long long)frame,
            (unsigned long long)plat::monotonic_ns(), (long long)plat::current_thread_id(), (unsigned long long)c.x[30]);
}

void MemoryPoolGetBufferAddress(CPU& c) {  // NVNbufferAddress (const NVNmemoryPool*)
    auto* p = get<MemoryPool>(c.x[0]);
    c.x[0] = p ? p->gpu : 0;
}

void MemoryPoolGetSize(CPU& c) {
    auto* p = get<MemoryPool>(c.x[0]);
    c.x[0] = p ? p->size : 0;
}

void MemoryPoolGetFlags(CPU& c) {
    auto* p = get<MemoryPool>(c.x[0]);
    c.x[0] = p ? p->flags : 0;
}

// NVNboolean nvnMemoryPoolMapVirtual(NVNmemoryPool* virtualPool, int count, const NVNmappingRequest* requests):
// each request maps [virtualOffset, +size) of the virtual pool onto [physicalOffset, +size) of a physical pool.
// Request layout (0x28 bytes, logged once to check): {NVNmemoryPool* physicalPool; s64 physicalOffset;
// s64 virtualOffset; u64 size; NVNstorageClass storageClass}.
void MemoryPoolMapVirtual(CPU& c) {
    auto* v = get<MemoryPool>(c.x[0]);
    uint32_t n = uint32_t(c.x[1]);
    static int logged = 0;
    for (uint32_t k = 0; k < n; k++) {
        uint64_t r = c.x[2] + 0x28ull * k;
        uint64_t phys = ld<uint64_t>(r), poff = ld<uint64_t>(r + 8), voff = ld<uint64_t>(r + 16), size = ld<uint64_t>(r + 24);
        if (logged < 4) {
            logged++;
            log("nvn: map virtual %llx: phys pool %llx +%llx -> virtual +%llx size %llx (class %x)", (unsigned long long)c.x[0],
                (unsigned long long)phys, (unsigned long long)poff, (unsigned long long)voff, (unsigned long long)size,
                ld<uint32_t>(r + 32));
        }
        if (!v) continue;
        std::lock_guard lk(objects_lock());
        if (phys)
            v->mappings[voff] = {phys, poff, size};
        else
            v->mappings.erase(voff);  // unmap
        g_pools_generation.fetch_add(1);  // pools_generation()
        uint64_t frame = 0;
        if (const auto sequence = pool_lineage_event(false, frame))
            log("pool-lineage: v=1 seq=%llu action=map-virtual pool=%llx gpu=%llx physical=%llx physical-offset=%llx virtual-offset=%llx bytes=%llx frame=%llu host=%llu tid=%lld lr=%llx",
                (unsigned long long)sequence, (unsigned long long)c.x[0], (unsigned long long)v->gpu,
                (unsigned long long)phys, (unsigned long long)poff, (unsigned long long)voff, (unsigned long long)size,
                (unsigned long long)frame, (unsigned long long)plat::monotonic_ns(),
                (long long)plat::current_thread_id(), (unsigned long long)c.x[30]);
    }
    c.x[0] = 1;
}

// Guest memory is host memory, so buffers need nothing. Textures are copies on the GPU (untiled at first use): a
// flush over one means the CPU wrote it (a glyph cache rasterises text this way), so it is uploaded again.
// (NVNmemoryPool*, ptrdiff_t offset, size_t size)
void MemoryPoolFlushMappedRange(CPU& c) {
    uint64_t pool = c.x[0], off = c.x[1], size = c.x[2];
    uint64_t frame = 0;
    if (const auto sequence = pool_lineage_event(true, frame))
        log("pool-lineage: v=1 seq=%llu action=flush pool=%llx offset=%llx bytes=%llx frame=%llu host=%llu tid=%lld lr=%llx",
            (unsigned long long)sequence, (unsigned long long)pool, (unsigned long long)off, (unsigned long long)size,
            (unsigned long long)frame, (unsigned long long)plat::monotonic_ns(), (long long)plat::current_thread_id(), (unsigned long long)c.x[30]);
    std::lock_guard lk(objects_lock());
    auto it = pool_textures().find(pool);
    if (it == pool_textures().end()) return;
    for (uint64_t guest : it->second) {
        auto o = objects().find(guest);
        auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
        if (!t || t->offset >= off + size || t->offset + t->storage_size <= off) continue;
        if (t->image) {  // rendered images ignore it (nvn_pipeline.cpp)
            uint64_t base = std::max(off, t->offset), end = std::min(off + size, t->offset + t->storage_size);
            t->mark_dirty(base - t->offset, end - t->offset);
        }
    }
}
// The CPU is about to read what the GPU wrote: with NX_ASYNC_GPU, compute results still in flight are waited for.
void MemoryPoolInvalidateMappedRange(CPU&) {
    wait_submits_so_far(kWaitFinalize);  // a submit replayed on another thread: its results first (nvn_queue.cpp)
    worker_finish();  // compute results reach guest memory when their submit is replayed and done
    gpu_wait(gpu_write_back_serial());
}

// ---- buffers ----------------------------------------------------------------------------------------------------

struct Buffer : Object {
    uint64_t pool = 0;  // guest NVNmemoryPool*
    uint64_t offset = 0, size = 0;
    uint64_t memory = 0, gpu = 0;
};

void BufferSetDebugLabel(CPU& c) { SetDebugLabel<Buffer>(c); }

void BufferInitialize(CPU& c) {  // NVNboolean (NVNbuffer*, const NVNbufferBuilder*)
    uint64_t guest = c.x[0], builder = c.x[1];
    auto& b = make<Buffer>(guest);
    b.pool = driver(c, "nvnBufferBuilderGetMemoryPool", {builder});
    b.offset = driver(c, "nvnBufferBuilderGetMemoryOffset", {builder});
    b.size = driver(c, "nvnBufferBuilderGetSize", {builder});
    if (auto* p = get<MemoryPool>(b.pool)) {
        b.memory = pool_host(*p, b.offset);
        b.gpu = p->gpu + b.offset;
    }
    c.x[0] = 1;
}

void BufferFinalize(CPU& c) { destroy(c.x[0]); }

void BufferMap(CPU& c) {
    const auto guest = c.x[0];
    auto* b = get<Buffer>(guest);
    const auto memory = b ? b->memory : 0;
    uint64_t frame = 0;
    if (const auto sequence = pool_lineage_event(true, frame)) {
        const auto pool = b ? b->pool : 0, offset = b ? b->offset : 0;
        const auto bytes = b ? b->size : 0, gpu = b ? b->gpu : 0;
        // Observe the input registers before x0 becomes the original API result.
        // These are values only; do not follow caller pointers or lease objects.
        const auto registers = diagnostic::pool_lineage_registers(pool_lineage_options(), c.x);
        log("pool-lineage: v=1 seq=%llu action=map-buffer buffer=%llx pool=%llx offset=%llx bytes=%llx cpu=%llx gpu=%llx found=%u frame=%llu host=%llu tid=%lld lr=%llx regs=%s",
            (unsigned long long)sequence, (unsigned long long)guest, (unsigned long long)pool,
            (unsigned long long)offset, (unsigned long long)bytes, (unsigned long long)memory,
            (unsigned long long)gpu, unsigned(b != nullptr), (unsigned long long)frame,
            (unsigned long long)plat::monotonic_ns(), (long long)plat::current_thread_id(),
            (unsigned long long)c.x[30], registers.data());
    }
    c.x[0] = memory;
}

void BufferGetAddress(CPU& c) {
    auto* b = get<Buffer>(c.x[0]);
    c.x[0] = b ? b->gpu : 0;
}

void BufferGetSize(CPU& c) {
    auto* b = get<Buffer>(c.x[0]);
    c.x[0] = b ? b->size : 0;
}

void BufferGetMemoryPool(CPU& c) {
    auto* b = get<Buffer>(c.x[0]);
    c.x[0] = b ? b->pool : 0;
}

void BufferGetMemoryOffset(CPU& c) {
    auto* b = get<Buffer>(c.x[0]);
    c.x[0] = b ? b->offset : 0;
}

void BufferFlushMappedRange(CPU&) {}
void BufferInvalidateMappedRange(CPU&) {}

// ---- textures ---------------------------------------------------------------------------------------------------

// NX_TRACE_TEXTURES=1 (or =<frame>: from that presented frame on) logs texture inits, finalizations and pool
// registrations.
bool trace_textures() {
    static const char* e = std::getenv("NX_TRACE_TEXTURES");
    static const uint64_t from = e ? std::strtoull(e, nullptr, 10) : 0;
    return e && g_frame >= from;
}

// Every texture key by descriptor GPU address and by host memory, noted under objects_lock (alone) wherever a texture
// enters the registry. Only a hint: a reader checks each key against the registry. Dead keys go when their bucket has
// doubled.
struct AddressKeys { std::vector<uint64_t> keys; size_t sweep = 32; };
std::unordered_map<uint64_t, AddressKeys> g_textures_by_gpu, g_textures_by_memory;
void note_texture_key(AddressKeys& bucket, uint64_t key, uint64_t Texture::*field, uint64_t address) {
    if (std::find(bucket.keys.begin(), bucket.keys.end(), key) != bucket.keys.end()) return;
    if (bucket.keys.size() >= bucket.sweep) {
        std::erase_if(bucket.keys, [&](uint64_t k) {
            const auto o = objects().find(k);
            const auto* t = o == objects().end() || !o->second ? nullptr : o->second->as_texture();
            return !t || t->*field != address;
        });
        bucket.sweep = std::max<size_t>(32, bucket.keys.size() * 2);
    }
    bucket.keys.push_back(key);
}
void note_texture_address(uint64_t key, const Texture& t) {
    note_texture_key(g_textures_by_gpu[t.gpu], key, &Texture::gpu, t.gpu);
    note_texture_key(g_textures_by_memory[t.memory], key, &Texture::memory, t.memory);
}

uint64_t keep_for_slots(uint64_t guest);  // below, with the pool registrations
void hand_image_to_snapshots(uint64_t guest);  // below

// NX_REINIT_WAITS_REPLAY=1 (experiment): texture objects are re-initialized and finalized only between replays, never
// while a submit is being replayed on another thread (the intermittent course band, DEBUG.md #54).
std::unique_lock<std::recursive_mutex> reinit_guard() {
    static const bool wait = std::getenv("NX_REINIT_WAITS_REPLAY") != nullptr;
    return wait ? std::unique_lock<std::recursive_mutex>(gpu_lock()) : std::unique_lock<std::recursive_mutex>();
}

void TextureInitialize(CPU& c) {  // NVNboolean (NVNtexture*, const NVNtextureBuilder*)
    auto guard = reinit_guard();
    uint64_t guest = c.x[0], builder = c.x[1];
    if(!native_guest_span(builder,8,1)||!native_device_alive(ld<uint64_t>(builder))){c.x[0]=0;return;}
    // Re-initializing a texture a pool slot still names (without finalizing it: Wonder reuses the structs of its
    // dynamic-resolution targets every frame) keeps the old one for those slots, as the pool's descriptor copy
    // would: replayed later, a frame's draws sampled another frame's AO and ambient-light buffers (dark course
    // actors, docs/nvn/DEBUG.md #39).
    // The new incarnation is built aside and published whole, in the section that retires the old one (#55): a replay
    // on another thread could see a texture half built (a size, memory 0) or a gap with none. NX_TEXTURE_RACE_OLD=1:
    // the old one goes first and the new one is filled in place.
    static const bool old = texture_race_old();
    std::unique_ptr<Texture> fresh = old ? nullptr : std::make_unique<Texture>();
    if (old) {
        std::lock_guard lk(objects_lock());
        keep_for_slots(guest);
        hand_image_to_snapshots(guest);
    }
    auto& t = old ? make<Texture>(guest) : *fresh;
    t.target = uint32_t(driver(c, "nvnTextureBuilderGetTarget", {builder}));
    t.format = uint32_t(driver(c, "nvnTextureBuilderGetFormat", {builder}));
    t.flags = uint32_t(driver(c, "nvnTextureBuilderGetFlags", {builder}));
    t.levels = uint32_t(driver(c, "nvnTextureBuilderGetLevels", {builder}));
    t.samples = uint32_t(driver(c, "nvnTextureBuilderGetSamples", {builder}));
    t.width = uint32_t(driver(c, "nvnTextureBuilderGetWidth", {builder}));
    t.height = uint32_t(driver(c, "nvnTextureBuilderGetHeight", {builder}));
    t.depth = uint32_t(driver(c, "nvnTextureBuilderGetDepth", {builder}));
    t.stride = uint32_t(driver(c, "nvnTextureBuilderGetStride", {builder}));
    t.depth_stencil_mode = uint32_t(driver(c, "nvnTextureBuilderGetDepthStencilMode", {builder}));
    t.pool = driver(c, "nvnTextureBuilderGetMemoryPool", {builder});
    t.offset = driver(c, "nvnTextureBuilderGetMemoryOffset", {builder});
    t.storage_size = texture_storage_size(c, builder);
    uw_widen_texture(t);  // NX_ULTRAWIDE: screen-sized render targets get the display's width
    if (old) {
        std::lock_guard lk(objects_lock());
        pool_texture_add(t.pool, guest);
    }
    // SDK53 has no GetPackagedTextureLayout procedure. Its actual setter
    // encodes presence at +0x58; do not call a nonexistent newer-SDK getter.
    try { t.block_height_gobs=sdk53_packaged_block_height({reinterpret_cast<const uint8_t*>(builder),0x5a}); }
    catch(const std::invalid_argument& error){fatal("native packaged texture: %s",error.what());}
    static const std::string trace_builder = std::getenv("NX_TRACE_BUILDER") ? std::getenv("NX_TRACE_BUILDER") : "";
    static int builder_logs = 0;
    const bool builder_format = trace_builder == "1" || [&] {
        char f[16];
        std::snprintf(f, sizeof f, "%x", t.format);
        for (size_t at = 0; at <= trace_builder.size();) {
            const size_t end = std::min(trace_builder.find(',', at), trace_builder.size());
            if (trace_builder.compare(at, end - at, f) == 0) return true;
            at = end + 1;
        }
        return false;
    }();
    if (!trace_builder.empty() && builder_format && !t.block_height_gobs && !t.stride && t.levels == 1 && builder_logs < 80 &&
        native_guest_span(builder, 0x80, 1)) {
        builder_logs++;
        char hex[0x80 * 2 + 1];
        for (int k = 0; k < 0x80; k++) std::snprintf(hex + 2 * k, 3, "%02x", ld<uint8_t>(builder + k));
        uint32_t pool_flags = 0;
        {
            std::shared_lock lk(objects_lock());
            if (auto po = objects().find(t.pool); po != objects().end())
                if (auto* mp = dynamic_cast<MemoryPool*>(po->second.get())) pool_flags = mp->flags;
        }
        log("builder: texture %llx %ux%ux%u target %u format %#x flags %#x pool %llx flags %#x offset %llx: %s",
            (unsigned long long)guest, t.width, t.height, t.depth, t.target, t.format, t.flags,
            (unsigned long long)t.pool, pool_flags, (unsigned long long)t.offset, hex);
    }
    if(t.block_height_gobs) {
        if((t.target!=1&&t.target!=4&&t.target!=8&&t.target!=9)||(t.target==1&&t.depth!=1)||(t.target==9&&(t.depth<6||t.depth%6))||t.samples>1||t.stride)fatal("packaged texture requires supported 2D/cube non-MSAA layout");
        log("nvn: packaged texture %llx %ux%u format=%u block-height=%u",static_cast<unsigned long long>(guest),t.width,t.height,t.format,t.block_height_gobs);
    }

    // Swizzle: single-channel textures are often read through it (a font atlas in R8 read as alpha = R); without
    // it Vulkan returns alpha 1 and the text shaders covered the screen.
    {
        uint64_t tmp = scratch(c, 16);
        for (int k = 0; k < 4; k++) st<uint32_t>(tmp + 4 * k, 2u + k);
        driver(c, "nvnTextureBuilderGetSwizzle", {builder, tmp, tmp + 4, tmp + 8, tmp + 12});
        for (int k = 0; k < 4; k++) t.swizzle[k] = uint8_t(std::min<uint32_t>(ld<uint32_t>(tmp + 4 * k), 5));
    }
    if (auto* p = get<MemoryPool>(t.pool)) {
        t.memory = pool_host(*p, t.offset);
        t.gpu = p->gpu + t.offset;
    }
    if (g_trace || trace_textures())
        log("nvn: texture %llx: memory %llx target %u format %#x %ux%ux%u levels %u samples %u flags %x size %llx block height %u "
            "swizzle %u%u%u%u", (unsigned long long)guest, (unsigned long long)t.memory, t.target, t.format, t.width, t.height, t.depth, t.levels,
            t.samples, t.flags, (unsigned long long)t.storage_size, t.block_height_gobs, t.swizzle[0], t.swizzle[1],
            t.swizzle[2], t.swizzle[3]);
    if(!native_guest_span(guest,0xb0,3))fatal("native texture descriptor storage is not writable");
    Sdk53TextureWire wire;wire.device=ld<uint64_t>(builder);wire.gpu=t.gpu;wire.pool=t.pool;wire.offset=t.offset;wire.stride=t.stride;wire.aspect=format_aspect(t.format);
    wire.fields={t.flags,t.target,t.width,t.height,t.depth,t.levels,t.format,t.samples,t.swizzle[0],t.swizzle[1],t.swizzle[2],t.swizzle[3],t.depth_stencil_mode};
    const auto bytes=sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(guest),bytes.data(),bytes.size());

    if (!old) {
        std::lock_guard lk(objects_lock());
        note_replaced(guest);
        keep_for_slots(guest);
        hand_image_to_snapshots(guest);
        pool_texture_add(t.pool, guest);
        note_texture_address(guest, *fresh);
        publish_locked(guest, std::move(fresh));
    }
    c.x[0] = 1;
}

// Pool registrations by texture: {pool, id} slots that named it (a slot re-registered since is skipped when read).
std::unordered_map<uint64_t, std::vector<std::pair<uint64_t, uint32_t>>> g_registered;
uint64_t g_next_kept = 0, g_released_kept = 0;
std::deque<std::pair<uint64_t, uint64_t>> g_kept_order;  // (host key, kept at ns), oldest first
constexpr uint64_t kKeptTexture = 0xF000000000000000ull;  // host keys of finalized textures a pool still names

// NVN pools hold a copy of the texture's descriptor: a texture may be finalized while registered and stay sampleable
// through the pool (Wonder does it for most course objects: Goombas, trees, bushes drew black with the dummy, and
// every such draw ended the render pass; docs/nvn/DEBUG.md #38). The object moves to a host key the pool slots are
// pointed at, and is destroyed once no slot names it.
// Moves the texture at `guest` to a host key when a pool slot still names it, and points those slots there (under
// objects_lock). Returns the key, or 0 when no slot names it.
uint64_t keep_for_slots(uint64_t guest) {
    // Off unless NX_KEEP_TEXTURES=1: kept textures fed stale data to the course's sky (white, blocky) and did not fix
    // what they were for (docs/nvn/DEBUG.md #38); missing pool textures sample the dummy without a pass break (#34).
    static const bool on = std::getenv("NX_KEEP_TEXTURES") != nullptr;
    if (!on) return 0;
    auto reg = g_registered.find(guest);
    uint64_t kept = 0;
    if (reg == g_registered.end()) return 0;
    for (auto [pool, id] : reg->second) {
        auto po = objects().find(pool);
        auto* d = po == objects().end() ? nullptr : dynamic_cast<DescriptorPool*>(po->second.get());
        auto slot = d ? d->textures.find(id) : decltype(d->textures.end()){};
        if (!d || slot == d->textures.end() || slot->second != guest) continue;
        if (!kept) {
            auto o = objects().find(guest);
            if (o == objects().end() || !dynamic_cast<Texture*>(o->second.get())) break;
            kept = kKeptTexture | ++g_next_kept;
            if (g_next_kept % 2000 == 0)
                log("nvn: %llu textures kept for their pool slots, %llu released", (unsigned long long)g_next_kept,
                    (unsigned long long)g_released_kept);
            std::unique_ptr<Object> moved = std::move(o->second);
            objects().erase(o);  // before inserting: an insertion may rehash and invalidate `o`
            note_texture_address(kept, *moved->as_texture());
            objects()[kept] = std::move(moved);
            g_registered[kept];
        }
        slot->second = kept;
        g_registered[kept].push_back({pool, id});
        if (g_registered[kept].size() == 1) g_kept_order.push_back({kept, plat::monotonic_ns()});
    }
    g_registered.erase(guest);
    pool_texture_drop(guest, kept);
    return kept;
}

// The game rarely re-registers those slots: a kept texture nothing sampled for 2 s goes (its slots then sample the
// dummy, as before). Without this they piled up at ~450 per second (6 GB in two minutes). Under objects_lock.
void expire_kept() {
    uint64_t now = plat::monotonic_ns();
    for (int n = 0; n < 8 && !g_kept_order.empty(); n++) {
        auto [key, since] = g_kept_order.front();
        auto o = objects().find(key);
        auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
        // Never sampled: 250 ms (a course load finalizes thousands); sampled: 2 s after the last use.
        uint64_t sampled = t ? t->last_sampled.load() : 0;
        if (t && (sampled ? std::max(since, sampled) + 2'000'000'000ull : since + 250'000'000ull) > now) break;
        g_kept_order.pop_front();
        if (!t) continue;
        g_registered.erase(key);
        pool_texture_drop(key);
        defer_object(std::move(o->second));
        objects().erase(o);
        g_released_kept++;
    }
}

void TextureCompare(CPU& c){
 std::shared_lock guard(objects_lock());const auto a=objects().find(c.x[0]),b=objects().find(c.x[1]);const auto* x=a==objects().end()?nullptr:dynamic_cast<Texture*>(a->second.get());const auto* y=b==objects().end()?nullptr:dynamic_cast<Texture*>(b->second.get());if(!x||!y){if(!native_guest_span(c.x[0],0x55,1)||!native_guest_span(c.x[1],0x55,1))fatal("texture comparison descriptor is unreadable");c.x[0]=sdk53_texture_descriptors_equal({reinterpret_cast<const uint8_t*>(c.x[0]),0x55},{reinterpret_cast<const uint8_t*>(c.x[1]),0x55});return;}
 c.x[0]=std::tie(x->pool,x->offset,x->target,x->format,x->flags,x->levels,x->samples,x->width,x->height,x->depth,x->depth_stencil_mode)==std::tie(y->pool,y->offset,y->target,y->format,y->flags,y->levels,y->samples,y->width,y->height,y->depth,y->depth_stencil_mode)&&std::memcmp(x->swizzle,y->swizzle,4)==0;
}

bool retain_copied_target(uint64_t guest);  // objects_lock held

void TextureFinalize(CPU& c) {
    auto guard = reinit_guard();
    uint64_t guest = c.x[0];
    if (trace_textures()) log("nvn: texture %llx finalized", (unsigned long long)guest);
    static const bool old = texture_race_old();
    {
        std::lock_guard lk(objects_lock());
        note_replaced(guest);  // a replay in flight keeps resolving it (#55)
        hand_image_to_snapshots(guest);
        uint64_t kept = keep_for_slots(guest);
        pool_texture_drop(guest);
        expire_kept();
        if (kept || (!old && retain_copied_target(guest))) return;
        if (!old) {  // in the same section (#55)
            if (auto o = objects().find(guest); o != objects().end()) defer_object(std::move(o->second)), objects().erase(o);
            return;
        }
    }
    destroy(guest);
}

// ---- pool snapshots ---------------------------------------------------------------------------------------------
// An NVN texture pool holds a copy of each registered texture's descriptor: a game may finalize the NVNtexture, or
// re-initialize it as something else, and still sample the slot. Wonder does both with its light-probe cubemaps at a
// course load (the struct becomes a 2D texture, a cube binding then fell back to the black dummy: dark Goombas and
// trees, docs/nvn/DEBUG.md #42). Each registration keeps a copy of the texture as registered under a host key; when
// the texture object dies or is re-initialized, the copies inherit its GPU image. texture_for (nvn_draw.cpp) uses the
// copy when the slot's texture is gone or no longer has the registered target and format.
constexpr uint64_t kSnapshot = 0xE000000000000000ull;
uint64_t g_next_snapshot = 0;
// Each registered slot owns one reference, including aliases of a copied snapshot.
// Admission hints only; unlike pool_textures, these must not affect flush dirtiness.
// Callers hold objects_lock. Keys are revalidated against current owned objects.
using TextureIdentityFields = std::array<uint32_t,13>;
TextureIdentityFields texture_identity_fields(const Texture& t) {
    return {t.flags,t.target,t.width,t.height,t.depth,t.levels,t.format,t.samples,
            t.swizzle[0],t.swizzle[1],t.swizzle[2],t.swizzle[3],t.depth_stencil_mode};
}
using SnapshotAdmissionKey = std::tuple<uint64_t,uint64_t,uint64_t,uint64_t,TextureIdentityFields>;
bool snapshot_descriptor_index() {
    static const bool enabled = [] {
        const auto* e = std::getenv("NX_TEXTURE_SNAPSHOT_DESCRIPTOR_INDEX");
        return !e || e[0] != '0';
    }();
    return enabled;
}
// These descriptor fields are copied once by make_snapshot. Slot registration
// changes pool_swizzle and ViewInfo, and image inheritance changes image only.
// Any future descriptor mutation must update this admission key under the lock.
SnapshotAdmissionKey snapshot_admission_key(const Texture& t) {
    if (!snapshot_descriptor_index()) return {t.pool,t.gpu,0,0,{}};
    return {t.pool,t.gpu,t.offset,t.stride,texture_identity_fields(t)};
}
SnapshotAdmissionKey snapshot_admission_key(uint64_t descriptor) {
    const auto pool=ld<uint64_t>(descriptor+0x10),gpu=ld<uint64_t>(descriptor+0x80);
    if (!snapshot_descriptor_index()) return {pool,gpu,0,0,{}};
    TextureIdentityFields fields;
    for (size_t i=0;i<fields.size();++i) fields[i]=ld<uint32_t>(descriptor+0x20+i*4);
    return {pool,gpu,ld<uint64_t>(descriptor+0x18),ld<uint64_t>(descriptor+0x60),fields};
}
// Recently finalized render targets can still be named by SDK descriptor
// copies. Keep the initialized object behind a private key. Only the original
// descriptor and the same physical allocation can recover that key.
constexpr uint64_t kCopiedTarget = 0xD000000000000000ull;
constexpr size_t kCopiedTargetLimit = 128;
using CopiedTargetKey = std::tuple<uint64_t, uint64_t, uint64_t, uint64_t, uint64_t, TextureIdentityFields>;
struct CopiedTargetOwner {
    uint64_t key, physical_gpu;
};
std::map<CopiedTargetKey, CopiedTargetOwner> g_copied_targets;
uint64_t g_next_copied_target = 0;

bool copied_targets_on() {
    static const bool enabled = [] {
        const auto* value = std::getenv("NX_RETAIN_COPIED_TARGETS");
        return value && value[0] == '1';
    }();
    return enabled;
}

const MemoryPool* live_pool_locked(uint64_t key) {
    const auto found = objects().find(key);
    return found == objects().end() ? nullptr : dynamic_cast<const MemoryPool*>(found->second.get());
}

uint64_t copied_target_physical_gpu(const Texture& t) {
    const auto* pool = live_pool_locked(t.pool);
    if (!pool || !t.storage_size || t.offset > pool->size ||
        t.storage_size > pool->size - t.offset || t.gpu != pool->gpu + t.offset)
        return 0;
    if (pool->memory) {
        // The observed direct-pool copy is the full-size RG32F target.
        if (t.target != 1 || t.format != 0x16 || t.width != 2048 || t.height != 2048 ||
            t.depth != 1 || t.levels != 1 || t.memory != pool->memory + t.offset)
            return 0;
        return pool->gpu;
    }
    auto mapping = pool->mappings.upper_bound(t.offset);
    if (mapping == pool->mappings.begin()) return 0;
    --mapping;
    const auto& span = mapping->second;
    const auto delta = t.offset - mapping->first;
    if (delta > span.size || t.storage_size > span.size - delta) return 0;
    const auto* physical = live_pool_locked(span.physical);
    if (!physical || !physical->memory || span.physical_offset > physical->size ||
        delta > physical->size - span.physical_offset)
        return 0;
    const auto offset = span.physical_offset + delta;
    if (t.storage_size > physical->size - offset || t.memory != physical->memory + offset)
        return 0;
    return physical->gpu;
}

CopiedTargetKey copied_target_key(uint64_t descriptor) {
    TextureIdentityFields fields;
    for (size_t i = 0; i < fields.size(); ++i) fields[i] = ld<uint32_t>(descriptor + 0x20 + i * 4);
    return {ld<uint64_t>(descriptor + 8), ld<uint64_t>(descriptor + 0x10),
            ld<uint64_t>(descriptor + 0x80), ld<uint64_t>(descriptor + 0x18),
            ld<uint64_t>(descriptor + 0x60), fields};
}

void drop_copied_target(std::map<CopiedTargetKey, CopiedTargetOwner>::iterator entry) {
    const auto key = entry->second.key;
    g_copied_targets.erase(entry);
    if (auto found = objects().find(key); found != objects().end()) {
        note_replaced(key);
        defer_object(std::move(found->second));
        objects().erase(found);
    }
}

bool retain_copied_target(uint64_t guest) {
    if (!copied_targets_on() || !native_guest_span(guest, 0xb0, 1)) return false;
    const auto found = objects().find(guest);
    const auto* texture = found == objects().end() || !found->second ? nullptr : found->second->as_texture();
    if (!texture || (texture->flags & ~8u) || texture->stride || texture->block_height_gobs ||
        (texture->target != 1 && texture->target != 4) || texture->samples > 1)
        return false;
    const auto physical_gpu = copied_target_physical_gpu(*texture);
    if (!physical_gpu) return false;
    const auto device = ld<uint64_t>(guest + 8);
    const CopiedTargetKey key{device, texture->pool, texture->gpu, texture->offset, texture->stride,
                              texture_identity_fields(*texture)};
    if (!native_device_alive_locked(device) || copied_target_key(guest) != key ||
        (ld<uint32_t>(guest + 0x54) & 3) != format_aspect(texture->format))
        return false;
    if (auto previous = g_copied_targets.find(key); previous != g_copied_targets.end())
        drop_copied_target(previous);
    if (g_copied_targets.size() == kCopiedTargetLimit) {
        const auto oldest = std::min_element(g_copied_targets.begin(), g_copied_targets.end(),
            [](const auto& a, const auto& b) { return a.second.key < b.second.key; });
        drop_copied_target(oldest);
    }
    const auto id = kCopiedTarget | ++g_next_copied_target;
    auto owned = std::move(found->second);
    objects().erase(found);
    objects().emplace(id, std::move(owned));
    g_copied_targets.emplace(key, CopiedTargetOwner{id, physical_gpu});
    return true;
}

uint64_t recover_copied_target(uint64_t descriptor) {
    if (!copied_targets_on()) return 0;
    const auto entry = g_copied_targets.find(copied_target_key(descriptor));
    if (entry == g_copied_targets.end()) return 0;
    const auto found = objects().find(entry->second.key);
    const auto* texture = found == objects().end() || !found->second ? nullptr : found->second->as_texture();
    if (!texture || (ld<uint32_t>(descriptor + 0x54) & 3) != format_aspect(texture->format) ||
        copied_target_physical_gpu(*texture) != entry->second.physical_gpu)
        return 0;
    static std::atomic<uint64_t> recovered{0};
    if (recovered.fetch_add(1, std::memory_order_relaxed) < 24)
        log("nvn: recovered copied render target guest=%llx owner=%llx gpu=%llx memory=%llx",
            (unsigned long long)descriptor, (unsigned long long)entry->second.key,
            (unsigned long long)texture->gpu, (unsigned long long)texture->memory);
    return entry->second.key;
}

std::map<SnapshotAdmissionKey,std::set<uint64_t>> g_snapshot_admission;
std::unordered_map<uint64_t, uint64_t> g_snapshot_owners;
std::unordered_map<uint64_t, std::vector<uint64_t>> g_snapshots_of;  // guest texture -> its snapshots
std::deque<std::pair<uint64_t, uint64_t>> g_snapshot_images;         // (snapshot, since ns) that own an image

uint64_t make_snapshot(uint64_t guest) {  // under objects_lock
    auto o = objects().find(guest);
    auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
    if (!t) return 0;
    if ((guest & 0xF000000000000000ull) == kSnapshot) {
        auto owner = g_snapshot_owners.find(guest);
        if (owner == g_snapshot_owners.end() || owner->second == UINT64_MAX) return 0;
        ++owner->second;
        return guest;
    }
    auto copy = std::make_unique<Texture>();
    copy->target = t->target, copy->format = t->format, copy->flags = t->flags, copy->levels = t->levels;
    copy->samples = t->samples, copy->depth_stencil_mode = t->depth_stencil_mode;
    copy->volume_texels_complete.store(t->volume_texels_complete.load(std::memory_order_acquire));
    copy->width = t->width, copy->height = t->height, copy->depth = t->depth, copy->stride = t->stride;
    copy->pool = t->pool, copy->offset = t->offset, copy->storage_size = t->storage_size;
    copy->memory = t->memory, copy->gpu = t->gpu, copy->block_height_gobs = t->block_height_gobs;
    std::memcpy(copy->swizzle, t->swizzle, sizeof copy->swizzle);
    copy->pool_swizzle = t->pool_swizzle.load();
    uint64_t key = kSnapshot | ++g_next_snapshot;
    note_texture_address(key, *copy);
    objects()[key] = std::move(copy);
    g_snapshot_owners.emplace(key, 1);
    g_snapshot_admission[snapshot_admission_key(*t)].insert(key);
    auto& keys = g_snapshots_of[guest];
    if (keys.size() >= 16)  // re-registered every frame: forget the copies already dropped
        keys.erase(std::remove_if(keys.begin(), keys.end(), [](uint64_t k) { return !objects().count(k); }), keys.end());
    keys.push_back(key);
    return key;
}

void drop_snapshot(uint64_t key) {  // under objects_lock
    auto owner = g_snapshot_owners.find(key);
    if (owner == g_snapshot_owners.end()) return;
    if (--owner->second) return;
    g_snapshot_owners.erase(owner);
    g_registered.erase(key);
    auto o = objects().find(key);
    const auto* texture=o==objects().end()?nullptr:dynamic_cast<Texture*>(o->second.get());
    if(texture) {
        const auto bucket=g_snapshot_admission.find(snapshot_admission_key(*texture));
        if(bucket!=g_snapshot_admission.end()) {
            bucket->second.erase(key);
            if(bucket->second.empty())g_snapshot_admission.erase(bucket);
        }
    } else {
        // Keep hints bounded even if an already absent registry entry retires.
        for(auto bucket=g_snapshot_admission.begin();bucket!=g_snapshot_admission.end();) {
            bucket->second.erase(key);
            if(bucket->second.empty())bucket=g_snapshot_admission.erase(bucket);else ++bucket;
        }
    }
    if (o == objects().end()) return;
    note_replaced(key);  // a replay in flight may resolve the slot to this copy (pool_entry_at, DEBUG.md #63)
    defer_object(std::move(o->second));
    objects().erase(o);
}

void hand_image_to_snapshots(uint64_t guest) {  // under objects_lock: the texture at `guest` is going away
    auto s = g_snapshots_of.find(guest);
    if (s == g_snapshots_of.end()) return;
    auto o = objects().find(guest);
    auto* t = o == objects().end() ? nullptr : dynamic_cast<Texture*>(o->second.get());
    uint64_t now = plat::monotonic_ns();
    for (uint64_t key : s->second) {
        auto so = objects().find(key);
        auto* snap = so == objects().end() ? nullptr : dynamic_cast<Texture*>(so->second.get());
        // Cubes and cube arrays only (the light probes): inheriting every image kept ~450 per second alive.
        if (!snap || !t || !t->image || snap->image || (t->target != 8 && t->target != 9)) continue;
        snap->image = t->image;
        g_snapshot_images.push_back({key, now});
    }
    g_snapshots_of.erase(s);
    // A copy holding an image nothing sampled for 2 s lets it go (their slots are rarely re-registered).
    for (int n = 0; n < 8 && !g_snapshot_images.empty(); n++) {
        auto [key, since] = g_snapshot_images.front();
        auto so = objects().find(key);
        auto* snap = so == objects().end() ? nullptr : dynamic_cast<Texture*>(so->second.get());
        if (snap && std::max<uint64_t>(since, snap->last_sampled) + 2'000'000'000ull > now) break;
        g_snapshot_images.pop_front();
        if (snap) snap->image.reset();
    }
}

// A kept texture no slot names any more is destroyed (under objects_lock).
void release_kept(uint64_t key) {
    // Descriptor snapshots use the E prefix and remain owned by their registering pool.
    // Only the distinct F-prefixed retired-texture registry belongs to this cleanup.
    if ((key & 0xF000000000000000ull) != kKeptTexture) return;
    auto reg = g_registered.find(key);
    if (reg != g_registered.end())
        for (auto [pool, id] : reg->second) {
            auto po = objects().find(pool);
            auto* d = po == objects().end() ? nullptr : dynamic_cast<DescriptorPool*>(po->second.get());
            if (d && d->textures.count(id) && d->textures[id] == key) return;  // still named
        }
    g_registered.erase(key);
    pool_texture_drop(key);
    if (auto o = objects().find(key); o != objects().end()) defer_object(std::move(o->second)), objects().erase(o);
    g_released_kept++;
}

// nvnTextureWriteTexels(const NVNtexture*, const NVNtextureView*, const NVNcopyRegion*, const void* data) and the
// Strided form (+ ptrdiff_t rowStride, ptrdiff_t imageStride). NVNcopyRegion: {int x, y, z, width, height, depth}.
// The driver would swizzle the texels into the texture's memory; we keep them for the GPU image instead.
void write_texels(CPU& c, uint64_t row_stride, uint64_t image_stride) {
    auto* t = get<Texture>(c.x[0]);
    uint64_t region = c.x[2], data = c.x[3];
    if (!t || !region || !data) return;
    ViewInfo v = read_view(c, c.x[1]);
    Texture::TexelWrite w;
    w.level = v.base_level;
    w.x = ld<uint32_t>(region), w.y = ld<uint32_t>(region + 4), w.z = ld<uint32_t>(region + 8);
    w.w = ld<uint32_t>(region + 12), w.h = ld<uint32_t>(region + 16), w.d = std::max(1u, ld<uint32_t>(region + 20));
    uint32_t bw = 1, bh = 1, bytes = 4;
    format_block(t->format, bw, bh, bytes);
    uint64_t row = uint64_t((w.w + bw - 1) / bw) * bytes, rows = (w.h + bh - 1) / bh;
    if (!row_stride) row_stride = row;
    if (!image_stride) image_stride = row_stride * rows;
    if (row * rows * w.d > (256ull << 20)) return;
    w.data.resize(row * rows * w.d);
    for (uint32_t z = 0; z < w.d; z++)
        for (uint64_t r = 0; r < rows; r++)
            std::memcpy(w.data.data() + (z * rows + r) * row,
                        reinterpret_cast<const void*>(data + z * image_stride + r * row_stride), row);
    static std::map<uint64_t, uint64_t> counts;
    std::lock_guard lk(objects_lock());
    uint64_t n = ++counts[c.x[0]];
    if (n == 1 || n == 100 || n == 1000)
        log("nvn: WriteTexels #%llu into %llx (%ux%u fmt %#x): %ux%ux%u at %u,%u,%u level %u", (unsigned long long)n,
            (unsigned long long)c.x[0], t->width, t->height, t->format, w.w, w.h, w.d, w.x, w.y, w.z, w.level);
    if(t->target==2&&native_volume_full_write({t->width,t->height,t->depth,t->levels,t->format,t->samples},{w.level,w.x,w.y,w.z,w.w,w.h,w.d,w.data.size()}))t->volume_texels_complete.store(true,std::memory_order_release);
    t->writes.push_back(std::move(w));
    t->has_writes.store(true, std::memory_order_release);
}

void TextureWriteTexels(CPU& c) { write_texels(c, 0, 0); }
void TextureWriteTexelsStrided(CPU& c) { write_texels(c, c.x[4], c.x[5]); }
void TextureFlushTexels(CPU&) {}  // coherent: the writes above are what matters

// NX_NATIVE_PERF=1: registry walks and descriptors nothing matched, reported with the timing log.
std::atomic<uint64_t> g_identity_walks{0}, g_identity_missed{0};

bool verify_identity() {
    static const bool on = [] { const char* e = std::getenv("NX_IDENTITY_VERIFY"); return e && e[0] == '1'; }();
    return on;
}

// NX_IDENTITY_VERIFY=1: the address index found nothing; the registry walk must agree.
template <typename Matches>
void verify_no_owner(const Matches& matches) {
    static std::atomic<uint64_t> checked{0}, wrong{0};
    for (const auto& [owner, object] : objects()) {
        if ((owner & 0xF000000000000000ull) == kCopiedTarget) continue;
        if (const auto* t = object ? object->as_texture() : nullptr; t && matches(*t)) { wrong++; break; }
    }
    if (const auto n = ++checked; n % 1000 == 0)
        log("identity-verify: %llu addresses without an owner, %llu wrong", (unsigned long long)n,
            (unsigned long long)wrong.load());
}

// NX_IDENTITY_VERIFY=1: the owner the pool's whole texture list gives, against the one found by address.
void verify_pool_owner(uint64_t by_address, uint64_t by_pool) {
    static std::atomic<uint64_t> checked{0}, wrong{0};
    if (by_address != by_pool) wrong++;
    if (const auto n = ++checked; n % 5000 == 0 || (by_address != by_pool && wrong.load() <= 20))
        log("identity-verify: %llu pool owners by address, %llu wrong (last %llx, the pool's list %llx)",
            (unsigned long long)n, (unsigned long long)wrong.load(), (unsigned long long)by_address,
            (unsigned long long)by_pool);
}

// NX_IDENTITY_VERIFY=1: what the registry walk would have picked, against the newest snapshot.
template <typename Matches>
void verify_newest_owner(uint64_t newest, const Matches& matches) {
    static std::atomic<uint64_t> checked{0}, same{0}, same_image{0}, no_image_yet{0}, other_image{0}, other_memory{0};
    const auto* mine = objects().at(newest)->as_texture();
    for (const auto& [owner, object] : objects()) {
        if ((owner & 0xF000000000000000ull) == kCopiedTarget) continue;
        const auto* t = object ? object->as_texture() : nullptr;
        if (!t || !matches(*t)) continue;
        if (owner == newest) same++;
        else if (t->memory != mine->memory) other_memory++;
        else if (!t->image || !mine->image) no_image_yet++;
        else if (t->image == mine->image) same_image++;
        else other_image++;
        break;
    }
    if (const auto n = ++checked; n % 5000 == 0)
        log("identity-verify: %llu choices, same owner %llu, same image %llu, image not made yet %llu, other image %llu, "
            "other memory %llu", (unsigned long long)n, (unsigned long long)same.load(),
            (unsigned long long)same_image.load(), (unsigned long long)no_image_yet.load(),
            (unsigned long long)other_image.load(), (unsigned long long)other_memory.load());
}

// Caller holds objects_lock shared or exclusive. Cache keys, not object pointers;
// every hit rechecks the complete descriptor against a current registry entry.
uint64_t texture_identity_locked(uint64_t key, bool matched_property = false) {
    perf::Scope perf_scope(perf::Region::TextureIdentity);
    if(auto found=objects().find(key);found!=objects().end()) {
        if(!(found->second ? found->second->as_texture() : nullptr))throw std::invalid_argument("native texture query object type");
        return key;
    }
    if(native_guest_span(key,0xb0,1)&&native_device_alive_locked(ld<uint64_t>(key+8))) {
        auto matches=[key](const Texture& texture){
            if(ld<uint64_t>(key+0x80)!=texture.gpu||ld<uint64_t>(key+0x10)!=texture.pool||ld<uint64_t>(key+0x18)!=texture.offset||ld<uint64_t>(key+0x60)!=texture.stride)return false;
            const auto fields=texture_identity_fields(texture);
            if((ld<uint32_t>(key+0x54)&3)!=format_aspect(texture.format))return false;
            for(size_t i=0;i<fields.size();++i)if(ld<uint32_t>(key+0x20+i*4)!=fields[i])return false;
            return true;
        };
        // SDK stack copies of the same descriptor can share a positive owner.
        // Every hit still checks the current object type and complete descriptor.
        // Identity selection also checks generation. No misses or raw pointers cache.
        static const bool shared = [] { const char* e=std::getenv("NX_TEXTURE_IDENTITY_SHARED_CACHE");return !e||e[0]!='0'; }();
        // A scalar getter for a compared field only needs one current matching
        // owner: every complete match has that same value. Binding selection
        // and storage_size still require the legacy first-match choice.
        static const bool property_cache = [] {
            const auto* e = std::getenv("NX_TEXTURE_PROPERTY_CACHE");
            return !e || e[0] != '0';
        }();
        struct Hit{uint64_t descriptor=0,owner=0,generation=0;};thread_local Hit cache[64];
        const auto gpu=ld<uint64_t>(key+0x80),pool=ld<uint64_t>(key+0x10);
        const auto slot=shared?((gpu>>8)^(gpu>>16)^(gpu>>24)^(pool>>4))&63:((key>>4)^(key>>12))&7;
        auto& hit=cache[slot];const auto generation=objects_lock().generation.load(std::memory_order_acquire);
        if ((shared || hit.descriptor == key) &&
            (hit.generation == generation || (matched_property && property_cache))) {
            const auto found = objects().find(hit.owner);
            const auto* texture = found == objects().end() ? nullptr :
                (found->second ? found->second->as_texture() : nullptr);
            // Do not refresh generation on this hit. A subsequent binding must
            // resolve the current legacy winner after any registry mutation.
            if (texture && matches(*texture)) return hit.owner;
        }
        // Most copied render targets still have a live owner in this pool.
        // Reuse its existing key index before searching retained snapshots.
        // The index is only a hint: resolve and validate every candidate now.
        static const bool indexed = [] {
            const auto* e = std::getenv("NX_TEXTURE_POOL_INDEX");
            return !e || e[0] != '0';
        }();
        if (indexed) {
            const auto pool = pool_textures().find(ld<uint64_t>(key + 0x10));
            const auto live_match = [&](uint64_t owner) {
                const auto found = objects().find(owner);
                const auto* texture = found == objects().end() || !found->second ? nullptr : found->second->as_texture();
                return texture && matches(*texture);
            };
            // The first match in the pool's ordered keys, i.e. the smallest. Every texture of the pool is also in the
            // index of its GPU address, which a match shares, so the shorter of the two lists is searched.
            // NX_IDENTITY_POOL_ADDRESS=0: always the pool's. NX_IDENTITY_VERIFY=1: both, and count differences.
            static const bool pool_by_address = [] {
                const char* e = std::getenv("NX_IDENTITY_POOL_ADDRESS");
                return (!e || e[0] != '0') && !texture_race_old();
            }();
            if (pool != pool_textures().end()) {
                const auto by_pool = [&]() -> uint64_t {
                    for (const auto owner : pool->second) if (live_match(owner)) return owner;
                    return 0;
                };
                const auto bucket = pool_by_address ? g_textures_by_gpu.find(gpu) : g_textures_by_gpu.end();
                const size_t near_count = bucket == g_textures_by_gpu.end() ? 0 : bucket->second.keys.size();
                uint64_t owner = 0;
                if (pool_by_address && near_count < pool->second.size()) {
                    if (near_count) for (const auto k : bucket->second.keys) {
                        if ((k & 0xF000000000000000ull) == kSnapshot || (owner && k >= owner)) continue;  // no pool lists snapshots
                        if (live_match(k) && pool->second.contains(k)) owner = k;
                    }
                    if (verify_identity()) verify_pool_owner(owner, by_pool());
                } else {
                    owner = by_pool();
                }
                if (owner) { hit = {key, owner, generation}; return owner; }
            }
            const auto snapshots=g_snapshot_admission.find(snapshot_admission_key(key));
            static const bool newest = [] { const char* e=std::getenv("NX_IDENTITY_NEWEST");return !e||e[0]!='0'; }();
            // The newest match is all the loop below keeps by default: from the end, the first one is it.
            if(newest&&!verify_identity()&&snapshots!=g_snapshot_admission.end())
                for(auto k=snapshots->second.rbegin();k!=snapshots->second.rend();++k) {
                    const auto retained=g_snapshot_owners.find(*k);
                    if(retained==g_snapshot_owners.end()||!retained->second||!live_match(*k))continue;
                    hit={key,*k,generation};return *k;
                }
            uint64_t candidate=0;bool ambiguous=false;
            if(snapshots!=g_snapshot_admission.end())for(const auto owner:snapshots->second) {
                const auto retained=g_snapshot_owners.find(owner);
                if(retained==g_snapshot_owners.end()||!retained->second)continue;
                const auto found=objects().find(owner);
                const auto* texture=found==objects().end()?nullptr:(found->second ? found->second->as_texture() : nullptr);
                if(!texture||!matches(*texture))continue;
                // Snapshot keys only grow and the bucket is ordered: the last match is the newest registration.
                if(candidate)ambiguous=true;candidate=owner;
            }
            // Several live snapshots of one descriptor: every compared field is equal, so they name the same storage
            // and share one image (nvn_image.cpp). The registry walk returned whichever came first in hash order, at
            // the cost of thousands of objects per lookup; the newest registration is as valid and needs no walk.
            // NX_IDENTITY_NEWEST=0: the walk. NX_IDENTITY_VERIFY=1: walk too and count choices that differ in storage.
            if(candidate&&ambiguous&&newest&&verify_identity())verify_newest_owner(candidate,matches);
            if(candidate&&(!ambiguous||newest)){hit={key,candidate,generation};return candidate;}
        }
        // The address index holds every live texture, so when none of its keys matches the walk has nothing to find.
        // NX_IDENTITY_ADDRESS=0: always walk (as does NX_TEXTURE_RACE_OLD, which fills textures in place).
        static const bool by_address = [] { const char* e=std::getenv("NX_IDENTITY_ADDRESS");return (!e||e[0]!='0')&&!texture_race_old(); }();
        bool possible=!by_address;
        if(by_address)if(const auto bucket=g_textures_by_gpu.find(gpu);bucket!=g_textures_by_gpu.end())for(const auto owner:bucket->second.keys) {
            if ((owner & 0xF000000000000000ull) == kCopiedTarget) continue;
            const auto found=objects().find(owner);
            const auto* texture=found==objects().end()||!found->second?nullptr:found->second->as_texture();
            if(texture&&matches(*texture)){possible=true;break;}
        }
        if(!possible&&verify_identity())verify_no_owner(matches);
        if(possible&&perf::enabled())g_identity_walks.fetch_add(1,std::memory_order_relaxed);
        if(possible)for(const auto& [owner,object]:objects()) {
            if ((owner & 0xF000000000000000ull) == kCopiedTarget) continue;
            const auto* texture=object?object->as_texture():nullptr;if(!texture||!matches(*texture))continue;
            hit={key,owner,generation};static std::atomic<uint64_t> logged=0;if(logged.fetch_add(1,std::memory_order_relaxed)<32)log("nvn: descriptor copy matched live native texture");return owner;
        }
        if (const auto owner = recover_copied_target(key)) return owner;
    }
    if(perf::enabled())g_identity_missed.fetch_add(1,std::memory_order_relaxed);
    static std::atomic<uint64_t> unresolved{0};
    if(native_guest_span(key,0xb0,1)&&unresolved.fetch_add(1,std::memory_order_relaxed)<2000)log("nvn: unresolved texture descriptor guest=%llx device=%llx gpu=%llx pool=%llx target=%u width=%u height=%u format=%u",(unsigned long long)key,(unsigned long long)ld<uint64_t>(key+8),(unsigned long long)ld<uint64_t>(key+0x80),(unsigned long long)ld<uint64_t>(key+0x10),ld<uint32_t>(key+0x24),ld<uint32_t>(key+0x28),ld<uint32_t>(key+0x2c),ld<uint32_t>(key+0x38));
    if(null_missing_textures()&&native_guest_span(key,0xb0,1)){
        // A patch module copied a texture object no native texture backs (extra views' targets). Stand in a live
        // texture of the same target, size and format: those views may draw into a shared image, guest memory is
        // untouched, and the run continues where hardware would just use the copied descriptor.
        const auto target=ld<uint32_t>(key+0x24),width=ld<uint32_t>(key+0x28),height=ld<uint32_t>(key+0x2c),format=ld<uint32_t>(key+0x38);
        // Exact match first; then the same format at least as large (a render area still fits); then the same size.
        // The choice is kept while that texture is still there with the same shape: up to three registry walks per
        // lookup otherwise, and a stand-in that changed with the hash order. NX_STANDIN_CACHE=0: choose every time.
        static const bool keep_choice = [] { const char* e=std::getenv("NX_STANDIN_CACHE");return !e||e[0]!='0'; }();
        using Shape=std::array<uint32_t,4>;
        struct Choice{uint64_t owner;Shape shape;};
        static std::mutex choice_lock;static std::map<Shape,Choice> choices;
        const Shape wanted{target,width,height,format};
        if(keep_choice){
            std::lock_guard guard(choice_lock);
            if(const auto known=choices.find(wanted);known!=choices.end()){
                const auto found=objects().find(known->second.owner);
                const auto* t=found==objects().end()||!found->second?nullptr:found->second->as_texture();
                if(t&&Shape{t->target,t->width,t->height,t->format}==known->second.shape)return known->second.owner;
                choices.erase(known);
            }
        }
        for(int pass=0;pass<3;++pass){
            uint64_t best=0;uint64_t best_area=~0ull;
            for(const auto& [owner,object]:objects()){
                if ((owner & 0xF000000000000000ull) == kCopiedTarget) continue;
                const auto* t=object?object->as_texture():nullptr;
                if(!t||t->target!=target)continue;
                const bool ok=pass==0?(t->width==width&&t->height==height&&t->format==format):
                              pass==1?(t->format==format&&t->width>=width&&t->height>=height):
                                      (t->width==width&&t->height==height);
                if(!ok)continue;
                const uint64_t area=uint64_t(t->width)*t->height;
                if(area<best_area){best=owner;best_area=area;}
            }
            if(!best)continue;
            if(keep_choice){
                const auto* t=objects().at(best)->as_texture();
                std::lock_guard guard(choice_lock);choices[wanted]={best,Shape{t->target,t->width,t->height,t->format}};
            }
            static std::atomic<uint64_t> logged=0;
            if(logged.fetch_add(1,std::memory_order_relaxed)<48)log("nvn: stand-in texture %llx (pass %d) for unbacked copy %llx (%ux%u format %u)",(unsigned long long)best,pass,(unsigned long long)key,width,height,format);
            return best;
        }
    }
    throw std::invalid_argument("native texture descriptor requires a live resource identity");
}

#define NX_TEXTURE_GETTER(fn, field, matched_property) \
    void fn(CPU& c) {                         \
        std::shared_lock guard(objects_lock()); \
        uint64_t id_ = 0;                             try { id_ = texture_identity_locked(c.x[0], matched_property); }         catch (...) { log("nvn: %s on an unresolved texture copy, caller %s", #fn, describe(c.x[30]).c_str()); if (null_missing_textures()) { c.x[0] = 0; return; } nx::backtrace(c); throw; }         auto* t = static_cast<Texture*>(objects().at(id_).get()); \
        c.x[0] = uint64_t(t->field);          \
    }
NX_TEXTURE_GETTER(TextureGetWidth, width, true)
NX_TEXTURE_GETTER(TextureGetHeight, height, true)
NX_TEXTURE_GETTER(TextureGetDepth, depth, true)
NX_TEXTURE_GETTER(TextureGetFormat, format, true)
NX_TEXTURE_GETTER(TextureGetTarget, target, true)
NX_TEXTURE_GETTER(TextureGetLevels, levels, true)
NX_TEXTURE_GETTER(TextureGetSamples, samples, true)
NX_TEXTURE_GETTER(TextureGetFlags, flags, true)
NX_TEXTURE_GETTER(TextureGetStride, stride, true)
NX_TEXTURE_GETTER(TextureGetMemoryPool, pool, true)
NX_TEXTURE_GETTER(TextureGetMemoryOffset, offset, true)
NX_TEXTURE_GETTER(TextureGetStorageSize, storage_size, false)
// Vulkan image requirements account for implementation-owned resource memory.
// This backend exposes no additional client-managed NVN ZCull allocation.
// https://docs.vulkan.org/refpages/latest/refpages/source/VkMemoryRequirements.html
void TextureGetZCullStorageSize(CPU& c) {
    std::shared_lock guard(objects_lock());(void)texture_identity_locked(c.x[0]);c.x[0]=0;
}

NX_TEXTURE_GETTER(TextureGetDepthStencilMode, depth_stencil_mode, true)
#undef NX_TEXTURE_GETTER

// ---- samplers and descriptor pools ----------------------------------------------------------------------------

// NVNboolean nvn{Texture,Sampler}PoolInitialize(pool, const NVNmemoryPool*, ptrdiff_t offset, int numDescriptors)
void DescriptorPoolInitialize(CPU& c) {
    auto& d = make<DescriptorPool>(c.x[0]);
    d.pool = c.x[1];
    d.offset = c.x[2];
    d.count = uint32_t(c.x[3]);
    c.x[0] = 1;
}

void DescriptorPoolFinalize(CPU& c) {
    std::lock_guard guard(objects_lock());const auto key=c.x[0];auto found=objects().find(key);auto* pool=found==objects().end()?nullptr:dynamic_cast<DescriptorPool*>(found->second.get());
    if(!pool)throw std::invalid_argument("native descriptor pool finalize identity");
    auto diagnostic=g_view_debug.lower_bound({key,0});
    while(diagnostic!=g_view_debug.end()&&diagnostic->first.first==key)diagnostic=g_view_debug.erase(diagnostic);
    std::set<uint64_t> textures;for(const auto& [id,texture]:pool->textures)textures.insert(texture);
    for(const auto& [id,snapshot]:pool->snapshots)drop_snapshot(snapshot);
    for(auto texture:textures){auto registered=g_registered.find(texture);if(registered==g_registered.end())continue;auto& slots=registered->second;slots.erase(std::remove_if(slots.begin(),slots.end(),[key](const auto& slot){return slot.first==key;}),slots.end());if(slots.empty())g_registered.erase(registered);}
    note_replaced(key);defer_object(std::move(found->second));objects().erase(found);
    for(auto texture:textures)release_kept(texture);
}

// nvnTexturePoolRegisterTexture / RegisterImage(pool, int id, const NVNtexture*, const NVNtextureView*)
void TexturePoolRegister(CPU& c) {
    auto registration = NativeTextureRegistration::capture(c.x[2]);
    const ViewInfo view = read_view(c, c.x[3]);
    if(std::getenv("NX_VIEW_TARGET_DIAGNOSTIC")){
        RegisteredViewDebug debug;debug.source=registration.source_key();debug.snapshot=registration.snapshot_key();debug.view=c.x[3];
        if(debug.view){const auto output=scratch(c,4);st<uint32_t>(output,0);debug.target_set=(driver(c,"nvnTextureViewGetTarget",{debug.view,output})&1)!=0;debug.view_target=ld<uint32_t>(output);}
        std::lock_guard guard(objects_lock());const auto found=objects().find(debug.snapshot);const auto* texture=found==objects().end()?nullptr:dynamic_cast<Texture*>(found->second.get());
        if(texture){debug.target=texture->target;debug.width=texture->width;debug.height=texture->height;debug.depth=texture->depth;debug.format=texture->format;debug.memory=texture->memory;debug.storage=texture->storage_size;}
        g_view_debug[{c.x[0],uint32_t(c.x[1])}]=debug;
    }
    if (trace_textures()) {
        auto* texture = get<Texture>(registration.snapshot_key());
        log("nvn: captured pool registration id=%u texture=%llx size=%ux%u", uint32_t(c.x[1]),
            (unsigned long long)registration.source_key(), texture ? texture->width : 0, texture ? texture->height : 0);
    }
    registration.register_slot(c.x[0], uint32_t(c.x[1]), view);
}

void DescriptorPoolGetMemoryPool(CPU& c) {
    auto* d = get<DescriptorPool>(c.x[0]);
    c.x[0] = d ? d->pool : 0;
}

void DescriptorPoolGetMemoryOffset(CPU& c) {
    auto* d = get<DescriptorPool>(c.x[0]);
    c.x[0] = d ? d->offset : 0;
}

void DescriptorPoolGetSize(CPU& c) {
    auto* d = get<DescriptorPool>(c.x[0]);
    c.x[0] = d ? d->count : 0;
}

// nvnDeviceGetTextureHandle(device, int textureID, int samplerID): Maxwell's bindless handle, texture id in the
// low 20 bits and sampler id above (what the shaders' TEX instructions decode). Texel fetch: the texture id alone.
void DeviceGetTextureHandle(CPU& c) { c.x[0] = (c.x[1] & 0xFFFFF) | ((c.x[2] & 0xFFF) << 20); }
void DeviceGetTexelFetchHandle(CPU& c) { c.x[0] = c.x[1] & 0xFFFFF; }
void DeviceGetImageHandle(CPU& c) { c.x[0] = c.x[1] & 0xFFFFF; }

}  // namespace

NativeTextureRegistration NativeTextureRegistration::capture(uint64_t descriptor) {
    std::lock_guard guard(objects_lock());
    const uint64_t source = descriptor ? texture_identity_locked(descriptor) : 0;
    const uint64_t snapshot = source ? make_snapshot(source) : 0;
    if (source && !snapshot) throw std::invalid_argument("native texture registration lost resource identity");
    return NativeTextureRegistration(source, snapshot);
}

NativeTextureRegistration::~NativeTextureRegistration() {
    if (pending_ && snapshot_) { std::lock_guard guard(objects_lock()); drop_snapshot(snapshot_); }
}

void NativeTextureRegistration::register_slot(uint64_t pool, uint32_t id, const ViewInfo& view) {
    std::lock_guard guard(objects_lock());
    if (!pending_) throw std::invalid_argument("native texture registration already committed");
    auto object = objects().find(pool);
    auto* target = object == objects().end() ? nullptr : dynamic_cast<DescriptorPool*>(object->second.get());
    if (!target || id >= target->count) throw std::invalid_argument("native texture registration pool or slot");
    PoolEntry before;
    if (auto it = target->textures.find(id); it != target->textures.end()) before.has = true, before.texture = it->second;
    if (auto it = target->snapshots.find(id); it != target->snapshots.end()) before.snapshot = it->second;
    if (auto it = target->views.find(id); it != target->views.end()) before.has_view = true, before.view = it->second;
    if (view.swizzle) {
        if (auto it = objects().find(source_); it != objects().end())
            if (auto* texture = dynamic_cast<Texture*>(it->second.get())) texture->pool_swizzle = view.swizzle;
        if (auto it = objects().find(snapshot_); it != objects().end())
            if (auto* texture = dynamic_cast<Texture*>(it->second.get())) texture->pool_swizzle = view.swizzle;
    }
    note_pool_change(pool, id, before);
    target->textures[id] = source_;
    if (snapshot_) target->snapshots[id] = snapshot_; else target->snapshots.erase(id);
    if (view.base_level || view.levels || view.min_layer || view.layers || view.swizzle || view.format) target->views[id] = view;
    else target->views.erase(id);
    // The new slot now owns the captured reference, including self-registration.
    pending_ = false;
    if (before.snapshot) drop_snapshot(before.snapshot);
    if (source_) {
        auto& slots = g_registered[source_];
        const std::pair<uint64_t,uint32_t> slot{pool,id};
        if (std::find(slots.begin(),slots.end(),slot)==slots.end()) slots.push_back(slot);
    }
    if (before.texture && before.texture != source_) release_kept(before.texture);
}

NX_HLE("nvnMemoryPoolInitialize", MemoryPoolInitialize);
NX_HLE("nvnMemoryPoolFinalize", MemoryPoolFinalize);
NX_HLE("nvnMemoryPoolSetDebugLabel", MemoryPoolSetDebugLabel);
NX_HLE("nvnSamplerSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnTextureSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnProgramSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnCommandBufferSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnQueueSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnWindowSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnDeviceSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnSyncSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnEventSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnTexturePoolSetDebugLabel", ObjectSetDebugLabel);
NX_HLE("nvnSamplerPoolSetDebugLabel", ObjectSetDebugLabel);

NX_HLE("nvnMemoryPoolMap", MemoryPoolMap);
NX_HLE("nvnMemoryPoolMapVirtual", MemoryPoolMapVirtual);
NX_HLE("nvnTextureWriteTexels", TextureWriteTexels);
NX_HLE("nvnTextureWriteTexelsStrided", TextureWriteTexelsStrided);
NX_HLE("nvnTextureFlushTexels", TextureFlushTexels);
NX_HLE("nvnMemoryPoolGetBufferAddress", MemoryPoolGetBufferAddress);
NX_HLE("nvnMemoryPoolGetSize", MemoryPoolGetSize);
NX_HLE("nvnMemoryPoolGetFlags", MemoryPoolGetFlags);
NX_HLE("nvnMemoryPoolFlushMappedRange", MemoryPoolFlushMappedRange);
NX_HLE("nvnMemoryPoolInvalidateMappedRange", MemoryPoolInvalidateMappedRange);
NX_HLE("nvnBufferInitialize", BufferInitialize);
NX_HLE("nvnBufferSetDebugLabel", BufferSetDebugLabel);
NX_HLE("nvnBufferFinalize", BufferFinalize);
NX_HLE("nvnBufferMap", BufferMap);
NX_HLE("nvnBufferGetAddress", BufferGetAddress);
NX_HLE("nvnBufferGetSize", BufferGetSize);
NX_HLE("nvnBufferGetMemoryPool", BufferGetMemoryPool);
NX_HLE("nvnBufferGetMemoryOffset", BufferGetMemoryOffset);
NX_HLE("nvnBufferFlushMappedRange", BufferFlushMappedRange);
NX_HLE("nvnBufferInvalidateMappedRange", BufferInvalidateMappedRange);
NX_HLE("nvnTextureInitialize", TextureInitialize);
NX_HLE("nvnTextureFinalize", TextureFinalize);
NX_HLE("nvnTextureGetWidth", TextureGetWidth);
NX_HLE("nvnTextureGetHeight", TextureGetHeight);
NX_HLE("nvnTextureGetDepth", TextureGetDepth);
NX_HLE("nvnTextureGetFormat", TextureGetFormat);
NX_HLE("nvnTextureGetTarget", TextureGetTarget);
NX_HLE("nvnTextureGetLevels", TextureGetLevels);
NX_HLE("nvnTextureGetSamples", TextureGetSamples);
NX_HLE("nvnTextureGetFlags", TextureGetFlags);
NX_HLE("nvnTextureGetStride", TextureGetStride);
NX_HLE("nvnTextureGetMemoryPool", TextureGetMemoryPool);
NX_HLE("nvnTextureGetMemoryOffset", TextureGetMemoryOffset);
NX_HLE("nvnTextureGetStorageSize", TextureGetStorageSize);
NX_HLE("nvnTextureGetZCullStorageSize", TextureGetZCullStorageSize);
NX_HLE("nvnTextureGetDepthStencilMode", TextureGetDepthStencilMode);
NX_HLE("nvnSamplerPoolInitialize", DescriptorPoolInitialize);
NX_HLE("nvnTexturePoolInitialize", DescriptorPoolInitialize);
NX_HLE("nvnSamplerPoolFinalize", DescriptorPoolFinalize);
NX_HLE("nvnTexturePoolFinalize", DescriptorPoolFinalize);
NX_HLE("nvnTexturePoolRegisterTexture", TexturePoolRegister);
NX_HLE("nvnTexturePoolRegisterImage", TexturePoolRegister);
NX_HLE("nvnSamplerPoolGetMemoryPool", DescriptorPoolGetMemoryPool);
NX_HLE("nvnTexturePoolGetMemoryPool", DescriptorPoolGetMemoryPool);
NX_HLE("nvnSamplerPoolGetMemoryOffset", DescriptorPoolGetMemoryOffset);
NX_HLE("nvnTexturePoolGetMemoryOffset", DescriptorPoolGetMemoryOffset);
NX_HLE("nvnSamplerPoolGetSize", DescriptorPoolGetSize);
NX_HLE("nvnTexturePoolGetSize", DescriptorPoolGetSize);
NX_HLE("nvnDeviceGetTextureHandle", DeviceGetTextureHandle);
NX_HLE("nvnDeviceGetTexelFetchHandle", DeviceGetTexelFetchHandle);
NX_HLE("nvnDeviceGetImageHandle", DeviceGetImageHandle);

// Caller holds objects_lock shared or exclusive.
bool native_copied_target_key(uint64_t key){return (key & 0xF000000000000000ull) == kCopiedTarget;}
uint64_t native_texture_identity_locked(uint64_t key){return texture_identity_locked(key);}
// Caller holds objects_lock. Texture keys noted at `memory`, some of them perhaps dead or moved since.
const std::vector<uint64_t>& texture_keys_at_memory(uint64_t memory) {
    static const std::vector<uint64_t> none;
    const auto bucket = g_textures_by_memory.find(memory);
    return bucket == g_textures_by_memory.end() ? none : bucket->second.keys;
}
void texture_identity_log(uint64_t frames) {
    if (!perf::enabled() || !frames) return;
    log("texture-identity per frame: registry walks %llu, unmatched %llu",
        (unsigned long long)(g_identity_walks.exchange(0) / frames), (unsigned long long)(g_identity_missed.exchange(0) / frames));
}
void debug_registered_texture_view(uint64_t pool,uint32_t id){
    std::shared_lock guard(objects_lock());const auto found=g_view_debug.find({pool,id});
    if(found==g_view_debug.end()){log("native view diagnostic missing pool=%llx id=%x",(unsigned long long)pool,id);return;}
    const auto& d=found->second;
    log("native registered view pool=%llx id=%x source=%llx snapshot=%llx ptr=%llx target-set=%u view-target=%u base-target=%u size=%ux%ux%u format=%u memory=%llx storage=%llu",
        (unsigned long long)pool,id,(unsigned long long)d.source,(unsigned long long)d.snapshot,(unsigned long long)d.view,
        unsigned(d.target_set),d.view_target,d.target,d.width,d.height,d.depth,d.format,(unsigned long long)d.memory,(unsigned long long)d.storage);
}

}  // namespace nx::nvn

NX_HLE("nvnTextureCompare",nx::nvn::TextureCompare);
