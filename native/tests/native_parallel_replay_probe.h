// SPDX-License-Identifier: GPL-3.0-or-later
// NX_PARALLEL_REPLAY against the serial replay, on this machine's device: the same submits (draws over several targets,
// inline uniform updates, one block of memory under two GPU addresses, counter reports and reads of them, conditional
// draws, whole and masked clears) are replayed serially and with workers. The command streams (native_stream_recorder.h),
// the images and guest memory must be equal.
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <random>
#include <stdexcept>
#include <vector>

#include "native_parallel_test_shaders.h"
#include "native_program_stages.h"
#include "native_stream_recorder.h"
#include "nvn/nvn_draw_state.h"
#include "nvn/nvn_parallel.h"
#include "platform.h"

namespace nx::nvn {
void gpu_submit(const std::vector<std::shared_ptr<CmdList>>&, std::shared_ptr<const DeferredValues>);
}

namespace native_parallel_probe {
using namespace nx;
using namespace nx::nvn;
namespace rec = stream_recorder;

inline void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(std::string("parallel replay probe: ") + what);
}

constexpr uint64_t kBlockCount = 3000, kBlock = 4096, kVertexAt = kBlockCount * kBlock, kMeshes = 64, kMesh = 65536;
constexpr uint64_t kRecordsAt = kVertexAt + kMeshes * kMesh, kRecords = 64, kPool = kRecordsAt + 65536;
constexpr uint32_t kTargets = 4, kSources = 8;

struct Shape {
    uint32_t draws, big_passes, small_passes;
    bool odd;    // updates, reports, masked clears
    // Draws and conditions read the reported counters. When an earlier submit's reach guest memory is up to the GPU, in
    // the serial replay too, so each submit then waits for the one before; else they overlap, and retire in mid-replay.
    bool reads;
};

struct Scene {
    uint64_t memory = 0, gpu = 0, alias = 0, program = 0, descriptors = 0;
    uint64_t targets[kTargets]{}, depth = 0, sources[kSources]{};
    ShaderInfo vertex, fragment;

    static uint64_t alloc(uint64_t bytes) {
        const auto p = kernel_alloc(bytes, 65536);
        vm_set(p, bytes, kMemHeap, 3), std::memset(reinterpret_cast<void*>(p), 0, bytes);
        return p;
    }
    void make_all(uint64_t device) {
        vertex.hash = "authored-parallel-vertex", fragment.hash = "authored-parallel-fragment";
        vertex.spirv.assign(std::begin(native_parallel_vertex), std::end(native_parallel_vertex));
        fragment.spirv.assign(std::begin(native_parallel_fragment), std::end(native_parallel_fragment));
        for (auto* s : {&vertex, &fragment}) {
            require(reflect_spirv(s->spirv.data(), s->spirv.size(), s->refl), "shader reflection");
            s->stage = s->refl.stage;
        }
        memory = alloc(kPool);
        const auto pool_key = alloc(256), alias_key = alloc(256);
        auto& pool = make<MemoryPool>(pool_key);
        pool.memory = memory, pool.size = kPool, pool.gpu = gpu = gpu_alloc(kPool), pool_register(&pool);
        auto& second = make<MemoryPool>(alias_key);
        second.size = kVertexAt, second.gpu = alias = gpu_alloc(kVertexAt), pool_register(&second);
        second.mappings[0] = {pool_key, 0, kVertexAt};
        require(replay::guest_bytes(alias + 4096) == replay::guest_bytes(gpu + 4096), "one block at two GPU addresses");
        auto texture = [&](uint32_t format, uint32_t size) {
            const auto key = alloc(256);
            auto& t = make<Texture>(key);
            t.target = 1, t.format = format, t.width = t.height = size, t.depth = t.levels = t.samples = 1;
            return key;
        };
        for (auto& t : targets) t = texture(0x25, 64);
        depth = texture(0x34, 64);
        for (auto& t : sources) t = texture(0x25, 16);
        descriptors = alloc(256);
        auto& d = make<DescriptorPool>(descriptors);
        d.count = 64, d.samplers[0] = SamplerInfo{};
        for (uint32_t k = 0; k < kSources; k++) d.textures[16 + k] = sources[k];
        for (uint32_t k = 0; k < kTargets; k++) d.textures[32 + k] = targets[k];
        program = alloc(256);
        CPU api{};
        api.x[0] = program, api.x[1] = device;
        hle_lookup("nvnProgramInitialize")(api);
        require(api.x[0] == 1, "program");
        set_program_stages(program, {&vertex, &fragment});
    }
    float* at(uint64_t offset) const { return reinterpret_cast<float*>(memory + offset); }
    void fill_memory(std::mt19937& rng) const {
        for (uint64_t k = 0; k < kVertexAt / 4; k++) at(0)[k] = float(rng() % 1000) / 1000.0f - 0.5f;
        for (uint64_t k = kVertexAt / 4; k < kRecordsAt / 4; k++) at(0)[k] = float(rng() % 4000) / 1000.0f - 2.0f;
        for (uint64_t m = 0; m < kMeshes; m++) {  // the last 4 KB of a mesh: 16-bit indices
            auto* index = reinterpret_cast<uint16_t*>(memory + kVertexAt + m * kMesh + kMesh - 4096);
            for (uint32_t k = 0; k < 2048; k++) index[k] = uint16_t(rng() % 1024);
        }
        std::memset(at(kRecordsAt), 0, kPool - kRecordsAt);
    }

