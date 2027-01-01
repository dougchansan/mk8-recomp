// SPDX-License-Identifier: GPL-3.0-or-later
// Between the runtime (and its replay workers) and the driver: every command recorded into a real command buffer is
// noted, and the notes of a part join the stream when it is queued. State commands are not noted themselves: a draw is
// noted with what is in force there, that is the pipeline, the dynamic state, the contents of its descriptor sets, and
// the bytes behind its buffers as they are when the part is queued. Only what its pipeline reads counts, and all of that
// must have been set in the same command buffer (`unset` counts what was not). So a stream does not depend on how the commands are
// spread over command buffers, on descriptor set handles, or on state that is set again.
#pragma once
#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

#include "nvn/nvn_vk.h"

namespace stream_recorder {
using namespace nx::vk;

struct Hash {
    uint64_t v = 0xcbf29ce484222325ull;
    void bytes(const void* p, size_t n) {
        const auto* b = static_cast<const uint8_t*>(p);
        for (; n >= 8; b += 8, n -= 8) {
            uint64_t w;
            std::memcpy(&w, b, 8), v = (v ^ w) * 0x9E3779B97F4A7C15ull, v ^= v >> 29;
        }
        for (; n; b++, n--) v = (v ^ *b) * 0x100000001B3ull;
    }
    template <typename T>
    void add(T x) {
        uint64_t w[4] = {};
        static_assert(sizeof x <= sizeof w);
        std::memcpy(w, &x, sizeof x), bytes(w, sizeof w);
    }
    template <typename... T>
    void all(T... x) {
        (add(x), ...);
    }
};
struct Bytes {  // of the upload memory
    uint64_t at, size;
};
struct Place {
    VkBuffer buffer;
    uint64_t at;
};
struct Note {
    const char* what;
    uint64_t hash;
    std::vector<Bytes> bytes;
    std::vector<Place> places;
};
struct Write {
    uint32_t type;
    uint64_t a, b, c;
};
struct Reads {  // what a graphics pipeline reads
    uint32_t sets = 0, vertex = 0;  // masks
    std::array<bool, 7> dynamic{};
};
struct Commands {
    std::vector<Note> notes;
    VkPipeline pipeline{};
    std::array<VkDescriptorSet, 4> sets{};
    std::vector<uint32_t> offsets;
    std::map<uint32_t, std::pair<VkBuffer, uint64_t>> vertex;
    VkBuffer index{};
    uint64_t index_at = 0;
    VkIndexType index_type{};
    std::array<uint64_t, 7> dynamic{};
    std::array<bool, 7> dynamic_set{};
    void set_dynamic(size_t which, uint64_t value) { dynamic[which] = value, dynamic_set[which] = true; }
};
inline std::mutex lock;
inline std::map<VkCommandBuffer, Commands> commands;
inline std::map<VkDescriptorSet, std::map<uint32_t, Write>> sets;
inline std::vector<Bytes> gpu_written;  // this submit's; what the GPU puts there is not known when a part is queued
inline std::vector<Note> stream;
inline VkBuffer ring{};
inline uint8_t* ring_ptr = nullptr;
// Upload memory and the conditions' buffer are filled round and round over the whole process, so where a submit's data
// lies differs from run to run: the submit's places are numbered as they are met.
inline std::map<std::pair<VkBuffer, uint64_t>, uint64_t> place_numbers;
inline std::map<VkDescriptorSetLayout, uint32_t> set_layouts;  // their bindings
inline std::map<VkPipelineLayout, uint32_t> layouts;           // mask of the sets that have any
inline std::map<VkPipeline, Reads> pipelines;
inline uint32_t most_buffers = 0, unset = 0;
inline std::vector<Place> noted_places;  // of the note being made (under `lock`)

template <typename H>
uint64_t bits(H h) {
    uint64_t v = 0;
    std::memcpy(&v, &h, sizeof h);
    return v;
}
// Images and views made during a run have other handles in the next one: they count by the order they were made in.
inline std::map<uint64_t, uint64_t> made;
template <typename H>
uint64_t made_as(H h) {
    const auto it = made.find(bits(h));
    return it == made.end() ? bits(h) : it->second;
}
inline uint64_t makes = 0;
template <typename H>
void note_made(H h) {
    made[bits(h)] = ++makes;
}
inline uint64_t place(VkBuffer b, uint64_t at) {
    noted_places.push_back({b, at});
    return 0;
}
inline void note(VkCommandBuffer cb, const char* what, const Hash& h, std::vector<Bytes> bytes = {}) {
    commands[cb].notes.push_back({what, h.v, std::move(bytes), std::move(noted_places)});
    noted_places.clear();
}
inline void wrote(VkBuffer b, uint64_t at, uint64_t size) {
    if (b == ring) gpu_written.push_back({at, size});
}
using Guard = std::lock_guard<std::mutex>;

#define NX_RECORDED(X)                                                                                                 \
    X(CmdBeginConditionalRenderingEXT) X(CmdEndConditionalRenderingEXT) X(CmdBeginQuery) X(CmdEndQuery)                \
    X(CmdBeginRendering) X(CmdEndRendering) X(CmdBindDescriptorSets) X(CmdBindIndexBuffer) X(CmdBindPipeline)          \
    X(CmdBindVertexBuffers) X(CmdClearAttachments) X(CmdClearColorImage) X(CmdClearDepthStencilImage) X(CmdCopyBuffer) \
    X(CmdCopyBufferToImage) X(CmdCopyQueryPoolResults) X(CmdDispatch) X(CmdDraw) X(CmdDrawIndexed) X(CmdFillBuffer)    \
    X(CmdPipelineBarrier) X(CmdPushConstants) X(CmdSetBlendConstants) X(CmdSetDepthBias) X(CmdSetScissor)              \
    X(CmdSetStencilCompareMask) X(CmdSetStencilReference) X(CmdSetStencilWriteMask) X(CmdSetViewport)                  \
    X(CmdUpdateBuffer) X(CmdWriteTimestamp) X(AllocateDescriptorSets) X(UpdateDescriptorSets) X(BeginCommandBuffer)    \
    X(QueueSubmit) X(CreateDescriptorSetLayout) X(CreatePipelineLayout) X(CreateGraphicsPipelines) \
    X(CreateImage) X(CreateImageView)
namespace driver {
#define X(name) inline PFN_vk##name name = nullptr;
NX_RECORDED(X)
#undef X
}  // namespace driver

inline void note_draw(VkCommandBuffer cb, const char* what, bool indexed, Hash h) {
    Commands& c = commands[cb];
    std::vector<Bytes> bytes;
    size_t dynamic = 0;
    const Reads& reads = pipelines[c.pipeline];
    h.add(c.pipeline), unset += !c.pipeline;
    for (uint32_t k = 0; k < 4; k++) {
        if (!(reads.sets >> k & 1)) continue;
        if (!c.sets[k]) {
            unset++;
            continue;
        }
        for (const auto& [binding, w] : sets[c.sets[k]]) {
            uint64_t at = w.b;
            if (w.type == VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC) at += c.offsets.at(dynamic++);
            if (w.a == bits(ring)) bytes.push_back({at, w.c}), at = place(ring, at);
            h.all(k, binding, w.type, w.a, at, w.c);
        }
    }
    for (uint32_t slot = 0; slot < 16; slot++) {
        if (!(reads.vertex >> slot & 1)) continue;
        const auto b = c.vertex.find(slot);
        if (b == c.vertex.end()) {
            unset++;
            continue;
        }
        h.all(slot, b->second.first, place(b->second.first, b->second.second));
        if (b->second.first == ring) bytes.push_back({b->second.second, 64});
    }
    for (size_t k = 0; k < reads.dynamic.size(); k++)
        if (reads.dynamic[k]) h.all(k, c.dynamic[k]), unset += !c.dynamic_set[k];
    unset += indexed && !c.index;
    if (indexed) h.all(c.index, place(c.index, c.index_at), c.index_type), bytes.push_back({c.index_at, 12});
    note(cb, what, h, std::move(bytes));
}

inline void VKAPI_CALL begin_conditional(VkCommandBuffer cb, const VkConditionalRenderingBeginInfoEXT* i) {
    {
        Guard g(lock);
        Hash h;
        h.all(i->buffer, place(i->buffer, i->offset), i->flags), note(cb, "conditional", h);
    }
    driver::CmdBeginConditionalRenderingEXT(cb, i);
}
inline void VKAPI_CALL end_conditional(VkCommandBuffer cb) {
    {
        Guard g(lock);
        note(cb, "end conditional", {});
    }
    driver::CmdEndConditionalRenderingEXT(cb);
}
// A slot's query pool is another one in the next run, so pools are left out.
inline void VKAPI_CALL begin_query(VkCommandBuffer cb, VkQueryPool p, uint32_t q, VkQueryControlFlags f) {
    {
        Guard g(lock);
        Hash h;
        h.all(q, f), note(cb, "query", h);
    }
    driver::CmdBeginQuery(cb, p, q, f);
}
inline void VKAPI_CALL end_query(VkCommandBuffer cb, VkQueryPool p, uint32_t q) {
    {
        Guard g(lock);
        Hash h;
        h.all(q), note(cb, "end query", h);
    }
    driver::CmdEndQuery(cb, p, q);
}
inline void VKAPI_CALL begin_rendering(VkCommandBuffer cb, const VkRenderingInfo* i) {
    {
        Guard g(lock);
        Hash h;
        h.all(i->renderArea, i->colorAttachmentCount);
        auto attachment = [&](const VkRenderingAttachmentInfo* a) {
            h.add(a != nullptr);
            if (!a) return;
            h.all(made_as(a->imageView), a->imageLayout, a->loadOp, a->storeOp);
            if (a->loadOp == VK_ATTACHMENT_LOAD_OP_CLEAR) h.bytes(&a->clearValue, 8);
        };
        for (uint32_t k = 0; k < i->colorAttachmentCount; k++) attachment(i->pColorAttachments + k);
        attachment(i->pDepthAttachment), attachment(i->pStencilAttachment);
        note(cb, "pass", h);
    }
    driver::CmdBeginRendering(cb, i);
}
inline void VKAPI_CALL end_rendering(VkCommandBuffer cb) {
    {
        Guard g(lock);
        note(cb, "end pass", {});
    }
    driver::CmdEndRendering(cb);
}
inline void VKAPI_CALL bind_sets(VkCommandBuffer cb, VkPipelineBindPoint p, VkPipelineLayout l, uint32_t first, uint32_t n,
                                 const VkDescriptorSet* s, uint32_t noff, const uint32_t* off) {
    {
        Guard g(lock);
        Commands& c = commands[cb];
        if (p == VK_PIPELINE_BIND_POINT_GRAPHICS) {
            std::copy_n(s, n, c.sets.begin() + first);
            if (!first) c.offsets.assign(off, off + noff);
        } else {
            Hash h;
            h.add(l);
            std::vector<Bytes> bytes;
            for (uint32_t k = 0; k < n; k++)
                for (const auto& [binding, w] : sets[s[k]]) {
                    const bool upload = w.a == bits(ring);
                    // What a dispatch may write is not known when its part is queued: noted by place only.
                    if (upload && w.type == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) gpu_written.push_back({w.b, w.c});
                    else if (upload) bytes.push_back({w.b, w.c});
                    VkBuffer buffer;
                    std::memcpy(&buffer, &w.a, sizeof buffer);
                    h.all(binding, w.type, w.a, place(buffer, w.b), w.c);
                }
            note(cb, "compute sets", h, std::move(bytes));
        }
    }
    driver::CmdBindDescriptorSets(cb, p, l, first, n, s, noff, off);
}
inline void VKAPI_CALL bind_index(VkCommandBuffer cb, VkBuffer b, VkDeviceSize at, VkIndexType t) {
    {
        Guard g(lock);
        Commands& c = commands[cb];
        c.index = b, c.index_at = at, c.index_type = t;
    }
    driver::CmdBindIndexBuffer(cb, b, at, t);
}
inline void VKAPI_CALL bind_pipeline(VkCommandBuffer cb, VkPipelineBindPoint p, VkPipeline l) {
    {
        Guard g(lock);
        Hash h;
        h.add(l);
        if (p == VK_PIPELINE_BIND_POINT_GRAPHICS) commands[cb].pipeline = l;
        else note(cb, "compute pipeline", h);
    }
    driver::CmdBindPipeline(cb, p, l);
}
inline void VKAPI_CALL bind_vertex(VkCommandBuffer cb, uint32_t first, uint32_t n, const VkBuffer* b, const VkDeviceSize* o) {
    {
        Guard g(lock);
        for (uint32_t k = 0; k < n; k++) commands[cb].vertex[first + k] = {b[k], o[k]};
    }
    driver::CmdBindVertexBuffers(cb, first, n, b, o);
}
inline void VKAPI_CALL clear_attachments(VkCommandBuffer cb, uint32_t n, const VkClearAttachment* a, uint32_t m,
                                         const VkClearRect* r) {
    {
        Guard g(lock);
        Hash h;
        h.bytes(a, n * sizeof *a), h.bytes(r, m * sizeof *r), note(cb, "clear attachments", h);
    }
    driver::CmdClearAttachments(cb, n, a, m, r);
}
inline void VKAPI_CALL clear_color(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearColorValue* v, uint32_t n,
                                   const VkImageSubresourceRange* r) {
    {
        Guard g(lock);
        Hash h;
        h.all(made_as(i), l), h.bytes(v, sizeof *v), h.bytes(r, n * sizeof *r), note(cb, "clear colour", h);
    }
    driver::CmdClearColorImage(cb, i, l, v, n, r);
}
inline void VKAPI_CALL clear_depth(VkCommandBuffer cb, VkImage i, VkImageLayout l, const VkClearDepthStencilValue* v,
                                   uint32_t n, const VkImageSubresourceRange* r) {
    {
        Guard g(lock);
        Hash h;
        h.all(made_as(i), l), h.bytes(v, sizeof *v), h.bytes(r, n * sizeof *r), note(cb, "clear depth", h);
    }
    driver::CmdClearDepthStencilImage(cb, i, l, v, n, r);
}
inline void VKAPI_CALL copy_buffer(VkCommandBuffer cb, VkBuffer a, VkBuffer b, uint32_t n, const VkBufferCopy* r) {
    {
        Guard g(lock);
        Hash h;
        h.all(a, b);
        for (uint32_t k = 0; k < n; k++)
            h.all(place(a, r[k].srcOffset), place(b, r[k].dstOffset), r[k].size), wrote(b, r[k].dstOffset, r[k].size);
        note(cb, "copy buffer", h);
    }
    driver::CmdCopyBuffer(cb, a, b, n, r);
}
inline void VKAPI_CALL copy_to_image(VkCommandBuffer cb, VkBuffer a, VkImage b, VkImageLayout l, uint32_t n,
                                     const VkBufferImageCopy* r) {
    {
        Guard g(lock);
        Hash h;
        h.all(made_as(b), l);
        std::vector<Bytes> bytes;
        for (uint32_t k = 0; k < n; k++) {
            h.add(place(a, r[k].bufferOffset)), h.bytes(&r[k].bufferRowLength, sizeof *r - 8);
            if (a == ring) bytes.push_back({r[k].bufferOffset, 4});  // at least a texel or block
        }
        note(cb, "copy to image", h, std::move(bytes));
    }
    driver::CmdCopyBufferToImage(cb, a, b, l, n, r);
}
// A timestamp is another one in every run and ends up in guest memory: a fixed value instead.
inline void VKAPI_CALL copy_results(VkCommandBuffer cb, VkQueryPool p, uint32_t q, uint32_t n, VkBuffer b, VkDeviceSize at,
                                    VkDeviceSize stride, VkQueryResultFlags f) {
    {
        Guard g(lock);
        Hash h;
        h.all(q, n, b, place(b, at), stride, f), wrote(b, at, n * stride), note(cb, "query results", h);
    }
    if (b == ring) driver::CmdFillBuffer(cb, b, at, 8, 0x1234);
    else driver::CmdCopyQueryPoolResults(cb, p, q, n, b, at, stride, f);
}
inline void VKAPI_CALL dispatch(VkCommandBuffer cb, uint32_t x, uint32_t y, uint32_t z) {
    {
        Guard g(lock);
        Hash h;
        h.all(x, y, z), note(cb, "compute", h);
    }
    driver::CmdDispatch(cb, x, y, z);
}
inline void VKAPI_CALL draw(VkCommandBuffer cb, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    {
        Guard g(lock);
        Hash h;
        h.all(a, b, c, d), note_draw(cb, "draw", false, h);
    }
    driver::CmdDraw(cb, a, b, c, d);
}
inline void VKAPI_CALL draw_indexed(VkCommandBuffer cb, uint32_t a, uint32_t b, uint32_t c, int32_t d, uint32_t e) {
    {
        Guard g(lock);
        Hash h;
        h.all(a, b, c, d, e), note_draw(cb, "draw indexed", true, h);
    }
    driver::CmdDrawIndexed(cb, a, b, c, d, e);
}
inline void VKAPI_CALL fill(VkCommandBuffer cb, VkBuffer b, VkDeviceSize at, VkDeviceSize n, uint32_t v) {
    {
        Guard g(lock);
        Hash h;
        h.all(b, place(b, at), n, v), wrote(b, at, n), note(cb, "fill", h);
    }
    driver::CmdFillBuffer(cb, b, at, n, v);
}
inline void VKAPI_CALL barrier(VkCommandBuffer cb, VkPipelineStageFlags a, VkPipelineStageFlags b, VkDependencyFlags f,
                               uint32_t n, const VkMemoryBarrier* m, uint32_t nb, const VkBufferMemoryBarrier* bb,
                               uint32_t ni, const VkImageMemoryBarrier* ib) {
    {
        Guard g(lock);
        Hash h;
        h.all(a, b, f, n, nb, ni);
        for (uint32_t k = 0; k < n; k++) h.all(m[k].srcAccessMask, m[k].dstAccessMask);
        for (uint32_t k = 0; k < nb; k++)
            h.all(bb[k].srcAccessMask, bb[k].dstAccessMask, bb[k].buffer, place(bb[k].buffer, bb[k].offset), bb[k].size);
        for (uint32_t k = 0; k < ni; k++)
            h.all(ib[k].srcAccessMask, ib[k].dstAccessMask, ib[k].oldLayout, ib[k].newLayout, made_as(ib[k].image)),
                h.bytes(&ib[k].subresourceRange, sizeof ib[k].subresourceRange);
        note(cb, "barrier", h);
    }
    driver::CmdPipelineBarrier(cb, a, b, f, n, m, nb, bb, ni, ib);
}
inline void VKAPI_CALL push_constants(VkCommandBuffer cb, VkPipelineLayout l, VkShaderStageFlags s, uint32_t at, uint32_t n,
                                      const void* v) {
    {
        Guard g(lock);
        Hash h;
        h.all(l, s, at), h.bytes(v, n), note(cb, "push constants", h);
    }
    driver::CmdPushConstants(cb, l, s, at, n, v);
}
inline void VKAPI_CALL set_blend(VkCommandBuffer cb, const float v[4]) {
    {
        Guard g(lock);
        Hash h;
        h.bytes(v, 16), commands[cb].set_dynamic(0, h.v);
    }
    driver::CmdSetBlendConstants(cb, v);
}
inline void VKAPI_CALL set_bias(VkCommandBuffer cb, float a, float b, float c) {
    {
        Guard g(lock);
        Hash h;
        h.all(a, b, c), commands[cb].set_dynamic(1, h.v);
    }
    driver::CmdSetDepthBias(cb, a, b, c);
}
inline void VKAPI_CALL set_scissor(VkCommandBuffer cb, uint32_t f, uint32_t n, const VkRect2D* v) {
    {
        Guard g(lock);
        Hash h;
        h.bytes(v, n * sizeof *v), commands[cb].set_dynamic(2, h.v);
    }
    driver::CmdSetScissor(cb, f, n, v);
}
inline void VKAPI_CALL set_viewport(VkCommandBuffer cb, uint32_t f, uint32_t n, const VkViewport* v) {
    {
        Guard g(lock);
        Hash h;
        h.bytes(v, n * sizeof *v), commands[cb].set_dynamic(6, h.v);
    }
    driver::CmdSetViewport(cb, f, n, v);
}
inline void set_stencil(VkCommandBuffer cb, size_t which, VkStencilFaceFlags f, uint32_t v) {
    Guard g(lock);
    uint64_t d = commands[cb].dynamic[which];
    if (f & VK_STENCIL_FACE_FRONT_BIT) d = (d & ~0xffull) | v;
    if (f & VK_STENCIL_FACE_BACK_BIT) d = (d & ~0xff00ull) | uint64_t(v) << 8;
    commands[cb].set_dynamic(which, d);
}
inline void VKAPI_CALL set_compare(VkCommandBuffer cb, VkStencilFaceFlags f, uint32_t v) {
    set_stencil(cb, 3, f, v), driver::CmdSetStencilCompareMask(cb, f, v);
}
inline void VKAPI_CALL set_reference(VkCommandBuffer cb, VkStencilFaceFlags f, uint32_t v) {
    set_stencil(cb, 4, f, v), driver::CmdSetStencilReference(cb, f, v);
}
inline void VKAPI_CALL set_write(VkCommandBuffer cb, VkStencilFaceFlags f, uint32_t v) {
    set_stencil(cb, 5, f, v), driver::CmdSetStencilWriteMask(cb, f, v);
}
inline void VKAPI_CALL update_buffer(VkCommandBuffer cb, VkBuffer b, VkDeviceSize at, VkDeviceSize n, const void* v) {
    {
        Guard g(lock);
        Hash h;
        h.all(b, at), h.bytes(v, n), note(cb, "update buffer", h);
    }
    driver::CmdUpdateBuffer(cb, b, at, n, v);
}
inline void VKAPI_CALL timestamp(VkCommandBuffer cb, VkPipelineStageFlagBits s, VkQueryPool p, uint32_t q) {
    {
        Guard g(lock);
        Hash h;
        h.all(s, q), note(cb, "timestamp", h);
    }
    driver::CmdWriteTimestamp(cb, s, p, q);
}
inline VkResult VKAPI_CALL allocate_sets(VkDevice d, const VkDescriptorSetAllocateInfo* i, VkDescriptorSet* s) {
    const VkResult r = driver::AllocateDescriptorSets(d, i, s);
    Guard g(lock);
    if (r == VK_SUCCESS)
        for (uint32_t k = 0; k < i->descriptorSetCount; k++) sets[s[k]].clear();
    return r;
}
inline void VKAPI_CALL update_sets(VkDevice d, uint32_t n, const VkWriteDescriptorSet* w, uint32_t m,
                                   const VkCopyDescriptorSet* c) {
    {
        Guard g(lock);
        for (uint32_t k = 0; k < n; k++) {
            Write& out = sets[w[k].dstSet][w[k].dstBinding];
            out.type = uint32_t(w[k].descriptorType);
            if (const auto* b = w[k].pBufferInfo) out.a = bits(b->buffer), out.b = b->offset, out.c = b->range;
            else if (const auto* i = w[k].pImageInfo) out.a = made_as(i->imageView), out.b = bits(i->sampler), out.c = i->imageLayout;
        }
    }
    driver::UpdateDescriptorSets(d, n, w, m, c);
}
inline VkResult VKAPI_CALL create_set_layout(VkDevice d, const VkDescriptorSetLayoutCreateInfo* i,
                                             const VkAllocationCallbacks* a, VkDescriptorSetLayout* out) {
    const VkResult r = driver::CreateDescriptorSetLayout(d, i, a, out);
    Guard g(lock);
    if (r == VK_SUCCESS) set_layouts[*out] = i->bindingCount;
    return r;
}
inline VkResult VKAPI_CALL create_layout(VkDevice d, const VkPipelineLayoutCreateInfo* i, const VkAllocationCallbacks* a,
                                         VkPipelineLayout* out) {
    const VkResult r = driver::CreatePipelineLayout(d, i, a, out);
    Guard g(lock);
    uint32_t mask = 0;
    for (uint32_t k = 0; k < i->setLayoutCount; k++) mask |= uint32_t(set_layouts[i->pSetLayouts[k]] != 0) << k;
    if (r == VK_SUCCESS) layouts[*out] = mask;
    return r;
}
inline VkResult VKAPI_CALL create_pipelines(VkDevice d, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo* i,
                                            const VkAllocationCallbacks* a, VkPipeline* out) {
    const VkResult r = driver::CreateGraphicsPipelines(d, cache, n, i, a, out);
    Guard g(lock);
    for (uint32_t k = 0; r == VK_SUCCESS && k < n; k++) {
        Reads reads;
        reads.sets = layouts[i[k].layout];
        if (const auto* v = i[k].pVertexInputState)
            for (uint32_t b = 0; b < v->vertexBindingDescriptionCount; b++)
                reads.vertex |= 1u << v->pVertexBindingDescriptions[b].binding;
        if (const auto* s = i[k].pDynamicState)
            for (uint32_t b = 0; b < s->dynamicStateCount; b++)
                switch (s->pDynamicStates[b]) {
                    case VK_DYNAMIC_STATE_BLEND_CONSTANTS: reads.dynamic[0] = true; break;
                    case VK_DYNAMIC_STATE_DEPTH_BIAS: reads.dynamic[1] = true; break;
                    case VK_DYNAMIC_STATE_SCISSOR: reads.dynamic[2] = true; break;
                    case VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK: reads.dynamic[3] = true; break;
                    case VK_DYNAMIC_STATE_STENCIL_REFERENCE: reads.dynamic[4] = true; break;
                    case VK_DYNAMIC_STATE_STENCIL_WRITE_MASK: reads.dynamic[5] = true; break;
                    case VK_DYNAMIC_STATE_VIEWPORT: reads.dynamic[6] = true; break;
                    default: unset++;  // one this recorder does not follow
                }
        pipelines[out[k]] = reads;
    }
    return r;
}
inline VkResult VKAPI_CALL create_image(VkDevice d, const VkImageCreateInfo* i, const VkAllocationCallbacks* a, VkImage* out) {
    const VkResult r = driver::CreateImage(d, i, a, out);
    Guard g(lock);
    if (r == VK_SUCCESS) note_made(*out);
    return r;
}
inline VkResult VKAPI_CALL create_view(VkDevice d, const VkImageViewCreateInfo* i, const VkAllocationCallbacks* a, VkImageView* out) {
    const VkResult r = driver::CreateImageView(d, i, a, out);
    Guard g(lock);
    if (r == VK_SUCCESS) note_made(*out);
    return r;
}
inline VkResult VKAPI_CALL begin(VkCommandBuffer cb, const VkCommandBufferBeginInfo* i) {
    {
        Guard g(lock);
        commands[cb] = {};
    }
    return driver::BeginCommandBuffer(cb, i);
}
inline VkResult VKAPI_CALL queue(VkQueue q, uint32_t n, const VkSubmitInfo* s, VkFence f) {
    {
        Guard g(lock);
        for (uint32_t k = 0; k < n; k++) {
            most_buffers = std::max(most_buffers, s[k].commandBufferCount);
            for (uint32_t c = 0; c < s[k].commandBufferCount; c++)
                for (Note& e : commands[s[k].pCommandBuffers[c]].notes) {
                    Hash h{e.hash};
                    for (const Bytes& b : e.bytes)
                        if (std::none_of(gpu_written.begin(), gpu_written.end(), [&](const Bytes& w) {
                                return b.at < w.at + w.size && w.at < b.at + b.size;
                            }))
                            h.bytes(ring_ptr + b.at, b.size);
                    for (const Place& p : e.places)
                        h.add(place_numbers.emplace(std::pair{p.buffer, p.at}, place_numbers.size()).first->second);
                    stream.push_back({e.what, h.v, {}, {}});
                }
        }
        stream.push_back({"queued", 0, {}, {}});
    }
    return driver::QueueSubmit(q, n, s, f);
}

// Before the first replay: nvn_parallel.cpp keeps the pointers it finds then.
inline void install() {
#define X(name) driver::name = p_vk##name;
    NX_RECORDED(X)
#undef X
    p_vkCmdBeginConditionalRenderingEXT = begin_conditional, p_vkCmdEndConditionalRenderingEXT = end_conditional;
    p_vkCmdBeginQuery = begin_query, p_vkCmdEndQuery = end_query;
    p_vkCmdBeginRendering = begin_rendering, p_vkCmdEndRendering = end_rendering;
    p_vkCmdBindDescriptorSets = bind_sets, p_vkCmdBindIndexBuffer = bind_index, p_vkCmdBindPipeline = bind_pipeline;
    p_vkCmdBindVertexBuffers = bind_vertex, p_vkCmdClearAttachments = clear_attachments;
    p_vkCmdClearColorImage = clear_color, p_vkCmdClearDepthStencilImage = clear_depth, p_vkCmdCopyBuffer = copy_buffer;
    p_vkCmdCopyBufferToImage = copy_to_image, p_vkCmdCopyQueryPoolResults = copy_results, p_vkCmdDispatch = dispatch;
    p_vkCmdDraw = draw, p_vkCmdDrawIndexed = draw_indexed, p_vkCmdFillBuffer = fill, p_vkCmdPipelineBarrier = barrier;
    p_vkCmdPushConstants = push_constants, p_vkCmdSetBlendConstants = set_blend, p_vkCmdSetDepthBias = set_bias;
    p_vkCmdSetScissor = set_scissor, p_vkCmdSetStencilCompareMask = set_compare;
    p_vkCmdSetStencilReference = set_reference, p_vkCmdSetStencilWriteMask = set_write, p_vkCmdSetViewport = set_viewport;
    p_vkCmdUpdateBuffer = update_buffer, p_vkCmdWriteTimestamp = timestamp;
    p_vkAllocateDescriptorSets = allocate_sets, p_vkUpdateDescriptorSets = update_sets;
    p_vkBeginCommandBuffer = begin, p_vkQueueSubmit = queue;
    p_vkCreateDescriptorSetLayout = create_set_layout, p_vkCreateImage = create_image, p_vkCreateImageView = create_view;
    p_vkCreatePipelineLayout = create_layout, p_vkCreateGraphicsPipelines = create_pipelines;
}
}  // namespace stream_recorder
