#include "native_thread_policy_probe.h"
#include "native_measurement.h"
#include <source_location>
#include "nvn/native_readback_memory.h"
namespace nx::nvn {VkQueue vk_queue();uint32_t vk_queue_family();}
namespace nx::nvn {uint64_t native_early_chunks_for_probe();}
#if defined(_WIN32)
#include <windows.h>
#include "native_failure.h"
#endif
#include <algorithm>
#include <atomic>
#include <thread>
#include <chrono>
#include <map>
#include <set>
#include <limits>
#include <array>
// SPDX-License-Identifier: GPL-3.0-or-later
// Same compiled runtime as the game, but no guest modules are loaded or executed.
#include <nx/runtime.h>
#include "ipc.h"
#include "native_exit_policy.h"
#include "platform.h"
#include "nvn/native_device.h"
#include "nvn/native_raster_policy.h"
#include "nvn/nvn_vk.h"
#include "nvn/nvn_pacer.h"
#include "nvn/nvn_draw_state.h"
#include "nvn/sdk53_texture_wire.h"
#include "nvn/native_texture_registration.h"
#include "native_mii/random.h"
namespace nx::nvn {std::recursive_mutex& gpu_lock();GpuImage* ensure_contents(VkCommandBuffer,uint64_t);}
namespace nx::nvn {std::map<uint64_t, std::set<uint64_t>>& pool_textures();}
#include <iostream>
#include <cstdlib>
#include <string_view>
namespace nx::nvn { std::shared_ptr<CmdList> peek_list(uint64_t); }  // nvn_cmd.cpp
namespace {
std::atomic<uint32_t> audio_probe_count{0},audio_probe_mask{0};
std::atomic<bool> audio_probe_bad{false};
void authored_audio_done(void* context) noexcept {
    const auto id=reinterpret_cast<uintptr_t>(context);
    if(id<1||id>4){audio_probe_bad=true;return;}
    if(audio_probe_mask.fetch_or(1u<<id)&(1u<<id))audio_probe_bad=true;
    ++audio_probe_count;
}
void other_audio_done(void*) noexcept {audio_probe_bad=true;}
unsigned callback_calls=0;uint64_t expected_control=0;bool callback_adds=true;
void authored_memory_callback(nx::CPU& c){
 if(c.x[1]!=1||c.x[2]>4096||c.x[3]!=expected_control)throw std::runtime_error("callback ABI assertion");
 ++callback_calls;if(!callback_adds)return;c.x[1]=expected_control;c.x[2]=4096;auto add=nx::hle_lookup("nvnCommandBufferAddControlMemory");if(!add)throw std::runtime_error("control memory entry missing");add(c);
}
nx::HleRegistrar authored_registration("authoredMemoryCallback",authored_memory_callback);
}
#include "native_avc_bridge_probe.h"
#include "native_buffer_texture_probe.h"
#include "native_volume_sample_probe.h"
#include "native_small_r11_probe.h"
#include "native_gpu_volume_probe.h"
#include "native_rgb565_probe.h"
#include "native_bc3_block_probe.h"
#include "native_uniform_snapshot_probe.h"
#include "native_single_layer_array_sample_probe.h"
#include "native_counter_probe.h"
#include "native_span_cache_probe.h"
#include "native_texture_compare_read_probe.h"
#include "native_command_tail_probe.h"
#include "native_empty_draw_probe.h"
#include "native_null_sampler_probe.h"
#include "native_conditional_probe.h"
#include "native_point_probe.h"
#include "native_pipeline_recipe_probe.h"
#include "native_overlay.h"
#include "native_early_chunk_probe.h"
#include "native_depth_contract_probe.h"
#include "native_counter_sync_probe.h"
#include "native_wait_cancellation_probe.h"
#include "native_frame_context_probe.h"
#include "native_call_phase_probe.h"
#include "native_worker_inventory_probe.h"
#include "native_callback_state_probe.h"
#include "native_record_capacity_probe.h"
#include "native_texture_property_probe.h"
#include "native_texture_snapshot_probe.h"
#include "native_wait_timeout_cancel_probe.h"
#include "native_buffer_lineage_probe.h"
#include "native_parallel_race_probe.h"

namespace {
int upload_dedup_probe() {
    using namespace nx::nvn;
    using namespace nx::nvn::replay;
#if defined(_WIN32)
    _putenv_s("NX_ASYNC_GPU", "2");
    _putenv_s("NX_PIPELINED", "0");
#endif
    unsigned checks = 0;
    auto require = [&](bool value, const std::source_location site = std::source_location::current()) {
        ++checks;
        if (!value) throw std::runtime_error("upload dedup assertion " + std::to_string(checks) + " at " + std::to_string(site.line()));
    };
    const bool disabled = std::getenv("NX_NO_DEDUP") != nullptr;
    nx::memory_init();
    const auto device = nx::kernel_alloc(7008, 16);
    nx::vm_set(device, 7008, nx::kMemHeap, 3);
    require(initialize_native_device(device, 0));
    std::lock_guard lock(gpu_lock());
    require(frame_begin(true) != VK_NULL_HANDLE);
    // Close initialization's empty stats window before the authored sequence.
    dedup_log();
    dedup_reset();
    std::vector<uint8_t> source(131072);
    auto* p = source.data();
    for (unsigned i = 0; i < 64; ++i) p[i] = uint8_t(i * 17 + 31);
    auto slot = [](const uint8_t* value) { const auto n = uintptr_t(value); return (n >> 4 ^ n >> 14) & 1023; };
    uint8_t* q = nullptr;
    for (size_t i = 512; i + 64 <= source.size(); i += 16) {
        if (slot(p + i) == slot(p)) { q = p + i; break; }
    }
    require(q != nullptr);
    std::memcpy(q, p, 64);
    uint64_t checksum = 0;
    auto upload = [&](const uint8_t* bytes, uint64_t size, uint64_t padded, uint64_t align) {
        auto result = dedup_upload(bytes, size, padded, align);
        require(result.buffer != VK_NULL_HANDLE && result.ptr != nullptr);
        require(result.offset % align == 0);
        bool exact = true;
        for (uint64_t i = 0; i < padded; ++i) {
            exact &= result.ptr[i] == (bytes && i < size ? bytes[i] : 0);
            checksum += result.ptr[i];
        }
        require(exact);
        return result;
    };
    upload(nullptr, 0, 32, 16);
    upload(p, 0, 16, 16);
    upload_alloc(1, 2);  // Force the following align=1 upload to an odd offset.
    auto first = upload(p, 32, 48, 1);
    require((first.offset & 1) == 1);
    const auto original = p[0];
    p[0] ^= 0xff;
    require(first.ptr[0] == original);  // The upload owns a copy, not guest storage.
    p[0] = original;
    auto front = upload(p, 32, 48, 1);
    require((front.offset == first.offset) == !disabled);
    auto collision = upload(q, 32, 48, 1);
    require(collision.offset != front.offset);
    auto fallback = upload(p, 32, 48, 1);
    require((fallback.offset == first.offset) == !disabled);
    auto aligned = upload(p, 32, 48, 2);
    require(aligned.offset != fallback.offset);
    auto resized = upload(p, 31, 48, 2);
    require(resized.offset != aligned.offset);
    auto padded = upload(p, 31, 64, 2);
    require(padded.offset != resized.offset);
    p[4] ^= 0x5a;
    dedup_invalidate(p + 4, 1);
    auto invalidated = upload(p, 31, 64, 2);
    require(invalidated.offset != padded.offset);
    dedup_invalidate(p + 256, 1);
    auto untouched = upload(p, 31, 64, 2);
    require((untouched.offset == invalidated.offset) == !disabled);
    dedup_reset();
    auto reset = upload(p, 31, 64, 2);
    require(reset.offset != untouched.offset);
    dedup_log();
    frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, false);
    require(gpu_wait(gpu_serial()));
    std::cout << "native upload dedup checks=" << checks << " calls=12 checksum=" << checksum
              << " disabled=" << disabled << " guest_modules=0 PASS\n";
    return 0;
}
}  // namespace

namespace {
int upload_dedup_wrap_probe() {
    using namespace nx::nvn;
    using namespace nx::nvn::replay;
#if defined(_WIN32)
    _putenv_s("NX_ASYNC_GPU", "2"); _putenv_s("NX_PIPELINED", "0");
#endif
    unsigned checks = 0;
    auto require = [&](bool ok) { ++checks; if (!ok) throw std::runtime_error("dedup wrap check " + std::to_string(checks)); };
    nx::memory_init(); const auto device = nx::kernel_alloc(7008, 16);
    nx::vm_set(device, 7008, nx::kMemHeap, 3); require(initialize_native_device(device, 0));
    std::lock_guard lock(gpu_lock()); require(frame_begin(true) != VK_NULL_HANDLE);
    const auto ring = frame_ring_size(); require(ring >= 4096);
    dedup_log(); dedup_reset();
    std::array<uint8_t, 512> source{};
    auto* p = source.data() + 256; auto* q = source.data() + 128;
    std::memset(p, 0x35, 32); std::memset(q, 0x76, 32);
    auto first = dedup_upload(p, 32, 64, 16); require(first.offset == 0);
    auto padding_ok = [](const Upload& upload, uint8_t byte) {
        for (unsigned i = 0; i < 64; ++i) if (upload.ptr[i] != (i < 32 ? byte : 0)) return false;
        return true;
    };
    require(padding_ok(first, 0x35));
    // The next fresh key's lower_bound hint points to p's live node. The actual
    // allocation wraps over its own empty command stream and destroys that node.
    upload_alloc(ring - 64 - 16, 16);
    auto wrapped = dedup_upload(q, 32, 64, 16);
    require(wrapped.offset == 0 && padding_ok(wrapped, 0x76));
    auto reused = dedup_upload(q, 32, 64, 16);
    require(reused.offset == wrapped.offset && padding_ok(reused, 0x76));
    auto recreated = dedup_upload(p, 32, 64, 16);
    require(recreated.offset == 64 && padding_ok(recreated, 0x35));
    dedup_log(); frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, false);
    require(gpu_wait(gpu_serial()));
    std::cout << "native upload dedup wrap checks=" << checks << " calls=4 ring=" << ring << " guest_modules=0 PASS\n";
    return 0;
}

int upload_dedup_bench() {
    using namespace nx::nvn;
    using namespace nx::nvn::replay;
#if defined(_WIN32)
    _putenv_s("NX_ASYNC_GPU", "2"); _putenv_s("NX_PIPELINED", "0");
#endif
    auto require = [](bool ok) { if (!ok) throw std::runtime_error("dedup benchmark control"); };
    nx::memory_init(); const auto device = nx::kernel_alloc(7008, 16);
    nx::vm_set(device, 7008, nx::kMemHeap, 3); require(initialize_native_device(device, 0));
    std::lock_guard lock(gpu_lock()); require(frame_begin(true) != VK_NULL_HANDLE);
    constexpr unsigned entries = 1536, iterations = 1024, repeats = 4;
    require(std::getenv("NX_NO_DEDUP") == nullptr);
    require(frame_ring_size() >= uint64_t(iterations + 4) * entries * 48 + 64);
    std::vector<uint8_t> source(entries * 64);
    for (unsigned i = 0; i < entries; ++i) for (unsigned b = 0; b < 32; ++b) source[i * 64 + b] = uint8_t(i * 13 + b * 7);
    auto iteration = [&] {
        dedup_reset(); uint64_t checksum = 0;
        for (unsigned i = 0; i < entries; ++i) for (unsigned repeat = 0; repeat < repeats; ++repeat) {
            auto result = dedup_upload(source.data() + i * 64, 32, 48, 16);
            checksum += result.ptr[0];
            if (i + 1 == entries && repeat + 1 == repeats) {
                require(std::memcmp(result.ptr, source.data() + i * 64, 32) == 0);
                for (unsigned b = 32; b < 48; ++b) require(result.ptr[b] == 0);
            }
        }
        return checksum;
    };
    for (unsigned warm = 0; warm < 4; ++warm) require(iteration() == 783360);
    uint64_t cpu_before = 0, cycles_before = 0;
#if defined(_WIN32)
    auto cpu_stamp = [&] {
        FILETIME created{}, exited{}, kernel{}, user{};
        require(GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user));
        const auto ticks = [](const FILETIME& value) { return uint64_t(value.dwLowDateTime) | (uint64_t(value.dwHighDateTime) << 32); };
        return ticks(kernel) + ticks(user);
    };
    cpu_before = cpu_stamp();
    require(QueryThreadCycleTime(GetCurrentThread(), &cycles_before));
#endif
    const auto start = nx::plat::monotonic_ns();
    uint64_t checksum = 0;
    for (unsigned i = 0; i < iterations; ++i) checksum += iteration();
    const auto elapsed = nx::plat::monotonic_ns() - start;
    uint64_t cpu_100ns = 0, raw_cycles = 0;
#if defined(_WIN32)
    const auto cpu_after = cpu_stamp(); uint64_t cycles_after = 0;
    require(QueryThreadCycleTime(GetCurrentThread(), &cycles_after));
    require(cpu_after > cpu_before && cycles_after > cycles_before);
    cpu_100ns = cpu_after - cpu_before; raw_cycles = cycles_after - cycles_before;
#endif
    require(checksum == 802160640);
    frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, {}, false); require(gpu_wait(gpu_serial()));
    std::cout << "native upload dedup bench iterations=1024 entries=1536 queries=6291456 checksum=" << checksum
              << " elapsed_ns=" << elapsed << " cpu_100ns=" << cpu_100ns << " raw_cycles=" << raw_cycles << " guest_modules=0 PASS\n";
    return 0;
}
}  // namespace