    template <typename T>
    static void blob(CmdList& l, Cmd c, const T* p, size_t n) {
        c.blob = uint32_t(l.blobs.size());
        l.blobs.emplace_back(n * sizeof(T));
        std::memcpy(l.blobs.back().data(), p, n * sizeof(T));
        l.cmds.push_back(c);
    }
    std::vector<std::shared_ptr<CmdList>> submit(std::mt19937& rng, const Shape& shape, bool first) const {
        auto pick = [&](uint32_t n) { return uint32_t(rng() % n); };
        std::vector<std::shared_ptr<CmdList>> lists{std::make_shared<CmdList>()};
        auto put = [&](Cmd::Op op, auto&& set) {
            Cmd c{op};
            c.blob = UINT32_MAX;  // none
            set(c), lists.back()->cmds.push_back(c);
        };
        auto uniform = [&](int stage) {
            uint64_t from = shape.reads && pick(24) == 0 ? gpu + kRecordsAt + pick(8) * 256
                                                       : (pick(4) ? gpu : alias) + pick(kBlockCount) * kBlock;
            const int index = stage ? 0 : int(pick(2));
            put(Cmd::BindUniformBuffer, [&](Cmd& c) { c.i[0] = stage, c.i[1] = index, c.a[0] = from, c.a[1] = kBlock; });
        };
        auto mesh = [&] {
            const uint64_t from = gpu + kVertexAt + pick(kMeshes) * kMesh;
            put(Cmd::BindVertexBuffer, [&](Cmd& c) { c.a[0] = from, c.a[1] = 16384; });
        };
        auto source = [&] {
            const uint32_t id = pick(6) ? 16 + pick(kSources) : 32 + pick(kTargets);
            put(Cmd::BindTexture, [&](Cmd& c) { c.i[0] = 1, c.a[0] = id; });
        };
        put(Cmd::BindProgram, [&](Cmd& c) { c.a[0] = program; });
        put(Cmd::SetTexturePool, [&](Cmd& c) { c.a[0] = descriptors; });
        put(Cmd::SetSamplerPool, [&](Cmd& c) { c.a[0] = descriptors; });
        VertexAttrib attrib;
        attrib.format = 0x2e;
        VertexStream stream;
        stream.stride = 16;
        Cmd a{Cmd::BindVertexAttribs}, s{Cmd::BindVertexStreams};
        a.n = s.n = 1;
        blob(*lists.back(), a, &attrib, 1), blob(*lists.back(), s, &stream, 1);
        PolygonInfo polygon;
        polygon.mode = 2;
        blob(*lists.back(), Cmd{Cmd::BindPolygonState}, &polygon, 1);
        put(Cmd::SetRenderEnable, [](Cmd& c) { c.n = 1; });
        for (int k = 0; k < 2; k++)
            put(Cmd::BindUniformBuffer, [&](Cmd& c) { c.i[1] = k, c.a[0] = gpu + k * kBlock, c.a[1] = kBlock; });
        uniform(1), mesh(), source();
        if (shape.odd) put(Cmd::ResetCounter, [](Cmd& c) { c.n = 1; });
        for (uint32_t k = 0; first && k < kTargets; k++) {  // what the last run left
            put(Cmd::SetRenderTargets, [&](Cmd& c) { c.n = 1, c.a[0] = targets[k], c.a[8] = depth; });
            put(Cmd::ClearColor, [&](Cmd& c) { c.mask = 15, c.f[3] = 1; });
            put(Cmd::ClearDepthStencil, [&](Cmd& c) { c.mask = 1, c.f[0] = 1; });
        }
        const uint32_t passes = shape.big_passes + shape.small_passes;
        const uint32_t few = 2, many = (shape.draws - shape.small_passes * few) / shape.big_passes;
        uint32_t bigs = 0;
        for (uint32_t pass = 0; pass < passes; pass++) {
            const bool is_big = pass % (passes / shape.big_passes) == 0 && bigs < shape.big_passes;
            bigs += is_big;
            if (pass % 40 == 39) lists.push_back(std::make_shared<CmdList>());
            const uint32_t target = pass % kTargets, with_depth = pick(3), clear = pick(3), channel = pick(3);
            put(Cmd::SetRenderTargets, [&](Cmd& c) { c.n = 1, c.a[0] = targets[target], c.a[8] = with_depth ? depth : 0; });
            if (!clear) put(Cmd::ClearColor, [&](Cmd& c) { c.mask = 15, c.f[channel] = 0.25f, c.f[3] = 1; });
            for (uint32_t k = 0; k < (is_big ? many : few); k++) {
                const uint32_t what = pick(8);
                if (what < 5) uniform(int(what & 1));
                if (what == 2) source();
                if (what == 3) mesh();
                if (what == 4) uniform(0);
                if (pick(12) == 0) {
                    ChannelMaskInfo mask;
                    std::fill_n(mask.mask, 8, uint8_t(pick(4) ? 15 : 1 + pick(14)));
                    blob(*lists.back(), Cmd{Cmd::BindChannelMaskState}, &mask, 1);
                }
                if (pick(16) == 0) {
                    DepthStencilInfo d;
                    std::memset(static_cast<void*>(&d), 0, sizeof d);  // pipelines are looked up by its bytes, gaps included
                    d.depth_test = uint8_t(pick(2)), d.depth_write = uint8_t(pick(2)), d.depth_func = 1 + pick(8);
                    blob(*lists.back(), Cmd{Cmd::BindDepthStencilState}, &d, 1);
                }
                const uint32_t x = pick(16), y = pick(16), z = pick(4), w = pick(256);
                if (pick(20) == 0)
                    put(z & 1 ? Cmd::SetViewport : Cmd::SetScissor,
                        [&](Cmd& c) { c.i[0] = int32_t(x), c.i[1] = int32_t(y), c.i[2] = c.i[3] = 48; });
                if (pick(20) == 0) put(Cmd::SetStencilRef, [&](Cmd& c) { c.n = w, c.mask = 1 + x % 3; });
                if (pick(20) == 0) put(Cmd::SetBlendColor, [&](Cmd& c) { c.f[z] = 0.5f; });
                if (pick(20) == 0) put(Cmd::SetPolygonOffsetClamp, [&](Cmd& c) { c.f[0] = float(x % 3), c.f[1] = float(y % 3); });
                if (shape.odd) odd(rng, *lists.back(), shape.reads);
                const uint32_t from = pick(512), count = pick(300), of = pick(kMeshes);
                if (pick(2)) {
                    put(Cmd::DrawArrays, [&](Cmd& c) { c.n = 4, c.i[0] = int32_t(from), c.i[1] = 3 + int32_t(z) * 3, c.i[3] = 1; });
                } else {
                    const uint64_t index = gpu + kVertexAt + of * kMesh + kMesh - 4096 + from * 2;
                    put(Cmd::DrawElements, [&](Cmd& c) { c.n = 4, c.mask = 1, c.a[0] = index, c.i[0] = 6 + int32_t(count) * 3, c.i[3] = 1; });
                }
            }
        }
        return lists;
    }
    void odd(std::mt19937& rng, CmdList& list, bool reads) const {
        auto pick = [&](uint32_t n) { return uint32_t(rng() % n); };
        if (pick(10) == 0) {  // mostly the same few blocks, sometimes one no update met before
            std::vector<float> data(64);
            for (float& f : data) f = float(pick(1000)) / 1000.0f;
            Cmd c{Cmd::UpdateUniformBuffer};
            const uint32_t block = pick(3) ? pick(11) : pick(kBlockCount);
            c.a[0] = (pick(2) ? gpu : alias) + block * kBlock, c.a[1] = kBlock;
            blob(list, c, data.data(), data.size());
        }
        if (reads && pick(12) == 0) {
            Cmd c{Cmd::SetRenderEnable};
            c.n = 1;
            if (pick(3)) c.op = Cmd::SetRenderEnableConditional, c.a[0] = gpu + kRecordsAt + pick(kRecords - 1) * 16, c.n = pick(2);
            list.cmds.push_back(c);
        }
        if (pick(90) == 0) {
            Cmd c{Cmd::ReportCounter};
            c.n = 1, c.a[0] = gpu + kRecordsAt + pick(kRecords) * 16;
            list.cmds.push_back(c);
        }
        if (pick(40) == 0) {
            Cmd c{Cmd::ClearColor};
            c.mask = 1 + pick(14), c.f[0] = c.f[1] = 0.75f;
            list.cmds.push_back(c);
        }
    }
};

