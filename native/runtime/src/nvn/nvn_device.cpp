// SPDX-License-Identifier: GPL-3.0-or-later
// Native device admission; SDK constants are queried from compiled SDK getters.
#include "nvn_vk.h"
#include "native_device.h"
#include "native_raster_policy.h"
#include "native_counters.h"
#include "native_memory_epoch.h"
#include "native_guest_span.h"
#include "platform.h"
#include <cstdlib>
#include "win_compat.h"
#include <algorithm>
#include <stdexcept>
namespace nx::nvn {
VkPhysicalDevice vk_physical();
namespace {
bool trace_calls() {
    static const bool enabled = [] {
        const auto* e = std::getenv("NX_TRACE_NVN_CALLS");
        return e && e[0] == '1';
    }();
    return enabled;
}
std::atomic<uint64_t> current_device=0;
struct Device final:Object{std::atomic<uint32_t> origin=0,depth_mode=0;std::atomic<bool> ready=false;VkDevice backend=VK_NULL_HANDLE;};
struct SpanBounds{uint64_t begin=0,end=0;};
// A range is good when the guest map gives the permissions and its pages are committed. Windows answers the second part
// by walking every page of the region: ~5 ms in the game's heap, for each thread after each change of the map, 110 ms a
// frame while character select loads. The runtime's own record of what it committed gives the same answer.
// NX_SPAN_HOST_CHECK=1: ask Windows (the old check). =2: use the old check and log where the record differs.
int span_host_check(){static const int mode=[]{const char* e=std::getenv("NX_SPAN_HOST_CHECK");return e?std::atoi(e):0;}();return mode;}
bool walk_span(uint64_t address,uint64_t bytes,uint32_t permissions,SpanBounds* bounds,[[maybe_unused]] bool host){
 if(!address||address>=(1ull<<39)||bytes>(1ull<<39)-address)return false;
 for(uint64_t cursor=address;cursor<address+bytes;){auto v=vm_query(cursor);if(cursor<v.addr||cursor-v.addr>=v.size||(v.perm&permissions)!=permissions)return false;
#ifdef _WIN32
  if(!host)
#endif
  {uint64_t begin=0;const uint64_t to=committed_end(cursor,begin);if(!to)return false;
   const auto end=std::min<uint64_t>(v.addr+v.size,to);if(bounds&&cursor==address)*bounds={std::max<uint64_t>(v.addr,begin),end};cursor=end;continue;}
#ifdef _WIN32
  MEMORY_BASIC_INFORMATION info{};if(!VirtualQuery(reinterpret_cast<void*>(cursor),&info,sizeof(info))||info.State!=MEM_COMMIT||(info.Protect&(PAGE_GUARD|PAGE_NOACCESS)))return false;
  if((permissions&2)&&!(info.Protect&(PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))return false;
  const auto end=std::min<uint64_t>(v.addr+v.size,reinterpret_cast<uint64_t>(info.BaseAddress)+info.RegionSize);if(end<=cursor)return false;
  if(bounds&&cursor==address)*bounds={std::max<uint64_t>(v.addr,reinterpret_cast<uint64_t>(info.BaseAddress)),end};
  cursor=std::min(end,address+bytes);
#endif
 }return true;
}
std::atomic<uint64_t> g_span_walks{0},g_span_walk_ns{0};
bool uncached_span_valid(uint64_t address,uint64_t bytes,uint32_t permissions,SpanBounds* bounds=nullptr){
 static const bool timed=std::getenv("NX_SLOW_FRAME_LOG")!=nullptr;
 const uint64_t start=timed?plat::monotonic_ns():0;
 const int mode=span_host_check();
 const bool valid=walk_span(address,bytes,permissions,bounds,mode!=0);
 if(timed){g_span_walks.fetch_add(1,std::memory_order_relaxed);g_span_walk_ns.fetch_add(plat::monotonic_ns()-start,std::memory_order_relaxed);}
 if(mode==2){
  static std::atomic<uint64_t> checked{0},differ{0};
  const bool map=walk_span(address,bytes,permissions,nullptr,false);
  const auto n=++checked;const bool wrong=map!=valid;if(wrong)differ++;
  if(n%20000==0||(wrong&&differ.load()<=20))log("span-check: %llu compared, %llu differ (last %llx +%llx perm %u: map %d, host %d)",(unsigned long long)n,
   (unsigned long long)differ.load(),(unsigned long long)address,(unsigned long long)bytes,permissions,int(map),int(valid));
 }
 return valid;
}
bool span_valid(uint64_t address,uint64_t bytes,uint32_t permissions){
 static const bool cache_enabled=[] {const auto* e=std::getenv("NX_SPAN_CACHE");return !e||e[0]!='0';}();
 if(!cache_enabled)return uncached_span_valid(address,bytes,permissions);
 if(!address||address>=(1ull<<39)||bytes>(1ull<<39)-address)return false;
 struct Entry{uint64_t epoch=0,address=0,bytes=0;uint32_t permissions=0;};
 static thread_local Entry entries[64];
 static const bool range_cache=[] {const auto* e=std::getenv("NX_SPAN_RANGE_CACHE");return !e||e[0]!='0';}();
 static thread_local Entry regions[16];
 static thread_local uint32_t next_region=0;
 auto& entry=entries[((address>>4)^(address>>14))&63];
 const auto epoch=memory_epoch::stable();
 if(range_cache&&epoch){
  for(const auto& region:regions)
   if(region.epoch==epoch&&address>=region.address&&address-region.address<=region.bytes&&
      bytes<=region.bytes-(address-region.address)&&(region.permissions&permissions)==permissions&&memory_epoch::stable()==epoch)return true;
 }
 if(epoch&&entry.epoch==epoch&&entry.address==address&&bytes<=entry.bytes&&
    (entry.permissions&permissions)==permissions&&memory_epoch::stable()==epoch)return true;
 SpanBounds bounds;
 const bool valid=uncached_span_valid(address,bytes,permissions,range_cache?&bounds:nullptr);
 // Store successful answers only. Any map or host backing mutation
 // invalidates all thread caches; failed checks and in-flight mutations do not cache.
 if(valid&&epoch&&memory_epoch::stable()==epoch){
  entry={epoch,address,bytes,permissions};
  // VM permissions and Win32 protection are uniform throughout this exact
  // intersection. Never extend an answer beyond either reported region.
  if(range_cache&&bounds.end>bounds.begin)regions[next_region++&15]={epoch,bounds.begin,bounds.end-bounds.begin,permissions};
 }
 return valid;
}
}
bool native_guest_span(uint64_t address,uint64_t bytes,uint32_t permissions){return span_valid(address,bytes,permissions);}
void span_walk_totals(uint64_t& walks,uint64_t& ns){walks=g_span_walks.load(std::memory_order_relaxed);ns=g_span_walk_ns.load(std::memory_order_relaxed);}
bool native_device_alive(uint64_t key){auto* d=get<Device>(key);return d&&d->ready.load(std::memory_order_acquire);}
// Caller holds objects_lock: avoid recursively acquiring its shared_mutex.
bool native_device_alive_locked(uint64_t key){const auto found=objects().find(key);auto* device=found==objects().end()?nullptr:dynamic_cast<Device*>(found->second.get());return device&&device->ready.load(std::memory_order_acquire);}
bool initialize_native_device(uint64_t key,uint32_t flags){
 if(flags||!span_valid(key,7008,3))return false;
 auto owned=std::make_unique<Device>();auto* identity=owned.get();
 {std::lock_guard guard(objects_lock());if(objects().contains(key))return false;for(const auto& [k,v]:objects())if(dynamic_cast<Device*>(v.get()))return false;objects().emplace(key,std::move(owned));}
 if(!initialize_backend()||!vk_device())fatal("native Vulkan device admission failed; process must stop");
 {std::lock_guard guard(objects_lock());const auto it=objects().find(key);if(it==objects().end()||it->second.get()!=identity)fatal("native device publication identity changed");identity->backend=vk_device();identity->ready.store(true,std::memory_order_release);current_device.store(key,std::memory_order_release);}
 log("nvn: native device initialized guest=%llx flags=%u",(unsigned long long)key,flags);return true;
}
void finalize_native_device(uint64_t key){
 if(!native_device_alive(key))fatal("native device finalize requires live identity");worker_finish();
 {std::lock_guard guard(gpu_lock());if(!vk::p_vkDeviceWaitIdle||vk::p_vkDeviceWaitIdle(vk_device())!=VK_SUCCESS)fatal("native device drain failed");native_counter_release();}
 auto* device=get<Device>(key);if(!device)fatal("native device identity lost while draining");device->ready.store(false,std::memory_order_release);current_device.store(0,std::memory_order_release);destroy(key);log("nvn: native device finalized");
}
void set_native_origin(uint64_t key,uint32_t mode){auto* device=get<Device>(key);if(!device||!device->ready.load()||mode!=1)throw std::invalid_argument("native raster supports a live device and upper-left origin only");device->origin.store(mode,std::memory_order_release);log("nvn: native window origin mode=%u",mode);}
// Pipelines read the mode when they are made: a mode set after some were made is logged (they would keep the old one).
std::atomic<uint32_t> g_depth_mode{0};std::atomic<bool> g_depth_mode_read{false};
uint32_t native_depth_mode(){g_depth_mode_read.store(true,std::memory_order_relaxed);return g_depth_mode.load(std::memory_order_acquire);}
bool native_clip_z_minus_one_to_one(){static const bool ignore=[]{const char* e=std::getenv("NX_IGNORE_DEPTH_MODE");return e&&e[0]=='1';}();return ignore||native_depth_mode()==0;}
void set_native_depth_mode(uint64_t key,uint32_t mode){auto* device=get<Device>(key);if(!device||!device->ready.load()||mode>1)throw std::invalid_argument("native depth mode needs a live device and NEAR_IS_MINUS_W or NEAR_IS_ZERO");
 const auto old=g_depth_mode.exchange(mode,std::memory_order_acq_rel);device->depth_mode.store(mode,std::memory_order_release);
 log("nvn: native depth mode=%u%s",mode,old!=mode&&g_depth_mode_read.load()?" (changed after pipelines were made: they keep the old mode)":"");}
uint32_t native_window_origin(){auto* device=get<Device>(current_device.load(std::memory_order_acquire));return device&&device->ready.load()?device->origin.load(std::memory_order_acquire):0;}
namespace {
void DeviceSetOrigin(CPU& c){set_native_origin(c.x[0],uint32_t(c.x[1]));}
void DeviceSetDepthMode(CPU& c){set_native_depth_mode(c.x[0],uint32_t(c.x[1]));}
void DeviceGetDepthMode(CPU& c){if(!native_device_alive(c.x[0]))fatal("native depth mode getter requires live device");c.x[0]=get<Device>(c.x[0])->depth_mode.load(std::memory_order_acquire);}
void DeviceGetOrigin(CPU& c){if(!native_device_alive(c.x[0]))fatal("native origin getter requires live device");c.x[0]=native_window_origin();}
void DeviceInitialize(CPU& c){const auto key=c.x[0],builder=c.x[1];if(!span_valid(builder,16,1)){c.x[0]=0;return;}const auto getter=real_proc(c,"nvnDeviceGetInteger");if(!getter)fatal("SDK integer getter is missing");const auto tmp=scratch(c,8);
 guest_call(c,getter,{0,0,tmp});guest_call(c,getter,{0,1,tmp+4});const auto major=ld<uint32_t>(tmp),minor=ld<uint32_t>(tmp+4);
 if(major!=53||minor!=105)fatal("unsupported MK8D native builder ABI %u.%u",major,minor);
 // SDK53.105's own SetDefaults zeroes16bytes and SetFlags stores u32 at +0.
 const auto flags=ld<uint32_t>(builder);log("nvn: admitted SDK builder ABI %u.%u",major,minor);log("nvn: native device request guest=%llx builder=%llx flags=%u",(unsigned long long)key,(unsigned long long)builder,flags);c.x[0]=initialize_native_device(key,flags)?1:0;}
void DeviceFinalize(CPU& c){finalize_native_device(c.x[0]);}
void DeviceGetInteger(CPU& c){
 const auto pname=uint32_t(c.x[1]);if(c.x[0]&&!native_device_alive(c.x[0]))fatal("native device property requires live device");
 if(!span_valid(c.x[2],4,2))fatal("native device property output is not writable");
 // Report implemented native features, not the console driver's feature mask.
 uint32_t value=0;bool native=true;
 switch(pname){
 case 40:case 50:case 59:case 66:case 67:case 68:case 69:case 71:case 72:case 73:case 74:case 75:case 76:case 87:case 97:value=0;break;
 case 41:{if(!native_device_alive(c.x[0]))fatal("native format query requires live device");VkFormatProperties format{};vk::p_vkGetPhysicalDeviceFormatProperties(vk_physical(),VK_FORMAT_S8_UINT,&format);const auto need=VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;value=(format.optimalTilingFeatures&need)==need;break;}
 case 42:value=1;break; // Native ASTC decoder supplies Vulkan RGBA8 uploads.
 case 23:case 24:case 55:value=1;break; // Compatibility reservation unit; SPIR-V/driver owns actual shader spill storage.
 case 56:value=256;break; // Native linear-layout alignment.
 case 58:value=65536;break; // Native virtual-pool address allocation granularity.
 case 45:case 61:case 62:case 63:case 64:case 65:{if(!native_device_alive(c.x[0]))fatal("native limit query requires live device");VkPhysicalDeviceProperties properties{};vk::p_vkGetPhysicalDeviceProperties(vk_physical(),&properties);const auto& limits=properties.limits;
  switch(pname){case 45:value=limits.maxImageArrayLayers;break;case 61:case 65:value=limits.maxImageDimension2D;break;case 62:value=limits.maxTexelBufferElements;break;case 63:value=limits.maxImageDimension3D;break;case 64:value=limits.maxImageDimensionCube;break;}break;}
 case 43:fatal("native L2 cache size is not exposed by this backend");
 default:native=false;break;
 }
 if(native){if(!native_device_alive(c.x[0]))fatal("native device capability requires live device");st<uint32_t>(c.x[2],value);if(trace_calls())log("nvn: native property %u value=%u",pname,value);return;}
 if(pname>97)fatal("unsupported SDK device property %u",pname);
 driver(c,"nvnDeviceGetInteger",{0,pname,c.x[2]});if(trace_calls())log("nvn: SDK property %u delivered",pname);
}
}
}
NX_HLE("nvnDeviceInitialize",nx::nvn::DeviceInitialize);
NX_HLE("nvnDeviceFinalize",nx::nvn::DeviceFinalize);
NX_HLE("nvnDeviceSetDepthMode",nx::nvn::DeviceSetDepthMode);
NX_HLE("nvnDeviceGetDepthMode",nx::nvn::DeviceGetDepthMode);
NX_HLE("nvnDeviceGetInteger",nx::nvn::DeviceGetInteger);

NX_HLE("nvnDeviceSetWindowOriginMode",nx::nvn::DeviceSetOrigin);
NX_HLE("nvnDeviceGetWindowOriginMode",nx::nvn::DeviceGetOrigin);
