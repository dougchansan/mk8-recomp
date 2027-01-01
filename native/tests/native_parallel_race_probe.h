// SPDX-License-Identifier: GPL-3.0-or-later
// Submits shaped like an 8-player race's, for the planner's own time and for its shortcuts: about 5,500 draws, each
// through two small lists recorded once and called again every frame (a material's state and textures, a mesh's
// streams), several programs, four uniform blocks, three vertex streams and three textures a draw, a texture slot
// nothing is bound to, conditional draws, and a hundred small inline updates. The lists are recorded and submitted
// through the NVN entry points, so call links, handles and fences are the real ones.
#pragma once
#include <functional>
#include <memory>
#include <thread>

#include "native_parallel_replay_probe.h"
#include "native_race_test_shaders.h"
#include "nvn/nvn_draw_context.h"
#include "nvn/nvn_plan_fast.h"

namespace native_parallel_probe {

struct RaceScene : Scene {
    static constexpr uint32_t kPrograms = 24, kMaterials = 700, kRaceMeshes = 400, kTextures = 400, kSamplers = 6;
    static constexpr uint64_t kCommandBytes = 32ull << 20, kFrameBytes = 4ull << 20, kPrerecorded = 8ull << 20;
    static constexpr uint32_t kLate = 900;  // a texture id registered and taken back again with `churn`
    uint64_t programs[kPrograms]{}, commands = 0, command_pool = 0, control = 0, buffer = 0, queue = 0, api_memory = 0;
    std::vector<uint64_t> textures, materials, meshes;
    std::unique_ptr<ShaderInfo> stages[kPrograms][2];
    bool churn = false;  // textures re-initialized and filled anew before every submit
    mutable uint64_t frame = 0;

    static uint64_t call(const char* name, std::initializer_list<uint64_t> args) {
        CPU api{};
        size_t k = 0;
        for (const uint64_t a : args) api.x[k++] = a;
        hle_lookup(name)(api);
        return api.x[0];
    }
    void fill_texture(uint64_t key, uint32_t seed) const {
        auto* region = reinterpret_cast<int32_t*>(api_memory);
        const int32_t area[] = {0, 0, 0, 16, 16, 1};
        std::memcpy(region, area, sizeof area);
        auto* texels = reinterpret_cast<uint32_t*>(api_memory + 64);
        for (uint32_t k = 0; k < 256; k++) texels[k] = (seed * 2654435761u + k * 0x01030507u) & 0x3f3f3f3fu;
        call("nvnTextureWriteTexels", {key, 0, api_memory, api_memory + 64});
    }
    static void make_texture(uint64_t key, uint32_t format) {
        auto& t = make<Texture>(key);
        t.target = 1, t.format = format, t.width = t.height = 16, t.depth = t.levels = t.samples = 1;
    }
    void put(Cmd::Op op, const std::function<void(Cmd&)>& set, const void* blob = nullptr, size_t size = 0) const {
        Cmd c{op};
        c.blob = UINT32_MAX;
        set(c), record(buffer, c, blob, size);
    }
    void begin_list(uint64_t offset, uint64_t size) const {
        call("nvnCommandBufferAddCommandMemory", {buffer, command_pool, offset, size});
        call("nvnCommandBufferAddControlMemory", {buffer, control, 4ull << 20});
        call("nvnCommandBufferBeginRecording", {buffer});
    }
    // Each run begins with the same textures, all new.
    void fill_memory(std::mt19937& rng) const {
        Scene::fill_memory(rng);
        if (!churn) return;
        frame = 0;
        for (uint32_t k = 0; k < kTextures; k++) replace_texture(textures[k], 0x25, k + 1);
        set_late(false, 0);
    }
    static void replace(uint64_t key) {
        std::lock_guard lock(objects_lock());
        note_replaced(key);
    }
    void replace_texture(uint64_t key, uint32_t format, uint32_t seed) const {
        replace(key), make_texture(key, format), fill_texture(key, seed);
    }
    // Slot kLate of the texture pool, as nvnTexturePoolRegisterTexture changes one.
    void set_late(bool on, uint64_t texture) const {
        std::lock_guard lock(objects_lock());
        auto& pool = *static_cast<DescriptorPool*>(objects().at(descriptors).get());
        PoolEntry before;
        if (const auto it = pool.textures.find(kLate); it != pool.textures.end()) before.has = true, before.texture = it->second;
        note_pool_change(descriptors, kLate, before);
        if (on) pool.textures[kLate] = texture;
        else pool.textures.erase(kLate);
    }
    uint64_t end_list() const { return call("nvnCommandBufferEndRecording", {buffer}); }

