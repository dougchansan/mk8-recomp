#include "native_perf.h"
#include "native_measurement.h"
// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_counters.h"
#include "native_sample_query_scope.h"
#include "native_conditional.h"
#include "native_conditional_shader.h"
#include "native_counter_shaders.h"
#include "native_device.h"
#include "native_guest_span.h"
#include "nvn_draw_state.h"
#include "nvn_res_scale.h"
#include "nvn_tween.h"
#include "nvn_parallel.h"
#include <algorithm>
#include <array>
#include <vector>
#include <cstring>
#include <numeric>
#include <cstdlib>
#include <stdexcept>

namespace nx::nvn {
VkQueue vk_queue();
uint32_t vk_queue_family();
namespace {
using namespace vk;
constexpr uint32_t slots_count=kFrameSlots,query_count=16384,invalid_query=UINT32_MAX;
struct Slot {
    VkQueryPool samples=VK_NULL_HANDLE,timestamps=VK_NULL_HANDLE;
    uint32_t next_sample=0,next_timestamp=0,pending_first=0,pending_count=0;
    bool reports=false;
    uint32_t part=0,host_first=0,host_count=0,host_part=0;
    uint64_t host_epoch=0,submit_id=0,present_id=0;
    std::vector<uint64_t> host_values;
};
struct Kernel {VkDescriptorSetLayout descriptors=VK_NULL_HANDLE;VkPipelineLayout layout=VK_NULL_HANDLE;VkPipeline pipeline=VK_NULL_HANDLE;};
struct Counters {
    std::array<Slot,slots_count> slots;
    VkBuffer total=VK_NULL_HANDLE;VkDeviceMemory memory=VK_NULL_HANDLE;
    uint64_t result_offset=0;
    uint64_t cpu_samples=0,reset_epoch=0;
    Kernel sum,clock,conditional,area;
    VkBuffer predicates=VK_NULL_HANDLE;VkDeviceMemory predicates_memory=VK_NULL_HANDLE;uint64_t predicate_stride=0;
    VkDescriptorBufferInfo conditional_word{};  // the prepared condition's
    VkCommandBuffer conditional_prepared=VK_NULL_HANDLE;
    const uint8_t* conditional_record=nullptr;uint32_t conditional_mode=0,conditional_slot=UINT32_MAX;  // kNone: not kept
    bool conditional_active=false;
    VkQueryPool current_query=VK_NULL_HANDLE;VkCommandPool current_pool=VK_NULL_HANDLE;
    VkCommandBuffer current_command=VK_NULL_HANDLE;VkFence current_fence=VK_NULL_HANDLE;
    NativeCounterRatio ratio{};
    uint32_t slot=UINT32_MAX,active=invalid_query;
    VkCommandBuffer command=VK_NULL_HANDLE;
    bool initialized=false,enabled=false,draw_scope=false;
    bool total_zero=false;  // a reset not recorded: the sum in `total` counts as zero until settle_total() clears it
    // Reports of samples whose record is not written yet: each is one query's own result, the queries in a row.
    struct Later {VkDescriptorBufferInfo record;};
    std::vector<Later> later;uint32_t later_first=0;
    VkDescriptorBufferInfo run_total{};  // in-between frames: the sum as the recorded submit found it
} counters;
// Grouped precise queries passed native samples/conditional regressions and
// a complete Stadium race followed by Water Park's first lap. Explicit0 keeps
// the per-draw diagnostic control; all sample reports and waits stay intact.
bool coalesced_samples() {static const bool value=[] {const char* e=std::getenv("NX_COALESCE_SAMPLE_QUERIES");return !e||e[0]=='1';}();return value;}
bool sample_query_stats() {static const bool value=[] {const char* e=std::getenv("NX_COUNTER_QUERY_STATS");return e&&e[0]=='1';}();return value;}
// NX_CONDITION_REUSE=0: a condition is converted for every draw that has it, each time ending the render pass, as before.
// NX_CONDITION_AHEAD=0: only when a draw needs it, not before a pass begins.
bool condition_reuse() {static const bool value=[] {const char* e=std::getenv("NX_CONDITION_REUSE");return !e||e[0]!='0';}();return value;}
bool condition_ahead() {static const bool value=[] {const char* e=std::getenv("NX_CONDITION_AHEAD");return !e||e[0]!='0';}();return value;}
// Samples are counted from a reset on. Those of draws that a reset follows before any report are never read, and each
// pass of them costs the GPU a copy that waits: glow, light and display passes, most of a frame. They are not counted.
// NX_COUNTER_ALL=1: all are, as before.
bool counted_only() {static const bool value=[] {const char* e=std::getenv("NX_COUNTER_ALL");return !(e&&e[0]=='1');}();return value;}
struct Wanted {
    bool known=false,count=true;   // of the draws up to the next counter command
    bool first=true;               // no counter command in this submit yet
    uint32_t resets=0;             // submits in a row whose first counter command was a reset
    uint64_t left_out=0;
} wanted;
// A counter command was replayed: what follows it is looked at anew.
void wanted_next(bool reset) {
    if(wanted.first)wanted.first=false,wanted.resets=reset?wanted.resets+1:0;
    wanted.known=false;
}
bool wanted_now() {
    if(!counted_only())return true;
    if(!wanted.known){
        const NextCounter next=replay_next_counter();
        // At the end of a submit the next one decides, which is not known yet. A game that has begun each of its last
        // submits with a reset is taken to do so again.
        wanted.count=next==NextCounter::Report||next==NextCounter::Unknown||(next==NextCounter::None&&wanted.resets<8);
        wanted.known=true;
    }
    return wanted.count;
}
// A game tests several things one after another: reset, one draw, report, and again. Each reset and report ended the
// render pass and each report waited for its own copy. They are kept until something reads a record, and then copied
// together, once. NX_COUNTER_BATCH=0: one by one, as before.
bool batched_reports() {static const bool value=[] {const char* e=std::getenv("NX_COUNTER_BATCH");return !(e&&e[0]=='0');}();return value;}
constexpr size_t kMostLater=64;
// NX_COUNTER_TRACE=<submit>: that submit's counter commands, queries, copies and new conditions. 0: of two submits each time a
// file named counter_trace appears in the data folder.
uint64_t counter_submit=0,trace_from=1ull<<62;
void trace_wanted() {
    static const bool on=[] {const char* e=std::getenv("NX_COUNTER_TRACE");return e&&!std::strtoull(e,nullptr,10);}();
    if(!on||counter_submit%30)return;
    static const std::string path=plat::data_root()+"/counter_trace";
    if(std::remove(path.c_str())==0)trace_from=counter_submit;
}
bool tracing() {static const uint64_t at=[] {const char* e=std::getenv("NX_COUNTER_TRACE");return e?std::strtoull(e,nullptr,10):0ull;}();return counter_submit>=(at?at:trace_from)&&counter_submit<(at?at:trace_from)+2;}
struct ConditionCounts {uint64_t draws=0,converted=0,ahead=0,reused=0,ended=0,reset=0;} condition_counts;
uint64_t sample_draws=0,sample_queries=0,sample_ends=0;
// Explicit0 is the previous host-visible temporary path for measured controls.
bool local_results(){static const bool value=[] {const char* e=std::getenv("NX_COUNTER_LOCAL_RESULTS");return !e||e[0]!='0';}();return value;}
bool retired_results(){static const bool value=[] {const char* e=std::getenv("NX_COUNTER_HOST_RESOLVE");return !e||e[0]!='0';}();return value;}

void require(VkResult result,const char* operation) {
    if(result!=VK_SUCCESS)throw std::runtime_error(std::string("native counter ")+operation+" failed: "+std::to_string(result));
}
Kernel kernel(const uint32_t* code,size_t bytes,uint32_t bindings,uint32_t push_bytes) {
    Kernel result;
    std::array<VkDescriptorSetLayoutBinding,2> entries{};
    for(uint32_t index=0;index<bindings;++index)entries[index]={index,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr};
    VkDescriptorSetLayoutCreateInfo descriptors{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    descriptors.bindingCount=bindings;descriptors.pBindings=entries.data();
    require(p_vkCreateDescriptorSetLayout(vk_device(),&descriptors,nullptr,&result.descriptors),"descriptor layout");
    VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT,0,push_bytes};
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount=1;layout.pSetLayouts=&result.descriptors;layout.pushConstantRangeCount=1;layout.pPushConstantRanges=&push;
    require(p_vkCreatePipelineLayout(vk_device(),&layout,nullptr,&result.layout),"pipeline layout");
    VkShaderModuleCreateInfo module_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};module_info.codeSize=bytes;module_info.pCode=code;
    VkShaderModule module=VK_NULL_HANDLE;require(p_vkCreateShaderModule(vk_device(),&module_info,nullptr,&module),"shader module");
    VkComputePipelineCreateInfo pipeline{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pipeline.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};pipeline.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;
    pipeline.stage.module=module;pipeline.stage.pName="main";pipeline.layout=result.layout;
    const auto status=p_vkCreateComputePipelines(vk_device(),VK_NULL_HANDLE,1,&pipeline,nullptr,&result.pipeline);
    p_vkDestroyShaderModule(vk_device(),module,nullptr);require(status,"compute pipeline");
    return result;
}
void initialize() {
    if(counters.initialized)return;
    if(!vk_device()||!vk_features().shaderInt64)throw std::runtime_error("native counters require an initialized device with shaderInt64");
    VkPhysicalDeviceProperties properties{};p_vkGetPhysicalDeviceProperties(vk_physical(),&properties);
    uint32_t count=0;p_vkGetPhysicalDeviceQueueFamilyProperties(vk_physical(),&count,nullptr);
    std::vector<VkQueueFamilyProperties> families(count);p_vkGetPhysicalDeviceQueueFamilyProperties(vk_physical(),&count,families.data());
    if(vk_queue_family()>=count||families[vk_queue_family()].timestampValidBits!=64)
        throw std::runtime_error("native counter clock profile requires 64 timestamp bits");
    counters.ratio=native_counter_ratio(properties.limits.timestampPeriod);
    // NX_GPU_TIME_SCALE=N: the game's GPU clock runs N times slower (timestamps and the current GPU time alike). The
    // game times its GPU work with these and lowers its render resolution when a frame looks long.
    if(const char* e=std::getenv("NX_GPU_TIME_SCALE"))if(const uint64_t n=std::strtoull(e,nullptr,10);n>1){
        counters.ratio.denominator*=n;const uint64_t g=std::gcd(counters.ratio.numerator,counters.ratio.denominator);
        counters.ratio.numerator/=g;counters.ratio.denominator/=g;
        log("native counters: GPU time scaled down %llu times (NX_GPU_TIME_SCALE)",(unsigned long long)n);}
    counters.sum=kernel(native_counter_sum_spv,sizeof(native_counter_sum_spv),2,4);
    counters.clock=kernel(native_counter_clock_spv,sizeof(native_counter_clock_spv),1,16);
    // Prefix0..16 remains the accumulator/predicate ABI. GPU-only query data
    // follows at an aligned, disjoint range in the same owned allocation.
    const uint64_t alignment=std::max<uint64_t>(8,properties.limits.minStorageBufferOffsetAlignment);
    counters.result_offset=(16+alignment-1)&~(alignment-1);
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};buffer.size=counters.result_offset+uint64_t(query_count)*8;
    buffer.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    if(vk_conditional_rendering())buffer.usage|=VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
    require(p_vkCreateBuffer(vk_device(),&buffer,nullptr,&counters.total),"total buffer");
    VkMemoryRequirements requirements{};p_vkGetBufferMemoryRequirements(vk_device(),counters.total,&requirements);
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=requirements.size;
    allocation.memoryTypeIndex=memory_type(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    require(p_vkAllocateMemory(vk_device(),&allocation,nullptr,&counters.memory),"total allocation");
    require(p_vkBindBufferMemory(vk_device(),counters.total,counters.memory,0),"total binding");
    log("native counters: query scratch local=%u offset=%llu capacity=%u memory_type=%u",unsigned(local_results()),
        (unsigned long long)counters.result_offset,query_count*8,allocation.memoryTypeIndex);
    counters.initialized=true;
    log("native counters: GPU period %.9g ns, native ratio %llu/%llu, timestamp bits64",double(properties.limits.timestampPeriod),
        (unsigned long long)counters.ratio.numerator,(unsigned long long)counters.ratio.denominator);
}
Slot& context(VkCommandBuffer command) {
    if(!command||counters.command!=command||counters.slot>=slots_count)
        throw std::runtime_error("native counter command buffer is not the active frame part");
    return counters.slots[counters.slot];
}
void pool(VkCommandBuffer command,VkQueryPool& handle,VkQueryType type) {
    if(handle)return;
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};info.queryType=type;info.queryCount=query_count;
    require(p_vkCreateQueryPool(vk_device(),&info,nullptr,&handle),"query pool");
    p_vkCmdResetQueryPool(command,handle,0,query_count);
}
void barrier(VkCommandBuffer command,VkDescriptorBufferInfo buffer,VkAccessFlags source,VkAccessFlags destination,
             VkPipelineStageFlags before=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VkPipelineStageFlags after=VK_PIPELINE_STAGE_ALL_COMMANDS_BIT) {
    VkBufferMemoryBarrier memory{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};memory.srcAccessMask=source;memory.dstAccessMask=destination;
    memory.srcQueueFamilyIndex=memory.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
    memory.buffer=buffer.buffer;memory.offset=buffer.offset;memory.size=buffer.range;
    p_vkCmdPipelineBarrier(command,before,after,0,0,nullptr,1,&memory,0,nullptr);
}
void dispatch(VkCommandBuffer command,const Kernel& program,const VkDescriptorBufferInfo* buffers,uint32_t count,const void* push,uint32_t bytes) {
    const auto set=descriptor_set(program.descriptors);
    std::array<VkWriteDescriptorSet,2> writes{};
    for(uint32_t index=0;index<count;++index){auto& write=writes[index];write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet=set;write.dstBinding=index;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;write.pBufferInfo=buffers+index;}
    p_vkUpdateDescriptorSets(vk_device(),count,writes.data(),0,nullptr);
    p_vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,program.pipeline);
    p_vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,program.layout,0,1,&set,0,nullptr);
    p_vkCmdPushConstants(command,program.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,bytes,push);
    p_vkCmdDispatch(command,1,1,1);
}
void finish_samples(VkCommandBuffer command) {
    if(counters.active==invalid_query)return;
    auto& slot=context(command);
    if(!pass_open()||counters.draw_scope)throw std::runtime_error("native grouped query closed outside pass or inside Draw");
    const auto query=counters.active;
    p_vkCmdEndQuery(command,slot.samples,query);
    if(!slot.pending_count)slot.pending_first=query;
    if(query!=slot.pending_first+slot.pending_count)throw std::runtime_error("native query results are not contiguous");
    ++slot.pending_count;counters.active=invalid_query;
    if(sample_query_stats())++sample_ends;
}
void merge_retired_samples(VkCommandBuffer command) {
    if(!counters.cpu_samples)return;
    if(gpu_profile_marks_on())gpu_profile_mark(command,"counter retired merge");
    const auto value=counters.cpu_samples;counters.cpu_samples=0;
    const VkDescriptorBufferInfo data{counters.total,counters.result_offset,8},total{counters.total,0,8};
    barrier(command,data,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    // The inline value is copied into command-buffer storage at this call.
    p_vkCmdUpdateBuffer(command,data.buffer,data.offset,8,&value);
    barrier(command,data,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    barrier(command,total,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT);
    const VkDescriptorBufferInfo bindings[]={total,data};const uint32_t count=1;
    dispatch(command,counters.sum,bindings,2,&count,sizeof count);
    barrier(command,total,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    if(gpu_profile_marks_on())gpu_profile_mark(command,"outside passes (clears, uploads, copies)");
}
// The reset that was not recorded. No render pass is open.
void settle_total(VkCommandBuffer command) {
    if(!counters.total_zero)return;
    counters.total_zero=false;
    const VkDescriptorBufferInfo total{counters.total,0,8};
    barrier(command,total,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_TRANSFER_WRITE_BIT);
    p_vkCmdFillBuffer(command,counters.total,0,8,0);
    barrier(command,total,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
}
void scale_area(VkCommandBuffer command,const VkDescriptorBufferInfo& record) {  // NX_RES_SCALE: s times the pixels each way pass s*s times the samples
    if(!counters.area.pipeline)counters.area=kernel(native_counter_area_spv,sizeof(native_counter_area_spv),1,16);
    const uint64_t area[]={1920ull*1080,uint64_t(res::host_size(1920,res::scale()))*res::host_size(1080,res::scale())};
    dispatch(command,counters.area,&record,1,area,sizeof area);
}
// NX_REPORTS_ONCE: records every run of this submit writes. A report of the first run alone must not follow one of them:
// the later runs would leave the older value.
std::vector<const uint8_t*> each_run;
// The records of the reports kept for later, all at once.
void settle_reports(VkCommandBuffer command) {
    if(counters.later.empty())return;
    auto& slot=context(command);
    if(pass_open())draw_end_rendering(command,2);
    const auto list=std::move(counters.later);counters.later.clear();
    const uint32_t count=uint32_t(list.size());
    if(tracing())log("counter trace: %u reports written together",count);
    // In-between frames: the later runs of the submit find the records as the first left them.
    if(tween::g_reports_once)parallel::first_run_only(true);
    if(gpu_profile_marks_on())gpu_profile_mark(command,"counter query copy");
    pool(command,slot.timestamps,VK_QUERY_TYPE_TIMESTAMP);
    if(slot.next_timestamp>=query_count)throw std::runtime_error("native timestamp query capacity exceeded");
    // Every earlier use of the records and of the query results' place, here or in a command buffer queued before.
    VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    memory.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
    p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&memory,0,nullptr,0,nullptr);
    const uint64_t results=counters.result_offset;
    p_vkCmdCopyQueryPoolResults(command,slot.samples,counters.later_first,count,counters.total,results,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT);
    const auto time=slot.next_timestamp++;
    p_vkCmdWriteTimestamp(command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,slot.timestamps,time);
    p_vkCmdCopyQueryPoolResults(command,slot.timestamps,time,1,counters.total,results+uint64_t(count)*8,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT);
    memory.srcAccessMask=VK_ACCESS_MEMORY_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT;
    p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&memory,0,nullptr,0,nullptr);
    for(uint32_t index=0;index<count;++index){
        const auto& record=list[index].record;
        const VkBufferCopy parts[]={{results+uint64_t(index)*8,record.offset,8},{results+uint64_t(count)*8,record.offset+8,8}};
        p_vkCmdCopyBuffer(command,counters.total,record.buffer,2,parts);
    }
    if(gpu_profile_marks_on())gpu_profile_mark(command,"counter reduction");
    memory.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&memory,0,nullptr,0,nullptr);
    const uint64_t ratio[]={counters.ratio.numerator,counters.ratio.denominator};
    for(const auto& one:list)dispatch(command,counters.clock,&one.record,1,ratio,sizeof ratio);
    memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;
    if(res::on()){
        p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&memory,0,nullptr,0,nullptr);
        for(const auto& one:list)scale_area(command,one.record);
    }
    memory.dstAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;
    p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,0,1,&memory,0,nullptr,0,nullptr);
    if(gpu_profile_marks_on())gpu_profile_mark(command,"outside passes (clears, uploads, copies)");
    parallel::first_run_only(false);
}
// Whether this report can wait: what was drawn since a reset is one query, next to those of the reports waiting.
bool report_later(VkCommandBuffer command,Slot& slot,const uint8_t* destination) {
    if(!batched_reports()||!local_results())return false;
    if(tween::g_reports_once&&std::find(each_run.begin(),each_run.end(),destination)!=each_run.end())return false;
    finish_samples(command);
    if(!counters.total_zero||counters.cpu_samples||slot.pending_count!=1)return false;
    auto& later=counters.later;
    if(!later.empty()&&(later.size()>=kMostLater||slot.pending_first!=counters.later_first+later.size()))settle_reports(command);
    const auto to=replay::written_report_bind_later(command,destination);
    if(!to.buffer)return false;
    for(const auto& one:later)if(one.record.buffer==to.buffer&&one.record.offset==to.offset){settle_reports(command);break;}
    if(later.empty())counters.later_first=slot.pending_first;
    later.push_back({{to.buffer,to.offset,16}});
    return true;
}
void resolve(VkCommandBuffer command) {
    auto& slot=context(command);
    if(!slot.pending_count&&!counters.cpu_samples)return;
    draw_end_rendering(command,2);
    settle_total(command);
    merge_retired_samples(command);
    if(!slot.pending_count)return;
    const uint32_t count=slot.pending_count;
    if(tracing())log("counter trace: copy of %u queries",count);
    if(gpu_profile_marks_on())gpu_profile_mark(command,"counter query copy");
    VkDescriptorBufferInfo data{};
    if(local_results()){
        data={counters.total,counters.result_offset,uint64_t(count)*8};
        // Earlier reductions may still read this range, including in a queued
        // command buffer. Order all old reads/writes before reusing the prefix.
        barrier(command,data,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT);
    }else{
        const auto results=upload_alloc(uint64_t(count)*8,256);
        data={results.buffer,results.offset,uint64_t(count)*8};
    }
    p_vkCmdCopyQueryPoolResults(command,slot.samples,slot.pending_first,count,data.buffer,data.offset,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT);
    const VkDescriptorBufferInfo total{counters.total,0,8};
    barrier(command,data,VK_ACCESS_TRANSFER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    if(gpu_profile_marks_on())gpu_profile_mark(command,"counter reduction");
    barrier(command,total,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT);
    const VkDescriptorBufferInfo bindings[]={total,data};dispatch(command,counters.sum,bindings,2,&count,sizeof count);
    barrier(command,total,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    if(gpu_profile_marks_on())gpu_profile_mark(command,"outside passes (clears, uploads, copies)");
    slot.pending_count=0;
}
uint8_t* target(uint64_t address) {
    if(!address||(address&15))return nullptr;
    uint64_t offset=0;auto* memory=pool_at_gpu(address,&offset);
    if(!memory||offset>memory->size||16>memory->size-offset)return nullptr;
    const auto host=pool_host(*memory,offset);
    return host&&native_guest_span(host,16,3)?reinterpret_cast<uint8_t*>(host):nullptr;
}
void destroy_kernel(Kernel& program) {
    if(program.pipeline)p_vkDestroyPipeline(vk_device(),program.pipeline,nullptr);
    if(program.layout)p_vkDestroyPipelineLayout(vk_device(),program.layout,nullptr);
    if(program.descriptors)p_vkDestroyDescriptorSetLayout(vk_device(),program.descriptors,nullptr);
    program={};
}
}
bool native_counter_target_valid(uint64_t address) {return target(address)!=nullptr;}
void native_counter_frame_begin(uint32_t index,VkCommandBuffer command) {
    const auto reset_started = perf::enabled() ? perf::now() : 0;
    if(counters.conditional_active)throw std::runtime_error("native conditional scope crossed frames");
    if(index>=slots_count||counters.active!=invalid_query||counters.draw_scope)throw std::runtime_error("native counter frame lifecycle mismatch");
    if(!counters.later.empty())throw std::runtime_error("native counter reports escaped their command buffer");
    counters.slot=index;counters.command=command;counters.conditional_prepared=VK_NULL_HANDLE;
    replay::conditions().clear(); // The records may hold other values now.
    wanted.known=false,wanted.first=true;++counter_submit;trace_wanted();each_run.clear();
    auto& slot=counters.slots[index];
    if(slot.pending_count||slot.host_count)throw std::runtime_error("native counter results escaped their command buffer retirement");
    slot.part=0;slot.submit_id=measurement::submit_id;slot.present_id=measurement::present_id;
    static const bool full_reset = [] { const auto* e = std::getenv("NX_FULL_QUERY_RESET"); return e && e[0]=='1'; }();
    // Pools are reset completely when created. On reuse only queries issued in
    // their last use need resetting; every other slot is still in reset state.
    const auto samples = full_reset ? query_count : slot.next_sample;
    const auto timestamps = full_reset ? query_count : slot.next_timestamp;
    if(slot.samples && samples)p_vkCmdResetQueryPool(command,slot.samples,0,samples);
    if(slot.timestamps && timestamps)p_vkCmdResetQueryPool(command,slot.timestamps,0,timestamps);
    slot.next_sample=slot.next_timestamp=0;slot.reports=false;
    if(counters.enabled)pool(command,slot.samples,VK_QUERY_TYPE_OCCLUSION);
    if(tween::g_active){
        counters.run_total={};
        if(counters.initialized){
            const auto kept=upload_alloc(16,16);const VkBufferCopy copy{0,kept.offset,8};
            counters.run_total={kept.buffer,kept.offset,8};p_vkCmdCopyBuffer(command,counters.total,kept.buffer,1,&copy);
        }
    }
    if(reset_started) {
        static uint64_t calls=0,ns=0;
        ns+=perf::now()-reset_started;
        if(++calls%60==0){log("native counter reset over60: total_ms=%.6f full=%u",double(ns)/1e6,unsigned(full_reset));ns=0;}
    }
}
// In-between frames: the recorded commands run several times, each beginning with the queries not yet used and the sum as
// it was the first time. What saves the sum is among them, and saves the same value each time.
void native_counter_run_again(uint32_t index,VkCommandBuffer command) {
    if(index>=slots_count)return;
    const auto& slot=counters.slots[index];
    if(slot.samples&&slot.next_sample)p_vkCmdResetQueryPool(command,slot.samples,0,slot.next_sample);
    if(slot.timestamps&&slot.next_timestamp)p_vkCmdResetQueryPool(command,slot.timestamps,0,slot.next_timestamp);
    if(counters.run_total.buffer){const VkBufferCopy copy{counters.run_total.offset,0,8};p_vkCmdCopyBuffer(command,counters.run_total.buffer,counters.total,1,&copy);}
}
void native_counter_part_begin(VkCommandBuffer command) {
    if(counters.conditional_active)throw std::runtime_error("native conditional scope crossed frame parts");
    counters.conditional_prepared=VK_NULL_HANDLE;
    if(counters.active!=invalid_query)throw std::runtime_error("native counter query crossed command buffers");
    if(counters.slot>=slots_count||++counters.slots[counters.slot].part>=8)throw std::runtime_error("native counter part index mismatch");
    counters.command=command;
}
void native_counter_part_end(VkCommandBuffer command,bool guaranteed_retirement) {
    if(counters.command!=command)return;
    if(counters.active!=invalid_query)throw std::runtime_error("native counter draw query was not ended");
    if(counters.conditional_active)throw std::runtime_error("native conditional scope crossed command buffers");
    auto& slot=context(command);
    settle_reports(command);
    if(slot.pending_count&&!wanted_now())slot.pending_count=0; // Nothing reads them: a reset comes first.
    if(!slot.pending_count)return;
    if(retired_results()&&guaranteed_retirement){
        if(slot.host_count)throw std::runtime_error("native counter retirement range already owned");
        slot.host_first=slot.pending_first;slot.host_count=slot.pending_count;
        slot.host_part=slot.part;slot.host_epoch=counters.reset_epoch;slot.pending_count=0;
    }else resolve(command);
}
void native_counter_retired(uint32_t index,uint32_t queued_parts) {
    if(index>=slots_count)throw std::runtime_error("native counter retirement slot");
    auto& slot=counters.slots[index];if(!slot.host_count)return;
    if(slot.host_part>=8)throw std::runtime_error("native counter retirement part index");
    const uint32_t required=(1u<<(slot.host_part+1))-1;
    // NX_COUNTER_DEFER: a later submit may have reset the samples before this one retired. Its counts are from before
    // that reset and belong to no total now.
    static const bool deferred=[]{const char* e=std::getenv("NX_COUNTER_DEFER");return e&&e[0]=='1';}();
    if(deferred&&slot.samples&&slot.host_epoch!=counters.reset_epoch&&(queued_parts&required)==required){slot.host_count=0;return;}
    if(!slot.samples||slot.host_epoch!=counters.reset_epoch||(queued_parts&required)!=required)
        throw std::runtime_error("native counter retirement ownership mismatch");
    // Called after the existing full slot fence and before any query-pool reset.
    // Consume real, completed hardware-query values; availability failure is fatal.
    measurement::Context owner(slot.submit_id,slot.present_id);
    measurement::Scope measured("counter-retire",index,slot.host_count);
    slot.host_values.resize(slot.host_count);
    require(p_vkGetQueryPoolResults(vk_device(),slot.samples,slot.host_first,slot.host_count,
        slot.host_values.size()*sizeof(uint64_t),slot.host_values.data(),sizeof(uint64_t),VK_QUERY_RESULT_64_BIT),"retired sample results");
    for(const auto value:slot.host_values)counters.cpu_samples+=value;
    slot.host_count=0;
}
bool native_counter_requires_wait() {return counters.slot<slots_count&&counters.slots[counters.slot].reports;}
void native_counter_reset(VkCommandBuffer command,uint32_t type) {
    if(type!=1)throw std::invalid_argument("native counter reset supports samples-passed only");
    initialize();auto& slot=context(command);wanted_next(true);
    if(tracing())log("counter trace: reset, %u queries pending",slot.pending_count);
    if(!vk_features().occlusionQueryPrecise||zero_draws_on())throw std::runtime_error("native samples require precise occlusion and no overlapping diagnostic query");
    const bool later=batched_reports()&&counters.enabled&&slot.samples;
    if(later)finish_samples(command);
    else{draw_end_rendering(command,2);pool(command,slot.samples,VK_QUERY_TYPE_OCCLUSION);}
    if(counters.active!=invalid_query)throw std::runtime_error("native counter reset inside a draw");
    slot.pending_count=0;
    counters.cpu_samples=0;++counters.reset_epoch;
    condition_counts.reset+=replay::conditions().clear();
    counters.total_zero=true;
    if(!later)settle_total(command);
    counters.enabled=true;
}
void native_counter_settle(VkCommandBuffer command) {settle_reports(command);}
void native_counter_end_render_pass(VkCommandBuffer command) {finish_samples(command);}
void native_counter_before_helper_draw(VkCommandBuffer command) {
    // An explicit counted Draw bracket may use the helper as authored geometry.
    // Internal clears outside that bracket must never add title samples.
    if(!counters.draw_scope)finish_samples(command);
}
void native_counter_log_queries(uint64_t frames) {
    if(!frames||!sample_query_stats())return;
    log("native sample queries over %llu: draws=%llu queries=%llu ended=%llu coalesced=%u",
        (unsigned long long)frames,(unsigned long long)sample_draws,(unsigned long long)sample_queries,
        (unsigned long long)sample_ends,unsigned(coalesced_samples()));
    sample_draws=sample_queries=sample_ends=0;
}
uint32_t native_counter_draw_begin(VkCommandBuffer command) {
    if(!counters.enabled)return invalid_query;
    if(!wanted_now()){++wanted.left_out;return invalid_query;}
    auto& slot=context(command);
    if(!pass_open()||!slot.samples||counters.draw_scope||zero_draws_on())
        throw std::runtime_error("native occlusion query scope mismatch");
    if(sample_query_stats())++sample_draws;
    if(coalesced_samples()&&counters.active!=invalid_query){counters.draw_scope=true;return counters.active;}
    if(counters.active!=invalid_query||slot.next_sample>=query_count)
        throw std::runtime_error("native occlusion query scope/capacity mismatch");
    counters.active=slot.next_sample++;
    if(tracing())log("counter trace: query %u begins at draw %llu",counters.active,(unsigned long long)replay::g_stats.done);
    p_vkCmdBeginQuery(command,slot.samples,counters.active,VK_QUERY_CONTROL_PRECISE_BIT);
    counters.draw_scope=true;if(sample_query_stats())++sample_queries;
    return counters.active;
}
void native_counter_draw_end(VkCommandBuffer command,uint32_t query) {
    if(query==invalid_query)return;
    (void)context(command);
    if(counters.active!=query||!pass_open()||!counters.draw_scope)throw std::runtime_error("native occlusion query end mismatch");
    counters.draw_scope=false;
    if(!coalesced_samples())finish_samples(command);
}
void native_counter_report(VkCommandBuffer command,uint32_t type,uint64_t address) {
    static std::array<uint64_t,8> phase_ns{};
    static uint64_t profiled_reports=0;
    uint64_t phase_started=perf::enabled()?perf::now():0;
    auto phase=[&](unsigned index){if(phase_started){const auto now=perf::now();phase_ns[index]+=now-phase_started;phase_started=now;}};
    if(!native_counter_report_type(type)||replay::written_separate())throw std::invalid_argument("unsupported native counter report profile");
    auto* destination=target(address);if(!destination)throw std::invalid_argument("native counter result requires a live aligned writable range");
    initialize();auto& slot=context(command);if(type==1)wanted_next(false);
    if(tracing())log("counter trace: report type %u to %llx (%llx) at draw %llu",type,(unsigned long long)address,(unsigned long long)uintptr_t(destination),(unsigned long long)replay::g_stats.done);
    phase(0);
    if(type==1&&counters.enabled&&report_later(command,slot,destination)){
        slot.reports=true;
        replay::conditions().begin_operation();replay::conditions().look_ahead=true;
        return;
    }
    draw_end_rendering(command,2);
    settle_reports(command);
    phase(1);
    if(type==1){if(!counters.enabled)throw std::runtime_error("native samples report requires an initial reset");resolve(command);settle_total(command);}
    pool(command,slot.timestamps,VK_QUERY_TYPE_TIMESTAMP);
    if(slot.next_timestamp>=query_count)throw std::runtime_error("native timestamp query capacity exceeded");
    phase(2);
    const auto result=replay::written_report_bind(command,destination,16,16);
    if(tween::g_reports_once)each_run.push_back(destination);
    phase(3);
    const VkDescriptorBufferInfo record{result.buffer,result.offset,16};
    if(type==1){const VkDescriptorBufferInfo total{counters.total,0,8};barrier(command,total,VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_TRANSFER_READ_BIT);
        const VkBufferCopy copy{0,result.offset,8};p_vkCmdCopyBuffer(command,counters.total,result.buffer,1,&copy);}
    else p_vkCmdFillBuffer(command,result.buffer,result.offset,8,0);
    phase(4);
    const auto query=slot.next_timestamp++;
    p_vkCmdWriteTimestamp(command,type==16?VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT:VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,slot.timestamps,query);
    p_vkCmdCopyQueryPoolResults(command,slot.timestamps,query,1,result.buffer,result.offset+8,8,VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WAIT_BIT);
    phase(5);
    // Diagnostic control for visibility of the timestamp copy to its conversion.
    static const bool complete=[] {const char* e=std::getenv("NX_COUNTER_COMPLETE_VISIBILITY");return !e||e[0]!='0';}();
    barrier(command,record,complete?VK_ACCESS_MEMORY_WRITE_BIT:VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT,
        complete?VK_PIPELINE_STAGE_ALL_COMMANDS_BIT:VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    const uint64_t ratio[]={counters.ratio.numerator,counters.ratio.denominator};dispatch(command,counters.clock,&record,1,ratio,sizeof ratio);
    if(type==1&&res::on()){
        barrier(command,record,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        scale_area(command,record);
    }
    phase(6);
    barrier(command,record,VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    phase(7);
    if(phase_started && ++profiled_reports%300==0){
        log("native counter report over300: target=%.3f end-pass=%.3f pool=%.3f written-bind=%.3f fill=%.3f query-copy=%.3f conversion=%.3f barrier=%.3f ms",
            double(phase_ns[0])/1e6,double(phase_ns[1])/1e6,double(phase_ns[2])/1e6,double(phase_ns[3])/1e6,
            double(phase_ns[4])/1e6,double(phase_ns[5])/1e6,double(phase_ns[6])/1e6,double(phase_ns[7])/1e6);
        phase_ns={};
    }
    slot.reports=true;
    replay::conditions().begin_operation();replay::conditions().look_ahead=true; // The record is written.
    static uint64_t types=0;if(!(types&(1ull<<type))){types|=1ull<<type;log("native GPU counter report type=%u",type);}
}
// Failure-only authored probe: read a completed raw query without modifying it.
uint64_t native_counter_query_for_probe(uint32_t index) {
    std::lock_guard lock(gpu_lock());uint64_t ticks=0;
    if(counters.slot>=slots_count||index>=counters.slots[counters.slot].next_timestamp)return UINT64_MAX;
    const auto status=p_vkGetQueryPoolResults(vk_device(),counters.slots[counters.slot].timestamps,index,1,sizeof ticks,&ticks,sizeof ticks,VK_QUERY_RESULT_64_BIT);
    if(status!=VK_SUCCESS){log("native raw query probe status=%d",int(status));return UINT64_MAX;}
    return ticks;
}
uint64_t native_counter_current_ns() {
    perf::Scope perf_scope(perf::Region::Timestamp);
    std::lock_guard lock(gpu_lock());initialize();
    extern bool vk_calibrated_timestamp(uint64_t&, uint64_t&);
    uint64_t calibrated_ticks = 0, deviation = 0;
    if (vk_calibrated_timestamp(calibrated_ticks, deviation)) {
        static bool reported = false;
        if (!reported) {
            reported = true;
            log("native GPU clock: calibrated DEVICE domain, deviation=%llu ns, no queue submission",
                (unsigned long long)deviation);
        }
        return native_counter_timestamp_ns(native_gpu_counter_ticks(calibrated_ticks,counters.ratio));
    }
    if(!counters.current_pool){
        VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool_info.flags=VK_COMMAND_POOL_CREATE_TRANSIENT_BIT|VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool_info.queueFamilyIndex=vk_queue_family();
        require(p_vkCreateCommandPool(vk_device(),&pool_info,nullptr,&counters.current_pool),"current clock command pool");
        VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};allocation.commandPool=counters.current_pool;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;
        require(p_vkAllocateCommandBuffers(vk_device(),&allocation,&counters.current_command),"current clock command");
        VkQueryPoolCreateInfo query{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};query.queryType=VK_QUERY_TYPE_TIMESTAMP;query.queryCount=1;
        require(p_vkCreateQueryPool(vk_device(),&query,nullptr,&counters.current_query),"current clock query");
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};require(p_vkCreateFence(vk_device(),&fence,nullptr,&counters.current_fence),"current clock fence");
    }
    require(p_vkResetCommandPool(vk_device(),counters.current_pool,0),"current clock reset");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    require(p_vkBeginCommandBuffer(counters.current_command,&begin),"current clock begin");
    p_vkCmdResetQueryPool(counters.current_command,counters.current_query,0,1);
    p_vkCmdWriteTimestamp(counters.current_command,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,counters.current_query,0);
    require(p_vkEndCommandBuffer(counters.current_command),"current clock end");
    require(p_vkResetFences(vk_device(),1,&counters.current_fence),"current clock fence reset");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&counters.current_command;
    require(p_vkQueueSubmit(vk_queue(),1,&submit,counters.current_fence),"current clock submit");
    require(p_vkWaitForFences(vk_device(),1,&counters.current_fence,VK_TRUE,5000000000ull),"current clock wait");
    uint64_t ticks=0;require(p_vkGetQueryPoolResults(vk_device(),counters.current_query,0,1,sizeof ticks,&ticks,sizeof ticks,VK_QUERY_RESULT_64_BIT),"current clock result");
    return native_counter_timestamp_ns(native_gpu_counter_ticks(ticks,counters.ratio));
}
namespace {
const uint8_t* conditional_target(uint64_t address) {
    if(!address||(address&15))return nullptr;
    uint64_t offset=0;auto* pool=pool_at_gpu(address,&offset);
    if(!pool||offset>pool->size||24>pool->size-offset)return nullptr;
    if(pool->memory&&pool->memory>UINT64_MAX-offset)return nullptr;
    const auto host=pool_host(*pool,offset);
    if(!host||host>UINT64_MAX-23||!native_guest_span(host,24,1))return nullptr;
    if(!pool->memory)
        for(uint64_t byte=1;byte<24;++byte)
            if(pool_host(*pool,offset+byte)!=host+byte)return nullptr;
    return reinterpret_cast<const uint8_t*>(host);
}
struct Condition {const uint8_t* host;uint32_t mode;};
void predicate_buffer() {
    if(counters.predicates)return;
    VkPhysicalDeviceProperties properties{};p_vkGetPhysicalDeviceProperties(vk_physical(),&properties);
    const uint64_t alignment=std::max<uint64_t>(16,properties.limits.minStorageBufferOffsetAlignment);
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};buffer.size=alignment*kConditionSlots;
    buffer.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT|VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT;
    VkBuffer made=VK_NULL_HANDLE;require(p_vkCreateBuffer(vk_device(),&buffer,nullptr,&made),"predicate buffer");
    VkMemoryRequirements requirements{};p_vkGetBufferMemoryRequirements(vk_device(),made,&requirements);
    VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=requirements.size;
    allocation.memoryTypeIndex=memory_type(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    require(p_vkAllocateMemory(vk_device(),&allocation,nullptr,&counters.predicates_memory),"predicate allocation");
    require(p_vkBindBufferMemory(vk_device(),made,counters.predicates_memory,0),"predicate binding");
    counters.predicates=made;counters.predicate_stride=alignment;
}
// In-between frames, with NX_REPORTS_ONCE: what a condition decided in the first run holds for the later ones. They find the
// records as the submit's last reports left them, not as they were when the condition was read: a record that is reported
// again after its condition hid other draws than in the first run (racers lost the light that is drawn around them and were
// black). NX_CONDITIONS_ONCE=0: every run decides anew.
bool conditions_once() {static const bool value=[] {const char* e=std::getenv("NX_CONDITIONS_ONCE");return !(e&&e[0]=='0');}();return value&&tween::g_reports_once;}
VkDescriptorBufferInfo predicate(uint32_t slot) {return {counters.predicates,slot*counters.predicate_stride,16};}
// No render pass is open. One barrier before all of them and one after: they write a slot each.
void convert(VkCommandBuffer command,const std::vector<Condition>& list) {
    settle_reports(command);
    predicate_buffer();
    if(conditions_once())parallel::first_run_only(true);
    if(!counters.conditional.pipeline)counters.conditional=kernel(native_conditional_spv,sizeof(native_conditional_spv),2,4);
    // Kept before the records are read: reading may wait for an earlier submit, whose results may then reach a record
    // that was read already, and that drops it. Those are read again (the waits run out with the submits in flight).
    auto& kept=replay::conditions();
    std::vector<uint32_t> slots(list.size());std::vector<Upload> sources(list.size());std::vector<uint8_t> stays(list.size());
    std::vector<size_t> todo(list.size());for(size_t index=0;index<todo.size();++index)todo[index]=index;
    for(int round=0;round<4&&!todo.empty();++round){
        for(const auto index:todo)slots[index]=kept.store(list[index].host,list[index].mode);
        for(const auto index:todo)stays[index]=kept.find(list[index].host,list[index].mode)==slots[index];
        for(const auto index:todo)sources[index]=replay::read_upload_outside(command,list[index].host,24,24,256);
        todo.clear();
        for(size_t index=0;index<list.size();++index)
            if(stays[index]&&kept.find(list[index].host,list[index].mode)!=slots[index])todo.push_back(index);
    }
    replay::dedup_forget_last(); // This may run in the middle of another read.
    // The records' last writes, and every earlier use of the slots, in this command buffer or one queued before it.
    VkMemoryBarrier memory{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    memory.srcAccessMask=VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_SHADER_WRITE_BIT;
    p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,0,1,&memory,0,nullptr,0,nullptr);
    for(size_t index=0;index<list.size();++index){
        const VkDescriptorBufferInfo bindings[]={predicate(slots[index]),
            {sources[index].buffer,sources[index].offset,24}};
        dispatch(command,counters.conditional,bindings,2,&list[index].mode,sizeof(uint32_t));
        if(!index)counters.conditional_word=bindings[0];
    }
    memory.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;memory.dstAccessMask=VK_ACCESS_CONDITIONAL_RENDERING_READ_BIT_EXT;
    p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_CONDITIONAL_RENDERING_BIT_EXT,0,1,&memory,0,nullptr,0,nullptr);
    if(conditions_once())parallel::first_run_only(false);
    condition_counts.converted+=list.size();
    if(tracing())for(const auto& one:list)log("counter trace: condition %llx mode %u at draw %llu, %s",(unsigned long long)uintptr_t(one.host),one.mode,(unsigned long long)replay::g_stats.done,replay::written_overlaps(one.host,24)?"reported in this submit":"from before it");
}
// The conditions ahead that are not converted, added to `list`. One that is written before its draw comes is dropped
// by that write like any other, and converted again.
void add_ahead(std::vector<Condition>& list) {
    auto& kept=replay::conditions();
    if(!condition_ahead()||!kept.look_ahead)return;
    kept.look_ahead=false;
    // Never the slot of the condition the next draw was prepared with: only slots not given out since the last clear.
    const size_t own=list.size(),most=std::min<size_t>(512,kept.room());
    if(own>=most)return;
    bool more=false;
    replay_conditions_ahead([&](const Cmd& c) {
        const auto* host=c.n<=1?conditional_target(c.a[0]):nullptr;
        if(!host||kept.find(host,c.n)!=ConvertedConditions::kNone)return true;
        for(const auto& have:list)if(have.host==host&&have.mode==c.n)return true;
        list.push_back({host,c.n});
        more=list.size()>=most;
        return !more;
    });
    kept.look_ahead=more; // The rest before the next pass.
    condition_counts.ahead+=list.size()-own;
}
}
bool native_conditional_target_valid(uint64_t address) {return conditional_target(address)!=nullptr;}
void native_conditional_ahead(VkCommandBuffer command) {
    if(!condition_reuse()||!condition_ahead()||!replay::conditions().look_ahead||!vk_conditional_rendering())return;
    if(pass_open()||replay::written_separate()||counters.command!=command||counters.conditional_active)return;
    std::vector<Condition> list;add_ahead(list);
    if(list.empty())return;
    initialize();
    const auto word=counters.conditional_word; // A draw may have prepared its own just before.
    convert(command,list);
    counters.conditional_word=word;
    // Converting these may have let a late report reach the prepared one's record: that one again.
    if(counters.conditional_prepared==command&&counters.conditional_slot!=ConvertedConditions::kNone&&
       replay::conditions().find(counters.conditional_record,counters.conditional_mode)!=counters.conditional_slot){
        convert(command,{{counters.conditional_record,counters.conditional_mode}});
        counters.conditional_slot=replay::conditions().find(counters.conditional_record,counters.conditional_mode);
    }
}
void native_conditional_log() {
    const auto& n=condition_counts;
    if(n.draws+n.converted)
        log("nvn conditions: %llu prepared, %llu found converted, %llu converted (%llu of them ahead), %llu render passes ended, "
            "%llu dropped by counter resets",(unsigned long long)n.draws,(unsigned long long)n.reused,(unsigned long long)n.converted,
            (unsigned long long)n.ahead,(unsigned long long)n.ended,(unsigned long long)n.reset);
    condition_counts={};
    if(wanted.left_out)log("native counters: %llu draws not counted, as no report reads them",(unsigned long long)wanted.left_out);
    wanted.left_out=0;
}
void native_conditional_prepare(VkCommandBuffer command,uint64_t address,uint32_t mode) {
    if(mode>1||!native_conditional_target_valid(address)||replay::written_separate())
        throw std::invalid_argument("unsupported native conditional render range or mode");
    // Without VK_EXT_conditional_rendering (MoltenVK) the draws run unconditionally: the condition only skips work the
    // game expects to be hidden (occlusion), so drawing it anyway gives the same picture at some GPU cost.
    if(!vk_conditional_rendering()){static bool logged=false;if(!logged){logged=true;log("nvn/vk: no conditional rendering on this device: conditional draws run unconditionally");}return;}
    initialize();context(command);
    if(counters.conditional_active)throw std::runtime_error("native conditional rendering cannot nest");
    ++condition_counts.draws;
    if(condition_reuse()){
        const auto* record=conditional_target(address);
        if(const auto slot=replay::conditions().find(record,mode);slot!=ConvertedConditions::kNone){
            ++condition_counts.reused;counters.conditional_word=predicate(slot);
        }else{
            if(pass_open()){++condition_counts.ended;draw_end_rendering(command,2);}
            std::vector<Condition> list{{record,mode}};add_ahead(list);
            convert(command,list);
        }
        counters.conditional_prepared=command;
        counters.conditional_record=record;counters.conditional_mode=mode;
        counters.conditional_slot=replay::conditions().find(record,mode);
        return;
    }
    condition_counts.ended+=pass_open();++condition_counts.converted;
    draw_end_rendering(command,2);
    if(!counters.conditional.pipeline)counters.conditional=kernel(native_conditional_spv,sizeof(native_conditional_spv),2,4);
    uint64_t offset=0;auto* pool=pool_at_gpu(address,&offset);
    const auto host=reinterpret_cast<const uint8_t*>(pool_host(*pool,offset));
    const auto source=replay::read_upload(command,host,24,24,256);
    const VkDescriptorBufferInfo input{source.buffer,source.offset,24},output{counters.total,0,16};
    barrier(command,input,VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_SHADER_READ_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    barrier(command,output,VK_ACCESS_MEMORY_READ_BIT|VK_ACCESS_MEMORY_WRITE_BIT,VK_ACCESS_SHADER_WRITE_BIT,VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    const VkDescriptorBufferInfo bindings[]={output,input};dispatch(command,counters.conditional,bindings,2,&mode,sizeof mode);
    barrier(command,{counters.total,8,4},VK_ACCESS_SHADER_WRITE_BIT,VK_ACCESS_CONDITIONAL_RENDERING_READ_BIT_EXT,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_CONDITIONAL_RENDERING_BIT_EXT);
    counters.conditional_prepared=command;counters.conditional_word=output;
}
void native_conditional_begin(VkCommandBuffer command) {
    if(!vk_conditional_rendering())return;
    if(!pass_open()||counters.conditional_active||counters.conditional_prepared!=command)
        throw std::runtime_error("native conditional rendering scope mismatch");
    VkConditionalRenderingBeginInfoEXT info{VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT};
    info.buffer=counters.conditional_word.buffer;info.offset=counters.conditional_word.offset+8;
    p_vkCmdBeginConditionalRenderingEXT(command,&info);
    counters.conditional_active=true;
}
void native_conditional_end(VkCommandBuffer command) {
    if(!vk_conditional_rendering())return;
    if(!counters.conditional_active||counters.conditional_prepared!=command)
        throw std::runtime_error("native conditional rendering end mismatch");
    p_vkCmdEndConditionalRenderingEXT(command);
    counters.conditional_active=false;counters.conditional_prepared=VK_NULL_HANDLE;
}
void native_counter_release() {
    if(!vk_device())return;
    for(auto& slot:counters.slots){if(slot.samples)p_vkDestroyQueryPool(vk_device(),slot.samples,nullptr);if(slot.timestamps)p_vkDestroyQueryPool(vk_device(),slot.timestamps,nullptr);}
    if(counters.current_fence)p_vkDestroyFence(vk_device(),counters.current_fence,nullptr);
    if(counters.current_query)p_vkDestroyQueryPool(vk_device(),counters.current_query,nullptr);
    if(counters.current_pool)p_vkDestroyCommandPool(vk_device(),counters.current_pool,nullptr);
    destroy_kernel(counters.sum);destroy_kernel(counters.clock);destroy_kernel(counters.conditional);destroy_kernel(counters.area);
    if(counters.total)p_vkDestroyBuffer(vk_device(),counters.total,nullptr);
    if(counters.memory)p_vkFreeMemory(vk_device(),counters.memory,nullptr);
    if(counters.predicates)p_vkDestroyBuffer(vk_device(),counters.predicates,nullptr);
    if(counters.predicates_memory)p_vkFreeMemory(vk_device(),counters.predicates_memory,nullptr);
    replay::conditions().clear();
    counters={};
}
}
