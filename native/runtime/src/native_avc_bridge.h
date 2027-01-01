// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if defined(_WIN32) || defined(NX_AVC_FFMPEG)
#ifdef _WIN32
#include "native_mf_avc.h"
#else
#include "native_ffmpeg_avc.h"
#endif
#include "native_avc_sps.h"
#include <map>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
namespace nx::native_avc {
#ifdef _WIN32
inline void com_thread(){struct Apartment{HRESULT status=CoInitializeEx(nullptr,COINIT_MULTITHREADED);Apartment(){native_video::require(status,"Native AVC COM apartment");}~Apartment(){if(SUCCEEDED(status))CoUninitialize();}};static thread_local Apartment apartment;}
#else
inline void com_thread(){}
#endif
struct Picture {native_video::Frame frame;uint32_t id=0,idr=0;};
struct State {
 std::mutex mutex;uint64_t identity=0,pixels=0,pixel_capacity=0;bool failed=false,drained=false;uint32_t no_reorder=0;uint64_t next_token=0;
 std::optional<native_video::AvcInfo> info;std::unique_ptr<native_video::AvcDecoder> decoder;
 std::vector<uint8_t> prefix;std::deque<Picture> ready;std::map<int64_t,std::pair<uint32_t,uint32_t>> timestamps;
 ~State(){decoder.reset();if(pixels){vm_set(pixels,pixel_capacity,kMemFree,0);decommit(pixels,pixel_capacity);}if(identity){vm_set(identity,4096,kMemFree,0);decommit(identity,4096);}}
 void collect(std::vector<native_video::Frame> frames){for(auto& frame:frames){if(ready.size()>=16)throw std::runtime_error("Native AVC output queue bound");auto it=timestamps.lower_bound(frame.timestamp);if(it==timestamps.end()||it->first!=frame.timestamp){if(it!=timestamps.begin()){auto prior=std::prev(it);if(frame.timestamp>=prior->first&&frame.timestamp-prior->first<=1)it=prior;}if(it==timestamps.end()||std::llabs(it->first-frame.timestamp)>1)throw std::runtime_error("Native AVC output timestamp has no input owner");}ready.push_back({std::move(frame),it->second.first,it->second.second});timestamps.erase(it);}}
};
struct Backend {
 std::mutex mutex;std::map<uint64_t,std::shared_ptr<State>> instances;
#ifdef _WIN32
 Backend(){native_video::require(MFStartup(MF_VERSION),"Native AVC MFStartup");}
 ~Backend(){const HRESULT hr=CoInitializeEx(nullptr,COINIT_MULTITHREADED);instances.clear();MFShutdown();if(SUCCEEDED(hr))CoUninitialize();}
#endif
};
inline Backend& backend(){static Backend value;return value;}
inline std::shared_ptr<State> find(uint64_t identity){auto& host=backend();std::lock_guard lock(host.mutex);auto it=host.instances.find(identity);if(it==host.instances.end())throw std::invalid_argument("Unowned native AVC instance");return it->second;}
inline void result(CPU& c,int32_t status){c.x[0]=uint32_t(status);}
inline void init(CPU& c){
 try{if(!nvn::native_guest_span(c.x[0],8,3)||c.x[1]>1)throw std::invalid_argument("Native AVC initialization arguments");const auto output=c.x[0];com_thread();auto& host=backend();auto state=std::make_shared<State>();state->no_reorder=uint32_t(c.x[1]);state->identity=kernel_alloc(4096,4096);vm_set(state->identity,4096,kMemHeap,3);{std::lock_guard lock(host.mutex);host.instances.emplace(state->identity,state);}st<uint64_t>(output,state->identity);log("movie: native MF AVC instance initialized");result(c,0);}catch(const std::exception& e){log("movie: native AVC init failed: %s",e.what());result(c,-5);}
}
inline void release(CPU& c){
 try{com_thread();auto& host=backend();std::shared_ptr<State> state;{std::lock_guard lock(host.mutex);auto it=host.instances.find(c.x[0]);if(it==host.instances.end())throw std::invalid_argument("Unowned native AVC release");state=std::move(it->second);host.instances.erase(it);}std::lock_guard lock(state->mutex);state->failed=true;state->decoder.reset();log("movie: native MF AVC instance released");}catch(const std::exception& e){fatal("native AVC release: %s",e.what());}
}
inline void info(CPU& c){
 try{if(!nvn::native_guest_span(c.x[1],48,3))throw std::invalid_argument("Native AVC info storage");auto state=find(c.x[0]);std::lock_guard lock(state->mutex);if(state->failed){result(c,-2);return;}if(!state->info){result(c,-6);return;}const auto& i=*state->info;const uint32_t values[]={i.profile,i.width,i.height,i.range,i.matrix,i.par_width,i.par_height,i.crop,i.left,i.crop_width,i.top,i.crop_height};for(unsigned n=0;n<12;++n)st<uint32_t>(c.x[1]+4*n,values[n]);result(c,0);}catch(const std::exception& e){log("movie: native AVC info failed: %s",e.what());result(c,-1);}
}
inline void decode(CPU& c){
 std::shared_ptr<State> state;
 try{
  if(!nvn::native_guest_span(c.x[1],24,1)||!nvn::native_guest_span(c.x[2],8,3))throw std::invalid_argument("Native AVC decode argument storage");const auto input=ld<uint64_t>(c.x[1]);const auto length=ld<uint32_t>(c.x[1]+8),id=ld<uint32_t>(c.x[1]+12);if(!length||length>16*1024*1024||!nvn::native_guest_span(input,length,1))throw std::invalid_argument("Native AVC compressed input extent");com_thread();state=find(c.x[0]);std::lock_guard lock(state->mutex);if(state->failed||state->drained){result(c,-2);return;}
  const std::span<const uint8_t> bytes(reinterpret_cast<const uint8_t*>(input),length);const auto nals=native_video::avc_nals(bytes);bool picture=false,idr=false;
  for(auto nal:nals){if(nal.empty())continue;const auto kind=nal[0]&31;if(kind==7){const auto parsed=native_video::avc_info(nal);if(!state->info){state->decoder=std::make_unique<native_video::AvcDecoder>(parsed.width,parsed.height);state->info=parsed;st<uint64_t>(c.x[2],input);log("movie: native MF AVC headers profile=%u width=%u height=%u",parsed.profile,parsed.width,parsed.height);result(c,4);return;}if(parsed.width!=state->info->width||parsed.height!=state->info->height||parsed.profile!=state->info->profile)throw std::invalid_argument("Native AVC in-instance format change not admitted");}if(kind>=1&&kind<=5){picture=true;idr|=kind==5;}}
  if(!state->decoder)throw std::invalid_argument("Native AVC picture before SPS");
  if(!picture){if(state->prefix.size()+bytes.size()>1024*1024)throw std::invalid_argument("Native AVC parameter prefix bound");state->prefix.insert(state->prefix.end(),bytes.begin(),bytes.end());st<uint64_t>(c.x[2],input+length);result(c,1);return;}
  std::vector<uint8_t> packet;if(!state->prefix.empty()){packet=std::move(state->prefix);packet.insert(packet.end(),bytes.begin(),bytes.end());}else packet.assign(bytes.begin(),bytes.end());
  if(state->next_token>uint64_t(INT64_MAX/10000000))throw std::invalid_argument("Native AVC timestamp extent");const int64_t timestamp=int64_t(state->next_token++)*10000000;if(state->timestamps.size()>=32)throw std::invalid_argument("Native AVC pending timestamp capacity");if(!state->timestamps.emplace(timestamp,std::pair{id,uint32_t(idr)}).second)throw std::invalid_argument("Native AVC duplicate timestamp owner");auto decoded=state->decoder->push(packet,timestamp);if(state->next_token<=12)log("movie: native AVC input picture=%u token=%llu bytes=%llu outputs=%llu pending=%llu",id,(unsigned long long)(state->next_token-1),(unsigned long long)packet.size(),(unsigned long long)decoded.size(),(unsigned long long)state->timestamps.size());state->collect(std::move(decoded));st<uint64_t>(c.x[2],input+length);result(c,1);
 }catch(const std::exception& e){if(state){std::lock_guard lock(state->mutex);state->failed=true;}log("movie: native AVC decode failed: %s",e.what());result(c,-2);}
}
inline void next(CPU& c){
 std::shared_ptr<State> state;
 try{
  if(!nvn::native_guest_span(c.x[1],24,3)||c.x[2]>1)throw std::invalid_argument("Native AVC output argument storage");com_thread();state=find(c.x[0]);std::lock_guard lock(state->mutex);if(state->failed){result(c,-2);return;}
  if(c.x[2]&&!state->drained&&state->decoder){state->collect(state->decoder->drain());state->drained=true;}if(state->ready.empty()){result(c,0);return;}
  auto picture=std::move(state->ready.front());state->ready.pop_front();const auto& frame=picture.frame;const uint64_t size=uint64_t(frame.width)*frame.height*3/2;if(frame.nv12.size()!=size)throw std::invalid_argument("Native AVC decoded extent");
  if(!state->pixels){state->pixel_capacity=(size+4095)&~uint64_t(4095);state->pixels=kernel_alloc(state->pixel_capacity,4096);vm_set(state->pixels,state->pixel_capacity,kMemHeap,3);}if(size>state->pixel_capacity)throw std::invalid_argument("Native AVC output storage extent");
  auto* pixels=reinterpret_cast<uint8_t*>(state->pixels);const size_t luma=size_t(frame.width)*frame.height;std::memcpy(pixels,frame.nv12.data(),luma);for(size_t n=0;n<luma/4;++n){pixels[luma+n]=frame.nv12[luma+2*n];pixels[luma+luma/4+n]=frame.nv12[luma+2*n+1];}
  st<uint64_t>(c.x[1],state->pixels);st<uint32_t>(c.x[1]+8,picture.id);st<uint32_t>(c.x[1]+12,picture.idr);st<uint32_t>(c.x[1]+16,0);static std::atomic<uint64_t> count{0};const auto n=++count;if(n<=12||n%300==0)log("movie: native MF decoded picture=%u bytes=%llu count=%llu",picture.id,(unsigned long long)size,(unsigned long long)n);result(c,2);
 }catch(const std::exception& e){if(state){std::lock_guard lock(state->mutex);state->failed=true;}log("movie: native AVC output failed: %s",e.what());result(c,-2);}
}
}
NX_HLE("H264SwDecInit",nx::native_avc::init);
NX_HLE("H264SwDecRelease",nx::native_avc::release);
NX_HLE("H264SwDecGetInfo",nx::native_avc::info);
NX_HLE("H264SwDecDecode",nx::native_avc::decode);
NX_HLE("H264SwDecNextPicture",nx::native_avc::next);
#endif