    void make_race(uint64_t device) {
        make_all(device);
        api_memory = alloc(65536), control = alloc(4ull << 20), commands = alloc(kCommandBytes);
        command_pool = alloc(256), buffer = alloc(4096), queue = alloc(4096);
        auto& pool = make<MemoryPool>(command_pool);
        pool.memory = commands, pool.size = kCommandBytes, pool.gpu = gpu_alloc(kCommandBytes), pool_register(&pool);
        require(call("nvnCommandBufferInitialize", {buffer, device}) == 1, "command buffer");
        std::memcpy(reinterpret_cast<void*>(api_memory), &device, 8);
        require(call("nvnQueueInitialize", {queue, api_memory}) == 1, "queue");
        for (uint32_t p = 0; p < kPrograms; p++) {
            for (uint32_t k = 0; k < 2; k++) {
                auto& s = *(stages[p][k] = std::make_unique<ShaderInfo>());
                s.hash = (k ? "authored-race-fragment-" : "authored-race-vertex-") + std::to_string(p);
                if (k) s.spirv.assign(std::begin(native_race_fragment), std::end(native_race_fragment));
                else s.spirv.assign(std::begin(native_race_vertex), std::end(native_race_vertex));
                require(reflect_spirv(s.spirv.data(), s.spirv.size(), s.refl), "race shader reflection");
                s.stage = s.refl.stage;
                s.masks_known = s.sampled_float_profile = true;
            }
            programs[p] = alloc(256);
            call("nvnProgramInitialize", {programs[p], device});
            set_program_stages(programs[p], {stages[p][0].get(), stages[p][1].get()});
        }
        auto& d = *get<DescriptorPool>(descriptors);
        d.count = 1024;
        for (uint32_t k = 0; k < kSamplers; k++) d.samplers[k].wrap[0] = k % 3, d.samplers[k].lod_bias = float(k / 3);
        for (uint32_t k = 0; k < kTextures; k++) {
            textures.push_back(alloc(256)), make_texture(textures[k], 0x25), fill_texture(textures[k], k + 1);
            d.textures[100 + k] = textures[k];
            if (k % 5 == 0) d.views[100 + k].swizzle = 0x05020304u;  // the slot's own view
        }
        std::mt19937 rng(11);
        auto pick = [&](uint32_t n) { return uint32_t(rng() % n); };
        uint64_t at = 0;
        auto next_list = [&](auto&& body) {
            constexpr uint64_t bytes = 4096;
            begin_list(at, bytes), at += bytes, body();
            return end_list();
        };
        for (uint32_t m = 0; m < kMaterials; m++)
            materials.push_back(next_list([&] {
                put(Cmd::BindProgram, [&](Cmd& c) { c.a[0] = programs[pick(kPrograms)]; });
                PolygonInfo polygon;
                polygon.mode = 2, polygon.offset_enables = pick(6) ? 0 : 4;
                put(Cmd::BindPolygonState, [](Cmd&) {}, &polygon, sizeof polygon);
                DepthStencilInfo depth;
                std::memset(static_cast<void*>(&depth), 0, sizeof depth);
                depth.depth_test = 1, depth.depth_write = uint8_t(pick(4) != 0), // Always or never: every draw of a pass has the same depth, and how the GPU rounds such ties varies.
                depth.depth_func = pick(9) ? 8 : 1;
                put(Cmd::BindDepthStencilState, [](Cmd&) {}, &depth, sizeof depth);
                ColorStateInfo color;
                std::memset(static_cast<void*>(&color), 0, sizeof color);
                color.blend_enable[0] = uint8_t(pick(5) == 0);
                put(Cmd::BindColorState, [](Cmd&) {}, &color, sizeof color);
                BlendTarget blend;
                blend.src_rgb = blend.src_a = 2, blend.dst_rgb = blend.dst_a = 1, blend.eq_rgb = blend.eq_a = 1;
                put(Cmd::BindBlendState, [](Cmd&) {}, &blend, sizeof blend);
                ChannelMaskInfo mask;
                std::fill_n(mask.mask, 8, uint8_t(pick(9) ? 15 : 7));
                put(Cmd::BindChannelMaskState, [](Cmd&) {}, &mask, sizeof mask);
                for (int slot = 0; slot < 4; slot++) {
                    uint64_t handle = 100 + pick(kTextures) + (uint64_t(pick(kSamplers)) << 20);
                    if (slot == 2 && pick(8) == 0) handle = 32 + kTargets - 1;  // what a pass drew
                    if (slot == 3) handle = pick(3) ? 0 : pick(4) ? handle : kLate;
                    put(Cmd::BindTexture, [&](Cmd& c) { c.i[0] = 1, c.i[1] = slot, c.a[0] = handle; });
                }
                const uint64_t block = gpu + (kBlockCount - 1 - pick(700)) * kBlock;
                put(Cmd::BindUniformBuffer, [&](Cmd& c) { c.i[0] = 1, c.a[0] = block, c.a[1] = 1024; });
            }));
        for (uint32_t m = 0; m < kRaceMeshes; m++)
            meshes.push_back(next_list([&] {
                VertexAttrib attribs[3];
                VertexStream streams[3];
                for (uint32_t k = 0; k < 3; k++) attribs[k].format = 0x2e, attribs[k].stream = k, streams[k].stride = 16;
                put(Cmd::BindVertexAttribs, [](Cmd& c) { c.n = 3; }, attribs, sizeof attribs);
                put(Cmd::BindVertexStreams, [](Cmd& c) { c.n = 3; }, streams, sizeof streams);
                const uint64_t from = gpu + kVertexAt + pick(kMeshes) * kMesh + pick(4) * 4096;
                for (int k = 0; k < 3; k++)
                    put(Cmd::BindVertexBuffer, [&](Cmd& c) { c.i[0] = k, c.a[0] = from + k * 16384, c.a[1] = 16384; });
            }));
        require(at <= kPrerecorded, "command memory");
    }