inline uint64_t image_hash(const Scene& scene) {
    static const auto region = Scene::alloc(24), out = Scene::alloc(64 * 64 * 4);
    const int32_t area[] = {0, 0, 0, 64, 64, 1};
    std::memcpy(reinterpret_cast<void*>(region), area, sizeof area);
    rec::Hash h;
    for (uint64_t t : scene.targets) {
        CPU api{};
        api.x[0] = t, api.x[2] = region, api.x[3] = out;
        hle_lookup("nvnTextureReadTexels")(api);
        h.bytes(reinterpret_cast<void*>(out), 64 * 64 * 4);
    }
    return h.v;
}

struct Result {
    std::vector<rec::Note> stream;
    size_t barriers = 0;  // counted instead of compared (other_barriers)
    uint64_t images = 0;
    std::vector<uint64_t> memory;
};

// NX_PASS_BARRIER_LATE=1: planned submits wait at other places than serial ones by design. All other commands, the
// memory and the images still have to be equal.
inline bool other_barriers() {
    const char* e = std::getenv("NX_PASS_BARRIER_LATE");
    return e && e[0] == '1';
}

// The same submits from the same guest memory.
template <typename S>
Result run(const S& scene, uint32_t workers, uint32_t seed, uint32_t submits, const Shape& shape) {
    std::mt19937 rng(seed);
    scene.fill_memory(rng);
    {
        std::lock_guard guard(gpu_lock());
        frame_wait_all();
        parallel::set_workers(workers);
        replay::g_state = {};
        std::memset(static_cast<void*>(&replay::g_state.depth), 0, sizeof replay::g_state.depth);  // its gaps too
        rec::Guard lock(rec::lock);
        rec::stream.clear(), rec::most_buffers = 0;
        rec::made.clear(), rec::makes = 0;
    }
    for (uint32_t k = 0; k < submits; k++) {
        for (int n = 0; n < 200; n++) scene.at(rng() % (kVertexAt / 4) * 4)[0] = 0.125f;  // the game's own writes
        const auto lists = scene.submit(rng, shape, k == 0);
        {
            std::lock_guard guard(gpu_lock());
            if (shape.reads) frame_wait_all();
            const Upload u = upload_alloc(16, 16);
            rec::Guard lock(rec::lock);
            rec::ring = u.buffer, rec::ring_ptr = u.ptr - u.offset;
            rec::gpu_written.clear(), rec::place_numbers.clear();
        }
        gpu_submit(lists, {});
    }
    Result r;
    {
        std::lock_guard guard(gpu_lock());
        frame_wait_all();
        rec::Guard lock(rec::lock);
        r.stream = std::move(rec::stream), rec::stream = {};
        require(workers ? rec::most_buffers > 3 : rec::most_buffers == 1, "command buffers per part");
        require(rec::unset == 0, "a draw's pipeline reads state its command buffer never set");
    }
    if (other_barriers()) r.barriers = std::erase_if(r.stream, [](const rec::Note& n) { return !std::strcmp(n.what, "barrier"); });
    r.images = image_hash(scene);
    // With overlapping submits the serial replay itself now and then counts other samples from equal streams (seen in 2
    // of 5 runs without any worker), so the counters' values are compared only where submits wait for each other.
    if (!shape.reads) std::memset(scene.at(kRecordsAt), 0, kRecords * 16);
    r.memory.resize(kPool / 8), std::memcpy(r.memory.data(), scene.at(0), kPool);
    return r;
}

