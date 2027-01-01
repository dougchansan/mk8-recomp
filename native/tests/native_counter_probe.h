// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/native_counters.h"
#include "native_measurement.h"
#include "nvn/native_counter_clock.h"
namespace nx::nvn {uint64_t native_counter_query_for_probe(uint32_t);void native_counter_log_queries(uint64_t);}
#include "nvn/nvn_draw_state.h"
#include <array>
#include <cstring>
#include <chrono>
#include <cstdlib>

// An owned GPU workload for query-result placement. Every pass contains one
// precisely counted draw; readbacks test varying sizes and queued accumulation.
template<class Check> void native_counter_resolution_bench(uint64_t device,Check check) {
    using namespace nx;using namespace nx::nvn;
    auto alloc=[](uint64_t bytes){const auto address=kernel_alloc(bytes,4096);vm_set(address,bytes,kMemHeap,3);return address;};
    const auto memory=alloc(4096),pool_key=alloc(256),texture_key=alloc(256);
    auto& backing=make<MemoryPool>(pool_key);backing.memory=memory;backing.size=4096;backing.gpu=gpu_alloc(4096);pool_register(&backing);
    auto& texture=make<Texture>(texture_key);texture.target=1;texture.format=0x25;texture.width=texture.height=4;texture.depth=texture.levels=texture.samples=1;
    Targets targets{};targets.color_count=1;targets.colors[0]=texture_key;
    auto geometry=[&](VkCommandBuffer command,unsigned width){
        pass_begin(command,targets);const auto query=native_counter_draw_begin(command);
        const float red[]={1,0,0,1};check(mask_clear(command,targets,0,15,red,{{0,0},{width,4}}));
        native_counter_draw_end(command,query);pass_mark_written(1);draw_end_rendering(command);
    };
    auto begin=[&]{auto command=frame_begin(true);check(command!=VK_NULL_HANDLE);clears_begin_submit();replay::written_reset();replay::dedup_reset();return command;};
    auto read=[&](uint64_t context_id,uint64_t expected){
        measurement::Context context(context_id,0);auto command=begin();native_counter_report(command,1,backing.gpu);
        check(native_counter_requires_wait());frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
        check(ld<uint64_t>(memory)==expected);check(ld<uint64_t>(memory+8)>0);
    };
    constexpr std::array<unsigned,8> sizes={1,7,127,512,512,127,7,1};
    uint64_t checksum=0,draws=0;
    std::lock_guard lock(gpu_lock());
    for(unsigned run=0;run<sizes.size();++run){
        const unsigned width=run%3+1;
        {measurement::Context context(20000+2*run,0);auto command=begin();native_counter_reset(command,1);
         for(unsigned draw=0;draw<sizes[run];++draw)geometry(command,width);
         gpu_profile_mark(command,"counter benchmark tail");const auto started=plat::monotonic_ns();
         frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
         log("counter bench submit: id %u queries %u wall_ns %llu",20000+2*run,sizes[run],(unsigned long long)(plat::monotonic_ns()-started));}
        const uint64_t expected=uint64_t(sizes[run])*width*4;read(20001+2*run,expected);checksum+=expected;draws+=sizes[run];
    }
    // Reuse scratch across queued command buffers, with no intermediate report
    // or explicit wait. Existing slot retirement and the final report synchronize.
    uint64_t accumulated=0;
    for(unsigned run=0;run<8;++run){
        measurement::Context context(20100+run,0);auto command=begin();if(!run)native_counter_reset(command,1);
        const unsigned width=run%3+1,count=run+1;
        for(unsigned draw=0;draw<count;++draw)geometry(command,width);
        accumulated+=uint64_t(count)*width*4;
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},false);
    }
    read(20120,accumulated);
    // Reset must discard completed but not yet reported samples.
    {measurement::Context context(20130,0);auto command=begin();native_counter_reset(command,1);
     geometry(command,4);geometry(command,4);frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);}
    {measurement::Context context(20131,0);auto command=begin();native_counter_reset(command,1);geometry(command,1);
     native_counter_report(command,1,backing.gpu);frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);}
    check(ld<uint64_t>(memory)==4);
    // Existing non-counter write-backs gate the next replay. No report or
    // additional explicit wait is needed before recording that next observation.
    {measurement::Context context(20140,0);auto command=begin();native_counter_reset(command,1);geometry(command,4);
     const auto data=replay::written_bind(command,reinterpret_cast<uint8_t*>(memory+96),16,16);
     vk::p_vkCmdFillBuffer(command,data.buffer,data.offset,16,0x13579bdf);
     auto writes=draw_take_write_backs();check(!writes.empty());frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,std::move(writes),false);}
    read(20141,16);check(ld<uint32_t>(memory+96)==0x13579bdf);
    // A report cannot acquire samples from draws recorded after its GPU copy.
    {measurement::Context context(20150,0);auto command=begin();native_counter_reset(command,1);geometry(command,4);
     native_counter_report(command,1,backing.gpu+48);geometry(command,2);
     frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);}
    check(ld<uint64_t>(memory+48)==16);read(20151,24);
    // An intermediate part still resolves on the GPU; the final part may retire
    // through the already requested full fence. Both ranges contribute once.
    {measurement::Context context(20160,0);auto command=begin();native_counter_reset(command,1);frame_plan_split({});
     for(unsigned draw=0;draw<3;++draw)geometry(command,1);
     const auto first=command;command=frame_chunk(command,0,false);command=frame_chunk(command,2,false);check(command!=first);
     geometry(command,2);geometry(command,2);
     native_counter_part_end(command,true);
     unsigned rejected=0;bool ownership_only=true;
     for(uint32_t slot=0;slot<8;++slot)try{native_counter_retired(slot,2);}catch(const std::runtime_error& error){
         ++rejected;ownership_only=ownership_only&&std::strcmp(error.what(),"native counter retirement ownership mismatch")==0;
     }
     const auto* control=std::getenv("NX_COUNTER_HOST_RESOLVE");const bool host=!control||control[0]!='0';
     check(ownership_only);check(rejected==(host?1u:0u));
     frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);}
    read(20161,28);
    // A shorter resolve overwrites the same prefix after a larger one in the
    // same command buffer; both previously reported values must remain owned.
    {measurement::Context context(20200,0);auto command=begin();native_counter_reset(command,1);
     for(unsigned draw=0;draw<127;++draw)geometry(command,4);
     native_counter_report(command,1,backing.gpu+16);
     geometry(command,1);native_counter_report(command,1,backing.gpu+32);
     frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);}
    check(ld<uint64_t>(memory+16)==127*16);check(ld<uint64_t>(memory+32)==127*16+4);
    native_counter_log_queries(1);
    std::cout<<"native counter resolve bench runs=8 counted_draws="<<draws<<" checksum="<<checksum<<" queued_total="<<accumulated<<" PASS\n";
}