    // The frame's lists, recorded over those of four frames ago.
    std::vector<uint64_t> record_frame(std::mt19937& rng, const Shape& shape, bool first) const {
        auto pick = [&](uint32_t n) { return uint32_t(rng() % n); };
        const uint64_t from = kPrerecorded + (frame++ % 4) * kFrameBytes, lists_most = 48, bytes = kFrameBytes / lists_most & ~255ull;
        std::vector<uint64_t> handles;
        uint64_t at = from;
        auto next = [&] {
            if (at != from) handles.push_back(end_list());
            begin_list(at, bytes), at += bytes;
        };
        next();
        put(Cmd::SetTexturePool, [&](Cmd& c) { c.a[0] = descriptors; });
        put(Cmd::SetSamplerPool, [&](Cmd& c) { c.a[0] = descriptors; });
        put(Cmd::SetRenderEnable, [](Cmd& c) { c.n = 1; });
        put(Cmd::BindUniformBuffer, [&](Cmd& c) { c.i[0] = 1, c.i[1] = 1, c.a[0] = gpu + 4 * kBlock, c.a[1] = kBlock; });
        for (uint32_t k = 0; first && k < kTargets; k++) {
            put(Cmd::SetRenderTargets, [&](Cmd& c) { c.n = 1, c.a[0] = targets[k], c.a[8] = depth; });
            put(Cmd::ClearColor, [&](Cmd& c) { c.mask = 15, c.f[3] = 1; });
            put(Cmd::ClearDepthStencil, [&](Cmd& c) { c.mask = 1, c.f[0] = 1; });
        }
        const uint32_t passes = shape.big_passes + shape.small_passes, few = 2;
        const uint32_t many = (shape.draws - shape.small_passes * few) / shape.big_passes;
        uint32_t bigs = 0;
        for (uint32_t pass = 0; pass < passes; pass++) {
            const bool is_big = pass % (passes / shape.big_passes) == 0 && bigs < shape.big_passes;
            bigs += is_big;
            if (pass % (passes / 40 + 1) == passes / 40) next();
            const uint32_t target = pass % kTargets, clear = pick(3);
            put(Cmd::SetRenderTargets, [&](Cmd& c) { c.n = 1, c.a[0] = targets[target], c.a[8] = depth; });
            if (!clear) put(Cmd::ClearColor, [&](Cmd& c) { c.mask = 15, c.f[0] = 0.25f, c.f[3] = 1; });
            put(Cmd::SetViewport, [&](Cmd& c) { c.i[2] = c.i[3] = 64; });
            put(Cmd::SetScissor, [&](Cmd& c) { c.i[2] = c.i[3] = 64; });
            const uint32_t camera = pick(4);
            put(Cmd::BindUniformBuffer, [&](Cmd& c) { c.i[1] = 1, c.a[0] = gpu + camera * kBlock, c.a[1] = kBlock; });
            uint32_t material = 0;
            for (uint32_t k = 0; k < (is_big ? many : few); k++) {
                if (!k || pick(3)) {
                    material = pick(uint32_t(materials.size()));
                    put(Cmd::CallList, [&](Cmd& c) { c.a[0] = materials[material]; });
                    // Not the target being drawn: what that reads is up to the GPU, and differs from run to run.
                    if (target == kTargets - 1) put(Cmd::BindTexture, [](Cmd& c) { c.i[0] = 1, c.i[1] = 2, c.a[0] = 100; });
                }
                const uint32_t mesh = pick(uint32_t(meshes.size()));
                put(Cmd::CallList, [&](Cmd& c) { c.a[0] = meshes[mesh]; });
                const uint64_t object = gpu + 16 * kBlock + pick(8000) * 1024ull;
                put(Cmd::BindUniformBuffer, [&](Cmd& c) { c.a[0] = object, c.a[1] = pick(4) ? 256 : 1024; });
                if (pick(40) == 0) {
                    float data[4] = {float(pick(100)) / 100.0f, 0.5f, 0.25f, 0};
                    const uint64_t block = pick(11);
                    put(Cmd::UpdateUniformBuffer, [&](Cmd& c) { c.a[0] = gpu + block * kBlock, c.a[1] = kBlock, c.a[2] = 16; },
                        data, sizeof data);
                }
                const bool conditional = pick(12) == 0;
                if (conditional)
                    put(Cmd::SetRenderEnableConditional, [&](Cmd& c) { c.a[0] = gpu + kRecordsAt + pick(40) * 16, c.n = pick(2); });
                const uint32_t from_index = pick(512), count = pick(20), of = pick(kMeshes);
                const uint64_t index = gpu + kVertexAt + of * kMesh + kMesh - 4096 + from_index * 2;
                put(Cmd::DrawElements, [&](Cmd& c) { c.n = 4, c.mask = 1, c.a[0] = index, c.i[0] = 6 + int32_t(count) * 3, c.i[3] = 1; });
                if (conditional) put(Cmd::SetRenderEnable, [](Cmd& c) { c.n = 1; });
            }
        }
        handles.push_back(end_list());
        require(at <= from + kFrameBytes, "frame command memory");
        return handles;
    }

