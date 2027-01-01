// nn::vi (display/layers) and nv:: (graphics driver setup) at the API level. The layer is the platform's window
// (Win32 window / Android surface); its handle is the "native window" the game hands to vkCreateViSurfaceNN, which
// the Vulkan bridge turns into the platform's surface.
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <memory>
#include <vector>
#include <array>
#include <algorithm>
#include <mutex>
#include <thread>

#include <nx/runtime.h>

#include "kernel.h"
#include "platform.h"
#include "vi_state.h"
#include "compiled_callback.h"
#include "nvn/native_guest_span.h"
#include <atomic>
#include "native_avc_bridge.h"
#include "native_yuv_layout.h"

namespace nx {

// NX_DISPLAY_HZ=<hz> (30..360; study fps-unlock-1710): the host vsync event and the present unit run at <hz> instead of
// 60. Experimental: Wonder's logic steps one 1/60 s unit per present interval, so above 60 the game runs fast.
uint64_t display_period_ns() {
    static const uint64_t p = [] {
        const char* e = std::getenv("NX_DISPLAY_HZ");
        int hz = e ? std::atoi(e) : 0;
        if (hz < 30 || hz > 360) return uint64_t(16'666'667);
        log("vi: display at %d Hz (NX_DISPLAY_HZ)", hz);
        return uint64_t(1'000'000'000ull / uint64_t(hz));
    }();
    return p;
}

namespace {

// Native VI objects have real mapped storage and owned-window identities.

void initialize_vi(CPU& c){native_vi::initialize();c.x[0]=0;}

void OpenDefaultDisplay(CPU& c) {
    st<uint64_t>(c.x[0],native_vi::open_display());
    c.x[0] = 0;
}

void CreateLayer(CPU& c) {
    const auto layer=native_vi::create_layer(c.x[1]);st<uint64_t>(c.x[0],layer);c.x[0]=0;
    log("vi: owned layer created");
}
void GetNativeWindow(CPU& c){st<uint64_t>(c.x[0],uint64_t(native_vi::native_window(c.x[1])));c.x[0]=0;}
void SetLayerScalingMode(CPU& c){native_vi::set_scaling(c.x[0],uint32_t(c.x[1]));log("vi: ScaleToWindow applied");c.x[0]=0;}

void nv_set_allocator(CPU& c) {
    for(unsigned i=0;i<3;++i)if(!compiled_callback_target(c.x[i]))throw std::invalid_argument("native graphics allocator callback is not compiled");
    const char* current=hle_current_name();if(!current)throw std::invalid_argument("native graphics allocator entry name");const std::string name=current;
    const auto target=find_symbol(name.c_str());if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("native graphics allocator SDK setter is unavailable");
    // The inspected exported setter stores callbacks/userdata and installs its
    // compiled wrappers. It does not initialize a console GPU driver.
    call(c,target);log("nv: compiled graphics allocator callbacks registered via %s",name.c_str());
}

void nv_initialize_graphics(CPU& c) {
    if(!c.x[0]||!c.x[1]||!nvn::native_guest_span(c.x[0],c.x[1],3))throw std::invalid_argument("native graphics initialization work buffer");
    const auto target=find_symbol("_ZN2nv18InitializeGraphicsEPvm");
    if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("native graphics initializer SDK target unavailable");
    log("nv: entering compiled graphics initializer work-buffer bytes=%llu",(unsigned long long)c.x[1]);
    call(c,target);
    log("nv: compiled graphics initializer returned");
}

std::mutex native_movie_layout_mutex;std::vector<uint64_t> native_movie_nv12_decoders;

void native_movie_decoder_observe(CPU& c) {
    if(!nvn::native_guest_span(c.x[0],16,3))throw std::invalid_argument("native movie decoder object storage");
    const char* name=hle_current_name();if(!name)throw std::invalid_argument("native movie decoder entry");
    const auto target=find_symbol(name);if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled movie decoder constructor unavailable");
    const auto decoder=c.x[0];const bool native_nv12=uint32_t(c.x[1])==1&&uint32_t(c.x[2])==4&&uint32_t(c.x[3])==1;
    log("movie: compiled decoder constructor type=%u output-format=%u mode=%u",uint32_t(c.x[1]),uint32_t(c.x[2]),uint32_t(c.x[3]));
    call(c,target);
#if defined(_WIN32) || defined(NX_AVC_FFMPEG)
    {std::lock_guard lock(native_movie_layout_mutex);auto it=std::find(native_movie_nv12_decoders.begin(),native_movie_nv12_decoders.end(),decoder);if(native_nv12&&it==native_movie_nv12_decoders.end()){if(native_movie_nv12_decoders.size()>=64)throw std::runtime_error("native movie layout instance bound");native_movie_nv12_decoders.push_back(decoder);}else if(!native_nv12&&it!=native_movie_nv12_decoders.end())native_movie_nv12_decoders.erase(it);}
#endif
}

std::string native_movie_string(uint64_t address) {
    std::string value;
    for(size_t n=0;n<64;++n){if(!nvn::native_guest_span(address+n,1,1))throw std::invalid_argument("native codec name storage");const auto ch=ld<uint8_t>(address+n);if(!ch)return value;if(ch<32||ch>126)throw std::invalid_argument("native codec name encoding");value.push_back(char(ch));}
    throw std::invalid_argument("native codec name extent");
}

uint64_t native_movie_accessor(CPU& original,const char* name,uint64_t object){const auto target=find_symbol(name);if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled movie buffer accessor unavailable");CPU probe=original;probe.x[0]=object;call(probe,target);return probe.x[0];}
void native_movie_get_output_nv12(CPU& c){
 static thread_local unsigned output_depth=0;const bool outer=output_depth==0;struct Depth{unsigned& value;Depth(unsigned& v):value(v){++value;}~Depth(){--value;}}depth(output_depth);
 const auto decoder=c.x[0],buffer=c.x[2],returned_format=c.x[3];const char* entry=hle_current_name();if(!entry)throw std::invalid_argument("native movie output entry");const auto target=find_symbol(entry);if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled movie output unavailable");bool normalize=false;const bool has_returned_format=std::strcmp(entry,"_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE")==0;{std::lock_guard lock(native_movie_layout_mutex);normalize=outer&&std::find(native_movie_nv12_decoders.begin(),native_movie_nv12_decoders.end(),decoder)!=native_movie_nv12_decoders.end();}
 call(c,target);if(uint32_t(c.x[0])||!normalize)return;
 const auto data=native_movie_accessor(c,"_ZNK5movie6Buffer4DataEv",buffer),size=native_movie_accessor(c,"_ZNK5movie6Buffer4SizeEv",buffer),capacity=native_movie_accessor(c,"_ZNK5movie6Buffer8CapacityEv",buffer);
 const auto ctor=find_symbol("_ZN5movie9MediaDataC1Ev"),dtor=find_symbol("_ZN5movie9MediaDataD1Ev"),format=find_symbol("_ZN5movie7Decoder15GetOutputFormatEPNS_9MediaDataE"),find=find_symbol("_ZNK5movie9MediaData9FindInt32EPKcPi");for(auto fn:{ctor,dtor,format,find})if(!compiled_callback_target(fn)||fn>=kThunkBase)throw std::invalid_argument("compiled movie format query unavailable");
 static thread_local uint64_t scratch=kernel_alloc(256,16);vm_set(scratch,256,kMemHeap,3);CPU probe=c;probe.x[0]=scratch;call(probe,ctor);uint32_t width=0,height=0,color=0;
 try{
  probe=c;probe.x[0]=decoder;probe.x[1]=scratch;call(probe,format);if(uint32_t(probe.x[0]))throw std::invalid_argument("native movie output format query failed");
  auto integer=[&](const char* key){const auto length=std::strlen(key)+1;if(length>64)throw std::invalid_argument("movie format key extent");std::memcpy(reinterpret_cast<void*>(scratch+64),key,length);st<uint32_t>(scratch+144,0);probe=c;probe.x[0]=scratch;probe.x[1]=scratch+64;probe.x[2]=scratch+144;call(probe,find);if(!(probe.x[0]&1))throw std::invalid_argument("native movie output format key missing");return ld<uint32_t>(scratch+144);};
  width=integer("width");height=integer("height");color=integer("color-format");
 }catch(...){probe=c;probe.x[0]=scratch;call(probe,dtor);throw;}
 probe=c;probe.x[0]=scratch;call(probe,dtor);
 static std::atomic<unsigned> format_logs{0};if(++format_logs<=4)log("movie: native requested NV12 source-color=%u dimensions=%ux%u bytes=%llu capacity=%llu",color,width,height,(unsigned long long)size,(unsigned long long)capacity);
 if(color==21)return; // The real decoder already supplies NV12.
 if(color!=19)throw std::invalid_argument("native movie source color format is not admitted");const auto required=native_yuv420_bytes(width,height);if(size!=required||capacity<required||!nvn::native_guest_span(data,required,3))throw std::invalid_argument("native movie planar output storage");
 // The original SDK has copied into the caller's movie::Buffer. Fulfil the
 // requested NV12 format without changing codec metadata or borrowed codec data.
 native_i420_to_nv12({reinterpret_cast<uint8_t*>(data),size_t(required)},width,height);
 if(has_returned_format&&returned_format){const auto setter=find_symbol("_ZN5movie9MediaData8SetInt32EPKci");if(!compiled_callback_target(setter)||setter>=kThunkBase)throw std::invalid_argument("compiled movie format setter unavailable");std::memcpy(reinterpret_cast<void*>(scratch+64),"color-format",13);probe=c;probe.x[0]=returned_format;probe.x[1]=scratch+64;probe.x[2]=21;call(probe,setter);}
 static std::atomic<uint64_t> count{0};if(++count<=12)log("movie: normalized real planar output to requested NV12 %ux%u bytes=%llu",width,height,(unsigned long long)required);
}
void native_movie_decoder_destroy_observe(CPU& c){const auto decoder=c.x[0];const char* name=hle_current_name();if(!name)throw std::invalid_argument("movie destructor entry");const auto target=find_symbol(name);if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled movie destructor unavailable");{std::lock_guard lock(native_movie_layout_mutex);auto it=std::find(native_movie_nv12_decoders.begin(),native_movie_nv12_decoders.end(),decoder);if(it!=native_movie_nv12_decoders.end())native_movie_nv12_decoders.erase(it);}call(c,target);}

void native_codec_create_by_type(CPU& c) {
    const auto mime=native_movie_string(c.x[1]);const auto encoder=uint32_t(c.x[2]);
    if(encoder>1||!nvn::native_guest_span(c.x[8],8,3)||(c.x[3]&&!nvn::native_guest_span(c.x[3],4,3)))throw std::invalid_argument("native codec factory return storage");
    const auto output=c.x[8],requested_status=c.x[3];
    const auto target=find_symbol("_ZN7android10MediaCodec12CreateByTypeERKNS_2spINS_7ALooperEEEPKcbPi");
    if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled native MIME codec factory unavailable");
    uint64_t status=requested_status;if(!status){static thread_local uint64_t scratch=kernel_alloc(4,16);vm_set(scratch,4,kMemHeap,3);st<uint32_t>(scratch,0x7fffffff);status=scratch;c.x[3]=status;}
    log("movie: original MIME codec factory MIME=%s encoder=%u",mime.c_str(),encoder);call(c,target);
    log("movie: codec factory returned object=%u status=%d status-hex=%08x caller-status=%u",unsigned(ld<uint64_t>(output)!=0),int32_t(ld<uint32_t>(status)),ld<uint32_t>(status),unsigned(requested_status!=0));
}

void native_find_matching_codecs(CPU& c) {
    const auto mime=native_movie_string(c.x[0]);const uint32_t flags=uint32_t(c.x[3]);
    const auto output=c.x[4];
    const bool software_avc=mime=="video/avc"&&!uint32_t(c.x[1])&&!c.x[2]&&!(flags&16u);
    const auto target=find_symbol("_ZN7android8OMXCodec18findMatchingCodecsEPKcbS2_jPNS_6VectorINS_7String8EEE");
    if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled codec matching unavailable");
    call(c,target);
    if(!software_avc)return;
    const auto factory=find_symbol("_Z30SoftAVC_createSoftOMXComponentPKcPK16OMX_CALLBACKTYPEPvPP17OMX_COMPONENTTYPE");
    const auto construct=find_symbol("_ZN7android7String8C1EPKc");
    const auto destroy=find_symbol("_ZN7android7String8D1Ev");
    const auto insert=find_symbol("_ZN7android10VectorImpl8insertAtEPKvmm");
    for(const auto entry:{factory,construct,destroy,insert})if(!compiled_callback_target(entry)||entry>=kThunkBase)throw std::invalid_argument("compiled software AVC candidate APIs unavailable");
    if(!nvn::native_guest_span(output,40,3))throw std::invalid_argument("native codec candidate vector storage");
    // This SDK's OMXMaster already registers the bundled Google AVC plugin, but
    // its separate MIME candidate table selects only NVIDIA AVC. Use the real
    // SDK String8 constructor/copy/destructor to prepend that existing decoder.
    // Explicit component requests and hardware-only filtering remain original.
    static thread_local uint64_t scratch=kernel_alloc(64,16);vm_set(scratch,64,kMemHeap,3);
    constexpr char component[]="OMX.google.h264.decoder";
    std::memcpy(reinterpret_cast<void*>(scratch+16),component,sizeof(component));
    CPU probe=c;probe.x[0]=scratch;probe.x[1]=scratch+16;call(probe,construct);
    {
        probe=c;probe.x[0]=output;probe.x[1]=scratch;probe.x[2]=0;probe.x[3]=1;call(probe,insert);
        const auto result=int64_t(probe.x[0]);
        probe=c;probe.x[0]=scratch;call(probe,destroy);
        if(result<0)throw std::runtime_error("native software AVC candidate insertion failed");
    }
    log("movie: original SDK candidate vector prepended bundled component=%s flags=%08x",component,flags);
}

void native_codec_create_by_name_observe(CPU& c) {
    const auto name=native_movie_string(c.x[1]);const auto target=find_symbol("_ZN7android10MediaCodec21CreateByComponentNameERKNS_2spINS_7ALooperEEEPKcPi");
    if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled named codec factory unavailable");
    log("movie: explicit compiled codec component=%s",name.c_str());call(c,target);
}

void native_soft_avc_factory_observe(CPU& c) {
    const auto target=find_symbol("_Z30SoftAVC_createSoftOMXComponentPKcPK16OMX_CALLBACKTYPEPvPP17OMX_COMPONENTTYPE");
    if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled SoftAVC factory unavailable");
    log("movie: entering statically compiled SoftAVC factory");call(c,target);log("movie: SoftAVC factory returned object=%u",unsigned(c.x[0]!=0));
}

void native_omx_master_observe(CPU& c) {
    const auto master=c.x[0];const char* current=hle_current_name();if(!current)throw std::invalid_argument("native OMX constructor entry");
    const auto target=find_symbol(current),enumerate=find_symbol("_ZN7android9OMXMaster19enumerateComponentsEPcmj");
    if(!compiled_callback_target(target)||!compiled_callback_target(enumerate))throw std::invalid_argument("compiled OMX registry unavailable");
    call(c,target);log("movie: original OMX master constructed");
    static thread_local uint64_t text=kernel_alloc(128,16);vm_set(text,128,kMemHeap,3);CPU probe=c;
    for(uint32_t index=0;index<256;++index){std::memset(reinterpret_cast<void*>(text),0,128);probe.x[0]=master;probe.x[1]=text;probe.x[2]=128;probe.x[3]=index;call(probe,enumerate);if(uint32_t(probe.x[0])){log("movie: OMX registry enumeration ended index=%u status=%08x",index,uint32_t(probe.x[0]));break;}log("movie: OMX registry component[%u]=%s",index,native_movie_string(text).c_str());}
}

void native_codec_lookup_observe(CPU& c) {
    const auto name=native_movie_string(c.x[1]);const auto target=find_symbol("_ZNK7android14MediaCodecList15findCodecByNameEPKc");
    if(!compiled_callback_target(target))throw std::invalid_argument("compiled codec lookup unavailable");
    call(c,target);log("movie: codec-list lookup name=%s index=%lld",name.c_str(),(long long)int64_t(c.x[0]));
}

// Diagnostic wrappers preserve the original compiled call and its CPU result.
void native_codec_stage_observe(CPU& c) {
    const char* name=hle_current_name();if(!name)throw std::invalid_argument("native codec stage name");
    const std::string stage=name;const auto target=find_symbol(name);
    if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled codec stage unavailable");
    static std::mutex mutex;static std::vector<std::pair<std::string,unsigned>> counts;
    bool trace=false;
    if(std::getenv("NX_TRACE_CODEC")){std::lock_guard lock(mutex);auto it=std::find_if(counts.begin(),counts.end(),[&](const auto& x){return x.first==stage;});if(it==counts.end())it=counts.emplace(counts.end(),stage,0);trace=it->second++<12;}
    if(trace)log("movie: stage enter %s x1=%016llx x2=%016llx x3=%016llx caller=%s",stage.c_str(),(unsigned long long)c.x[1],(unsigned long long)c.x[2],(unsigned long long)c.x[3],describe(c.x[30]).c_str());
    if(trace&&stage=="_ZN7android10MediaCodec7onErrorEiiPKc"){
        std::string detail;if(c.x[3])for(size_t n=0;n<128&&nvn::native_guest_span(c.x[3]+n,1,1);++n){const auto ch=ld<uint8_t>(c.x[3]+n);if(!ch)break;detail+=ch>=32&&ch<127?char(ch):'?';}
        log("movie: asynchronous codec error status=%d hex=%08x action=%d detail=%s",int32_t(c.x[1]),uint32_t(c.x[1]),int32_t(c.x[2]),detail.c_str());
    }
    call(c,target);
    if(trace)log("movie: stage return %s result=%016llx",stage.c_str(),(unsigned long long)c.x[0]);
}

// Bounded diagnostics around the original SDK's movie-client event calls.
std::mutex movie_event_mutex;std::vector<uint64_t> movie_events;unsigned movie_event_traces=0;
void native_movie_register_events(CPU& c){
 const auto target=find_symbol("_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE");if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled movie event registration unavailable");
 if(std::getenv("NX_TRACE_CODEC")&&c.x[1]){if(!nvn::native_guest_span(c.x[1],24,1))throw std::invalid_argument("movie client event table storage");std::array<uint64_t,3> events{};for(unsigned n=0;n<3;++n)events[n]=ld<uint64_t>(c.x[1]+8*n);{std::lock_guard lock(movie_event_mutex);for(auto event:events)if(event&&std::find(movie_events.begin(),movie_events.end(),event)==movie_events.end())movie_events.push_back(event);}log("movie: registered client events input=%llx output=%llx other=%llx",(unsigned long long)events[0],(unsigned long long)events[1],(unsigned long long)events[2]);}
 call(c,target);
}
void native_movie_event_observe(CPU& c){
 const char* current=hle_current_name();if(!current)throw std::invalid_argument("SDK event observer entry");const std::string name=current;const auto target=find_symbol(current);if(!compiled_callback_target(target)||target>=kThunkBase)throw std::invalid_argument("compiled SDK event method unavailable");const auto event=c.x[0];bool trace=false;
 if(std::getenv("NX_TRACE_CODEC")){std::lock_guard lock(movie_event_mutex);trace=movie_event_traces<96&&std::find(movie_events.begin(),movie_events.end(),event)!=movie_events.end();if(trace)++movie_event_traces;}
 if(trace)log("movie: client event enter %s event=%llx caller=%s",name.c_str(),(unsigned long long)event,describe(c.x[30]).c_str());call(c,target);if(trace)log("movie: client event return %s event=%llx result=%llx",name.c_str(),(unsigned long long)event,(unsigned long long)c.x[0]);
}

// The display's vsync: a kernel event a host thread signals every 1/60 s. The game gets it as an nn::os
// SystemEvent (AttachSystemEvent with our read/write handles, auto clear: each wait consumes one vsync).
std::shared_ptr<EventState> g_vsync = std::make_shared<EventState>();

void vsync_thread() {
    plat::set_thread_name("vsync");
    uint64_t next = plat::monotonic_ns();
    for (;;) {
        next += display_period_ns();
        int64_t wait = int64_t(next - plat::monotonic_ns());
        if (wait > 0) plat::sleep_ns(wait);
        g_vsync->signaled = true;
        notify_all();
    }
}

void GetDisplayVsyncEvent(CPU& c) {  // (os::SystemEventType*, Display*)
    if(!native_vi::display_valid(c.x[1]))fatal("vsync requires owned live display");
    auto r = std::make_shared<KEvent>(), w = std::make_shared<KEvent>();
    r->state = w->state = g_vsync;
    uint32_t hr = handle_add(r), hw = handle_add(w);
    uint64_t attach = find_symbol("_ZN2nn2os17AttachSystemEventEPNS0_15SystemEventTypeEjbjbNS0_14EventClearModeE");
    uint64_t saved[8];
    for (int k = 0; k < 8; k++) saved[k] = c.x[k];
    c.x[1] = hr, c.x[2] = 1, c.x[3] = hw, c.x[4] = 1, c.x[5] = 1;  // x0: the SystemEventType; 1: AutoClear
    call(c, attach);
    for (int k = 0; k < 8; k++) c.x[k] = saved[k];
    static std::once_flag once;
    std::call_once(once, [] { std::thread(vsync_thread).detach(); });
    c.x[0] = 0;
}

}  // namespace

NX_HLE("_ZN2nn2vi10InitializeEv", initialize_vi);
NX_HLE("_ZN2nn2vi19SetLayerScalingModeEPNS0_5LayerENS0_11ScalingModeE",SetLayerScalingMode);
NX_HLE("_ZN2nn2vi18OpenDefaultDisplayEPPNS0_7DisplayE", OpenDefaultDisplay);
NX_HLE("_ZN2nn2vi11CreateLayerEPPNS0_5LayerEPNS0_7DisplayE", CreateLayer);
NX_HLE("_ZN2nn2vi15GetNativeWindowEPPvPNS0_5LayerE", GetNativeWindow);
NX_HLE("_ZN2nn2vi20GetDisplayVsyncEventEPNS_2os15SystemEventTypeEPNS0_7DisplayE", GetDisplayVsyncEvent);
NX_HLE("_ZN2nv20SetGraphicsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", nv_set_allocator);
NX_HLE("_ZN2nv28SetGraphicsDevtoolsAllocatorEPFPvmmS0_EPFvS0_S0_EPFS0_S0_mS0_ES0_", nv_set_allocator);
NX_HLE("_ZN2nv18InitializeGraphicsEPvm", nv_initialize_graphics);
NX_HLE("_ZN5movie7DecoderC1ENS_11DecoderTypeENS_19DecoderOutputFormatENS_11DecoderModeE",native_movie_decoder_observe);
NX_HLE("_ZN7android10MediaCodec12CreateByTypeERKNS_2spINS_7ALooperEEEPKcbPi",native_codec_create_by_type);
NX_HLE("_ZN7android10MediaCodec21CreateByComponentNameERKNS_2spINS_7ALooperEEEPKcPi",native_codec_create_by_name_observe);

}  // namespace nx

NX_HLE("_Z30SoftAVC_createSoftOMXComponentPKcPK16OMX_CALLBACKTYPEPvPP17OMX_COMPONENTTYPE",nx::native_soft_avc_factory_observe);

NX_HLE("_ZN7android9OMXMasterC1Ev",nx::native_omx_master_observe);
NX_HLE("_ZN7android9OMXMasterC2Ev",nx::native_omx_master_observe);
NX_HLE("_ZNK7android14MediaCodecList15findCodecByNameEPKc",nx::native_codec_lookup_observe);

NX_HLE("_ZN7android8OMXCodec18findMatchingCodecsEPKcbS2_jPNS_6VectorINS_7String8EEE",nx::native_find_matching_codecs);

NX_HLE("_ZN5movie7Decoder9ConfigureEPNS_9MediaDataE",nx::native_codec_stage_observe);
NX_HLE("_ZN5movie7Decoder5StartEv",nx::native_codec_stage_observe);
NX_HLE("_ZN5movie7Decoder12GetLastErrorEv",nx::native_codec_stage_observe);
NX_HLE("_ZN5movie7Decoder24AcquireOutputBufferIndexEPiPlPjS1_",nx::native_codec_stage_observe);
NX_HLE("_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferEPNS_9MediaDataE",nx::native_movie_get_output_nv12);
NX_HLE("_ZN5movie7Decoder15GetOutputBufferEiPNS_6BufferE",nx::native_movie_get_output_nv12);
NX_HLE("_ZN7android10MediaCodec9configureERKNS_2spINS_8AMessageEEERKNS1_INS_7SurfaceEEERKNS1_INS_7ICryptoEEEj",nx::native_codec_stage_observe);
NX_HLE("_ZN7android10MediaCodec5startEv",nx::native_codec_stage_observe);
NX_HLE("_ZN7android10MediaCodec19dequeueOutputBufferEPmS1_S1_PlPjl",nx::native_codec_stage_observe);
NX_HLE("_ZN7android10MediaCodec7onErrorEiiPKc",nx::native_codec_stage_observe);

NX_HLE("_ZN7android6ACodec11signalErrorE13OMX_ERRORTYPEi",nx::native_codec_stage_observe);
NX_HLE("_ZN7android6ACodec21allocateBuffersOnPortEj",nx::native_codec_stage_observe);
NX_HLE("_ZN7android6ACodec17LoadedToIdleState15allocateBuffersEv",nx::native_codec_stage_observe);
NX_HLE("_ZN7android6ACodec14configureCodecEPKcRKNS_2spINS_8AMessageEEE",nx::native_codec_stage_observe);
NX_HLE("_ZN7android28SoftVideoDecoderOMXComponent20internalGetParameterE13OMX_INDEXTYPEPv",nx::native_codec_stage_observe);
NX_HLE("_ZN7android28SoftVideoDecoderOMXComponent20internalSetParameterE13OMX_INDEXTYPEPv",nx::native_codec_stage_observe);
NX_HLE("_ZN7android7SoftAVC13onQueueFilledEj",nx::native_codec_stage_observe);

NX_HLE("_ZN5movie7Decoder20RegisterClientEventsEPNS_13DecoderEventsE",nx::native_movie_register_events);
NX_HLE("_ZN2nn2os9WaitEventEPNS0_9EventTypeE",nx::native_movie_event_observe);
NX_HLE("_ZN2nn2os11SignalEventEPNS0_9EventTypeE",nx::native_movie_event_observe);
NX_HLE("_ZN2nn2os10ClearEventEPNS0_9EventTypeE",nx::native_movie_event_observe);
NX_HLE("_ZN2nn2os12TryWaitEventEPNS0_9EventTypeE",nx::native_movie_event_observe);
NX_HLE("_ZN2nn2os14TimedWaitEventEPNS0_9EventTypeENS_8TimeSpanE",nx::native_movie_event_observe);

NX_HLE("_ZN5movie7DecoderD1Ev",nx::native_movie_decoder_destroy_observe);
NX_HLE("_ZN5movie7DecoderD2Ev",nx::native_movie_decoder_destroy_observe);