inline void require_same(const Result& r, const Result& serial, uint32_t seed, uint32_t workers) {
    // Lighter waits count too; passes that all share a target need as many as before. Without workers nothing changes.
    if (other_barriers())
        require(workers ? r.barriers && r.barriers <= serial.barriers : r.barriers == serial.barriers, "the number of waits");
    const size_t n = std::min(r.stream.size(), serial.stream.size());
    for (size_t k = 0; k < n; k++)
        if (std::strcmp(r.stream[k].what, serial.stream[k].what) || r.stream[k].hash != serial.stream[k].hash) {
            std::printf("seed %u workers %u: command %zu of %zu is \"%s\", serially \"%s\"\n", seed, workers, k, n,
                        r.stream[k].what, serial.stream[k].what);
            require(false, "the command streams differ");
        }
    require(r.stream.size() == serial.stream.size(), "one stream is longer");
    const auto at = std::mismatch(r.memory.begin(), r.memory.end(), serial.memory.begin());
    if (at.first != r.memory.end()) {
        std::printf("seed %u workers %u: guest memory at %llx is %llx, serially %llx\n", seed, workers,
                    (unsigned long long)(at.first - r.memory.begin()) * 8, (unsigned long long)*at.first,
                    (unsigned long long)*at.second);
        require(false, "guest memory differs");
    }
    if (r.images != serial.images) std::printf("seed %u workers %u: the images differ\n", seed, workers);
    require(r.images == serial.images, "the images differ");
}