    // Textures re-initialized in place, and a slot empty in every other submit, as a game does between frames.
    void change_textures(std::mt19937& rng) const {
        for (uint32_t n = 0; n < 60; n++) {
            const uint64_t key = textures[rng() % textures.size()];
            const uint32_t format = rng() % 2 ? 0x25 : 0x38;
            replace_texture(key, format, uint32_t(rng()));
        }
        const uint64_t late = textures[rng() % textures.size()];
        set_late(rng() % 2, late);
    }
    std::vector<std::shared_ptr<CmdList>> submit(std::mt19937& rng, const Shape& shape, bool first) const {
        if (churn) change_textures(rng);
        std::vector<std::shared_ptr<CmdList>> lists;
        for (const uint64_t h : record_frame(rng, shape, first)) lists.push_back(command_list(h));
        return lists;
    }
};

// What the game's threads do to the registry while a frame is replayed: its lock taken alone some 180 times a frame, a
// part of them for a texture slot registered anew.
struct GameThread {
    std::atomic<bool> stop{false};
    std::thread thread;
    explicit GameThread(uint64_t pool) : thread([this, pool] {
        for (uint32_t n = 0; !stop.load(std::memory_order_relaxed); std::this_thread::sleep_for(std::chrono::milliseconds(1)))
            for (uint32_t k = 0; k < 12; k++, n++) {
                std::lock_guard lock(objects_lock());
                if (n % 4 == 0) note_pool_change(pool, 950 + n % 40, {});
            }
    }) {}
    ~GameThread() { stop = true, thread.join(); }
};

inline void race_ready() {
    std::lock_guard guard(gpu_lock());
    require(frame_begin(false) != VK_NULL_HANDLE, "device");
    frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, true);
}

