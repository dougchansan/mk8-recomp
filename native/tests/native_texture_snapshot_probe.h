// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_cpu_cycles.h"
#include "nvn/native_texture_registration.h"
#include "nvn/sdk53_texture_wire.h"
#include <iostream>

inline int native_texture_snapshot_probe(bool benchmark) {
    using namespace nx;
    using namespace nx::nvn;
    unsigned checks = 0;
    auto require = [&](bool value) {
        ++checks;
        if (!value) throw std::runtime_error("texture snapshot assertion " + std::to_string(checks));
    };
    memory_init();
    const auto device = kernel_alloc(7008,16);
    vm_set(device,7008,kMemHeap,3);
    require(initialize_native_device(device,0));
    constexpr unsigned count = 256;
    const auto owner = kernel_alloc(256,16), table_key = kernel_alloc(128,16);
    const auto descriptors = kernel_alloc(count*0xb0,16);
    vm_set(descriptors,count*0xb0,kMemHeap,3);
    auto& table = make<DescriptorPool>(table_key);
    table.count = count+4;
    std::array<Sdk53TextureWire,count> wires;
    std::array<uint64_t,count> snapshots{};
    Sdk53TextureWire base;
    base.device=device; base.pool=0x7b44000000ull; base.gpu=0x1fc000000ull;
    base.offset=64; base.stride=32;
    base.fields={0,1,8,8,1,1,0x25,1,2,3,4,5,0};
    auto fill = [&](const Sdk53TextureWire& wire, uint64_t storage) {
        auto& t=make<Texture>(owner);
        t.pool=wire.pool; t.gpu=wire.gpu; t.offset=wire.offset; t.stride=uint32_t(wire.stride);
        t.flags=wire.fields[0]; t.target=wire.fields[1]; t.width=wire.fields[2]; t.height=wire.fields[3];
        t.depth=wire.fields[4]; t.levels=wire.fields[5]; t.format=wire.fields[6]; t.samples=wire.fields[7];
        for(unsigned i=0;i<4;++i)t.swizzle[i]=uint8_t(wire.fields[8+i]);
        t.depth_stencil_mode=wire.fields[12]; t.storage_size=storage;
    };
    auto call = [&](const char* name,uint64_t key) {
        const auto fn=hle_lookup(name); require(fn!=nullptr);
        CPU c{}; c.x[0]=key; fn(c); return c.x[0];
    };
    auto retire = [&] { (void)call("nvnTextureFinalize",owner); require(get<Texture>(owner)==nullptr); };
    auto write = [&](uint64_t descriptor,const Sdk53TextureWire& wire) {
        const auto bytes=sdk53_texture_wire(wire);
        std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());
    };
    for(unsigned i=0;i<count;++i) {
        auto wire=base;
        if(i>=1 && i<=13) {
            const auto field=i-1;
            wire.fields[field]=field>=8&&field<=11?0:wire.fields[field]+1;
        } else if(i==14) wire.offset+=32;
        else if(i==15) wire.stride+=32;
        else if(i==16) wire.pool+=0x100;
        else if(i==17) wire.gpu+=256;
        else if(i>=18) wire.fields[2]=64+i;
        wire.aspect=format_aspect(wire.fields[6]);
        wires[i]=wire;
        write(descriptors+i*0xb0,wire);
        fill(wire,i+1);
        ViewInfo view; view.base_level=1; view.levels=2; view.min_layer=1;
        view.layers=3; view.format=0x28; view.swizzle=0x02030405;
        auto captured=NativeTextureRegistration::capture(owner);
        snapshots[i]=captured.snapshot_key();
        captured.register_slot(table_key,i,view);
        require(table.snapshots.at(i)==snapshots[i] && table.views.at(i).format==view.format);
        require(get<Texture>(snapshots[i])->pool_swizzle.load()==view.swizzle);
        retire();
    }
    // Every compared field and address component has its own retained identity.
    for(unsigned i=0;i<count;++i) {
        const auto descriptor=descriptors+i*0xb0;
        const auto captured=NativeTextureRegistration::capture(descriptor);
        require(captured.source_key()==snapshots[i] && captured.snapshot_key()==snapshots[i]);
        require(call("nvnTextureGetStorageSize",descriptor)==i+1);
        require(call("nvnTextureGetWidth",descriptor)==wires[i].fields[2]);
    }
    const auto aspect=ld<uint32_t>(descriptors+0x54);
    st<uint32_t>(descriptors+0x54,aspect^3);
    bool invalid_aspect=false;
    try { (void)NativeTextureRegistration::capture(descriptors); }
    catch(const std::invalid_argument&) { invalid_aspect=true; }
    require(invalid_aspect);
    st<uint32_t>(descriptors+0x54,aspect);
    // View changes and shared ownership do not change descriptor identity.
    {
        auto alias=NativeTextureRegistration::capture(descriptors);
        bool bad_slot=false;
        try { alias.register_slot(table_key,table.count,{}); }
        catch(const std::invalid_argument&) { bad_slot=true; }
        require(bad_slot);
        ViewInfo other; other.swizzle=0x05040302; other.format=0x26;
        alias.register_slot(table_key,count,other);
        require(table.snapshots.at(count)==snapshots[0]);
    }
    {auto empty=NativeTextureRegistration::capture(0);empty.register_slot(table_key,0,{});}
    require(get<Texture>(snapshots[0])!=nullptr);
    require(call("nvnTextureGetStorageSize",descriptors)==1);
    // Equal descriptors with distinct non-compared storage sizes must retain
    // the original unordered-registry winner when the snapshot hint is ambiguous.
    fill(wires[0],0xeeee);
    {auto twin=NativeTextureRegistration::capture(owner);twin.register_slot(table_key,count+1,{});}
    const auto duplicate=table.snapshots.at(count+1);
    retire();
    uint64_t expected=0;
    {
        std::shared_lock guard(objects_lock());
        for(const auto& [key,object]:objects())
            if(key==snapshots[0]||key==duplicate){expected=key;break;}
    }
    require(expected!=0);
    require(call("nvnTextureGetWidth",descriptors)==8);
    require(call("nvnTextureGetStorageSize",descriptors)==get<Texture>(expected)->storage_size);
    {const auto held=NativeTextureRegistration::capture(descriptors);require(held.source_key()==expected);}
    {auto empty=NativeTextureRegistration::capture(0);empty.register_slot(table_key,count+1,{});}
    require(get<Texture>(duplicate)==nullptr);
    // Recreated live pool entries retain priority over retained copies.
    fill(wires[0],0xabcd);
    {std::lock_guard guard(objects_lock());pool_textures()[wires[0].pool].insert(owner);}
    require(call("nvnTextureGetStorageSize",descriptors)==0xabcd);
    {const auto held=NativeTextureRegistration::capture(descriptors);require(held.source_key()==owner);}
    retire();
    require(call("nvnTextureGetStorageSize",descriptors)==1);

    auto cpu_ticks=[] {
#ifdef _WIN32
        FILETIME created{},exited{},kernel{},user{};
        if(!GetThreadTimes(GetCurrentThread(),&created,&exited,&kernel,&user))
            throw std::runtime_error("snapshot workload thread CPU unavailable");
        return (uint64_t(kernel.dwHighDateTime)<<32|kernel.dwLowDateTime)+
               (uint64_t(user.dwHighDateTime)<<32|user.dwLowDateTime);
#else
        return uint64_t(0);
#endif
    };
    const unsigned queries=benchmark?65536:4096;
    uint64_t before_cycles=0,after_cycles=0,checksum=0;
    require(read_thread_cycles(before_cycles));
    const auto before_cpu=cpu_ticks(),before_ns=plat::monotonic_ns();
    for(unsigned n=0;n<queries;++n) {
        const unsigned i=(n*73)%count;
        // Real unrelated registry churn invalidates the strict cache generation.
        {std::lock_guard churn(objects_lock());}
        const auto held=NativeTextureRegistration::capture(descriptors+i*0xb0);
        require(held.source_key()==snapshots[i] && held.snapshot_key()==snapshots[i]);
        checksum+=get<Texture>(held.snapshot_key())->storage_size;
    }
    const auto query_ns=plat::monotonic_ns()-before_ns,query_cpu=cpu_ticks()-before_cpu;
    require(read_thread_cycles(after_cycles) && after_cycles>=before_cycles);
    require(checksum==uint64_t(queries/count)*count*(count+1)/2);
    const auto query_cycles=after_cycles-before_cycles;
    const unsigned replacements=benchmark?4096:128;
    require(read_thread_cycles(before_cycles));
    const auto lifecycle_cpu=cpu_ticks(),lifecycle_ns=plat::monotonic_ns();
    for(unsigned n=0;n<replacements;++n) {
        const auto& wire=wires[(n*73)%count];
        fill(wire,0x10000+n);
        {auto captured=NativeTextureRegistration::capture(owner);captured.register_slot(table_key,count+2,{});}
        retire();
    }
    const auto replacement_ns=plat::monotonic_ns()-lifecycle_ns,replacement_cpu=cpu_ticks()-lifecycle_cpu;
    require(read_thread_cycles(after_cycles) && after_cycles>=before_cycles);
    const auto replacement_cycles=after_cycles-before_cycles;
    {auto empty=NativeTextureRegistration::capture(0);empty.register_slot(table_key,count+2,{});}
    (void)call("nvnTexturePoolFinalize",table_key);
    for(auto key:snapshots)require(get<Texture>(key)==nullptr);
    bool retired=false;
    try{(void)NativeTextureRegistration::capture(descriptors);}
    catch(const std::invalid_argument&){retired=true;}
    require(retired);
    finalize_native_device(device);
    std::cout << "native snapshot admission queries=" << queries << " checksum=" << checksum
              << " query_ns=" << query_ns << " query_cpu_ticks=" << query_cpu << " query_cycles=" << query_cycles
              << " replacements=" << replacements << " replacement_ns=" << replacement_ns
              << " replacement_cpu_ticks=" << replacement_cpu << " replacement_cycles=" << replacement_cycles
              << " checks=" << checks << " fields/view/aliases/legacy-winner/recreation/retirement PASS\n";
    return 0;
}