template<class Check> void native_counter_probe(uint64_t device,Check check) {
    using namespace nx;using namespace nx::nvn;
    auto alloc=[](uint64_t size){auto address=kernel_alloc(size,4096);vm_set(address,size,kMemHeap,3);return address;};
    const auto memory=alloc(4096),pool_key=alloc(256),command_key=alloc(256),control=alloc(4096),texture_key=alloc(256);
    auto& backing=make<MemoryPool>(pool_key);backing.memory=memory;backing.size=4096;backing.gpu=gpu_alloc(4096);pool_register(&backing);
    std::memset(reinterpret_cast<void*>(memory),0xcd,4096);
    CPU api{};
    auto call=[&](const char* name){auto function=hle_lookup(name);check(function!=nullptr);function(api);};
    api.x[0]=command_key;api.x[1]=device;call("nvnCommandBufferInitialize");check(api.x[0]==1);
    api.x[0]=command_key;api.x[1]=pool_key;api.x[2]=0;api.x[3]=4096;call("nvnCommandBufferAddCommandMemory");
    api.x[0]=command_key;api.x[1]=control;api.x[2]=4096;call("nvnCommandBufferAddControlMemory");
    auto begin=[&]{api.x[0]=command_key;call("nvnCommandBufferBeginRecording");};
    auto end=[&]{api.x[0]=command_key;call("nvnCommandBufferEndRecording");auto result=command_list(api.x[0]);check(bool(result));return result;};
    auto reset=[&](uint32_t type){api.x[0]=command_key;api.x[1]=type;call("nvnCommandBufferResetCounter");};
    auto report=[&](uint32_t type,uint64_t address){api.x[0]=command_key;api.x[1]=type;api.x[2]=address;call("nvnCommandBufferReportCounter");};
    bool rejected=false;try{reset(1);}catch(const std::invalid_argument&){rejected=true;}check(rejected);
    begin();
    for(unsigned variant=0;variant<4;++variant){rejected=false;try{
        if(variant==0)reset(0);else if(variant==1)report(99,backing.gpu);else if(variant==2)report(0,backing.gpu+8);else report(0,backing.gpu+4096);
    }catch(const std::invalid_argument&){rejected=true;}check(rejected);}
    vm_set(memory,4096,kMemHeap,1);rejected=false;try{report(0,backing.gpu);}catch(const std::invalid_argument&){rejected=true;}check(rejected);vm_set(memory,4096,kMemHeap,3);
    reset(1);auto reset_list=end();check(reset_list->cmds.size()==1&&reset_list->cmds[0].op==Cmd::ResetCounter);
    auto report_list=[&](uint32_t type,uint32_t offset){begin();report(type,backing.gpu+offset);auto list=end();check(list->cmds.size()==1&&list->cmds[0].op==Cmd::ReportCounter);return list;};
    const auto top=report_list(16,0),empty=report_list(1,16),first=report_list(1,32),second=report_list(1,48),repeat=report_list(1,64),reset_empty=report_list(1,80),bottom=report_list(0,96),last=report_list(1,112),across=report_list(1,128);
    auto& texture=make<Texture>(texture_key);texture.target=1;texture.width=texture.height=4;texture.depth=texture.levels=1;texture.format=0x25;
    Targets targets{};targets.color_count=1;targets.colors[0]=texture_key;
    auto current=[&]{api.x[0]=device;call("nvnDeviceGetCurrentTimestampInNanoseconds");return api.x[0];};
    auto timestamp=[&](uint32_t offset){api.x[0]=device;api.x[1]=memory+offset;call("nvnDeviceGetTimestampInNanoseconds");return api.x[0];};
    auto execute=[&](VkCommandBuffer command,const std::shared_ptr<CmdList>& list){Targets ignored{};replay_list(command,ignored,*list,0);};
    auto geometry=[&](VkCommandBuffer command,bool end_pass=true){
        // Consecutive counted draws intentionally share this rendering scope.
        if (!pass_open_on(targets)) {
            if (pass_open()) draw_end_rendering(command);
            pass_begin(command,targets);
        }
        const auto query=native_counter_draw_begin(command);
        const float red[]={1,0,0,1};VkRect2D rectangle{{0,0},{4,4}};
        check(mask_clear(command,targets,0,15,red,rectangle));
        native_counter_draw_end(command,query);pass_mark_written(1);if(end_pass)draw_end_rendering(command);
    };
    const auto before=current();
    if (std::getenv("NX_CLOCK_BENCH")) {
        auto previous = before;
        const auto started = std::chrono::steady_clock::now();
        for (unsigned k = 0; k < 64; ++k) {
            const auto value = current();
            check(value >= previous);
            previous = value;
        }
        const double elapsed = std::chrono::duration<double,std::micro>(
            std::chrono::steady_clock::now()-started).count();
        log("native clock benchmark: calls=64 total_us=%.3f us_per_call=%.3f",elapsed,elapsed/64.0);
    }
    {
        std::lock_guard lock(gpu_lock());
        auto command=frame_begin(false);clears_begin_submit();replay::written_reset();replay::dedup_reset();
        execute(command,top);execute(command,reset_list);execute(command,empty);
        geometry(command);execute(command,first);geometry(command);execute(command,second);execute(command,repeat);
        execute(command,reset_list);execute(command,reset_empty);geometry(command);execute(command,last);execute(command,bottom);
        check(native_counter_requires_wait());
        // A report after graphics must wait for its final part even in pipelined mode.
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
    }
    for(auto [offset,value]:std::array<std::pair<uint32_t,uint64_t>,8>{{{0,0},{16,0},{32,16},{48,32},{64,32},{80,0},{96,0},{112,16}}})
        check(ld<uint64_t>(memory+offset)==value);
    const auto after=current(),first_time=timestamp(0),last_time=timestamp(96);
    check(before<=first_time&&first_time<=last_time&&last_time<=after);
    check(first_time>0&&timestamp(16)>=first_time&&timestamp(112)<=last_time);
    {
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);clears_begin_submit();replay::written_reset();replay::dedup_reset();
        geometry(command); // No report: command-buffer retirement still accumulates these samples.
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
    }
    {
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);replay::written_reset();replay::dedup_reset();execute(command,across);
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
    }
    check(ld<uint64_t>(memory+128)==32);check(timestamp(128)>=last_time);
    // An internal masked-clear draw between two counted title Draw brackets
    // must not contribute to samples, even while the same render pass remains.
    const auto helper_excluded=report_list(1,144);
    {
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);
        clears_begin_submit();replay::written_reset();replay::dedup_reset();execute(command,reset_list);
        geometry(command,false);
        const float green[]={0,1,0,1};check(mask_clear(command,targets,0,15,green,{{0,0},{4,4}}));
        geometry(command,false);execute(command,helper_excluded);
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
    }
    check(ld<uint64_t>(memory+144)==32);
    log("native samples golden: two counted draws + uncounted helper clear = 32");
    // Consecutive Draw brackets share one render pass: exact sample totals
    // must be unchanged regardless of query grouping or later resets/reports.
    const std::array<unsigned,4> run_lengths={1,2,5,17};
    std::array<std::shared_ptr<CmdList>,4> run_reports;
    for(unsigned run=0;run<run_lengths.size();++run)run_reports[run]=report_list(1,160+run*16);
    {
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);
        clears_begin_submit();replay::written_reset();replay::dedup_reset();
        for(unsigned run=0;run<run_lengths.size();++run){
            execute(command,reset_list);
            for(unsigned draw=0;draw<run_lengths[run];++draw)geometry(command,false);
            execute(command,run_reports[run]);
        }
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
    }
    for(unsigned run=0;run<run_lengths.size();++run)check(ld<uint64_t>(memory+160+run*16)==16*run_lengths[run]);
    log("native samples consecutive runs: 1/2/5/17 draws return exact16/32/80/272");
    // Vulkan clears may contribute implementation-dependent query samples.
    // The original clear API between counted Draw brackets must contribute0.
    const auto ordinary_clear_excluded=report_list(1,224);
    {
        std::lock_guard lock(gpu_lock());auto command=frame_begin(false);
        clears_begin_submit();replay::written_reset();replay::dedup_reset();execute(command,reset_list);
        geometry(command,false);
        Cmd clear{Cmd::ClearColor};clear.n=0;clear.mask=15;clear.f[1]=clear.f[3]=1;
        draw_clear(command,targets,clear);
        geometry(command,false);execute(command,ordinary_clear_excluded);
        frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
    }
    check(ld<uint64_t>(memory+224)==32);
    log("native samples ordinary-clear exclusion: two counted draws + ClearColor = 32");
    // Reuse the frame-slot query pools with shrinking, empty and growing sets.
    // Unused queries must remain reset; used queries must not retain old values.
    for(unsigned frame=0;frame<24;++frame){
        const unsigned count=frame%6;
        const auto low=current();
        Upload padded_counter{};
        const auto allocation_test=std::getenv("NX_COUNTER_ALLOCATION_TEST");
        {
            std::lock_guard lock(gpu_lock());auto command=frame_begin(false);
            replay::written_reset();replay::dedup_reset();
            const auto upload_before=frame_upload_used();
            for(unsigned query=0;query<count;++query)native_counter_report(command,query%2?0:16,backing.gpu+256+16*query);
            if(allocation_test&&frame==1) {
                const auto bytes=frame_upload_used()-upload_before;
                log("native counter allocation bytes=%llu expected=%s",(unsigned long long)bytes,allocation_test);
                check(std::strcmp(allocation_test,"legacy")==0 ? bytes>=65536 : bytes<=1024);
                check(replay::written_read(command,reinterpret_cast<const uint8_t*>(memory+256),16,65536,256,padded_counter));
            }
            frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,draw_take_write_backs(),false);
        }
        const auto high=current();
        if(padded_counter.ptr) {
            check(std::memcmp(padded_counter.ptr,reinterpret_cast<const void*>(memory+256),16)==0);
            bool zero=true;for(unsigned i=16;i<65536;++i)zero&=padded_counter.ptr[i]==0;
            check(zero);log("native counter padded GPU read exact16/zero-tail PASS");
        }
        for(unsigned query=0;query<count;++query){const auto value=timestamp(256+16*query);
            if(!(value>=low&&value<=high))log("native timestamp bounds failure frame=%u query=%u low=%llu value=%llu high=%llu rawValue=%llu rawTime=%llu deltaLow=%lld deltaHigh=%lld",frame,query,
                (unsigned long long)low,(unsigned long long)value,(unsigned long long)high,
                (unsigned long long)ld<uint64_t>(memory+256+16*query),(unsigned long long)ld<uint64_t>(memory+264+16*query),
                (long long)(value-low),(long long)(value-high));
            if(!(value>=low&&value<=high)) {
                const auto raw=native_counter_query_for_probe(query);VkPhysicalDeviceProperties properties{};vk::p_vkGetPhysicalDeviceProperties(vk_physical(),&properties);
                const auto ratio=native_counter_ratio(properties.limits.timestampPeriod);
                log("native raw query failure query=%u rawTicks=%llu expectedNativeTicks=%llu observedNativeTicks=%llu ratio=%llu/%llu",query,
                    (unsigned long long)raw,(unsigned long long)native_gpu_counter_ticks(raw,ratio),
                    (unsigned long long)ld<uint64_t>(memory+264+16*query),(unsigned long long)ratio.numerator,(unsigned long long)ratio.denominator);
            }
            check(value>=low&&value<=high);
            const auto raw=native_counter_query_for_probe(query);check(raw!=UINT64_MAX);
            VkPhysicalDeviceProperties properties{};vk::p_vkGetPhysicalDeviceProperties(vk_physical(),&properties);
            check(ld<uint64_t>(memory+256+16*query)==0);
            check(ld<uint64_t>(memory+264+16*query)==native_gpu_counter_ticks(raw,native_counter_ratio(properties.limits.timestampPeriod)));}
    }
    api.x[0]=command_key;call("nvnCommandBufferFinalize");api.x[0]=pool_key;call("nvnMemoryPoolFinalize");destroy(texture_key);
}