// A slot empty when a replay first asks is asked again once something is registered in it, and only then need be.
inline void late_slot(const RaceScene& scene) {
    std::lock_guard guard(gpu_lock());
    scene.set_late(false, 0);
    ReplayScope replay(current_epoch());
    replay::DrawContext& ctx = replay::g_context;
    ctx.state.texture_pool = ctx.state.sampler_pool = scene.descriptors;
    for (auto& handle : ctx.state.textures[1]) handle = RaceScene::kLate;
    const std::vector<const ShaderInfo*> shaders{scene.stages[0][0].get(), scene.stages[0][1].get()};
    auto texture = [&] {
        replay::gather_textures(ctx, shaders);
        require(!ctx.textures.resolved.empty(), "the shader samples");
        return ctx.textures.resolved[0].texture;
    };
    require(texture() == 0 && texture() == 0, "an empty slot");
    {
        std::lock_guard lock(objects_lock());
        note_pool_change(scene.descriptors, 950, {});
    }
    require(texture() == 0, "another slot changed");
    scene.set_late(true, scene.textures[3]);
    require(texture() == scene.textures[3], "a slot registered during a replay");
}

// The view kept with a texture handle, within one replay: a new one comes back once views were destroyed, the texture
// has another image, the handle is sampled as another shape, or the handle's slot went to another handle.
inline void kept_view(const RaceScene& scene) {
    constexpr uint32_t kSlot = 902, kLayered = 903, kOthers = 910, kOtherSlots = 32;
    const uint64_t key = scene.textures[0], second = scene.textures[1], layered = scene.sources[0];
    std::lock_guard guard(gpu_lock());
    scene.replace_texture(key, 0x25, 1), scene.replace_texture(second, 0x25, 2);
    RaceScene::replace(layered), RaceScene::make_texture(layered, 0x25);
    get<Texture>(layered)->target = 4, get<Texture>(layered)->depth = 2;  // a 2D array
    {
        std::lock_guard lock(objects_lock());
        auto& pool = *static_cast<DescriptorPool*>(objects().at(scene.descriptors).get());
        auto set = [&](uint32_t id, uint64_t texture, uint32_t swizzle) {
            note_pool_change(scene.descriptors, id, {}), pool.textures[id] = texture, pool.views[id].swizzle = swizzle;
        };
        set(kSlot, key, 0x05020304u), set(kLayered, layered, 0x05020304u);
        for (uint32_t k = 0; k < kOtherSlots; k++) set(kOthers + k, key, 0x05040203u);  // the same texture, another view
    }
    const VkCommandBuffer cb = frame_begin(false);
    {
        ReplayScope replay(current_epoch());
        replay::DrawContext& ctx = replay::g_context;
        ctx.state = {};
        ctx.state.texture_pool = ctx.state.sampler_pool = scene.descriptors;
        ShaderInfo arrayed = *scene.stages[0][1];
        for (auto& b : arrayed.refl.bindings)
            if (b.set == 2) b.image.arrayed = true;
        std::vector<const ShaderInfo*> shaders{scene.stages[0][0].get(), scene.stages[0][1].get()};
        const ProgramLayout& layout = program_layout(shaders);
        auto gather = [&](uint64_t handle) -> const replay::ResolvedTexture& {
            for (auto& h : ctx.state.textures[1]) h = handle;
            replay::gather_textures(ctx, shaders);
            return ctx.textures.resolved.at(0);
        };
        auto built = [&] {
            replay::build_sets(cb, ctx, shaders, layout);
            return ctx.sets.building.images.at(0).imageView;
        };
        auto same_as_without = [&](VkImageView view, const char* what) {
            const replay::ResolvedTexture& r = ctx.textures.resolved.at(0);
            VkImageLayout at{};
            require(view && view == sampled_view(cb, r.texture, ctx.textures.bindings.at(0).second->image, &r.view, &at, true, r.object), what);
        };
        auto view_of = [&](uint64_t handle, const char* what) {
            gather(handle);
            const VkImageView view = built();
            same_as_without(view, what);
            return view;
        };
        const VkImageView first = view_of(kSlot, "a view");
        require(view_of(kSlot, "the view again") == first, "one view for one handle");

        // The handle of a destroyed view may be given out again, so what counts is that a view was made.
        uint64_t makes = rec::makes;
        forget_image_views(*get<Texture>(key)->image);
        gather(kSlot);
        const VkImageView after = built();
        require(rec::makes == makes + 1, "a view destroyed during a replay is made again");
        same_as_without(after, "the view made again");

        view_of(100 + 1, "another texture");  // gives it its image
        Texture& texture = *get<Texture>(key);
        const std::shared_ptr<GpuImage> own = texture.image;
        texture.image = get<Texture>(second)->image;
        require(view_of(kSlot, "the view of a replaced image") != after, "a texture given another image");
        texture.image = own;
        require(view_of(kSlot, "the view of the first image") == after, "a texture given its image back");

        const VkImageView flat = view_of(kLayered, "an array's first layer");
        shaders[1] = &arrayed;
        require(view_of(kLayered, "an array") != flat, "one handle sampled as two shapes");
        shaders[1] = scene.stages[0][1].get();

        // The table of handles is emptied when half full. Between a draw's lookups and its sets, another handle of the
        // same texture gets the slot; the view made for the draw must not become that handle's.
        if (const SampledViewMemo* memo = gather(kSlot).memo) {
            const replay::DrawTextures draw = ctx.textures;
            uint64_t other = 0;
            for (uint32_t n = 0; !other && n < kOtherSlots * 4096; n++) {
                const uint64_t handle = kOthers + n % kOtherSlots + (uint64_t(n / kOtherSlots) << 20);
                if (gather(handle).memo == memo) other = handle;
            }
            require(other != 0, "a handle that takes the slot");
            ctx.textures = draw;
            same_as_without(built(), "a draw whose handle lost its slot");
            require(gather(other).memo == memo, "the slot stays the other handle's");
            same_as_without(built(), "the handle that took the slot");
            view_of(kSlot, "the first handle, looked up anew");
        }
    }
    frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, true);
}