inline int compare(uint64_t device) {
    {
        std::lock_guard guard(gpu_lock());
        require(frame_begin(false) != VK_NULL_HANDLE, "device");
        frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, true);
    }
    rec::install();
    Scene& scene = *new Scene;
    scene.make_all(device);
    run(scene, 0, 1, 8, {900, 6, 60, true, true});  // textures uploaded, pipelines made
    size_t checked = 0, draws = 0;
    for (uint32_t seed = 1; seed <= 6; seed++) {
        const Shape shape{900, 6, 60, true, seed % 2 == 1};
        const Result serial = run(scene, 0, seed, 8, shape);
        for (const auto& n : serial.stream) draws += n.what[0] == 'd';
        for (uint32_t workers : {1u, 2u, 4u, 16u}) {
            const Result r = run(scene, workers, seed, 8, shape);
            require_same(r, serial, seed, workers);
            if (other_barriers()) require(r.barriers < serial.barriers, "fewer waits here");
            checked += r.stream.size();
        }
    }
    parallel::log_stats();
    parallel::set_workers(0);
    require(draws > 20000, "enough draws");
    std::printf("native parallel replay: %zu commands compared, %zu draws for each worker count, streams, memory and images "
                "equal PASS\n", checked, draws);
    return 0;
}

// Wall time of gpu_submit for a submit shaped like an 8-player race's: about 5,000 draws, most of them in 11 passes.
inline int bench(uint64_t device) {
    Scene& scene = *new Scene;
    scene.make_all(device);
    const Shape shape{5000, 11, 340, false, false};
    for (uint32_t workers : {0u, 0u, 1u, 2u, 3u, 4u, 6u, 8u, 0u}) {
        std::mt19937 rng(7);
        scene.fill_memory(rng);
        parallel::set_workers(workers);
        std::vector<double> ms;
        uint64_t bytes = 0;
        for (uint32_t k = 0; k < 40; k++) {
            const auto lists = scene.submit(rng, shape, k == 0);
            const uint64_t t0 = plat::monotonic_ns();
            gpu_submit(lists, {});
            ms.push_back(double(plat::monotonic_ns() - t0) / 1e6);
            std::lock_guard guard(gpu_lock());
            bytes = frame_upload_used(), frame_wait_all();  // the GPU's time is not measured
        }
        std::sort(ms.begin(), ms.end());
        std::printf("workers %u: gpu_submit median %.2f ms, fastest %.2f, %.1f MB uploaded\n", workers, ms[20], ms[0],
                    double(bytes) / 1e6);
        parallel::log_stats();
    }
    parallel::set_workers(0);
    return 0;
}
}  // namespace native_parallel_probe
