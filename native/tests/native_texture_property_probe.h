// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_cpu_cycles.h"
#include "nvn/native_texture_registration.h"
#include "nvn/sdk53_texture_wire.h"
#include <iostream>

inline int native_texture_property_probe() {
    using namespace nx;
    using namespace nx::nvn;
    unsigned checks = 0;
    auto require = [&](bool value) {
        ++checks;
        if (!value) throw std::runtime_error("texture property assertion " + std::to_string(checks));
    };
    memory_init();
    const auto device = kernel_alloc(7008,16);
    vm_set(device,7008,kMemHeap,3);
    require(initialize_native_device(device,0));
    constexpr unsigned count = 8192, queries = 4096;
    constexpr uint64_t gpu = 0x1fd000000, pool = 0xacc000;
    const auto noise = kernel_alloc(count*256,16);
    for (unsigned i=0; i<count; ++i) make<Object>(noise+i*256);
    uint64_t owner = 0;
    {
        std::shared_lock guard(objects_lock());
        for (const auto& [key,object] : objects()) {
            (void)object;
            if (key>=noise && key-noise<count*256) owner=key;
        }
    }
    require(owner!=0);
    auto fill = [&](Texture& t, uint64_t storage) {
        t.gpu=gpu; t.pool=pool; t.offset=64; t.stride=32;
        t.target=1; t.format=0x25; t.width=t.height=8;
        t.depth=t.levels=t.samples=1; t.storage_size=storage;
    };
    fill(make<Texture>(owner),0x1111);
    const auto descriptor=kernel_alloc(0xb0,16);
    vm_set(descriptor,0xb0,kMemHeap,3);
    auto copy = [&] {
        const auto* t=get<Texture>(owner); require(t!=nullptr);
        Sdk53TextureWire wire;
        wire.device=device; wire.gpu=t->gpu; wire.pool=t->pool;
        wire.offset=t->offset; wire.stride=t->stride; wire.aspect=format_aspect(t->format);
        wire.fields={t->flags,t->target,t->width,t->height,t->depth,t->levels,t->format,t->samples,
                     t->swizzle[0],t->swizzle[1],t->swizzle[2],t->swizzle[3],t->depth_stencil_mode};
        const auto bytes=sdk53_texture_wire(wire);
        std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());
    };
    copy();
    auto query = [&](const char* name,uint64_t key) {
        const auto fn=hle_lookup(name);
        if (!fn) throw std::runtime_error("texture property getter unavailable");
        CPU cpu{}; cpu.x[0]=key; fn(cpu); return cpu.x[0];
    };
    auto width = [&] { return query("nvnTextureGetWidth",descriptor); };
    auto rejected = [&] {
        try { (void)width(); return false; }
        catch (const std::invalid_argument&) { return true; }
    };
    unsigned visited=0;
    {
        std::shared_lock guard(objects_lock());
        for (const auto& [key,object] : objects()) {
            (void)object; ++visited; if (key==owner) break;
        }
    }
    require(visited>=count/2);
    require(width()==8);
    uint64_t cycles_before=0,cycles_after=0;
    require(read_thread_cycles(cycles_before));
    const auto start=plat::monotonic_ns();
    uint64_t checksum=0;
    for (unsigned i=0; i<queries; ++i) {
        { std::lock_guard churn(objects_lock()); }
        checksum+=width();
    }
    const auto elapsed=plat::monotonic_ns()-start;
    require(read_thread_cycles(cycles_after) && cycles_after>=cycles_before);
    require(checksum==8ull*queries);
    for (unsigned field=0; field<13; ++field) {
        const auto address=descriptor+0x20+4*field;
        const auto original=ld<uint32_t>(address);
        st<uint32_t>(address,original+17); require(rejected());
        st<uint32_t>(address,original); require(width()==8);
    }
    for (const auto offset : {0x10u,0x18u,0x60u,0x80u}) {
        const auto original=ld<uint64_t>(descriptor+offset);
        st<uint64_t>(descriptor+offset,original+1); require(rejected());
        st<uint64_t>(descriptor+offset,original); require(width()==8);
    }
    const auto aspect=ld<uint32_t>(descriptor+0x54);
    st<uint32_t>(descriptor+0x54,aspect^3); require(rejected());
    st<uint32_t>(descriptor+0x54,aspect); require(width()==8);
    destroy(owner); require(rejected());
    make<Object>(owner); require(rejected());
    fill(make<Texture>(owner),0x1111); require(width()==8);
    make<Object>(descriptor); require(rejected());
    destroy(descriptor); require(width()==8);
    auto legacy_owner = [&] {
        std::shared_lock guard(objects_lock());
        for (const auto& [key,object] : objects()) {
            const auto* t=object ? object->as_texture() : nullptr;
            if (t && t->gpu==gpu && t->pool==pool) return key;
        }
        return uint64_t(0);
    };
    const auto twins=kernel_alloc(32*256,16);
    // New unordered-map nodes need not precede the warm owner. Use the actual
    // existing traversal order instead: replace an earlier Object node with a
    // matching Texture without moving the node, then require a changed winner.
    for (unsigned i=0; i<32; ++i) make<Object>(twins+i*256);
    std::vector<uint64_t> order;
    {
        std::shared_lock guard(objects_lock());
        for (const auto& [key,object] : objects()) {
            (void)object;
            if (key>=twins && key-twins<32*256) order.push_back(key);
        }
    }
    require(order.size()==32);
    destroy(owner);
    owner=order.back();
    fill(make<Texture>(owner),0x1111);
    require(width()==8);
    bool winner_changed=false;
    for (unsigned i=0; i<31; ++i) {
        require(width()==8);  // warm before inserting another equal descriptor
        fill(make<Texture>(order[30-i]),0x2222+i);
        if (i%4==3) { std::lock_guard guard(objects_lock()); objects().rehash(objects().bucket_count()*2); }
        const auto expected=legacy_owner(); require(expected!=0);
        winner_changed|=expected!=owner;
        require(width()==8);  // relaxed hit must NOT authorize a binding generation
        const auto* expected_texture=get<Texture>(expected); require(expected_texture!=nullptr);
        require(query("nvnTextureGetStorageSize",descriptor)==expected_texture->storage_size);
        const auto current_expected=legacy_owner();
        { const auto held=NativeTextureRegistration::capture(descriptor);
          require(held.source_key()==current_expected); }
    }
    require(winner_changed);
    for (unsigned i=0; i<32; ++i) if (twins+i*256!=owner) destroy(twins+i*256);
    require(width()==8);
    finalize_native_device(device);
    require(rejected());
    // Direct owned objects retain the preexisting getter contract after device finalization.
    require(query("nvnTextureGetWidth",owner)==8);
    destroy(owner);
    for (unsigned i=0; i<count; ++i) if (noise+i*256!=owner) destroy(noise+i*256);
    std::cout << "native texture property queries=" << queries << " ns_per_query=" << double(elapsed)/queries
              << " cycles=" << cycles_after-cycles_before << " visited=" << visited
              << " checksum=" << checksum << " checks=" << checks
              << " scalar-fields/strict-binding/strict-storage/retirement PASS\n";
    return 0;
}