// The race's submits with every shortcut of nvn_plan_fast.h off, serially, against all of them on, with 0 to 4 workers,
// and each of them alone.
inline int race_compare(uint64_t device) {
    race_ready();
    rec::install();
    RaceScene& scene = *new RaceScene;
    scene.make_race(device);
    scene.churn = true;
    const Shape shape{1500, 6, 80, false, true};
    size_t checked = 0, draws = 0;
    g_plan_slow = ~0u;
    run(scene, 0, 1, 4, shape);  // pipelines made
    for (uint32_t seed = 1; seed <= 4; seed++) {
        g_plan_slow = ~0u;
        const Result serial = run(scene, 0, seed, 5, shape);
        for (const auto& n : serial.stream) draws += n.what[0] == 'd';
        auto same = [&](uint32_t slow, uint32_t workers) {
            g_plan_slow = slow;
            const Result r = run(scene, workers, seed, 5, shape);
            require_same(r, serial, seed, workers);
            checked += r.stream.size();
        };
        for (const uint32_t workers : {0u, 1u, 2u, 4u}) same(0, workers);
        for (uint32_t one = 1; seed == 1 && one <= kPlanFlat; one <<= 1) same(~one, 2);
    }
    for (const uint32_t slow : {~0u, 0u}) g_plan_slow = slow, late_slot(scene), kept_view(scene);
    parallel::log_stats();
    parallel::set_workers(0);
    require(draws > 20000, "enough draws");
    std::printf("native parallel race: %zu commands compared, %zu draws a round, streams, memory and images equal PASS\n",
                checked, draws);
    return 0;
}

// Time of nvnQueueSubmitCommands, which replays the frame before it returns; the GPU's and the recording's are left out.
inline int race_bench(uint64_t device, uint32_t workers, uint32_t frames) {
    race_ready();
    RaceScene& scene = *new RaceScene;
    scene.make_race(device);
    parallel::set_workers(workers);
    const Shape shape{5500, 11, 500, false, false};
    std::mt19937 rng(7);
    scene.fill_memory(rng);
    std::vector<double> ms;
    auto* handles = reinterpret_cast<uint64_t*>(scene.api_memory);
    GameThread game(scene.descriptors);
    for (uint32_t k = 0; k < frames; k++) {
        const auto lists = scene.record_frame(rng, shape, k == 0);
        std::copy(lists.begin(), lists.end(), handles);
        const uint64_t t0 = plat::monotonic_ns();
        RaceScene::call("nvnQueueSubmitCommands", {scene.queue, lists.size(), scene.api_memory});
        ms.push_back(double(plat::monotonic_ns() - t0) / 1e6);
        std::lock_guard guard(gpu_lock());
        frame_wait_all();
    }
    parallel::log_stats();
    ms.erase(ms.begin(), ms.begin() + std::min<size_t>(ms.size() / 4, 20));  // pipelines and textures being made
    std::sort(ms.begin(), ms.end());
    std::printf("race: %u workers, submit median %.3f ms, tenth %.3f, fastest %.3f\n", workers, ms[ms.size() / 2],
                ms[ms.size() / 10], ms[0]);
    return 0;
}

}  // namespace native_parallel_probe
