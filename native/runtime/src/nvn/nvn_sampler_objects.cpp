// NVN samplers (docs/NVN.md, N4; restored in docs/nvn/DEBUG.md #50: commit c41b534 replaced this file with the
// sampler cache, and every texture sampled with SamplerInfo{} since: nearest, clamp, mip 0, shadow compare ALWAYS).
// Sampler objects and sampler-pool entries, decoded into SamplerInfo from the
// builder through the SDK driver's getters. The sampler objects' own getters (nvnSamplerGetMinMagFilter, ... the
// game reads them back) answer from the decoded state. Getter shapes from the game's call sites:
//   GetMinMagFilter(s, &min, &mag)   GetWrapMode(s, &s, &t, &r)   GetLodClamp(s, &min, &max)   GetLodBias(s) -> float
//   GetCompare(s, &mode, &func)      GetBorderColor(s, float[4])  GetMaxAnisotropy(s) -> float
//   GetReductionFilter(s) -> enum
#include <cstdlib>
#include <atomic>
#include <algorithm>
#include <cstring>

#include "nvn.h"
#include "native_guest_span.h"
#include "sdk53_sampler_descriptor.h"
#include "sdk53_sampler_values.h"
#include "native_device.h"

namespace nx::nvn {

namespace {

struct Sampler : Object {
    SamplerInfo info;
};

SamplerInfo decode_builder(CPU& c, uint64_t b) {
    SamplerInfo s;
    uint64_t tmp = scratch(c, 32);
    driver(c, "nvnSamplerBuilderGetMinMagFilter", {b, tmp, tmp + 4});
    s.min_filter = ld<uint32_t>(tmp), s.mag_filter = ld<uint32_t>(tmp + 4);
    driver(c, "nvnSamplerBuilderGetWrapMode", {b, tmp, tmp + 4, tmp + 8});
    for (int k = 0; k < 3; k++) s.wrap[k] = ld<uint32_t>(tmp + 4 * k);
    driver(c, "nvnSamplerBuilderGetLodClamp", {b, tmp, tmp + 4});
    s.lod_min = ld<float>(tmp), s.lod_max = ld<float>(tmp + 4);
    s.lod_bias = guest_call_f(c, real_proc(c, "nvnSamplerBuilderGetLodBias"), {b});
    driver(c, "nvnSamplerBuilderGetCompare", {b, tmp, tmp + 4});
    s.compare_mode = ld<uint32_t>(tmp), s.compare_func = ld<uint32_t>(tmp + 4);
    driver(c, "nvnSamplerBuilderGetBorderColor", {b, tmp});
    std::memcpy(s.border, reinterpret_cast<const void*>(tmp), 16);
    s.max_anisotropy = guest_call_f(c, real_proc(c, "nvnSamplerBuilderGetMaxAnisotropy"), {b});
    s.reduction = uint32_t(driver(c, "nvnSamplerBuilderGetReductionFilter", {b}));
    return s;
}

void log_sampler(const SamplerInfo& s) {
    static const bool on = std::getenv("NX_NVN_STATES") != nullptr;
    if (on)
        log("nvn state sampler: filter %u/%u wrap %u %u %u lod %g..%g bias %g compare %u/%u aniso %g reduction %u",
            s.min_filter, s.mag_filter, s.wrap[0], s.wrap[1], s.wrap[2], double(s.lod_min), double(s.lod_max),
            double(s.lod_bias), s.compare_mode, s.compare_func, double(s.max_anisotropy), s.reduction);
}

void SamplerInitialize(CPU& c) {  // NVNboolean (NVNsampler*, const NVNsamplerBuilder*)
    uint64_t guest = c.x[0], builder = c.x[1];
    if (!native_guest_span(guest, 0x60, 3) || !native_guest_span(builder, 0x50, 1)) { c.x[0] = 0; return; }
    SamplerInfo info = decode_builder(c, builder);
    // SDK 53 initializes the public descriptor with a zero prefix and the builder bytes.
    uint8_t descriptor[0x60]{};
    std::memcpy(descriptor + 8, reinterpret_cast<const void*>(builder), 0x50);
    std::memcpy(reinterpret_cast<void*>(guest), descriptor, sizeof descriptor);
    make<Sampler>(guest).info = info;
    log_sampler(info);
    c.x[0] = 1;
}

void SamplerCompare(CPU& c) {
    if (!native_guest_span(c.x[0], 0x50, 1) || !native_guest_span(c.x[1], 0x50, 1))
        fatal("sampler comparison descriptor is unreadable");
    c.x[0] = sdk53_sampler_descriptors_equal(
        {reinterpret_cast<const uint8_t*>(c.x[0]), 0x50},
        {reinterpret_cast<const uint8_t*>(c.x[1]), 0x50});
}

void SamplerFinalize(CPU& c) { destroy(c.x[0]); }

void register_info(uint64_t pool, uint32_t id, const SamplerInfo& info) {
    if (auto* d = get<DescriptorPool>(pool)) {
        std::lock_guard lk(objects_lock());
        // A replay in flight resolves the slot as of its mark (nvn_incarnation.cpp): a changed sampler keeps the
        // one it replaces (re-registering the same sampler every frame records nothing).
        SamplerSlot before;
        if (auto it = d->samplers.find(id); it != d->samplers.end()) before.has = true, before.info = it->second;
        if (!before.has || std::memcmp(&before.info, &info, sizeof info) != 0) note_sampler_change(pool, id, before);
        d->samplers[id] = info;
    }
}

SamplerInfo info_of(uint64_t guest);
void RegisterSampler(CPU& c) {  // Descriptor values may be copied independently of the original object.
    const auto* pool=get<DescriptorPool>(c.x[0]);if(!pool||c.x[1]>=pool->count)throw std::invalid_argument("native sampler pool registration range");
    register_info(c.x[0],uint32_t(c.x[1]),info_of(c.x[2]));
}

void RegisterSamplerBuilder(CPU& c) {  // (NVNsamplerPool*, int id, const NVNsamplerBuilder*)
    SamplerInfo info = decode_builder(c, c.x[2]);
    register_info(c.x[0], uint32_t(c.x[1]), info);
}

SamplerInfo info_of(uint64_t guest) {
    if(auto* sampler=get<Sampler>(guest))return sampler->info;
    if(!native_guest_span(guest,0x50,1))throw std::invalid_argument("native sampler descriptor is unreadable");
    const auto values=sdk53_sampler_values({reinterpret_cast<const uint8_t*>(guest),0x50});
    if(!native_device_alive(values.device))throw std::invalid_argument("native sampler descriptor device is not live");
    SamplerInfo info;info.min_filter=values.min;info.mag_filter=values.mag;std::copy(values.wrap.begin(),values.wrap.end(),info.wrap);info.lod_min=values.lod_min;info.lod_max=values.lod_max;info.lod_bias=values.bias;info.compare_mode=values.mode;info.compare_func=values.func;std::copy(values.border.begin(),values.border.end(),info.border);info.max_anisotropy=values.anisotropy;info.reduction=values.reduction;
    static std::atomic<uint64_t> logged=0;if(logged.fetch_add(1,std::memory_order_relaxed)<32)log("nvn: copied SDK53 sampler decoded compare=%u/%u",info.compare_mode,info.compare_func);return info;
}

void GetMinMagFilter(CPU& c) {
    const SamplerInfo& s = info_of(c.x[0]);
    if (c.x[1]) st<uint32_t>(c.x[1], s.min_filter);
    if (c.x[2]) st<uint32_t>(c.x[2], s.mag_filter);
}

void GetWrapMode(CPU& c) {
    const SamplerInfo& s = info_of(c.x[0]);
    for (int k = 0; k < 3; k++)
        if (c.x[1 + k]) st<uint32_t>(c.x[1 + k], s.wrap[k]);
}

void GetLodClamp(CPU& c) {
    const SamplerInfo& s = info_of(c.x[0]);
    if (c.x[1]) st<float>(c.x[1], s.lod_min);
    if (c.x[2]) st<float>(c.x[2], s.lod_max);
}

void GetLodBias(CPU& c) { c.v[0].f32[0] = info_of(c.x[0]).lod_bias; }
void GetMaxAnisotropy(CPU& c) { c.v[0].f32[0] = info_of(c.x[0]).max_anisotropy; }
void GetReductionFilter(CPU& c) { c.x[0] = info_of(c.x[0]).reduction; }

void GetCompare(CPU& c) {
    const SamplerInfo& s = info_of(c.x[0]);
    if (c.x[1]) st<uint32_t>(c.x[1], s.compare_mode);
    if (c.x[2]) st<uint32_t>(c.x[2], s.compare_func);
}

void GetBorderColor(CPU& c) {
    if (c.x[1]) std::memcpy(reinterpret_cast<void*>(c.x[1]), info_of(c.x[0]).border, 16);
}

}  // namespace

NX_HLE("nvnSamplerInitialize", SamplerInitialize);
NX_HLE("nvnSamplerFinalize", SamplerFinalize);
NX_HLE("nvnSamplerCompare", SamplerCompare);
NX_HLE("nvnSamplerPoolRegisterSampler", RegisterSampler);
NX_HLE("nvnSamplerPoolRegisterSamplerBuilder", RegisterSamplerBuilder);
NX_HLE("nvnSamplerGetMinMagFilter", GetMinMagFilter);
NX_HLE("nvnSamplerGetWrapMode", GetWrapMode);
NX_HLE("nvnSamplerGetLodClamp", GetLodClamp);
NX_HLE("nvnSamplerGetLodBias", GetLodBias);
NX_HLE("nvnSamplerGetMaxAnisotropy", GetMaxAnisotropy);
NX_HLE("nvnSamplerGetReductionFilter", GetReductionFilter);
NX_HLE("nvnSamplerGetCompare", GetCompare);
NX_HLE("nvnSamplerGetBorderColor", GetBorderColor);

}  // namespace nx::nvn