int main(int argc,char** argv){try{
 // Authored result records are part of verification. Do not silently lose a
 // buffered completion record or accept a failed redirected output stream.
 std::cout.setf(std::ios::unitbuf);
 std::cout.exceptions(std::ios::badbit | std::ios::failbit);
 if(argc==2&&std::string_view(argv[1])=="--upload-dedup-probe")return upload_dedup_probe();
 if(argc==2&&std::string_view(argv[1])=="--upload-dedup-wrap")return upload_dedup_wrap_probe();
 if(argc==2&&std::string_view(argv[1])=="--upload-dedup-bench")return upload_dedup_bench();
 if(argc==4&&std::string_view(argv[1])=="--buffer-lineage")return authored_buffer_lineage::run(argv[2],std::string_view(argv[3])=="cap");
 if(argc==2&&std::string_view(argv[1])=="--texture-property-cache")return native_texture_property_probe();
 if(argc==2&&std::string_view(argv[1])=="--texture-snapshot-index")return native_texture_snapshot_probe(false);
 if(argc==2&&std::string_view(argv[1])=="--texture-snapshot-workload")return native_texture_snapshot_probe(true);
 if(argc==2&&std::string_view(argv[1])=="--wait-timeout-cancel-race")return native_wait_timeout_cancel_probe();
 if(argc==2&&std::string_view(argv[1])=="--record-capacity-bench")return native_record_capacity_bench();
 if(argc==2&&std::string_view(argv[1])=="--call-phase")return authored_call_phase::run();
 if(argc==2&&std::string_view(argv[1])=="--call-phase-callbacks")return authored_call_phase::run(true);
 if(argc==2&&std::string_view(argv[1])=="--worker-inventory")return authored_worker_inventory::run();
 if(argc==2&&std::string_view(argv[1])=="--worker-context")return authored_worker_inventory::run(true);
 if(argc==2&&std::string_view(argv[1])=="--worker-context-invalid")return authored_worker_inventory::run(true,true);
 if(argc==3&&std::string_view(argv[1])=="--callback-state")return authored_callback_state::run(argv[2]);
 if(argc==2&&std::string_view(argv[1])=="--frame-context")return authored_frame_context::run();
 if(argc==2&&std::string_view(argv[1])=="--frame-context-mutex")return authored_frame_context::run_mutex();
 if(argc==2&&std::string_view(argv[1])=="--thread-policy")return authored_thread_probe::run();
 if(argc==2&&std::string_view(argv[1])=="--overlay"){unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("overlay assertion "+std::to_string(n));};std::vector<uint32_t> px;uint32_t w=0,h=0;check(nx::overlay_raster({"FPS 59.9","MAX 16.67 MS"},2,px,w,h));check(w==12*12+8&&h==2*18+8&&px.size()==size_t(w)*h);size_t lit=0;for(uint32_t p:px)lit+=p==0xFF40FF40u;check(lit>0&&lit<px.size()/2);check(px[0]==0xFF101010u&&px[size_t(w)*h-1]==0xFF101010u);std::vector<uint32_t> one;check(nx::overlay_raster({"1"},1,one,w,h));check(w==10&&h==13);const char* expect[7]={"..#..",".##..","..#..","..#..","..#..","..#..",".###."};for(uint32_t y=0;y<7;y++)for(uint32_t x=0;x<5;x++)check((one[size_t(y+2)*w+x+2]==0xFF40FF40u)==(expect[y][x]=='#'));check(!nx::overlay_raster({"FPS~"},1,one,w,h));std::cout<<"native overlay checks="<<n<<" PASS"<<std::endl;return 0;}
 if(argc==2&&std::string_view(argv[1])=="--pipeline-recipes"){unsigned n=0;auto check=[&](bool b,const std::source_location site=std::source_location::current()){++n;if(!b)throw std::runtime_error("pipeline recipe assertion "+std::to_string(n)+" at "+std::to_string(site.line()));};pipeline_recipe_probe::unit(check);std::cout<<"native pipeline recipes checks="<<n<<" PASS"<<std::endl;return 0;}
 if(argc==2&&std::string_view(argv[1])=="--mapped-readback-bench") {
  using namespace nx::nvn;using namespace nx::vk;
  auto require=[](bool ok){if(!ok)throw std::runtime_error("mapped readback benchmark assertion");};
  VkPhysicalDeviceMemoryProperties synthetic{};synthetic.memoryTypeCount=3;
  synthetic.memoryTypes[0].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
  synthetic.memoryTypes[1].propertyFlags=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  synthetic.memoryTypes[2].propertyFlags=synthetic.memoryTypes[0].propertyFlags|VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
  require(cached_coherent_readback_type(synthetic,7)==2);
  require(cached_coherent_readback_type(synthetic,3)==UINT32_MAX);
  require(cached_coherent_readback_type(synthetic,0)==UINT32_MAX);
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);require(initialize_native_device(device,0));
  constexpr uint64_t pixels=1920*1080,bytes=pixels*4;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};info.size=bytes;info.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VkBuffer buffer{};require(p_vkCreateBuffer(vk_device(),&info,nullptr,&buffer)==VK_SUCCESS);
  VkMemoryRequirements requirements{};p_vkGetBufferMemoryRequirements(vk_device(),buffer,&requirements);
  VkMemoryAllocateInfo allocation{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};allocation.allocationSize=requirements.size;allocation.memoryTypeIndex=readback_memory_type(requirements.memoryTypeBits);
  VkPhysicalDeviceMemoryProperties properties{};p_vkGetPhysicalDeviceMemoryProperties(vk_physical(),&properties);
  const auto flags=properties.memoryTypes[allocation.memoryTypeIndex].propertyFlags;
  require((flags&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))==(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT));
  VkDeviceMemory memory{};require(p_vkAllocateMemory(vk_device(),&allocation,nullptr,&memory)==VK_SUCCESS);require(p_vkBindBufferMemory(vk_device(),buffer,memory,0)==VK_SUCCESS);
  VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};pool_info.queueFamilyIndex=vk_queue_family();VkCommandPool pool{};require(p_vkCreateCommandPool(vk_device(),&pool_info,nullptr,&pool)==VK_SUCCESS);
  VkCommandBufferAllocateInfo command_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};command_info.commandPool=pool;command_info.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;command_info.commandBufferCount=1;
  VkCommandBuffer command{};require(p_vkAllocateCommandBuffers(vk_device(),&command_info,&command)==VK_SUCCESS);
  VkCommandBufferBeginInfo begin_info{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};require(p_vkBeginCommandBuffer(command,&begin_info)==VK_SUCCESS);
  p_vkCmdFillBuffer(command,buffer,0,bytes,0xff0000ff);
  VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=buffer;barrier.size=bytes;
  p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
  require(p_vkEndCommandBuffer(command)==VK_SUCCESS);VkFenceCreateInfo fence_info{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};VkFence fence{};require(p_vkCreateFence(vk_device(),&fence_info,nullptr,&fence)==VK_SUCCESS);
  VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;require(p_vkQueueSubmit(vk_queue(),1,&submit,fence)==VK_SUCCESS);require(p_vkWaitForFences(vk_device(),1,&fence,VK_TRUE,2'000'000'000ull)==VK_SUCCESS);
  void* mapped{};require(p_vkMapMemory(vk_device(),memory,0,VK_WHOLE_SIZE,0,&mapped)==VK_SUCCESS);
  std::vector<uint8_t> rgb(pixels*3);const auto* rgba=static_cast<const uint8_t*>(mapped);const auto start=nx::plat::monotonic_ns();
  for(uint64_t i=0;i<pixels;++i){rgb[i*3]=rgba[i*4];rgb[i*3+1]=rgba[i*4+1];rgb[i*3+2]=rgba[i*4+2];}
  const auto elapsed=nx::plat::monotonic_ns()-start;
  for(uint64_t i=0;i<rgb.size();++i)require(rgb[i]==(i%3?0:255));
  p_vkUnmapMemory(vk_device(),memory);p_vkDestroyFence(vk_device(),fence,nullptr);p_vkDestroyCommandPool(vk_device(),pool,nullptr);p_vkDestroyBuffer(vk_device(),buffer,nullptr);p_vkFreeMemory(vk_device(),memory,nullptr);
  std::printf("native GPU-written readback 1920x1080 type=%u flags=%x RGB-copy-ns=%llu exact-red PASS\n",allocation.memoryTypeIndex,flags,(unsigned long long)elapsed);return 0;
 }

 // A fence waited for while another thread submits it (NX_SUBMIT_THREAD, nvn_pacer.cpp). --submit-thread-unguarded: as
 // before the waits held for the submit, to show that the test finds it.
 if(argc==2&&(std::string_view(argv[1])=="--submit-thread"||std::string_view(argv[1])=="--submit-thread-unguarded")) {
#if defined(_WIN32)
  _putenv_s("NX_PIPELINED","2");_putenv_s("NX_FRAME_RATE","240");_putenv_s("NX_SUBMIT_THREAD","1");
#else
  setenv("NX_PIPELINED","2",1);setenv("NX_FRAME_RATE","240",1);setenv("NX_SUBMIT_THREAD","1",1);
#endif
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
  if(!nx::nvn::initialize_native_device(device,0))return 77;  // no device: skipped
  const auto lost=nx::nvn::pacer::lost_waits_for_probe(nx::nvn::vk_device(),nx::nvn::vk_queue(),20000,std::string_view(argv[1])!="--submit-thread");
  std::printf("submit thread: %u waits lost\n",lost);
  return lost?1:0;
 }
 const bool race_bench=argc==4&&std::string_view(argv[1])=="--parallel-race-bench"; // workers, frames
 const bool race_compare=argc==2&&std::string_view(argv[1])=="--parallel-race";
 if(race_bench||race_compare||(argc==2&&(std::string_view(argv[1])=="--parallel-replay"||std::string_view(argv[1])=="--parallel-replay-bench"))) {
#if defined(_WIN32)
  _putenv_s("NX_PIPELINED","2");
  if(!std::getenv("NX_SUBMIT_CHUNK_DRAWS"))_putenv_s("NX_SUBMIT_CHUNK_DRAWS","200");
#endif
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
  if(!nx::nvn::initialize_native_device(device,0))return 77;  // no device: skipped
  nx::nvn::set_native_origin(device,1);
  if(race_compare)return native_parallel_probe::race_compare(device);
  if(race_bench)return native_parallel_probe::race_bench(device,uint32_t(std::atoi(argv[2])),uint32_t(std::atoi(argv[3])));
  return std::string_view(argv[1])=="--parallel-replay"?native_parallel_probe::compare(device):native_parallel_probe::bench(device);
 }
 if(argc==2&&std::string_view(argv[1])=="--counter-resolve-bench") {
#if defined(_WIN32)
  _putenv_s("NX_ASYNC_GPU","2");_putenv_s("NX_PIPELINED","0");_putenv_s("NX_SUBMIT_CHUNK_DRAWS","1");
#endif
  unsigned checks=0;auto require=[&](bool value){++checks;if(!value)throw std::runtime_error("counter resolve benchmark assertion "+std::to_string(checks));};
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
  require(nx::nvn::initialize_native_device(device,0));native_counter_resolution_bench(device,require);
  std::cout<<"native counter resolve controls="<<checks<<" PASS\n";return 0;
 }

 if(argc==2&&std::string_view(argv[1])=="--gpu-phase-probe") {
  // An owned, repeatable GPU workload exercises slot reuse and two parts per
  // submit. Only the probe adds an explicit final wait to check GPU-written bytes.
#if defined(_WIN32)
  _putenv_s("NX_ASYNC_GPU","2");_putenv_s("NX_PIPELINED","0");_putenv_s("NX_SUBMIT_CHUNK_DRAWS","1");
#endif
  using namespace nx::nvn;using namespace nx::vk;
  unsigned checks=0;auto require=[&](bool value){++checks;if(!value)throw std::runtime_error("GPU phase probe assertion "+std::to_string(checks));};
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
  require(initialize_native_device(device,0));require(!gpu_profile_on());
  std::lock_guard lock(gpu_lock());std::vector<Upload> outputs;
  const auto chunks=native_early_chunks_for_probe();
  for(unsigned i=0;i<24;++i){
   nx::measurement::Context context(9000+i,0);
   auto cb=frame_begin(true);require(cb!=VK_NULL_HANDLE);frame_plan_split({});
   auto data=upload_alloc(64,16);std::memset(data.ptr,0,64);outputs.push_back(data);
   for(unsigned k=0;k<8;++k)gpu_profile_mark(cb,"probe "+std::to_string(i)+" part 0 mark "+std::to_string(k));
   p_vkCmdFillBuffer(cb,data.buffer,data.offset,32,0x12000000u+i);
   cb=frame_chunk(cb,0,false);cb=frame_chunk(cb,2,false);
   for(unsigned k=0;k<8;++k)gpu_profile_mark(cb,"probe "+std::to_string(i)+" part 1 mark "+std::to_string(k));
   p_vkCmdFillBuffer(cb,data.buffer,data.offset+32,32,0x34000000u+i);
   VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
   barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=data.buffer;barrier.offset=data.offset;barrier.size=64;
   p_vkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
   frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},false);
  }
  require(gpu_wait(gpu_serial()));require(native_early_chunks_for_probe()-chunks==24);
  uint64_t checksum=0;
  for(unsigned i=0;i<24;++i)for(unsigned word=0;word<16;++word){uint32_t value=0;std::memcpy(&value,outputs[i].ptr+4*word,4);require(value==(word<8?0x12000000u+i:0x34000000u+i));checksum+=value;}
  std::cout<<"native GPU phase probe submits=24 parts=48 checksum="<<checksum<<" checks="<<checks<<" PASS\n";return 0;
 }

 if(argc==2&&std::string_view(argv[1])=="--texture-registry-bench") {
  // Exercise the fallback with a mixed registry and invalidate the positive
  // cache between queries. No pool-index hint may hide the measured scan.
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
  if(!nx::nvn::initialize_native_device(device,0))throw std::runtime_error("registry benchmark device initialization");
  unsigned checks=0;auto require=[&](bool value){++checks;if(!value)throw std::runtime_error("registry identity regression "+std::to_string(checks));};
  constexpr unsigned count=8192,queries=2000;
  const auto owners=nx::kernel_alloc(512,16),noise=nx::kernel_alloc(count*256,16),descriptor=nx::kernel_alloc(0xb0,16);
  nx::vm_set(descriptor,0xb0,nx::kMemHeap,3);
  auto fill=[](nx::nvn::Texture& t){t.pool=0xaba000;t.gpu=0x1fa000000;t.offset=64;t.stride=32;t.target=1;t.format=0x25;t.width=t.height=8;t.depth=t.levels=t.samples=1;};
  fill(nx::nvn::make<nx::nvn::Texture>(owners));fill(nx::nvn::make<nx::nvn::Texture>(owners+256));
  for(unsigned i=0;i<count;++i){if(i&1){auto& t=nx::nvn::make<nx::nvn::Texture>(noise+i*256);fill(t);t.gpu+=256+i;}else nx::nvn::make<nx::nvn::Object>(noise+i*256);}
  auto copy=[&]{const auto* t=nx::nvn::get<nx::nvn::Texture>(owners);require(t!=nullptr);nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.gpu=t->gpu;wire.pool=t->pool;wire.offset=t->offset;wire.stride=t->stride;wire.aspect=nx::nvn::format_aspect(t->format);wire.fields={t->flags,t->target,t->width,t->height,t->depth,t->levels,t->format,t->samples,t->swizzle[0],t->swizzle[1],t->swizzle[2],t->swizzle[3],t->depth_stencil_mode};const auto bytes=nx::nvn::sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());};
  uint64_t first=owners,second=owners+256;
  copy();auto width=nx::hle_lookup("nvnTextureGetWidth");require(width!=nullptr);
  auto query=[&]{nx::CPU c{};c.x[0]=descriptor;width(c);return c.x[0];};
  // Equal descriptors with distinct owners must retain the registry's current
  // first-match choice, including after a rehash and address reuse.
  auto same_owner=[&]{uint64_t expected=0;{std::shared_lock guard(nx::nvn::objects_lock());for(const auto& [key,object]:nx::nvn::objects()){const auto* t=dynamic_cast<nx::nvn::Texture*>(object.get());if(t&&t->pool==0xaba000&&t->gpu==0x1fa000000){expected=key;break;}}}auto held=nx::nvn::NativeTextureRegistration::capture(descriptor);require(expected&&held.source_key()==expected);};
  same_owner();{std::lock_guard guard(nx::nvn::objects_lock());nx::nvn::objects().rehash(nx::nvn::objects().bucket_count()*2);}same_owner();
  // Rehash may place the original owners at the front. Select the last two
  // current texture nodes so the timed path really traverses the mixed registry.
  {std::lock_guard guard(nx::nvn::objects_lock());
   for(const auto& [key,object]:nx::nvn::objects())if(dynamic_cast<nx::nvn::Texture*>(object.get())){second=first;first=key;}
  }
  {std::lock_guard guard(nx::nvn::objects_lock());
   static_cast<nx::nvn::Texture*>(nx::nvn::objects().at(owners).get())->gpu+=100;
   static_cast<nx::nvn::Texture*>(nx::nvn::objects().at(owners+256).get())->gpu+=200;
   fill(*static_cast<nx::nvn::Texture*>(nx::nvn::objects().at(first).get()));
   fill(*static_cast<nx::nvn::Texture*>(nx::nvn::objects().at(second).get()));
  }
  {const auto* t=nx::nvn::get<nx::nvn::Texture>(first);nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.gpu=t->gpu;wire.pool=t->pool;wire.offset=t->offset;wire.stride=t->stride;wire.aspect=nx::nvn::format_aspect(t->format);wire.fields={t->flags,t->target,t->width,t->height,t->depth,t->levels,t->format,t->samples,t->swizzle[0],t->swizzle[1],t->swizzle[2],t->swizzle[3],t->depth_stencil_mode};const auto bytes=nx::nvn::sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());}
  unsigned visited=0;{std::shared_lock guard(nx::nvn::objects_lock());for(const auto& [key,object]:nx::nvn::objects()){++visited;if(key==first||key==second)break;}}require(visited>=count/2);
  uint64_t checksum=0;const auto start=nx::plat::monotonic_ns();
  for(unsigned q=0;q<queries;++q){{std::lock_guard churn(nx::nvn::objects_lock());}checksum+=query();}
  const auto elapsed=nx::plat::monotonic_ns()-start;require(checksum==queries*8ull);
  auto rejected=[&]{try{(void)query();return false;}catch(const std::invalid_argument&){return true;}};
  for(unsigned field=0;field<13;++field){const auto address=descriptor+0x20+field*4;const auto original=nx::ld<uint32_t>(address);nx::st<uint32_t>(address,original+17);require(rejected());nx::st<uint32_t>(address,original);require(query()==8);}
  nx::st<uint64_t>(descriptor+0x60,33);require(rejected());nx::st<uint64_t>(descriptor+0x60,32);
  nx::nvn::destroy(second);same_owner();nx::nvn::destroy(first);require(rejected());
  nx::nvn::make<nx::nvn::Object>(first);require(rejected());fill(nx::nvn::make<nx::nvn::Texture>(first));require(query()==8);same_owner();
  for(unsigned i=0;i<count;++i)nx::nvn::destroy(noise+i*256);nx::nvn::destroy(owners);nx::nvn::destroy(owners+256);nx::nvn::destroy(first);
  std::cout<<"native registry identity bench calls="<<queries<<" ns_per_call="<<double(elapsed)/queries<<" visited="<<visited<<" checksum="<<checksum<<" checks="<<checks<<" PASS\n";return 0;
 }

 if(argc==2&&std::string_view(argv[1])=="--texture-identity-bench") {
  nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
  if(!nx::nvn::initialize_native_device(device,0))throw std::runtime_error("identity benchmark device initialization");
  constexpr unsigned textures=32,copies=256,queries=100000;
  const auto pool=nx::kernel_alloc(256,16),owners=nx::kernel_alloc(textures*256,16),aliases=nx::kernel_alloc(copies*256,16);
  nx::vm_set(aliases,copies*256,nx::kMemHeap,3);
  auto& memory=nx::nvn::make<nx::nvn::MemoryPool>(pool);memory.gpu=0x100000000;memory.size=textures*65536;
  for(unsigned i=0;i<textures;++i) {
   const auto owner=owners+i*256;auto& texture=nx::nvn::make<nx::nvn::Texture>(owner);
   texture.pool=pool;texture.offset=i*65536;texture.gpu=memory.gpu+texture.offset;
   texture.target=1;texture.format=0x25;texture.width=4+i;texture.height=4;texture.depth=texture.levels=texture.samples=1;
   nx::nvn::pool_textures()[pool].insert(owner);
   nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.gpu=texture.gpu;wire.pool=pool;wire.offset=texture.offset;wire.aspect=nx::nvn::format_aspect(texture.format);
   wire.fields={texture.flags,texture.target,texture.width,texture.height,texture.depth,texture.levels,texture.format,texture.samples,texture.swizzle[0],texture.swizzle[1],texture.swizzle[2],texture.swizzle[3],texture.depth_stencil_mode};
   const auto bytes=nx::nvn::sdk53_texture_wire(wire);
   for(unsigned copy=i;copy<copies;copy+=textures)std::memcpy(reinterpret_cast<void*>(aliases+copy*256),bytes.data(),bytes.size());
  }
  auto width=nx::hle_lookup("nvnTextureGetWidth");if(!width)throw std::runtime_error("identity benchmark getter unavailable");
  const auto start=nx::plat::monotonic_ns();
  for(unsigned q=0;q<queries;++q){const auto copy=q%copies;nx::CPU c{};c.x[0]=aliases+copy*256;width(c);if(c.x[0]!=4+copy%textures)throw std::runtime_error("shared copied identity mismatch");}
  const auto elapsed=nx::plat::monotonic_ns()-start;
  // A cached owner cannot admit a mutated descriptor or a retired resource.
  nx::st<uint32_t>(aliases+0x28,999);nx::CPU c{};c.x[0]=aliases;bool rejected=false;
  try{width(c);}catch(const std::invalid_argument&){rejected=true;}
  if(!rejected)throw std::runtime_error("identity cache admitted changed fields");
  nx::st<uint32_t>(aliases+0x28,4);c.x[0]=aliases;width(c);if(c.x[0]!=4)throw std::runtime_error("identity cache retained a failed lookup");
  nx::nvn::destroy(owners);c.x[0]=aliases;rejected=false;try{width(c);}catch(const std::invalid_argument&){rejected=true;}
  if(!rejected)throw std::runtime_error("identity cache admitted a retired resource");
  std::printf("native copied identity queries=%u copies=%u textures=%u elapsed_ns=%llu ns_per_query=%.3f full-fields/retirement PASS\n",queries,copies,textures,(unsigned long long)elapsed,double(elapsed)/queries);
  return 0;
 }

 if(argc==2&&std::string_view(argv[1])=="--sleep-timing") {
  for(const int64_t requested : {500'000LL,1'000'000LL,5'000'000LL}) {
   std::array<uint64_t,30> samples{};
   for(auto& sample:samples) {
    const auto before=nx::plat::monotonic_ns();nx::plat::sleep_ns(requested);
    sample=nx::plat::monotonic_ns()-before;
    if(sample<uint64_t(requested)) throw std::runtime_error("native sleep returned before its deadline");
   }
   std::sort(samples.begin(),samples.end());
   std::printf("native sleep requested=%lld median=%llu worst=%llu ns PASS\n",
    (long long)requested,(unsigned long long)samples[15],(unsigned long long)samples.back());
  }
  std::atomic<unsigned> failed{};
  std::array<std::thread,4> threads;
  for(size_t i=0;i<threads.size();++i)threads[i]=std::thread([i,&failed] {
   for(unsigned n=0;n<12;++n) {
    const int64_t requested=250'000*(i+1);const auto start=nx::plat::monotonic_ns();
    nx::plat::sleep_ns(requested);
    if(nx::plat::monotonic_ns()-start<uint64_t(requested))++failed;
   }
  });
  for(auto& thread:threads)thread.join();
  if(failed)throw std::runtime_error("concurrent native sleep deadline violated");
  std::puts("native concurrent independent sleep deadlines PASS");return 0;
 }

 if(argc==2&&std::string_view(argv[1])=="--thread-timing") {
  uint64_t before{}, after{}, slept{}; long faults[2]{}, switches[2]{};
  nx::plat::thread_counters(before,faults,switches);
  const auto end=nx::plat::monotonic_ns()+120'000'000;
  uint64_t work=1;
  while(nx::plat::monotonic_ns()<end) work=work*6364136223846793005ULL+1;
  nx::plat::thread_counters(after,faults,switches);
  nx::plat::sleep_ns(120'000'000);
  nx::plat::thread_counters(slept,faults,switches);
  if(after<=before || slept<after || after-before>500'000'000)
   throw std::runtime_error("native thread CPU timing unavailable or wrong units");
  std::printf("native thread timing CPU-work=%llu ns sleep-CPU=%llu ns token=%llu PASS\n",
   (unsigned long long)(after-before),(unsigned long long)(slept-after),(unsigned long long)work);
  return 0;
 }

#if defined(_WIN32)
 if(argc==2&&std::string_view(argv[1])=="--muted-audio-device") {
     SetErrorMode(3);
     if(_putenv_s("NX_MUTE","1")||_putenv_s("NX_MUTED_AUDIO_DEVICE","1"))return 3;
     auto require=[](bool ok){if(!ok)throw std::runtime_error("native muted audio device assertion");};
     require(!nx::plat::audio_open(nullptr));require(nx::plat::audio_queued()==0);
     if(!nx::plat::audio_open(authored_audio_done)){std::cout<<"native muted audio device UNAVAILABLE"<<std::endl;return 4;}
     require(nx::plat::audio_open(authored_audio_done));require(!nx::plat::audio_open(other_audio_done));
     std::array<int16_t,4800> pcm{};
     require(!nx::plat::audio_submit(nullptr,sizeof pcm,reinterpret_cast<void*>(1)));
     require(!nx::plat::audio_submit(pcm.data(),0,reinterpret_cast<void*>(1)));
     require(!nx::plat::audio_submit(pcm.data(),sizeof pcm-1,reinterpret_cast<void*>(1)));
     require(!nx::plat::audio_submit(pcm.data(),uint64_t{1}<<32,reinterpret_cast<void*>(1)));
     require(nx::plat::audio_queued()==0&&audio_probe_count==0);
     uint64_t absolute_sum=0;
     for(uintptr_t id=1;id<=4;++id) {
         for(size_t sample=0;sample<pcm.size();++sample){pcm[sample]=(sample%96<48?1:-1)*int16_t(1000+id*100);absolute_sum+=uint64_t(std::abs(int(pcm[sample])));}
         require(nx::plat::audio_submit(pcm.data(),sizeof pcm,reinterpret_cast<void*>(id)));
         pcm.fill(0); // Platform owns its queued copy until the real callback.
     }
     const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
     while(audio_probe_count<4&&std::chrono::steady_clock::now()<deadline)std::this_thread::sleep_for(std::chrono::milliseconds(1));
     require(audio_probe_count==4&&audio_probe_mask==30&&!audio_probe_bad&&nx::plat::audio_queued()==0);
     require(absolute_sum>0);
     std::cout<<"native muted audio device PASS callbacks="<<audio_probe_count<<" unique-mask="<<audio_probe_mask<<" queued="<<nx::plat::audio_queued()<<" input-absolute-sum="<<absolute_sum<<" guest-modules=0 GPU-calls=0"<<std::endl;
     return 0;
 }
 if(argc==2&&(std::string_view(argv[1])=="--throw-native-thread"||std::string_view(argv[1])=="--throw-std-thread"||std::string_view(argv[1])=="--seh-no-guest")) {
     SetErrorMode(3);nx::plat::install_failure_handlers();
     if(std::string_view(argv[1])=="--seh-no-guest")RaiseException(0xe0425a11u,EXCEPTION_NONCONTINUABLE,0,nullptr);
     else if(std::string_view(argv[1])=="--throw-native-thread")
         nx::plat::start_thread([](void*){throw std::invalid_argument("authored native thread failure");},nullptr,1024*1024);
     else {
         if(_putenv_s("NX_REPLAY_THREAD","1"))return 3;
         nx::nvn::worker_run([]{throw std::runtime_error("authored std thread failure");});
     }
     nx::plat::sleep_ns(5000000000ll);return 2;
 }
#endif

 if(argc==2&&std::string_view(argv[1])=="--readback-sync") {
     if(_putenv_s("NX_ASYNC_GPU","0")||_putenv_s("NX_PIPELINED","0"))throw std::runtime_error("sync readback setup failed");
     unsigned checks=0;auto require=[&](bool ok){++checks;if(!ok)throw std::runtime_error("native sync readback assertion "+std::to_string(checks));};
     nx::memory_init();const auto device=nx::kernel_alloc(7008,16);nx::vm_set(device,7008,nx::kMemHeap,3);
     require(nx::nvn::initialize_native_device(device,0));require(!nx::nvn::async_gpu()&&!nx::nvn::pipelined());
     const auto owner=nx::kernel_alloc(256,16),region=nx::kernel_alloc(24,16),output=nx::kernel_alloc(128,16);
     nx::vm_set(region,24,nx::kMemHeap,3);nx::vm_set(output,128,nx::kMemHeap,3);
     auto& texture=nx::nvn::make<nx::nvn::Texture>(owner);texture.target=1;texture.format=0x25;texture.width=texture.height=4;texture.depth=texture.levels=texture.samples=1;
     nx::nvn::TextureClearInfo info;info.region={0,0,0,4,4,1};nx::nvn::Cmd clear{nx::nvn::Cmd::ClearTexture};clear.a[0]=owner;clear.mask=15;clear.f[0]=clear.f[3]=1;clear.blob=0;
     auto list=std::make_shared<nx::nvn::CmdList>();list->blobs.emplace_back(sizeof info);std::memcpy(list->blobs[0].data(),&info,sizeof info);list->cmds.push_back(clear);
     nx::nvn::gpu_submit({list},{});
     const std::array<int32_t,6> area{0,0,0,4,4,1};std::memcpy(reinterpret_cast<void*>(region),area.data(),24);
     auto read=nx::hle_lookup("nvnTextureReadTexels"),strided=nx::hle_lookup("nvnTextureReadTexelsStrided");require(read&&strided);
     nx::CPU args{};args.x[0]=owner;args.x[2]=region;args.x[3]=output+16;
     std::memset(reinterpret_cast<void*>(output),0xa5,128);read(args);
     for(unsigned i=0;i<128;++i)require(nx::ld<uint8_t>(output+i)==(i>=16&&i<80?((i-16)%4==0||(i-16)%4==3?255:0):0xa5));
     args.x[4]=20;args.x[5]=80;std::memset(reinterpret_cast<void*>(output),0xa5,128);strided(args);
     for(unsigned i=0;i<128;++i){const bool pixel=i>=16&&i<92&&(i-16)%20<16;require(nx::ld<uint8_t>(output+i)==(pixel?((i-16)%4==0||(i-16)%4==3?255:0):0xa5));}
     std::cout<<"native sync texture readback checks="<<checks<<" GPU-red/row-gaps PASS"<<std::endl;
     return 0;
 }
 if(argc==2&&std::string_view(argv[1])=="--counter-sync")return native_counter_sync_probe();
 if(argc==2&&std::string_view(argv[1])=="--zero-cutoff"){
  if(_putenv_s("NX_ZERO_DRAWS","1")||_putenv_s("NX_ZERO_DRAWS_UNTIL_FRAME","1"))throw std::runtime_error("zero cutoff setup failed");
  nx::g_frame=0;if(!nx::nvn::zero_draws_on())throw std::runtime_error("zero diagnostic did not start");
  nx::g_frame=1;if(nx::nvn::zero_draws_on())throw std::runtime_error("zero diagnostic did not stop before native counters");
  std::cout<<"zero diagnostic cutoff active-to-inactive PASS\n";
  return native_counter_sync_probe();
 }

#ifdef _WIN32
 if(argc==4&&std::string_view(argv[1])=="--avc-private")return codec_probe::run(argv[2],std::strtoull(argv[3],nullptr,16));
#endif
 const bool block_probe=argc==2&&std::string_view(argv[1])=="--gpu-block";
 const bool gpu=block_probe||(argc==2&&std::string_view(argv[1])=="--gpu");if(argc>1&&!gpu)throw std::runtime_error("expected --gpu, --gpu-block or no arguments");
 if(gpu){if(_putenv_s("NX_PIPELINED","1")||_putenv_s("NX_SNAP_RAW","1"))throw std::runtime_error("fixture pipeline/raw snapshot mode setup failed");}
 unsigned n=0;auto check=[&](bool b,const std::source_location site=std::source_location::current()){++n;if(!b)throw std::runtime_error("native device assertion "+std::to_string(n)+" at "+site.file_name()+":"+std::to_string(site.line()));};
 for(const char* name:{"_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_","_ZN2nv28SetGraphicsDevtoolsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_"}){auto setter=nx::hle_lookup(name);check(setter!=nullptr);nx::CPU invalid_allocator{};bool rejected=false;try{setter(invalid_allocator);}catch(const std::invalid_argument&){rejected=true;}check(rejected);}
 check(nx::find_symbol("nnMain")==0);nx::memory_init();native_span_cache_probe(check);native_texture_compare_read_probe(check);native_wait_cancellation_probe(check); {const auto mii_output=nx::kernel_alloc(6*sizeof(nx::mii::CharInfoElement),16);nx::vm_set(mii_output,6*sizeof(nx::mii::CharInfoElement),nx::kMemHeap,3);uint32_t creator_key=0;nx::IpcCtx mii_open{};mii_open.cmd=0;mii_open.in=reinterpret_cast<uint8_t*>(&creator_key);mii_open.in_size=4;auto mii_manager=nx::make_service("mii:u");check(mii_manager&&mii_manager->handle(mii_open)==0&&mii_open.out_objects.size()==1);auto database=mii_open.out_objects[0];for(uint32_t sources:{0u,1u,2u,3u}){nx::IpcCtx query{};query.cmd=2;query.in=reinterpret_cast<const uint8_t*>(&sources);query.in_size=4;check(database->handle(query)==0);uint32_t count=99;std::memcpy(&count,query.out.data(),4);check(count==((sources&2)?6u:0u));}uint32_t defaults_source=2;nx::IpcCtx list{};list.cmd=3;list.in=reinterpret_cast<const uint8_t*>(&defaults_source);list.in_size=4;list.b.push_back({mii_output,6*sizeof(nx::mii::CharInfoElement)});std::memset(reinterpret_cast<void*>(mii_output),0xcd,6*sizeof(nx::mii::CharInfoElement));check(database->handle(list)==0);check(nx::ld<uint8_t>(mii_output)==0xcd);check(list.validate_reply&&list.validate_reply());check(bool(list.commit_reply));list.commit_reply();nx::mii::CharInfoElement first{};std::memcpy(&first,reinterpret_cast<void*>(mii_output),sizeof first);check(first.source==1&&first.info.Verify()==nx::mii::ValidationResult::NoErrors);nx::IpcCtx revoked=list;revoked.out.clear();revoked.commit_reply={};revoked.validate_reply={};check(database->handle(revoked)==0);nx::vm_set(mii_output,6*sizeof(nx::mii::CharInfoElement),nx::kMemHeap,1);check(!revoked.validate_reply());nx::vm_set(mii_output,6*sizeof(nx::mii::CharInfoElement),nx::kMemHeap,3);nx::IpcCtx short_list{};short_list.cmd=3;short_list.in=reinterpret_cast<const uint8_t*>(&defaults_source);short_list.in_size=4;short_list.b.push_back({mii_output,sizeof(nx::mii::CharInfoElement)});check(database->handle(short_list)==0x47e);uint32_t invalid_source=4;nx::IpcCtx invalid_mii{};invalid_mii.cmd=2;invalid_mii.in=reinterpret_cast<const uint8_t*>(&invalid_source);invalid_mii.in_size=4;check(database->handle(invalid_mii)==0xe401);}
const auto device=nx::kernel_alloc(7008,16);
 check(!nx::nvn::initialize_native_device(device,0));
 nx::vm_set(device,7008,nx::kMemHeap,3); // Authored fixture explicitly admits its storage to the guest-visible bus.
 check(!nx::nvn::initialize_native_device(0,0));check(!nx::nvn::initialize_native_device(device,1));check(!nx::nvn::native_device_alive(device));check(nx::nvn::vk_device()==VK_NULL_HANDLE);
 const auto text_area=nx::kernel_alloc(1024,16),io=nx::kernel_alloc(128,16);nx::vm_set(text_area,1024,nx::kMemHeap,3);nx::vm_set(io,128,nx::kMemHeap,3);
 auto text=[&](uint64_t address,const std::string& value){std::memcpy(reinterpret_cast<void*>(address),value.c_str(),value.size()+1);};
 const std::string mount="fixture",filename=mount+":/authored-"+std::to_string(nx::plat::monotonic_ns())+".bin";text(text_area,mount);text(text_area+128,filename);std::memcpy(reinterpret_cast<void*>(io+32),"saveTest",8);
 nx::CPU fs{};auto file_api=[&](const char* name){auto fn=nx::hle_lookup(name);if(!fn)throw std::runtime_error(std::string("missing filesystem entry ")+name);fn(fs);};
 fs.x[0]=text_area;file_api("_ZN2nn2fs19MountDeviceSaveDataEPKc");check(fs.x[0]==0);
 fs.x[0]=text_area+128;fs.x[1]=8;file_api("_ZN2nn2fs10CreateFileEPKcl");check(fs.x[0]==0);
 fs.x[0]=io;fs.x[1]=text_area+128;fs.x[2]=3;file_api("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");check(fs.x[0]==0);const auto file=nx::ld<uint64_t>(io);
 fs.x[0]=file;fs.x[1]=0;fs.x[2]=io+32;fs.x[3]=8;fs.x[4]=io+64;file_api("_ZN2nn2fs9WriteFileENS0_10FileHandleElPKvmRKNS0_11WriteOptionE");check(fs.x[0]==0);
 fs.x[0]=text_area;file_api("_ZN2nn2fs14CommitSaveDataEPKc");check(fs.x[0]==0);fs.x[0]=file;file_api("_ZN2nn2fs9CloseFileENS0_10FileHandleE");
 fs.x[0]=io;fs.x[1]=text_area+128;fs.x[2]=1;file_api("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");check(fs.x[0]==0);const auto reopened=nx::ld<uint64_t>(io);fs.x[0]=reopened;fs.x[1]=0;fs.x[2]=io+80;fs.x[3]=8;file_api("_ZN2nn2fs8ReadFileENS0_10FileHandleElPvm");check(fs.x[0]==0&&!std::memcmp(reinterpret_cast<void*>(io+80),"saveTest",8));fs.x[0]=reopened;file_api("_ZN2nn2fs9CloseFileENS0_10FileHandleE");
 auto friends=nx::make_service("friend:u");nx::IpcCtx friend_open;friend_open.cmd=0;check(friends->handle(friend_open)==0&&friend_open.out_objects.size()==1);check(friend_open.out_objects[0]->name=="NativeOfflineFriendService");
 {
 auto service=friend_open.out_objects[0];nx::IpcCtx user{};user.cmd=4;check(nx::make_service("acc:u0")->handle(user)==0&&user.out.size()==16);
 std::array<uint8_t,32> args{};std::memcpy(args.data(),user.out.data(),16);
 for(unsigned pass=0;pass<2;++pass){nx::IpcCtx close{};close.cmd=10601;close.in=args.data();close.in_size=16;check(service->handle(close)==0&&close.out.empty()&&bool(close.commit_reply));check(close.validate_reply());close.commit_reply();}
 for(unsigned invalid=0;invalid<8;++invalid){nx::IpcCtx close{};close.cmd=10601;close.in=args.data();close.in_size=16;if(invalid==0)close.in=nullptr;if(invalid==1)close.in_size=24;if(invalid==2)close.send_pid=true;if(invalid==3)close.in_copy.push_back(1);if(invalid==4)close.x.push_back({1,0xe0});if(invalid==5)close.a.push_back({1,0xe0});if(invalid==6)close.in_objects.push_back(1);if(invalid==7)args[0]^=1;check(service->handle(close)==0xe401u&&!close.commit_reply);if(invalid==7)args[0]^=1;}
 const auto presence=nx::kernel_alloc(0xe0,16);nx::vm_set(presence,0xe0,nx::kMemHeap,3);std::memset(reinterpret_cast<void*>(presence),0x6d,0xe0);
 auto request=[&]{nx::IpcCtx c{};c.cmd=10610;c.in=args.data();c.in_size=24;c.send_pid=true;c.pid=nx::current_process()->id;c.x.push_back({presence,0xe0});return c;};
 {auto c=request();check(service->handle(c)==0&&c.out.empty()&&bool(c.commit_reply));check(c.validate_reply&&c.validate_reply());c.commit_reply();}
 for(unsigned invalid=0;invalid<14;++invalid){auto c=request();if(invalid==0)c.in=nullptr;if(invalid==1)c.in_size=16;if(invalid==2)c.send_pid=false;if(invalid==3)++c.pid;if(invalid==4)c.in_copy.push_back(1);if(invalid==5)c.in_move.push_back(1);if(invalid==6)c.a.push_back({presence,0xe0});if(invalid==7)c.b.push_back({presence,0xe0});if(invalid==8)c.c.push_back({presence,0xe0});if(invalid==9)c.in_objects.push_back(1);if(invalid==10)c.x.clear();if(invalid==11)--c.x[0].size;if(invalid==12)c.x[0].addr=0;if(invalid==13){c.in_size=32;args[24]=1;}check(service->handle(c)==0xe401u&&!c.commit_reply);args[24]=0;}
 {auto c=request();args[0]^=1;check(service->handle(c)==0xe401u&&!c.commit_reply);args[0]^=1;}
 {auto c=request();c.in_size=32;check(service->handle(c)==0);check(c.validate_reply());nx::vm_set(presence,0xe0,nx::kMemHeap,0);check(!c.validate_reply());nx::vm_set(presence,0xe0,nx::kMemHeap,3);}
 {auto c=request();check(service->handle(c)==0&&c.validate_reply());c.commit_reply();check(!c.validate_reply());}
 }
 auto reports=nx::make_service("prepo:u");nx::IpcCtx report_session;report_session.cmd=10400;check(reports->handle(report_session)==0&&report_session.out.size()==8);uint64_t native_report_session=0;std::memcpy(&native_report_session,report_session.out.data(),8);check(native_report_session!=0);nx::IpcCtx malformed_report;malformed_report.cmd=10100;check(reports->handle(malformed_report)!=0);
 auto fsp=nx::make_service("fsp-srv");nx::IpcCtx unbound_log;unbound_log.cmd=1005;check(fsp->handle(unbound_log)!=0&&unbound_log.out.empty());uint64_t fsp_placeholder=0;nx::IpcCtx bind_fsp;bind_fsp.cmd=1;bind_fsp.in=reinterpret_cast<const uint8_t*>(&fsp_placeholder);bind_fsp.in_size=8;check(fsp->handle(bind_fsp)!=0);bind_fsp.send_pid=true;check(fsp->handle(bind_fsp)==0&&bool(bind_fsp.commit_reply)&&bind_fsp.validate_reply());nx::IpcCtx pending_log;pending_log.cmd=1005;check(fsp->handle(pending_log)!=0);bind_fsp.commit_reply();nx::IpcCtx bound_log;bound_log.cmd=1005;check(fsp->handle(bound_log)==0&&bound_log.out.size()==4);
 uint64_t missing_archive[2]={3,0x0100000000000809ull};nx::IpcCtx missing_data;missing_data.cmd=202;missing_data.in=reinterpret_cast<const uint8_t*>(missing_archive);missing_data.in_size=16;check(fsp->handle(missing_data)==0x202&&missing_data.out_objects.empty());
 _putenv_s("NX_MII_ROMFS_IMAGE",NX_AUTHORED_IMAGE_PATH);_putenv_s("NX_MII_ROMFS_SHA256","9ac056b20af5fb961ccf89de921573d4b4b87e0c7a4640f98fcc2fcc6436e3fc");text(text_area+512,"nativeSystem");auto mount_system=nx::hle_lookup("_ZN2nn2fs15MountSystemDataEPKcNS_3ncm12SystemDataIdE");check(mount_system!=nullptr);fs.x[0]=text_area+512;fs.x[1]=0x0100000000000802ull;mount_system(fs);check(fs.x[0]==0);text(text_area+640,"nativeSystem:/dir/data.bin");fs.x[0]=io;fs.x[1]=text_area+640;fs.x[2]=1;file_api("_ZN2nn2fs8OpenFileEPNS0_10FileHandleEPKci");check(fs.x[0]==0);const auto system_file=nx::ld<uint64_t>(io);fs.x[0]=system_file;fs.x[1]=0;fs.x[2]=io+80;fs.x[3]=6;file_api("_ZN2nn2fs8ReadFileENS0_10FileHandleElPvm");check(fs.x[0]==0&&!std::memcmp(reinterpret_cast<void*>(io+80),"hello!",6));fs.x[0]=system_file;file_api("_ZN2nn2fs9CloseFileENS0_10FileHandleE");_putenv_s("NX_MII_ROMFS_IMAGE","");_putenv_s("NX_MII_ROMFS_SHA256","");
 auto mii=nx::make_service("mii:e");uint32_t mii_key=0;nx::IpcCtx mii_open;mii_open.cmd=0;mii_open.in=reinterpret_cast<const uint8_t*>(&mii_key);mii_open.in_size=4;check(mii->handle(mii_open)==0);check(mii_open.out_objects.size()==1&&mii_open.out_objects[0]->name=="IMiiDatabaseService");uint32_t mii_sources=1;nx::IpcCtx empty_miis;empty_miis.cmd=3;empty_miis.in=reinterpret_cast<uint8_t*>(&mii_sources);empty_miis.in_size=4;check(mii_open.out_objects[0]->handle(empty_miis)==0&&empty_miis.out.size()==4);mii_key=2;nx::IpcCtx bad_mii;bad_mii.cmd=0;bad_mii.in=reinterpret_cast<const uint8_t*>(&mii_key);bad_mii.in_size=4;check(mii->handle(bad_mii)!=0&&bad_mii.out_objects.empty());
 auto account=nx::make_service("acc:u0");nx::IpcCtx manager_request;manager_request.cmd=101;check(account->handle(manager_request)==0&&manager_request.out_objects.size()==1);auto manager=manager_request.out_objects[0];nx::IpcCtx availability;availability.cmd=0;check(manager->handle(availability)==0&&availability.out.size()==1&&availability.out[0]==0);
 nx::IpcCtx offline;offline.cmd=130;check(manager->handle(offline)!=0&&offline.out.empty());
 auto applet_service=nx::make_service("appletOE");nx::IpcCtx open_proxy;open_proxy.cmd=0;check(applet_service->handle(open_proxy)==0&&open_proxy.out_objects.size()==1);auto proxy=open_proxy.out_objects[0];nx::IpcCtx common_request;common_request.cmd=0;check(proxy->handle(common_request)==0);auto common=common_request.out_objects[0];nx::IpcCtx self_request;self_request.cmd=1;check(proxy->handle(self_request)==0);auto self=self_request.out_objects[0];
 for(unsigned i=0;i<3;++i){nx::IpcCtx message;message.cmd=1;check(common->handle(message)==0);}
 uint8_t on[4]={1,0,0,0};nx::IpcCtx operation;operation.cmd=11;operation.in=on;operation.in_size=4;check(self->handle(operation)==0);nx::IpcCtx before_notification;before_notification.cmd=1;check(common->handle(before_notification)!=0);operation.commit_reply();nx::IpcCtx mode_message;mode_message.cmd=1;check(common->handle(mode_message)==0&&mode_message.out.size()==4&&mode_message.arg<uint32_t>(0)==0);uint32_t mode_value=0;std::memcpy(&mode_value,mode_message.out.data(),4);check(mode_value==30);
 auto apm=nx::make_service("apm");nx::IpcCtx session_request;session_request.cmd=0;check(apm->handle(session_request)==0&&session_request.out_objects.size()==1);auto session=session_request.out_objects[0];uint32_t configuration[2]={1,0x92220007};nx::IpcCtx set_performance;set_performance.cmd=0;set_performance.in=reinterpret_cast<uint8_t*>(configuration);set_performance.in_size=8;check(session->handle(set_performance)==0);uint32_t mode=1;nx::IpcCtx get_performance;get_performance.cmd=1;get_performance.in=reinterpret_cast<uint8_t*>(&mode);get_performance.in_size=4;check(session->handle(get_performance)==0);uint32_t stored=0;std::memcpy(&stored,get_performance.out.data(),4);check(stored==0);set_performance.commit_reply();get_performance.out.clear();check(session->handle(get_performance)==0);std::memcpy(&stored,get_performance.out.data(),4);check(stored==configuration[1]);
 {
 nx::IpcCtx open{};open.cmd=20;check(proxy->handle(open)==0&&open.out_objects.size()==1);auto functions=open.out_objects[0];
 uint32_t value[2]={0xf6712345u,0};nx::IpcCtx request{};request.cmd=22;request.in=reinterpret_cast<uint8_t*>(value);request.in_size=4;
 check(nx::native_exit_policy().termination_status()==0);check(functions->handle(request)==0);check(bool(request.commit_reply));check(request.out.empty()&&request.out_copy.empty()&&request.out_move.empty());check(nx::native_exit_policy().termination_status()==0);request.commit_reply();check(nx::native_exit_policy().termination_status()==value[0]);
 for(unsigned malformed=0;malformed<6;++malformed){nx::IpcCtx bad{};bad.cmd=22;bad.in=reinterpret_cast<uint8_t*>(value);bad.in_size=4;if(malformed==0)bad.in_size=12;if(malformed==1)bad.in=nullptr;if(malformed==2)bad.a.push_back({1,4});if(malformed==3)bad.in_copy.push_back(1);if(malformed==4)bad.send_pid=true;if(malformed==5){bad.in_size=8;value[1]=1;}check(functions->handle(bad)==0xe401u&&!bad.commit_reply);check(nx::native_exit_policy().termination_status()==value[0]);value[1]=0;}
 value[0]=0;nx::IpcCtx reset{};reset.cmd=22;reset.in=reinterpret_cast<uint8_t*>(value);reset.in_size=8;check(functions->handle(reset)==0);check(nx::native_exit_policy().termination_status()!=0);reset.commit_reply();check(nx::native_exit_policy().termination_status()==0);
 }
 {
 uint32_t key=0;nx::IpcCtx open{};open.cmd=0;open.in=reinterpret_cast<uint8_t*>(&key);open.in_size=4;auto manager=nx::make_service("mii:u");check(manager->handle(open)==0&&open.out_objects.size()==1);auto database=open.out_objects[0];
 nx::IpcCtx preset{};preset.cmd=7;preset.in=reinterpret_cast<uint8_t*>(&key);preset.in_size=4;check(database->handle(preset)==0&&preset.out.size()==88);
 std::array<uint8_t,92> bytes{};std::memcpy(bytes.data(),preset.out.data(),88);
 for(uint32_t sources:{0u,1u,2u,3u}){std::memcpy(bytes.data()+88,&sources,4);const auto before=bytes;nx::IpcCtx refresh{};refresh.cmd=5;refresh.in=bytes.data();refresh.in_size=bytes.size();check(database->handle(refresh)==0x87eu);check(refresh.out.empty()&&!refresh.commit_reply&&!refresh.validate_reply&&bytes==before);}
 uint32_t source=4;std::memcpy(bytes.data()+88,&source,4);nx::IpcCtx invalid{};invalid.cmd=5;invalid.in=bytes.data();invalid.in_size=bytes.size();check(database->handle(invalid)==0x27eu);source=1;std::memcpy(bytes.data()+88,&source,4);auto malformed=bytes;malformed[offsetof(nx::mii::CharInfo,height)]=255;invalid.in=malformed.data();check(database->handle(invalid)==0xc87eu);
 for(unsigned test=0;test<5;++test){nx::IpcCtx bad{};bad.cmd=5;bad.in=bytes.data();bad.in_size=bytes.size();if(test==0)bad.in_size=88;if(test==1)bad.in=nullptr;if(test==2)bad.b.push_back({1,88});if(test==3)bad.in_move.push_back(1);if(test==4)bad.send_pid=true;check(database->handle(bad)==0xe401u&&bad.out.empty()&&!bad.commit_reply);}
 nx::IpcCtx index{};index.cmd=21;index.in=bytes.data();index.in_size=88;const auto unchanged=bytes;check(database->handle(index)==0x87eu);check(index.out.empty()&&!index.commit_reply&&bytes==unchanged);index.in=malformed.data();check(database->handle(index)==0xc87eu);index.in=bytes.data();index.in_size=84;check(database->handle(index)==0xe401u);index.in_size=88;index.in_copy.push_back(1);check(database->handle(index)==0xe401u);
 nx::IpcCtx count{};count.cmd=2;count.in=reinterpret_cast<uint8_t*>(&source);count.in_size=4;check(database->handle(count)==0&&count.arg<uint32_t>(0)==1);uint32_t users=99;std::memcpy(&users,count.out.data(),4);check(users==0);
 }
 {
 auto initialize=nx::hle_lookup("_ZN2nv18InitializeGraphicsEPvm");check(initialize!=nullptr);nx::CPU args{};bool invalid=false;try{initialize(args);}catch(const std::invalid_argument&){invalid=true;}check(invalid);
 const auto work=nx::kernel_alloc(4096,4096);nx::vm_set(work,4096,nx::kMemHeap,3);args.x[0]=work;args.x[1]=4096;bool no_sdk=false;try{initialize(args);}catch(const std::invalid_argument&){no_sdk=true;}check(no_sdk);nx::vm_set(work,4096,nx::kMemHeap,1);bool readonly=false;try{initialize(args);}catch(const std::invalid_argument&){readonly=true;}check(readonly);
 }
 {
 auto process=nx::current_process();check(process&&process->id==nx::plat::current_process_id());check(nx::handle_get(0xffff8001u)==process);
 nx::CPU query{};query.x[1]=0xffff8001u;nx::svc(query,0x24,0);check(query.x[0]==0&&query.x[1]==process->id);query.x[1]=0;nx::svc(query,0x24,0);check(query.x[0]==0xe401&&query.x[1]==0);
 const auto process_handle=nx::handle_add(process);query.x[1]=process_handle;nx::svc(query,0x24,0);check(query.x[0]==0&&query.x[1]==process->id);
 const auto area=nx::kernel_alloc(4096,4096);nx::vm_set(area,4096,nx::kMemHeap,3);auto work=std::make_shared<nx::KTransferMemory>();work->addr=area;work->size=4096;std::weak_ptr<nx::KTransferMemory> weak=work;const auto memory_handle=nx::handle_add(work);
 auto driver=nx::make_service("nvdrv");check(bool(driver));uint32_t size=4096;
 uint64_t aruid=process->id;{nx::IpcCtx early{};early.cmd=8;early.in=reinterpret_cast<uint8_t*>(&aruid);early.in_size=8;early.send_pid=true;early.pid=process->id;check(driver->handle(early)==0&&!early.commit_reply);uint32_t result=0;std::memcpy(&result,early.out.data(),4);check(result==3);}

 auto request=[&]{nx::IpcCtx ctx{};ctx.cmd=3;ctx.in=reinterpret_cast<uint8_t*>(&size);ctx.in_size=4;ctx.in_copy={process_handle,memory_handle};return ctx;};
 {auto bad=request();bad.in_copy[0]=memory_handle;check(driver->handle(bad)==0&&bad.out.size()==4&&!bad.commit_reply);uint32_t result=0;std::memcpy(&result,bad.out.data(),4);check(result==4);}
 {auto bad=request();bad.in_copy.pop_back();check(driver->handle(bad)==0xe401&&!bad.commit_reply);}
 {size=8192;auto bad=request();check(driver->handle(bad)==0&&!bad.commit_reply);uint32_t result=0;std::memcpy(&result,bad.out.data(),4);check(result==4);size=4096;}
 {auto dropped=request();check(driver->handle(dropped)==0&&bool(dropped.commit_reply));check(dropped.validate_reply&&dropped.validate_reply());}
 {auto init=request();check(driver->handle(init)==0&&bool(init.commit_reply));check(init.validate_reply&&init.validate_reply());nx::handle_close(memory_handle);work.reset();check(!weak.expired());init.commit_reply();}
 check(!weak.expired());{auto duplicate=request();check(driver->handle(duplicate)==0&&!duplicate.commit_reply);uint32_t result=0;std::memcpy(&result,duplicate.out.data(),4);check(result==8);}
 {nx::IpcCtx bind{};bind.cmd=8;bind.in=reinterpret_cast<uint8_t*>(&aruid);bind.in_size=8;bind.send_pid=true;bind.pid=process->id;check(driver->handle(bind)==0&&bool(bind.commit_reply));check(bind.validate_reply&&bind.validate_reply());bind.commit_reply();}
 {uint64_t foreign=process->id+1;nx::IpcCtx bad{};bad.cmd=8;bad.in=reinterpret_cast<uint8_t*>(&foreign);bad.in_size=8;bad.send_pid=true;bad.pid=process->id;check(driver->handle(bad)==0&&!bad.commit_reply);uint32_t result=0;std::memcpy(&result,bad.out.data(),4);check(result==4);bad.in=reinterpret_cast<uint8_t*>(&aruid);bad.pid=foreign;bad.out.clear();check(driver->handle(bad)==0xe401&&!bad.commit_reply);bad.pid=process->id;bad.send_pid=false;check(driver->handle(bad)==0xe401&&!bad.commit_reply);}
 {uint64_t enabled=1;nx::IpcCtx config{};config.cmd=13;config.in=reinterpret_cast<uint8_t*>(&enabled);config.in_size=8;check(driver->handle(config)==0&&bool(config.commit_reply));check(config.out.empty()&&config.out_copy.empty()&&config.out_move.empty());check(config.validate_reply&&config.validate_reply());config.commit_reply();}
 {uint64_t bad_value=2;nx::IpcCtx bad{};bad.cmd=13;bad.in=reinterpret_cast<uint8_t*>(&bad_value);bad.in_size=8;check(driver->handle(bad)==0xe401&&!bad.commit_reply);bad_value=1;bad.in_size=4;check(driver->handle(bad)==0xe401&&!bad.commit_reply);}
 {constexpr char path[]="/dev/nvhost-ctrl";const auto text=nx::kernel_alloc(sizeof path,16);nx::vm_set(text,sizeof path,nx::kMemHeap,3);std::memcpy(reinterpret_cast<void*>(text),path,sizeof path);nx::IpcCtx open{};open.cmd=0;open.a.push_back({text,sizeof(path)-1});check(driver->handle(open)==0&&open.out.size()==8&&!open.commit_reply);int32_t fd=0;uint32_t result=0;std::memcpy(&fd,open.out.data(),4);std::memcpy(&result,open.out.data()+4,4);check(fd==-1&&result==2);}
 driver.reset();check(weak.expired());nx::handle_close(process_handle);check(nx::handle_get(0xffff8001u)==process);
 }
 {
 const auto name=nx::kernel_alloc(32,16),output=nx::kernel_alloc(8,16),status=nx::kernel_alloc(4,16);for(auto [address,size]:{std::pair{name,32ull},std::pair{output,8ull},std::pair{status,4ull}})nx::vm_set(address,size,nx::kMemHeap,3);std::memcpy(reinterpret_cast<void*>(name),"video/avc",10);nx::st<uint64_t>(output,0x123456789abcdef0ull);nx::st<uint32_t>(status,0x55667788);auto factory=nx::hle_lookup("_ZN7android10MediaCodec12CreateByTypeERKNS_2spINS_7ALooperEEEPKcbPi");check(factory!=nullptr);nx::CPU args{};args.x[1]=name;args.x[2]=0;args.x[3]=status;args.x[8]=output;bool no_implementation=false;try{factory(args);}catch(const std::invalid_argument&){no_implementation=true;}check(no_implementation);check(nx::ld<uint64_t>(output)==0x123456789abcdef0ull&&nx::ld<uint32_t>(status)==0x55667788);
 args.x[1]=0;bool invalid=false;try{factory(args);}catch(const std::invalid_argument&){invalid=true;}check(invalid);
 }
 if(gpu){check(nx::nvn::initialize_native_device(device,0));check(nx::nvn::native_device_alive(device));check(nx::nvn::vk_device()!=VK_NULL_HANDLE);check(nx::nvn::native_window_origin()==0);nx::nvn::set_native_origin(device,1);check(nx::nvn::native_window_origin()==1);const auto output=nx::kernel_alloc(4,16);nx::vm_set(output,4,nx::kMemHeap,3);nx::st<uint32_t>(output,0xdeadbeef);nx::CPU query{};query.x[0]=device;query.x[1]=59;query.x[2]=output;auto getter=nx::hle_lookup("nvnDeviceGetInteger");check(getter!=nullptr);getter(query);check(nx::ld<uint32_t>(output)==0);
 for(uint32_t property:{40u,50u,59u,66u,67u,68u,69u,71u,72u,73u,74u,75u,76u,87u,97u}){query.x[0]=device;query.x[1]=property;getter(query);check(nx::ld<uint32_t>(output)==0);}
 for(uint32_t property:{23u,24u,42u,45u,55u,56u,58u,61u,62u,63u,64u,65u}){query.x[0]=device;query.x[1]=property;getter(query);check(nx::ld<uint32_t>(output)>0);}
 bool rejected=false;try{nx::nvn::set_native_origin(device,2);}catch(const std::exception&){rejected=true;}check(rejected&&nx::nvn::native_window_origin()==1);check(!nx::nvn::initialize_native_device(device,0));
 const auto queue=nx::kernel_alloc(256,16),builder=nx::kernel_alloc(16,16);nx::vm_set(queue,256,nx::kMemHeap,3);nx::vm_set(builder,16,nx::kMemHeap,3);nx::st<uint64_t>(builder,device);nx::st<uint32_t>(builder+8,1);
 nx::CPU queue_call{};queue_call.x[0]=queue;queue_call.x[1]=builder;auto queue_init=nx::hle_lookup("nvnQueueInitialize");check(queue_init!=nullptr);queue_init(queue_call);check(queue_call.x[0]==1);queue_call.x[0]=queue;queue_call.x[1]=builder;queue_init(queue_call);check(queue_call.x[0]==0);
 nx::st<uint32_t>(builder+8,2);const auto unsupported_queue=nx::kernel_alloc(256,16);nx::vm_set(unsupported_queue,256,nx::kMemHeap,3);queue_call.x[0]=unsupported_queue;queue_call.x[1]=builder;queue_init(queue_call);check(queue_call.x[0]==0);
 queue_call.x[0]=queue;auto queue_final=nx::hle_lookup("nvnQueueFinalize");check(queue_final!=nullptr);queue_final(queue_call);
 const auto cb=nx::kernel_alloc(256,16),pool_key=nx::kernel_alloc(128,16),command=nx::kernel_alloc(4096,16),control=nx::kernel_alloc(4096,16),rgba=nx::kernel_alloc(16,16);
 for(auto [addr,bytes]:{std::pair{cb,256ull},std::pair{pool_key,128ull},std::pair{command,4096ull},std::pair{control,4096ull},std::pair{rgba,16ull}})nx::vm_set(addr,bytes,nx::kMemHeap,3);
 auto& pool=nx::nvn::make<nx::nvn::MemoryPool>(pool_key);pool.memory=command;pool.size=4096;pool.gpu=nx::nvn::gpu_alloc(4096);
 nx::CPU commands{};auto api=[&](const char* name){auto fn=nx::hle_lookup(name);if(!fn)throw std::runtime_error(std::string("missing command API ")+name);fn(commands);};
 commands.x[0]=cb;commands.x[1]=device;api("nvnCommandBufferInitialize");check(commands.x[0]==1);
 commands.x[0]=cb;commands.x[1]=pool_key;commands.x[2]=0;commands.x[3]=4096;api("nvnCommandBufferSetShaderScratchMemory");check(commands.x[0]==cb);
 commands.x[0]=cb;commands.x[1]=pool_key;commands.x[2]=4096;commands.x[3]=4096;bool scratch_rejected=false;try{api("nvnCommandBufferSetShaderScratchMemory");}catch(const std::invalid_argument&){scratch_rejected=true;}check(scratch_rejected);
 const auto callback=nx::hle_address("authoredMemoryCallback");commands.x[0]=cb;commands.x[1]=callback;api("nvnCommandBufferSetMemoryCallback");commands.x[0]=cb;api("nvnCommandBufferGetMemoryCallback");check(commands.x[0]==callback);
 expected_control=control;commands.x[0]=cb;commands.x[1]=control;api("nvnCommandBufferSetMemoryCallbackData");commands.x[0]=cb;api("nvnCommandBufferGetMemoryCallbackData");check(commands.x[0]==control);
 commands.x[0]=cb;commands.x[1]=pool_key;commands.x[2]=0;commands.x[3]=4096;api("nvnCommandBufferAddCommandMemory");commands.x[0]=cb;api("nvnCommandBufferBeginRecording");
 for(unsigned i=0;i<4;++i)nx::st<float>(rgba+i*4,0.0f);commands.x[0]=cb;commands.x[1]=0;commands.x[2]=rgba;commands.x[3]=15;api("nvnCommandBufferClearColor");check(callback_calls==1);
 commands.x[0]=cb;api("nvnCommandBufferGetCommandMemoryUsed");check(commands.x[0]==16);commands.x[0]=cb;api("nvnCommandBufferGetControlMemoryUsed");check(commands.x[0]==4);
 for(float width:{0.0f,2.0f,std::numeric_limits<float>::quiet_NaN()}){commands.x[0]=cb;commands.v[0].f32[0]=width;bool rejected=false;try{api("nvnCommandBufferSetLineWidth");}catch(const std::invalid_argument&){rejected=true;}check(rejected);}commands.x[0]=cb;commands.v[0].f32[0]=1;api("nvnCommandBufferSetLineWidth");check(commands.x[0]==cb);commands.x[0]=cb;api("nvnCommandBufferGetCommandMemoryUsed");check(commands.x[0]==32);commands.x[0]=cb;api("nvnCommandBufferGetControlMemoryUsed");check(commands.x[0]==8);
 for(float size:{0.0f,-1.0f,std::numeric_limits<float>::quiet_NaN()}){commands.x[0]=cb;commands.v[0].f32[0]=size;bool rejected=false;try{api("nvnCommandBufferSetPointSize");}catch(const std::invalid_argument&){rejected=true;}check(rejected);}commands.x[0]=cb;commands.v[0].f32[0]=2;api("nvnCommandBufferSetPointSize");check(commands.x[0]==cb);commands.x[0]=cb;api("nvnCommandBufferGetCommandMemoryUsed");check(commands.x[0]==48);nx::nvn::Cmd point{nx::nvn::Cmd::SetPointSize};point.f[0]=2;check(nx::nvn::replay::raster_command(nx::nvn::replay::g_state,point)&&nx::nvn::replay::g_state.point_size==2);point.f[0]=0;bool point_rejected=false;try{nx::nvn::replay::raster_command(nx::nvn::replay::g_state,point);}catch(const std::invalid_argument&){point_rejected=true;}check(point_rejected);point.f[0]=1;check(nx::nvn::replay::raster_command(nx::nvn::replay::g_state,point)&&nx::nvn::replay::g_state.point_size==1);
 commands.x[0]=cb;api("nvnCommandBufferEndRecording");check(commands.x[0]!=0);commands.x[0]=cb;api("nvnCommandBufferGetCommandMemoryUsed");check(commands.x[0]==64);
 {  // a game that gives no more control memory when asked: the list still records (MK8D's menus after a few races)
  auto used=[&](const char* name){commands.x[0]=cb;api(name);return commands.x[0];};
  auto clear=[&]{commands.x[0]=cb;commands.x[1]=0;commands.x[2]=rgba;commands.x[3]=15;api("nvnCommandBufferClearColor");};
  callback_adds=false;callback_calls=0;
  commands.x[0]=cb;commands.x[1]=control;commands.x[2]=256;api("nvnCommandBufferAddControlMemory");commands.x[0]=cb;api("nvnCommandBufferBeginRecording");
  for(unsigned i=0;i<100;++i)clear();
  check(callback_calls==1);check(used("nvnCommandBufferGetControlMemoryUsed")==256);check(used("nvnCommandBufferGetControlMemoryFree")==0);check(used("nvnCommandBufferGetCommandMemoryUsed")==64+1600);
  commands.x[0]=cb;api("nvnCommandBufferEndRecording");const auto full=commands.x[0];check(full!=0);{const auto list=nx::nvn::peek_list(full);check(list&&list->cmds.size()==100);}
  commands.x[0]=cb;api("nvnCommandBufferBeginRecording");clear();commands.x[0]=cb;api("nvnCommandBufferEndRecording");check(commands.x[0]!=0&&callback_calls==1);
  commands.x[0]=cb;commands.x[1]=control;commands.x[2]=256;api("nvnCommandBufferAddControlMemory");check(used("nvnCommandBufferGetControlMemoryUsed")==0);
  callback_adds=true;
 }
 commands.x[0]=cb;api("nvnCommandBufferFinalize");commands.x[0]=pool_key;api("nvnMemoryPoolFinalize");
 const auto texture_a=nx::kernel_alloc(256,16),texture_b=nx::kernel_alloc(256,16);auto& ta=nx::nvn::make<nx::nvn::Texture>(texture_a);auto& tb=nx::nvn::make<nx::nvn::Texture>(texture_b);ta.pool=tb.pool=0x1234;ta.offset=tb.offset=64;ta.format=tb.format=0x25;ta.width=tb.width=16;ta.height=tb.height=16;ta.depth=tb.depth=1;ta.levels=tb.levels=1;ta.samples=tb.samples=1;
 nx::CPU compare{};auto cmp=nx::hle_lookup("nvnTextureCompare");check(cmp!=nullptr);compare.x[0]=texture_a;compare.x[1]=texture_b;cmp(compare);check(compare.x[0]==1);tb.width=32;compare.x[0]=texture_a;compare.x[1]=texture_b;cmp(compare);check(compare.x[0]==0);tb.width=16;tb.swizzle[3]=0;compare.x[0]=texture_a;compare.x[1]=texture_b;cmp(compare);check(compare.x[0]==0);compare.x[0]=texture_a;compare.x[1]=texture_a;cmp(compare);check(compare.x[0]==1);text(text_area+512,"owned texture label");auto label=nx::hle_lookup("nvnTextureSetDebugLabel");check(label!=nullptr);compare.x[0]=texture_a;compare.x[1]=text_area+512;label(compare);check(ta.debug_label=="owned texture label");text(text_area+512,"changed input");check(ta.debug_label=="owned texture label");compare.x[0]=texture_a;compare.x[1]=0;label(compare);check(ta.debug_label.empty());auto zcull=nx::hle_lookup("nvnTextureGetZCullStorageSize");check(zcull!=nullptr);nx::CPU zquery{};zquery.x[0]=texture_a;zquery.x[1]=0x12345678;zcull(zquery);check(zquery.x[0]==0);check(zquery.x[1]==0x12345678);ta.format=0x34;zquery.x[0]=texture_a;zcull(zquery);check(zquery.x[0]==0);const auto copied=nx::kernel_alloc(0xb0,16);nx::vm_set(copied,0xb0,nx::kMemHeap,3);std::memset(reinterpret_cast<void*>(copied),0,0xb0);nx::st<uint64_t>(copied+8,device);nx::st<uint64_t>(copied+0x80,ta.gpu);nx::st<uint64_t>(copied+0x10,ta.pool);nx::st<uint64_t>(copied+0x18,ta.offset);nx::st<uint64_t>(copied+0x60,ta.stride);nx::st<uint32_t>(copied+0x54,nx::nvn::format_aspect(ta.format));const std::array<uint32_t,13> desc={ta.flags,ta.target,ta.width,ta.height,ta.depth,ta.levels,ta.format,ta.samples,ta.swizzle[0],ta.swizzle[1],ta.swizzle[2],ta.swizzle[3],ta.depth_stencil_mode};for(size_t i=0;i<desc.size();++i)nx::st<uint32_t>(copied+0x20+i*4,desc[i]);zquery.x[0]=copied;zcull(zquery);check(zquery.x[0]==0);check(zquery.x[1]==0x12345678);auto copied_width=nx::hle_lookup("nvnTextureGetWidth");check(copied_width!=nullptr);zquery.x[0]=copied;const auto before_read=nx::nvn::objects_lock().generation.load();copied_width(zquery);check(zquery.x[0]==ta.width);check(nx::nvn::objects_lock().generation.load()==before_read);std::array<uint8_t,0xb0> saved_copy{};std::memcpy(saved_copy.data(),reinterpret_cast<void*>(copied),saved_copy.size());tb.width=32;nx::nvn::Sdk53TextureWire other;other.device=device;other.gpu=tb.gpu;other.pool=tb.pool;other.offset=tb.offset;other.stride=tb.stride;other.aspect=nx::nvn::format_aspect(tb.format);other.fields={tb.flags,tb.target,tb.width,tb.height,tb.depth,tb.levels,tb.format,tb.samples,tb.swizzle[0],tb.swizzle[1],tb.swizzle[2],tb.swizzle[3],tb.depth_stencil_mode};const auto other_bytes=nx::nvn::sdk53_texture_wire(other);std::memcpy(reinterpret_cast<void*>(copied),other_bytes.data(),other_bytes.size());zquery.x[0]=copied;copied_width(zquery);check(zquery.x[0]==32);tb.width=16;std::memcpy(reinterpret_cast<void*>(copied),saved_copy.data(),saved_copy.size());zquery.x[0]=copied;copied_width(zquery);check(zquery.x[0]==ta.width);const auto copied_pool=nx::kernel_alloc(128,16);auto& copied_descriptor_pool=nx::nvn::make<nx::nvn::DescriptorPool>(copied_pool);copied_descriptor_pool.count=4;auto register_texture=nx::hle_lookup("nvnTexturePoolRegisterTexture");check(register_texture!=nullptr);nx::CPU register_cpu{};register_cpu.x[0]=copied_pool;register_cpu.x[1]=1;register_cpu.x[2]=copied;register_texture(register_cpu);check(copied_descriptor_pool.textures.at(1)==texture_a);auto finalize_texture_pool=nx::hle_lookup("nvnTexturePoolFinalize");check(finalize_texture_pool!=nullptr);register_cpu.x[0]=copied_pool;finalize_texture_pool(register_cpu);check(nx::nvn::get<nx::nvn::DescriptorPool>(copied_pool)==nullptr);nx::st<uint32_t>(copied+0x28,ta.width+1);zquery.x[0]=copied;bool copy_rejected=false;try{zcull(zquery);}catch(const std::invalid_argument&){copy_rejected=true;}check(copy_rejected);nx::st<uint32_t>(copied+0x28,ta.width);for(uint64_t invalid:{uint64_t(0),device}){zquery.x[0]=invalid;bool rejected=false;try{zcull(zquery);}catch(const std::invalid_argument&){rejected=true;}check(rejected);}nx::nvn::destroy(texture_a);zquery.x[0]=texture_a;bool retired_rejected=false;try{zcull(zquery);}catch(const std::invalid_argument&){retired_rejected=true;}check(retired_rejected);zquery.x[0]=copied;bool retired_copy_rejected=false;try{zcull(zquery);}catch(const std::invalid_argument&){retired_copy_rejected=true;}check(retired_copy_rejected);nx::nvn::destroy(texture_b);

 // Copied admission must tolerate unrelated churn and stale pool-index hints,
 // while rejecting stale descriptors even when an owner address is reused.
 {
 const auto stale = nx::kernel_alloc(32,16), wrong = nx::kernel_alloc(32,16);
 const auto owner = nx::kernel_alloc(256,16), descriptor = nx::kernel_alloc(0xb0,16);
 constexpr uint64_t pool = 0x7a11000000ull;
 nx::vm_set(descriptor,0xb0,nx::kMemHeap,3);
 auto fill = [&](nx::nvn::Texture& texture, uint32_t width) {
     texture.pool=pool;texture.gpu=0x1fe000000ull;texture.offset=64;
     texture.target=1;texture.format=0x25;texture.width=width;texture.height=8;
     texture.depth=texture.levels=texture.samples=1;
 };
 fill(nx::nvn::make<nx::nvn::Texture>(owner),8);
 nx::nvn::make<nx::nvn::Object>(wrong);
 {
     std::lock_guard guard(nx::nvn::objects_lock());
     nx::nvn::pool_textures()[pool]={stale,wrong,owner};
 }
 auto copy_wire = [&](uint64_t source) {
     const auto* texture=nx::nvn::get<nx::nvn::Texture>(source);check(texture!=nullptr);
     nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.pool=texture->pool;
     wire.gpu=texture->gpu;wire.offset=texture->offset;wire.stride=texture->stride;
     wire.aspect=nx::nvn::format_aspect(texture->format);
     wire.fields={texture->flags,texture->target,texture->width,texture->height,texture->depth,
         texture->levels,texture->format,texture->samples,texture->swizzle[0],texture->swizzle[1],
         texture->swizzle[2],texture->swizzle[3],texture->depth_stencil_mode};
     const auto bytes=nx::nvn::sdk53_texture_wire(wire);
     std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());
 };
 auto width = [&] {nx::CPU query{};query.x[0]=descriptor;copied_width(query);return query.x[0];};
 auto rejected = [&] {try{(void)width();return false;}catch(const std::invalid_argument&){return true;}};
 copy_wire(owner);check(width()==8);
 const auto unrelated=nx::kernel_alloc(32,16);nx::nvn::make<nx::nvn::Object>(unrelated);
 check(width()==8);
 fill(nx::nvn::make<nx::nvn::Texture>(owner),16);check(rejected());
 copy_wire(owner);check(width()==16);
 nx::st<uint32_t>(descriptor+0x54,(nx::nvn::format_aspect(0x25)+1)&3);check(rejected());copy_wire(owner);check(width()==16);
 if(const auto* bench=std::getenv("NX_IDENTITY_BENCH");bench&&bench[0]=='1') {
     constexpr unsigned count=4096,calls=2000;const auto noise=nx::kernel_alloc(count*16,16);
     for(unsigned i=0;i<count;++i)nx::nvn::make<nx::nvn::Object>(noise+16*i);
     uint64_t checksum=0;const auto start=std::chrono::steady_clock::now();
     for(unsigned i=0;i<calls;++i) {
         {std::lock_guard unrelated_change(nx::nvn::objects_lock());}
         checksum+=width();
     }
     const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
     check(checksum==uint64_t(calls)*16);
     std::cout<<"native identity bench calls="<<calls<<" ns_per_call="<<double(ns)/calls<<" checksum="<<checksum<<"\n";
     for(unsigned i=0;i<count;++i)nx::nvn::destroy(noise+16*i);
 }
 nx::nvn::destroy(owner);check(rejected());
 nx::nvn::make<nx::nvn::Object>(owner);check(rejected());
 const auto fallback=nx::kernel_alloc(256,16);fill(nx::nvn::make<nx::nvn::Texture>(fallback),24);
 copy_wire(fallback);check(width()==24);nx::nvn::destroy(fallback);check(rejected());
 nx::nvn::destroy(owner);nx::nvn::destroy(wrong);nx::nvn::destroy(unrelated);
 {std::lock_guard guard(nx::nvn::objects_lock());nx::nvn::pool_textures().erase(pool);}
 }

 // A descriptor copied from a finalized texture can resolve through another pool's snapshot.
 // Replacing that secondary slot must not retire the first pool's owned snapshot.
 {
 const auto owner=nx::kernel_alloc(256,16), descriptor=nx::kernel_alloc(0xb0,16), pool_id=nx::kernel_alloc(128,16);
 nx::vm_set(descriptor,0xb0,nx::kMemHeap,3);
 auto& original=nx::nvn::make<nx::nvn::Texture>(owner);original.target=1;original.width=original.height=8;original.depth=original.levels=1;original.format=0x25;original.pool=0x9876;original.gpu=0x123400000ull;
 nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.gpu=original.gpu;wire.pool=original.pool;wire.aspect=nx::nvn::format_aspect(original.format);wire.fields={original.flags,original.target,original.width,original.height,original.depth,original.levels,original.format,original.samples,original.swizzle[0],original.swizzle[1],original.swizzle[2],original.swizzle[3],original.depth_stencil_mode};const auto bytes=nx::nvn::sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());
 auto& pool=nx::nvn::make<nx::nvn::DescriptorPool>(pool_id);pool.count=4;
 nx::CPU args{};args.x[0]=pool_id;args.x[1]=1;args.x[2]=descriptor;register_texture(args);auto snapshot=pool.snapshots.at(1);check(nx::nvn::get<nx::nvn::Texture>(snapshot)!=nullptr);
 auto finalize=nx::hle_lookup("nvnTextureFinalize");check(finalize!=nullptr);args.x[0]=owner;finalize(args);check(nx::nvn::get<nx::nvn::Texture>(owner)==nullptr);
 {
 std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);nx::nvn::TextureClearInfo info;info.region={0,0,0,8,8,1};nx::nvn::Cmd clear{nx::nvn::Cmd::ClearTexture};clear.a[0]=snapshot;clear.mask=15;clear.f[0]=clear.f[3]=1;nx::nvn::CmdList list;list.blobs.emplace_back(sizeof info);std::memcpy(list.blobs.back().data(),&info,sizeof info);list.cmds.push_back(clear);nx::nvn::Targets targets{};nx::nvn::replay_list(command,targets,list,0);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
 }
 args.x[0]=pool_id;args.x[1]=1;args.x[2]=descriptor;args.x[3]=0;register_texture(args);
 check(nx::nvn::get<nx::nvn::Texture>(pool.snapshots.at(1))!=nullptr);
 snapshot=pool.snapshots.at(1);
 nx::nvn::drain_objects();
 {
 std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::ensure_contents(command,snapshot);check(image&&image->rendered);auto readback=nx::nvn::upload_alloc(256,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={8,8,1};nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=256;nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);bool red=true;for(unsigned i=0;i<64;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+i*4,4);red&=pixel==0xff0000ffu;}check(red);
 }
 args.x[0]=pool_id;args.x[1]=2;args.x[2]=descriptor;args.x[3]=0;register_texture(args);check(pool.textures.at(2)==snapshot);
 const auto replacement=nx::kernel_alloc(256,16);auto& other=nx::nvn::make<nx::nvn::Texture>(replacement);other.target=1;other.width=other.height=4;other.depth=other.levels=1;other.format=0x25;
 args.x[0]=pool_id;args.x[1]=2;args.x[2]=replacement;register_texture(args);
 check(nx::nvn::get<nx::nvn::Texture>(snapshot)!=nullptr);
 check(pool.snapshots.at(1)==snapshot);check(nx::nvn::get<nx::nvn::Texture>(snapshot)->width==8);
 const auto second_pool_id=nx::kernel_alloc(128,16);auto& second_pool=nx::nvn::make<nx::nvn::DescriptorPool>(second_pool_id);second_pool.count=4;
 args.x[0]=second_pool_id;args.x[1]=1;args.x[2]=descriptor;args.x[3]=0;register_texture(args);check(second_pool.snapshots.at(1)==snapshot);
 auto pending=nx::nvn::NativeTextureRegistration::capture(descriptor);check(pending.snapshot_key()==snapshot);
 args.x[0]=pool_id;finalize_texture_pool(args);check(nx::nvn::get<nx::nvn::Texture>(snapshot)!=nullptr);check(nx::nvn::get<nx::nvn::Texture>(snapshot)->image&&nx::nvn::get<nx::nvn::Texture>(snapshot)->image->rendered);
 args.x[0]=second_pool_id;finalize_texture_pool(args);check(nx::nvn::get<nx::nvn::Texture>(snapshot)!=nullptr);
 nx::CPU pending_width{};pending_width.x[0]=descriptor;copied_width(pending_width);check(pending_width.x[0]==8);
 const auto final_pool_id=nx::kernel_alloc(128,16);auto& final_pool=nx::nvn::make<nx::nvn::DescriptorPool>(final_pool_id);final_pool.count=4;
 bool bad_slot=false;try{pending.register_slot(final_pool_id,4,{});}catch(const std::invalid_argument&){bad_slot=true;}check(bad_slot&&final_pool.snapshots.empty());
 pending.register_slot(final_pool_id,1,{});check(final_pool.snapshots.at(1)==snapshot);check(nx::nvn::get<nx::nvn::Texture>(snapshot)->image&&nx::nvn::get<nx::nvn::Texture>(snapshot)->image->rendered);
 bool duplicate=false;try{pending.register_slot(final_pool_id,1,{});}catch(const std::invalid_argument&){duplicate=true;}check(duplicate);
 {auto abandoned=nx::nvn::NativeTextureRegistration::capture(descriptor);args.x[0]=final_pool_id;finalize_texture_pool(args);check(nx::nvn::get<nx::nvn::Texture>(snapshot)!=nullptr);}
 check(nx::nvn::get<nx::nvn::Texture>(snapshot)==nullptr);nx::nvn::destroy(replacement);
 bool retired_descriptor=false;try{pending_width.x[0]=descriptor;copied_width(pending_width);}catch(const std::invalid_argument&){retired_descriptor=true;}check(retired_descriptor);
 }
 // The admission bucket is a hint: same-address snapshots can have different
 // shapes, and duplicate matches must retain the legacy search behavior.
 {
 constexpr uint64_t pool_key=0x7b22000000ull,gpu=0x1fd000000ull;
 const auto first=nx::kernel_alloc(256,16),second=nx::kernel_alloc(256,16);
 const auto descriptor_a=nx::kernel_alloc(0xb0,16),descriptor_b=nx::kernel_alloc(0xb0,16);
 for(auto descriptor:{descriptor_a,descriptor_b})nx::vm_set(descriptor,0xb0,nx::kMemHeap,3);
 auto create=[&](uint64_t owner,uint64_t descriptor,uint32_t width) {
     auto& texture=nx::nvn::make<nx::nvn::Texture>(owner);
     texture.pool=pool_key;texture.gpu=gpu;texture.target=1;texture.format=0x25;
     texture.width=width;texture.height=8;texture.depth=texture.levels=texture.samples=1;
     nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.pool=pool_key;wire.gpu=gpu;
     wire.aspect=nx::nvn::format_aspect(texture.format);
     wire.fields={texture.flags,texture.target,texture.width,texture.height,texture.depth,
         texture.levels,texture.format,texture.samples,texture.swizzle[0],texture.swizzle[1],
         texture.swizzle[2],texture.swizzle[3],texture.depth_stencil_mode};
     const auto bytes=nx::nvn::sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(descriptor),bytes.data(),bytes.size());
 };
 create(first,descriptor_a,8);create(second,descriptor_b,16);
 const auto table_key=nx::kernel_alloc(128,16);auto& table=nx::nvn::make<nx::nvn::DescriptorPool>(table_key);table.count=4;
 auto publish=[&](uint32_t id,uint64_t source) {nx::CPU args{};args.x[0]=table_key;args.x[1]=id;args.x[2]=source;register_texture(args);};
 publish(1,first);publish(2,first);publish(3,second);
 const auto snapshot_a=table.snapshots.at(1),duplicate_a=table.snapshots.at(2),snapshot_b=table.snapshots.at(3);
 check(snapshot_a!=duplicate_a&&snapshot_a!=snapshot_b);
 nx::nvn::destroy(first);nx::nvn::destroy(second);
 auto width=[&](uint64_t descriptor) {nx::CPU query{};query.x[0]=descriptor;copied_width(query);return query.x[0];};
 check(width(descriptor_a)==8);check(width(descriptor_b)==16);
 publish(2,0);check(nx::nvn::get<nx::nvn::Texture>(duplicate_a)==nullptr);
 check(width(descriptor_a)==8);check(width(descriptor_b)==16);
 if(const auto* bench=std::getenv("NX_IDENTITY_BENCH");bench&&bench[0]=='1') {
     constexpr unsigned count=4096,calls=2000;const auto noise=nx::kernel_alloc(count*16,16);
     for(unsigned i=0;i<count;++i)nx::nvn::make<nx::nvn::Object>(noise+16*i);
     uint64_t checksum=0;const auto start=std::chrono::steady_clock::now();
     for(unsigned i=0;i<calls;++i){{std::lock_guard unrelated_change(nx::nvn::objects_lock());}checksum+=width(descriptor_b);}
     const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-start).count();
     check(checksum==uint64_t(calls)*16);
     std::cout<<"native snapshot identity bench calls="<<calls<<" ns_per_call="<<double(ns)/calls<<" checksum="<<checksum<<"\n";
     for(unsigned i=0;i<count;++i)nx::nvn::destroy(noise+16*i);
 }
 nx::CPU finalize{};finalize.x[0]=table_key;finalize_texture_pool(finalize);
 check(nx::nvn::get<nx::nvn::Texture>(snapshot_a)==nullptr);check(nx::nvn::get<nx::nvn::Texture>(snapshot_b)==nullptr);
 for(auto descriptor:{descriptor_a,descriptor_b}) {
     bool retired=false;try{(void)width(descriptor);}catch(const std::invalid_argument&){retired=true;}check(retired);
 }
 }
 // CPU readback must consume actual GPU results and preserve output row gaps.
 {
     auto read=nx::hle_lookup("nvnTextureReadTexels");auto strided=nx::hle_lookup("nvnTextureReadTexelsStrided");
     check(read!=nullptr&&strided!=nullptr);
     const auto owner=nx::kernel_alloc(256,16),region=nx::kernel_alloc(24,16),output=nx::kernel_alloc(128,16);
     nx::vm_set(region,24,nx::kMemHeap,3);nx::vm_set(output,128,nx::kMemHeap,3);
     auto& texture=nx::nvn::make<nx::nvn::Texture>(owner);
     texture.target=1;texture.format=0x25;texture.width=texture.height=4;
     texture.depth=texture.levels=texture.samples=1;
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);
         auto* image=nx::nvn::image_of(owner);check(image!=nullptr);
         nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
         VkClearColorValue red{{1,0,0,1}};VkImageSubresourceRange subresource{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
         nx::vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&red,1,&subresource);image->rendered=true;
         nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
     }
     const std::array<int32_t,6> area{1,1,0,2,2,1};std::memcpy(reinterpret_cast<void*>(region),area.data(),24);
     nx::CPU args{};args.x[0]=owner;args.x[2]=region;args.x[3]=output+16;
     std::memset(reinterpret_cast<void*>(output),0xa5,128);read(args);
     for(unsigned i=0;i<128;++i)check(nx::ld<uint8_t>(output+i)==(i>=16&&i<32?((i-16)%4==0||(i-16)%4==3?255:0):0xa5));
     std::memset(reinterpret_cast<void*>(output),0xa5,128);args.x[4]=12;args.x[5]=24;strided(args);
     for(unsigned i=0;i<128;++i){const bool pixel=(i>=16&&i<24)||(i>=28&&i<36);check(nx::ld<uint8_t>(output+i)==(pixel?((i-16)%4==0||(i-16)%4==3?255:0):0xa5));}
     auto rejected=[&](nx::CPU bad){std::memset(reinterpret_cast<void*>(output),0xa5,128);bool threw=false;try{strided(bad);}catch(const std::invalid_argument&){threw=true;}check(threw);bool intact=true;for(unsigned i=0;i<128;++i)intact&=nx::ld<uint8_t>(output+i)==0xa5;check(intact);};
     auto bad=args;bad.x[4]=7;rejected(bad);bad=args;bad.x[4]=UINT64_MAX;rejected(bad);bad=args;bad.x[2]=0;rejected(bad);bad=args;bad.x[3]=UINT64_MAX-3;rejected(bad);
     nx::st<int32_t>(region,-1);rejected(args);nx::st<int32_t>(region,1);
     nx::st<int32_t>(region+12,4);rejected(args);nx::st<int32_t>(region+12,2);
     texture.samples=4;rejected(args);texture.samples=1;
     nx::vm_set(output,128,nx::kMemHeap,1);rejected(args);nx::vm_set(output,128,nx::kMemHeap,3);
     const auto blue=nx::kernel_alloc(64,16);nx::vm_set(blue,64,nx::kMemHeap,3);
     for(unsigned i=0;i<16;++i)nx::st<uint32_t>(blue+i*4,0xffff0000u);
     const std::array<int32_t,6> full{0,0,0,4,4,1};std::memcpy(reinterpret_cast<void*>(region),full.data(),24);
     auto write=nx::hle_lookup("nvnTextureWriteTexels");check(write!=nullptr);nx::CPU upload{};upload.x[0]=owner;upload.x[2]=region;upload.x[3]=blue;write(upload);
     args.x[4]=args.x[5]=0;read(args);bool pixels_blue=true;for(unsigned i=0;i<16;++i)pixels_blue&=nx::ld<uint32_t>(output+16+i*4)==0xffff0000u;check(pixels_blue);
     nx::nvn::destroy(owner);
     std::cout<<"native texture CPU readback GPU-red/strided-canaries/pending-blue/rejections PASS"<<std::endl;
 }
 // Separate replays can use the same lists epoch. Their handle selections
 // must not cross replay lifetime when an empty-at-mark registration changes.
 {
     const auto owner=nx::kernel_alloc(256,16),pool_key=nx::kernel_alloc(128,16);
     auto& texture=nx::nvn::make<nx::nvn::Texture>(owner);texture.target=1;texture.format=0x25;texture.width=texture.height=4;texture.depth=texture.levels=texture.samples=1;
     auto& pool=nx::nvn::make<nx::nvn::DescriptorPool>(pool_key);pool.count=4;
     auto pending=nx::nvn::NativeTextureRegistration::capture(owner);const auto snapshot=pending.snapshot_key();
     nx::CPU finalize{};finalize.x[0]=owner;nx::hle_lookup("nvnTextureFinalize")(finalize);
     const auto previous_tp=nx::nvn::replay::g_state.texture_pool,previous_sp=nx::nvn::replay::g_state.sampler_pool;
     const auto mark=nx::nvn::current_epoch();uint64_t first_serial=0;
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(mark);first_serial=nx::nvn::t_replay_serial;
         nx::nvn::replay::g_state.texture_pool=pool_key;nx::nvn::replay::g_state.sampler_pool=0;
         std::thread publisher([&]{pending.register_slot(pool_key,1,{});});publisher.join();
         uint64_t selected=0;nx::nvn::SamplerInfo sampler;nx::nvn::replay::texture_for(1,selected,sampler);check(selected==snapshot);
     }
     {auto empty=nx::nvn::NativeTextureRegistration::capture(0);empty.register_slot(pool_key,1,{});}
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(mark);
         check(nx::nvn::t_replay_mark==mark&&nx::nvn::t_replay_serial!=first_serial);
         uint64_t selected=0;nx::nvn::SamplerInfo sampler;nx::nvn::replay::texture_for(1,selected,sampler);
         std::cout<<"native same-mark next replay selected="<<std::hex<<selected<<std::dec<<" expected=0"<<std::endl;check(selected==0);
     }
     nx::nvn::replay::g_state.texture_pool=previous_tp;nx::nvn::replay::g_state.sampler_pool=previous_sp;
     nx::CPU retire{};retire.x[0]=pool_key;finalize_texture_pool(retire);
 }
 // Positive resolution remains stable when a generic registry retirement has
 // no incarnation record. This is a resolver invariant, not a game-cause claim.
 for(bool recreate:{false,true}) {
     const auto owner=nx::kernel_alloc(256,16);auto& original=nx::nvn::make<nx::nvn::Texture>(owner);
     original.target=1;original.format=0x25;original.width=original.height=4;original.depth=original.levels=original.samples=1;
     const auto bucket=((owner>>4)^(owner>>14))&1023;const uint64_t collision=0xd200000000000000ull|(bucket<<4);nx::nvn::make<nx::nvn::Texture>(collision);
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(nx::nvn::current_epoch());
         auto* before=nx::nvn::get<nx::nvn::Texture>(owner);check(before==&original);
         auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::image_of(owner);check(image!=nullptr);
         nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);VkClearColorValue red{{1,0,0,1}};VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
         nx::vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&red,1,&range);image->rendered=true;nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
         std::thread retirer([&]{nx::nvn::destroy(owner);if(recreate){auto fresh=std::make_unique<nx::nvn::Texture>();fresh->target=1;fresh->format=0x25;fresh->width=fresh->height=2;fresh->depth=fresh->levels=fresh->samples=1;std::lock_guard registry(nx::nvn::objects_lock());nx::nvn::note_replaced(owner);nx::nvn::publish_locked(owner,std::move(fresh));}});retirer.join();
         check(nx::nvn::get<nx::nvn::Texture>(collision)!=nullptr);auto* after=nx::nvn::get<nx::nvn::Texture>(owner);
         std::cout<<"native positive replay recreate="<<recreate<<" selected-stable="<<(after==before)<<std::endl;check(after==before);
         command=nx::nvn::frame_begin(false);nx::nvn::ImageShape shape{};shape.dim=1;shape.component=nx::nvn::ScalarType::Float;VkImageLayout layout{};
         check(nx::nvn::sampled_view(command,owner,shape,nullptr,&layout,true)!=VK_NULL_HANDLE);
         auto* selected=nx::nvn::ensure_contents(command,owner);check(selected==image&&selected->rendered);
         auto readback=nx::nvn::upload_alloc(64,16);nx::nvn::transition(command,*selected,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
         VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={4,4,1};nx::vk::p_vkCmdCopyImageToBuffer(command,selected->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);
         VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=64;
         nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
         bool red_pixels=true;for(unsigned i=0;i<16;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+i*4,4);red_pixels&=pixel==0xff0000ffu;}check(red_pixels);
     }
     auto* current=nx::nvn::get<nx::nvn::Texture>(owner);check(recreate?(current&&current->width==2):current==nullptr);
     {std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(nx::nvn::current_epoch());auto* next=nx::nvn::get<nx::nvn::Texture>(owner);check(recreate?(next&&next->width==2):next==nullptr);}
     nx::nvn::destroy(owner);nx::nvn::destroy(collision);
 }
 // An empty descriptor can be registered after its first lookup in this replay.
 {
     const auto owner=nx::kernel_alloc(256,16),pool_key=nx::kernel_alloc(128,16);
     auto& texture=nx::nvn::make<nx::nvn::Texture>(owner);
     texture.target=1;texture.format=0x25;texture.width=texture.height=4;
     texture.depth=texture.levels=texture.samples=1;
     auto& pool=nx::nvn::make<nx::nvn::DescriptorPool>(pool_key);pool.count=4;
     auto pending=nx::nvn::NativeTextureRegistration::capture(owner);
     const auto snapshot=pending.snapshot_key();check(snapshot!=0);
     nx::CPU finalize{};finalize.x[0]=owner;nx::hle_lookup("nvnTextureFinalize")(finalize);
     const auto replacement_owner=nx::kernel_alloc(256,16);
     auto& replacement_texture=nx::nvn::make<nx::nvn::Texture>(replacement_owner);
     replacement_texture.target=1;replacement_texture.format=0x25;replacement_texture.width=replacement_texture.height=2;
     replacement_texture.depth=replacement_texture.levels=replacement_texture.samples=1;
     auto replacement=nx::nvn::NativeTextureRegistration::capture(replacement_owner);
     const auto replacement_snapshot=replacement.snapshot_key();check(replacement_snapshot!=snapshot);
     finalize.x[0]=replacement_owner;nx::hle_lookup("nvnTextureFinalize")(finalize);

     const auto previous_texture_pool=nx::nvn::replay::g_state.texture_pool;
     const auto previous_sampler_pool=nx::nvn::replay::g_state.sampler_pool;
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(nx::nvn::current_epoch());
         nx::nvn::replay::g_state.texture_pool=pool_key;nx::nvn::replay::g_state.sampler_pool=0;
         uint64_t selected=0;nx::nvn::SamplerInfo sampler;
         nx::nvn::replay::texture_for(1,selected,sampler);check(selected==0);
         std::thread publisher([&]{pending.register_slot(pool_key,1,{});});publisher.join();
         check(nx::nvn::get<nx::nvn::Texture>(owner)==nullptr);
         nx::nvn::replay::texture_for(1,selected,sampler);
         std::cout<<"native late descriptor selected="<<std::hex<<selected<<" expected="<<snapshot<<std::dec<<std::endl;
         check(selected==snapshot);
         auto* resolved=nx::nvn::get<nx::nvn::Texture>(selected);check(resolved&&resolved->width==4&&resolved->format==0x25);
         auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::image_of(selected);check(image!=nullptr);
         nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
         VkClearColorValue red{{1,0,0,1}};VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
         nx::vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&red,1,&range);image->rendered=true;
         nx::nvn::ImageShape shape{};shape.dim=1;shape.component=nx::nvn::ScalarType::Float;
         VkImageLayout layout{};check(nx::nvn::sampled_view(command,selected,shape,nullptr,&layout,true)!=VK_NULL_HANDLE);
         auto readback=nx::nvn::upload_alloc(64,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
         VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={4,4,1};
         nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);
         VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
         barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=64;
         nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
         nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
         bool red_pixels=true;for(unsigned i=0;i<16;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+4*i,4);red_pixels&=pixel==0xff0000ffu;}check(red_pixels);
         std::thread replace_slot([&]{replacement.register_slot(pool_key,1,{});});replace_slot.join();
         nx::nvn::replay::texture_for(1,selected,sampler);check(selected==snapshot);
         check(nx::nvn::get<nx::nvn::Texture>(snapshot)==resolved);
     }
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(nx::nvn::current_epoch());
         uint64_t selected=0;nx::nvn::SamplerInfo sampler;nx::nvn::replay::texture_for(1,selected,sampler);
         check(selected==replacement_snapshot);auto* resolved=nx::nvn::get<nx::nvn::Texture>(selected);check(resolved&&resolved->width==2);
     }
     nx::nvn::replay::g_state.texture_pool=previous_texture_pool;nx::nvn::replay::g_state.sampler_pool=previous_sampler_pool;
     nx::CPU retire{};retire.x[0]=pool_key;finalize_texture_pool(retire);
     check(nx::nvn::get<nx::nvn::Texture>(snapshot)==nullptr);
 }
 // A positive fallback for an object born after the mark must survive its
 // finalization and eviction from the small per-replay lookup cache.
 for(bool recreate:{false,true}) {
     const auto owner=nx::kernel_alloc(256,16);
     const auto bucket=((owner>>4)^(owner>>14))&1023;
     const uint64_t collision=0xd100000000000000ull|(bucket<<4);
     nx::nvn::make<nx::nvn::Texture>(collision);
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope replay(nx::nvn::current_epoch());
         check(nx::nvn::get<nx::nvn::Texture>(owner)==nullptr); // Never pin a miss.
         auto publish=[&](uint32_t width) {
             auto fresh=std::make_unique<nx::nvn::Texture>();fresh->target=1;fresh->format=0x25;
             fresh->width=width;fresh->height=4;fresh->depth=fresh->levels=fresh->samples=1;
             std::lock_guard registry(nx::nvn::objects_lock());
             nx::nvn::note_replaced(owner);nx::nvn::publish_locked(owner,std::move(fresh));
         };
         std::thread publisher([&]{publish(4);});publisher.join();
         auto* before=nx::nvn::get<nx::nvn::Texture>(owner);check(before&&before->width==4);
         {
             auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::image_of(owner);check(image!=nullptr);
             nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
             VkClearColorValue red{{1,0,0,1}};VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
             nx::vk::p_vkCmdClearColorImage(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&red,1,&range);
             image->rendered=true;nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
         }
         std::thread retirer([&] {
             nx::CPU args{};args.x[0]=owner;nx::hle_lookup("nvnTextureFinalize")(args);
             if(recreate)publish(2);
         });retirer.join();
         {std::shared_lock registry(nx::nvn::objects_lock());check(nx::nvn::objects().contains(owner)==recreate);}
         check(nx::nvn::get<nx::nvn::Texture>(collision)!=nullptr);
         auto* after=nx::nvn::get<nx::nvn::Texture>(owner);
         std::cout<<"native postmark replay recreate="<<recreate<<" selected-incarnation-stable="<<(after==before)<<std::endl;
         check(after==before);
         auto command=nx::nvn::frame_begin(false);nx::nvn::ImageShape shape{};shape.dim=1;shape.component=nx::nvn::ScalarType::Float;
         VkImageLayout layout{};check(nx::nvn::sampled_view(command,owner,shape,nullptr,&layout,true)!=VK_NULL_HANDLE);
         auto* image=nx::nvn::ensure_contents(command,owner);check(image&&image->rendered);
         auto readback=nx::nvn::upload_alloc(64,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
         VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={4,4,1};
         nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);
         VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
         barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=64;
         nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
         nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
         bool red=true;for(unsigned i=0;i<16;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+4*i,4);red&=pixel==0xff0000ffu;}check(red);
     }
     auto* current=nx::nvn::get<nx::nvn::Texture>(owner);check(recreate?(current&&current->width==2):current==nullptr);
     {
         std::lock_guard gpu_lock(nx::nvn::gpu_lock());nx::nvn::ReplayScope next(nx::nvn::current_epoch());
         auto* current=nx::nvn::get<nx::nvn::Texture>(owner);check(recreate?(current&&current->width==2):current==nullptr);
     }
     nx::nvn::destroy(owner);nx::nvn::destroy(collision);
 }
 const auto volume_key=nx::kernel_alloc(256,16),volume_data=nx::kernel_alloc(256,16),volume_region=nx::kernel_alloc(32,16);nx::vm_set(volume_data,256,nx::kMemHeap,3);nx::vm_set(volume_region,32,nx::kMemHeap,3);
 auto& volume=nx::nvn::make<nx::nvn::Texture>(volume_key);volume.target=2;volume.width=volume.height=volume.depth=4;volume.levels=1;volume.format=0x25;volume.samples=0;
 for(unsigned z=0;z<4;++z)for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x){const auto at=volume_data+((z*4+y)*4+x)*4;nx::st<uint8_t>(at,x*17);nx::st<uint8_t>(at+1,y*31);nx::st<uint8_t>(at+2,z*47);nx::st<uint8_t>(at+3,255);}
 for(unsigned k=0;k<6;++k)nx::st<uint32_t>(volume_region+k*4,k<3?0:4);
 nx::CPU volume_cpu{};volume_cpu.x[0]=volume_key;volume_cpu.x[1]=0;volume_cpu.x[2]=volume_region;volume_cpu.x[3]=volume_data;auto write_volume=nx::hle_lookup("nvnTextureWriteTexels");check(write_volume!=nullptr);write_volume(volume_cpu);check(volume.volume_texels_complete.load());
 {std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::ensure_contents(command,volume_key);check(image&&image->view_type==VK_IMAGE_VIEW_TYPE_3D&&image->uploaded&&image->texels);auto readback=nx::nvn::upload_alloc(256,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={4,4,4};nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=256;nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);check(std::memcmp(readback.ptr,reinterpret_cast<void*>(volume_data),256)==0);}
 native_volume_sample_probe(volume_key,check);
 nx::nvn::destroy(volume_key);
 const auto cube_key=nx::kernel_alloc(256,16),cube_data=nx::kernel_alloc(384,16),cube_region=nx::kernel_alloc(32,16);nx::vm_set(cube_data,384,nx::kMemHeap,3);nx::vm_set(cube_region,32,nx::kMemHeap,3);auto& cube=nx::nvn::make<nx::nvn::Texture>(cube_key);cube.target=8;cube.width=cube.height=4;cube.depth=6;cube.levels=1;cube.format=0x25;cube.samples=0;for(unsigned i=0;i<384;++i)nx::st<uint8_t>(cube_data+i,uint8_t(i));for(unsigned i=0;i<6;++i)nx::st<uint32_t>(cube_region+i*4,i<3?0:i==5?6:4);nx::CPU cube_cpu{};cube_cpu.x[0]=cube_key;cube_cpu.x[1]=0;cube_cpu.x[2]=cube_region;cube_cpu.x[3]=cube_data;write_volume(cube_cpu);
 {std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::ensure_contents(command,cube_key);check(image&&image->layers==6&&image->view_type==VK_IMAGE_VIEW_TYPE_CUBE);check(nx::nvn::vk_features().imageCubeArray);nx::nvn::ImageShape shape{};shape.dim=3;shape.arrayed=true;shape.component=nx::nvn::ScalarType::Float;nx::nvn::ViewInfo view{};VkImageLayout layout{};auto sampled=nx::nvn::sampled_view(command,cube_key,shape,&view,&layout,true);check(sampled!=VK_NULL_HANDLE&&sampled!=image->view);shape.dim=2;shape.arrayed=false;bool wrong_view=false;try{nx::nvn::sampled_view(command,cube_key,shape,&view,&layout,true);}catch(const std::invalid_argument&){wrong_view=true;}check(wrong_view);bool missing_image=false;try{nx::nvn::sampled_view(command,0,shape,&view,&layout,true);}catch(const std::invalid_argument&){missing_image=true;}check(missing_image);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);}
 nx::nvn::destroy(cube_key);
 const auto depth_key=nx::kernel_alloc(256,16),depth_data=nx::kernel_alloc(64,16),depth_region=nx::kernel_alloc(32,16);nx::vm_set(depth_data,64,nx::kMemHeap,3);nx::vm_set(depth_region,32,nx::kMemHeap,3);auto& depth=nx::nvn::make<nx::nvn::Texture>(depth_key);depth.target=1;depth.width=depth.height=4;depth.depth=1;depth.levels=1;depth.format=0x34;depth.samples=0;for(unsigned i=0;i<16;++i)nx::st<float>(depth_data+i*4,float(i)/16);for(unsigned i=0;i<6;++i)nx::st<uint32_t>(depth_region+i*4,i<3?0:i==5?1:4);nx::CPU depth_cpu{};depth_cpu.x[0]=depth_key;depth_cpu.x[1]=0;depth_cpu.x[2]=depth_region;depth_cpu.x[3]=depth_data;write_volume(depth_cpu);
 {std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);auto* image=nx::nvn::ensure_contents(command,depth_key);check(image&&image->format==VK_FORMAT_D32_SFLOAT&&image->aspect==VK_IMAGE_ASPECT_DEPTH_BIT);nx::nvn::ImageShape shape{};shape.dim=1;shape.component=nx::nvn::ScalarType::Float;nx::nvn::ViewInfo view{};VkImageLayout layout{};check(nx::nvn::sampled_view(command,depth_key,shape,&view,&layout,true)!=VK_NULL_HANDLE);auto readback=nx::nvn::upload_alloc(64,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_DEPTH_BIT,0,0,1};region.imageExtent={4,4,1};nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=64;nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);check(std::memcmp(readback.ptr,reinterpret_cast<void*>(depth_data),64)==0);}
 nx::nvn::destroy(depth_key);


 const auto sampler_key=nx::kernel_alloc(0x60,16),sampler_out=nx::kernel_alloc(8,16),sampler_pool=nx::kernel_alloc(128,16);nx::vm_set(sampler_key,0x60,nx::kMemHeap,3);nx::vm_set(sampler_out,8,nx::kMemHeap,3);std::memset(reinterpret_cast<void*>(sampler_key),0,0x60);nx::st<uint64_t>(sampler_key+8,device);nx::st<uint32_t>(sampler_key+0x10,1);nx::st<uint32_t>(sampler_key+0x14,1);nx::st<float>(sampler_key+0x28,16);nx::st<uint32_t>(sampler_key+0x30,1);nx::st<uint32_t>(sampler_key+0x34,4);nx::st<float>(sampler_key+0x48,1);nx::CPU sampler_cpu{};sampler_cpu.x[0]=sampler_key;sampler_cpu.x[1]=sampler_out;sampler_cpu.x[2]=sampler_out+4;auto sampler_compare=nx::hle_lookup("nvnSamplerGetCompare");check(sampler_compare!=nullptr);sampler_compare(sampler_cpu);check(nx::ld<uint32_t>(sampler_out)==1&&nx::ld<uint32_t>(sampler_out+4)==4);auto& sampler_descriptor_pool=nx::nvn::make<nx::nvn::DescriptorPool>(sampler_pool);sampler_descriptor_pool.count=4;auto register_sampler=nx::hle_lookup("nvnSamplerPoolRegisterSampler");check(register_sampler!=nullptr);sampler_cpu.x[0]=sampler_pool;sampler_cpu.x[1]=1;sampler_cpu.x[2]=sampler_key;register_sampler(sampler_cpu);check(sampler_descriptor_pool.samplers.at(1).compare_mode==1&&sampler_descriptor_pool.samplers.at(1).compare_func==4);sampler_cpu.x[1]=4;bool sampler_range=false;try{register_sampler(sampler_cpu);}catch(const std::invalid_argument&){sampler_range=true;}check(sampler_range);nx::st<uint64_t>(sampler_key+8,0);sampler_cpu.x[0]=sampler_key;sampler_cpu.x[1]=sampler_out;sampler_cpu.x[2]=sampler_out+4;bool sampler_device=false;try{sampler_compare(sampler_cpu);}catch(const std::invalid_argument&){sampler_device=true;}check(sampler_device);nx::nvn::destroy(sampler_pool);
 const auto clear_key=nx::kernel_alloc(256,16),clear_data=nx::kernel_alloc(128,16),clear_region=nx::kernel_alloc(24,16),clear_color=nx::kernel_alloc(16,16),clear_cb=nx::kernel_alloc(256,16),clear_pool=nx::kernel_alloc(128,16),clear_commands=nx::kernel_alloc(4096,16),clear_control=nx::kernel_alloc(4096,16);for(auto [address,bytes]:{std::pair{clear_cb,256ull},std::pair{clear_data,128ull},std::pair{clear_region,24ull},std::pair{clear_color,16ull},std::pair{clear_commands,4096ull},std::pair{clear_control,4096ull}})nx::vm_set(address,bytes,nx::kMemHeap,3);auto& clear_texture=nx::nvn::make<nx::nvn::Texture>(clear_key);clear_texture.target=4;clear_texture.width=clear_texture.height=4;clear_texture.depth=2;clear_texture.levels=1;clear_texture.format=0x25;clear_texture.samples=0;for(unsigned i=0;i<32;++i){nx::st<uint32_t>(clear_data+i*4,0xffff0000u);}for(unsigned i=0;i<6;++i)nx::st<int32_t>(clear_region+i*4,i<3?0:i==5?2:4);nx::CPU clear_upload{};clear_upload.x[0]=clear_key;clear_upload.x[2]=clear_region;clear_upload.x[3]=clear_data;write_volume(clear_upload);nx::st<int32_t>(clear_region+8,1);nx::st<int32_t>(clear_region+20,1);for(unsigned i=0;i<4;++i)nx::st<float>(clear_color+i*4,i==1?0.0f:1.0f);auto& clear_memory_pool=nx::nvn::make<nx::nvn::MemoryPool>(clear_pool);clear_memory_pool.memory=clear_commands;clear_memory_pool.size=4096;clear_memory_pool.gpu=nx::nvn::gpu_alloc(4096);commands.x[0]=clear_cb;commands.x[1]=device;api("nvnCommandBufferInitialize");check(commands.x[0]==1);commands.x[0]=clear_cb;commands.x[1]=clear_pool;commands.x[2]=0;commands.x[3]=4096;api("nvnCommandBufferAddCommandMemory");commands.x[0]=clear_cb;commands.x[1]=clear_control;commands.x[2]=4096;api("nvnCommandBufferAddControlMemory");commands.x[0]=clear_cb;api("nvnCommandBufferBeginRecording");auto prepare_clear=[&](uint32_t mask){commands.x[0]=clear_cb;commands.x[1]=clear_key;commands.x[2]=0;commands.x[3]=clear_region;commands.x[4]=clear_color;commands.x[5]=mask;};prepare_clear(7);bool clear_mask=false;try{api("nvnCommandBufferClearTexture");}catch(const std::invalid_argument&){clear_mask=true;}check(clear_mask);nx::st<int32_t>(clear_region,1);prepare_clear(15);bool clear_partial=false;try{api("nvnCommandBufferClearTexture");}catch(const std::invalid_argument&){clear_partial=true;}check(clear_partial);nx::st<int32_t>(clear_region,0);prepare_clear(15);api("nvnCommandBufferClearTexture");const auto recorded_sync=nx::kernel_alloc(128,16);commands.x[0]=recorded_sync;commands.x[1]=device;api("nvnSyncInitialize");check(commands.x[0]==1);commands.x[0]=recorded_sync;commands.x[1]=0;api("nvnSyncWait");check(commands.x[0]==3);for(unsigned invalid=0;invalid<3;++invalid){commands.x[0]=clear_cb;commands.x[1]=invalid==0?0:recorded_sync;commands.x[2]=invalid==1?2:0;commands.x[3]=invalid==2?2:0;bool rejected=false;try{api("nvnCommandBufferFenceSync");}catch(const std::invalid_argument&){rejected=true;}check(rejected);}commands.x[0]=clear_cb;commands.x[1]=recorded_sync;commands.x[2]=0;commands.x[3]=0;api("nvnCommandBufferFenceSync");commands.x[0]=recorded_sync;commands.x[1]=0;api("nvnSyncWait");check(commands.x[0]==3);commands.x[0]=clear_cb;api("nvnCommandBufferEndRecording");const auto clear_handle=commands.x[0];auto clear_list=nx::nvn::command_list(commands.x[0]);check(bool(clear_list));{std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);nx::nvn::Targets targets{};nx::nvn::replay_list(command,targets,*clear_list,0);auto* image=nx::nvn::image_of(clear_key);check(image&&image->rendered&&image->layers==2);auto readback=nx::nvn::upload_alloc(128,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,2};region.imageExtent={4,4,1};nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=128;nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);bool pixels=true;for(unsigned i=0;i<32;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+i*4,4);pixels&=pixel==(i<16?0xffff0000u:0xffff00ffu);}if(!pixels){std::cerr<<"clear readback mismatch; recorded commands="<<clear_list->cmds.size()<<" op="<<unsigned(clear_list->cmds[0].op)<<" mask="<<clear_list->cmds[0].mask<<" color="<<clear_list->cmds[0].f[0]<<','<<clear_list->cmds[0].f[1]<<','<<clear_list->cmds[0].f[2]<<','<<clear_list->cmds[0].f[3]<<"\n";for(unsigned i=0;i<32;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+i*4,4);std::cerr<<i<<':'<<std::hex<<pixel<<std::dec<<' ';}std::cerr<<"\n";}check(pixels);}const auto submit_handles=nx::kernel_alloc(8,16);nx::vm_set(submit_handles,8,nx::kMemHeap,3);nx::st<uint64_t>(submit_handles,clear_handle);const auto fence_queue=nx::kernel_alloc(256,16);nx::vm_set(fence_queue,256,nx::kMemHeap,3);nx::st<uint32_t>(builder+8,1);queue_call.x[0]=fence_queue;queue_call.x[1]=builder;queue_init(queue_call);check(queue_call.x[0]==1);commands.x[0]=fence_queue;commands.x[1]=1;commands.x[2]=submit_handles;api("nvnQueueSubmitCommands");commands.x[0]=recorded_sync;commands.x[1]=1'000'000'000ull;api("nvnSyncWait");check(commands.x[0]==0||commands.x[0]==1);commands.x[0]=recorded_sync;commands.x[1]=0;api("nvnSyncWait");check(commands.x[0]==0);commands.x[0]=recorded_sync;api("nvnSyncFinalize");queue_call.x[0]=fence_queue;queue_final(queue_call);commands.x[0]=clear_cb;api("nvnCommandBufferFinalize");commands.x[0]=clear_pool;api("nvnMemoryPoolFinalize");nx::nvn::destroy(clear_key);
 const auto srgb_key=nx::kernel_alloc(256,16),srgb_data=nx::kernel_alloc(64,16),srgb_region=nx::kernel_alloc(24,16);nx::vm_set(srgb_data,64,nx::kMemHeap,3);nx::vm_set(srgb_region,24,nx::kMemHeap,3);auto& srgb_texture=nx::nvn::make<nx::nvn::Texture>(srgb_key);srgb_texture.target=1;srgb_texture.width=srgb_texture.height=4;srgb_texture.depth=1;srgb_texture.levels=1;srgb_texture.format=0x38;srgb_texture.samples=0;for(unsigned i=0;i<16;++i)nx::st<uint32_t>(srgb_data+i*4,0xffffffffu);for(unsigned i=0;i<6;++i)nx::st<int32_t>(srgb_region+i*4,i<3?0:i==5?1:4);nx::CPU srgb_upload{};srgb_upload.x[0]=srgb_key;srgb_upload.x[2]=srgb_region;srgb_upload.x[3]=srgb_data;write_volume(srgb_upload);nx::nvn::Cmd srgb_clear{nx::nvn::Cmd::ClearTexture};srgb_clear.a[0]=srgb_key;srgb_clear.mask=15;nx::nvn::TextureClearInfo srgb_info;srgb_info.view.format=0x25;srgb_info.region={0,0,0,4,4,1};nx::nvn::CmdList srgb_list;srgb_list.blobs.emplace_back(sizeof srgb_info);std::memcpy(srgb_list.blobs.back().data(),&srgb_info,sizeof srgb_info);srgb_list.cmds.push_back(srgb_clear);{std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);nx::nvn::Targets targets{};nx::nvn::replay_list(command,targets,srgb_list,0);auto* image=nx::nvn::image_of(srgb_key);check(image&&image->format==VK_FORMAT_R8G8B8A8_SRGB);auto readback=nx::nvn::upload_alloc(64,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={4,4,1};nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=64;nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);bool zero=true;for(unsigned i=0;i<64;++i)zero&=readback.ptr[i]==0;check(zero);}nx::nvn::destroy(srgb_key);

 // Clear through a copied render-target descriptor and read the canonical native image.
 {
 const auto target=nx::kernel_alloc(256,16), copy=nx::kernel_alloc(0xb0,16), bindings=nx::kernel_alloc(8,16);
 const auto command_key=nx::kernel_alloc(256,16), memory_key=nx::kernel_alloc(128,16);
 const auto command_data=nx::kernel_alloc(4096,16), control_data=nx::kernel_alloc(4096,16), color=nx::kernel_alloc(16,16);
 for(auto [address,size]:{std::pair{copy,0xb0ull},std::pair{bindings,8ull},std::pair{command_key,256ull},std::pair{command_data,4096ull},std::pair{control_data,4096ull},std::pair{color,16ull}})nx::vm_set(address,size,nx::kMemHeap,3);
 auto& texture=nx::nvn::make<nx::nvn::Texture>(target);texture.target=1;texture.width=texture.height=4;texture.depth=texture.levels=1;texture.format=0x25;
 nx::nvn::Sdk53TextureWire wire;wire.device=device;wire.aspect=nx::nvn::format_aspect(texture.format);wire.fields={texture.flags,texture.target,texture.width,texture.height,texture.depth,texture.levels,texture.format,texture.samples,texture.swizzle[0],texture.swizzle[1],texture.swizzle[2],texture.swizzle[3],texture.depth_stencil_mode};const auto wire_bytes=nx::nvn::sdk53_texture_wire(wire);std::memcpy(reinterpret_cast<void*>(copy),wire_bytes.data(),wire_bytes.size());nx::st<uint64_t>(bindings,copy);
 auto& memory=nx::nvn::make<nx::nvn::MemoryPool>(memory_key);memory.memory=command_data;memory.size=4096;memory.gpu=nx::nvn::gpu_alloc(4096);
 commands.x[0]=command_key;commands.x[1]=device;api("nvnCommandBufferInitialize");check(commands.x[0]==1);
 commands.x[0]=command_key;commands.x[1]=memory_key;commands.x[2]=0;commands.x[3]=4096;api("nvnCommandBufferAddCommandMemory");
 commands.x[0]=command_key;commands.x[1]=control_data;commands.x[2]=4096;api("nvnCommandBufferAddControlMemory");
 commands.x[0]=command_key;api("nvnCommandBufferBeginRecording");
 commands.x[0]=command_key;commands.x[1]=1;commands.x[2]=bindings;commands.x[3]=commands.x[4]=commands.x[5]=0;api("nvnCommandBufferSetRenderTargets");
 for(unsigned i=0;i<4;++i)nx::st<float>(color+i*4,i==0||i==3?1.0f:0.0f);
 commands.x[0]=command_key;commands.x[1]=0;commands.x[2]=color;commands.x[3]=15;api("nvnCommandBufferClearColor");
 commands.x[0]=command_key;api("nvnCommandBufferEndRecording");auto list=nx::nvn::command_list(commands.x[0]);check(bool(list));
 check(nx::nvn::get<nx::nvn::Texture>(list->cmds.front().a[0])!=nullptr);
 {
 std::lock_guard lock(nx::nvn::gpu_lock());auto command=nx::nvn::frame_begin(false);nx::nvn::clears_begin_submit();nx::nvn::Targets targets{};nx::nvn::replay_list(command,targets,*list,0);nx::nvn::draw_end_rendering(command);nx::nvn::clears_flush(command);
 auto* image=nx::nvn::image_of(target);check(image&&image->image);
 auto readback=nx::nvn::upload_alloc(64,16);nx::nvn::transition(command,*image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
 VkBufferImageCopy region{};region.bufferOffset=readback.offset;region.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};region.imageExtent={4,4,1};nx::vk::p_vkCmdCopyImageToBuffer(command,image->image,VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,readback.buffer,1,&region);
 VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=readback.buffer;barrier.offset=readback.offset;barrier.size=64;nx::vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
 nx::nvn::frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
 bool red=true;for(unsigned i=0;i<16;++i){uint32_t pixel;std::memcpy(&pixel,readback.ptr+i*4,4);red&=pixel==0xff0000ffu;}check(red);
 }
 commands.x[0]=command_key;api("nvnCommandBufferFinalize");commands.x[0]=memory_key;api("nvnMemoryPoolFinalize");nx::nvn::destroy(target);
 }
 native_gpu_volume_probe(check);
 if(!block_probe)native_rgb565_probe(check);
 native_bc3_block_probe(check);
 native_small_r11_probe(check);
 native_buffer_texture_probe(device,check);
 native_single_layer_array_sample_probe(check);
 native_uniform_snapshot_probe(check);
 native_image_snapshot_subresource_probe(check);
 native_full_hd_hdr_snapshot_probe(check);
 native_null_sampler_probe(device,check);
 native_empty_draw_probe(device,check);
 native_command_tail_probe(device,check);
 native_counter_probe(device,check);
 native_conditional_probe(device,check);
 native_point_probe(device,check);
 native_depth_contract_probe(device,check);
 {const unsigned before=n;pipeline_recipe_probe::unit(check);pipeline_recipe_probe::gpu(device,check);std::cout<<"native pipeline recipe checks="<<(n-before)<<" PASS"<<std::endl;}
 if(std::getenv("NX_SUBMIT_CHUNK_DRAWS")&&std::atoi(std::getenv("NX_SUBMIT_CHUNK_DRAWS"))>0)native_early_chunk_probe(device);
 nx::nvn::finalize_native_device(device);check(!nx::nvn::native_device_alive(device));check(nx::nvn::native_window_origin()==0);check(nx::find_symbol("nnMain")==0);}
 if(gpu&&std::getenv("NX_SUBMIT_CHUNK_DRAWS")&&std::atoi(std::getenv("NX_SUBMIT_CHUNK_DRAWS"))>0) {
  std::lock_guard guard(nx::nvn::gpu_lock());const auto chunks=nx::nvn::native_early_chunks_for_probe();
  if(!chunks)throw std::runtime_error("forced native early chunks did not execute");
  std::cout<<"native actual early chunks="<<chunks<<" PASS\n";
 }
 std::cout<<"native_device mode="<<(gpu?"gpu":"cpu")<<" checks="<<n<<" guest_modules=0 PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
