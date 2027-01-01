#include "native_perf.h"
// NVN command buffers (docs/NVN.md, N3): recording. Each nvnCommandBuffer* call appends a Cmd to the buffer's list;
// nvnCommandBufferEndRecording turns the list into an NVNcommandHandle, which the game submits (possibly many times)
// or calls from other command buffers. Replaying into Vulkan is nvn_vk.cpp's job.
//
// Signatures from the game's call sites (nvn_trace.txt): SetRenderTargets(cmd, n, const NVNtexture* const* colors,
// const NVNtextureView* const* views, const NVNtexture* depth, const NVNtextureView* depthView);
// ClearColor(cmd, int index, const float* rgba, int channelMask); ClearDepthStencil(cmd, float depth [s0],
// NVNboolean depthMask, int stencil, int stencilMask); SetViewport / SetScissor(cmd, int x, int y, int w, int h);
// CallCommands(cmd, int count, const NVNcommandHandle*).
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <deque>
#include <map>

#include "nvn.h"
#include "native_device.h"
#include "native_guest_span.h"
#include "native_recorded_shape.h"
#include "compiled_callback.h"
#include "native_texture_clear.h"
#include "native_texture_clear_view.h"
#include "native_texture_format.h"
#include "native_sampled_profile.h"
#include <thread>
#include <stdexcept>
#include "nvn_shaders.h"

namespace nx::nvn {
uint64_t native_texture_identity_locked(uint64_t);

std::shared_ptr<CmdList> peek_list(uint64_t handle);

namespace {

struct CommandBuffer : Object {
    std::mutex lock;
    std::shared_ptr<CmdList> recording = std::make_shared<CmdList>();
    // The memory the game hands over (AddCommandMemory / AddControlMemory) and what recording "uses" of it. Engines
    // look at the used amounts right after EndRecording (a list that used nothing is dropped, never submitted) and
    // at the free ones (to add memory in time), so usage grows with the commands recorded, survives EndRecording
    // and BeginRecording like the real memory does, and is given back only when memory is added. It never reaches
    // the total.
    uint64_t scratch_pool=0,scratch_offset=0,scratch_size=0;
    uint64_t callback=0,callback_data=0;
    CPU* recording_cpu=nullptr;std::thread::id recording_thread{};bool callback_active=false;
    uint64_t command_size = 0, control_size = 0;
    uint64_t command_base = 0, control_base = 0;  // usage before this recording
    // The game gave no more control memory when asked. Nothing of ours lies in it and its use is an estimate, so recording
    // goes on and it counts as full until the next AddControlMemory. MK8D has a list with 256 bytes that reaches 64
    // commands in the menus after a few races.
    bool control_full = false;
    uint64_t command_memory = 0;                  // the memory added last: its GPU address (see AddCommandMemory)
    uint64_t command_pool = 0;                    // its NVNmemoryPool*
};

bool trace_calls() {
    static const bool enabled = [] {
        const auto* e = std::getenv("NX_TRACE_NVN_CALLS");
        return e && e[0] == '1';
    }();
    return enabled;
}

constexpr uint64_t kCommandBytes = 16, kControlBytes = 4;  // per recorded command

uint64_t used(uint64_t size,uint64_t base,size_t cmds,uint64_t per){
 if(cmds>UINT64_MAX/per||base>size||uint64_t(cmds)*per>size-base)throw std::runtime_error("native command arena exhausted");
 return base+uint64_t(cmds)*per;
}

uint64_t control_used(const CommandBuffer& cb,size_t cmds){
 if(cb.control_full&&(cb.control_base>cb.control_size||uint64_t(cmds)*kControlBytes>cb.control_size-cb.control_base))return cb.control_size;
 return used(cb.control_size,cb.control_base,cmds,kControlBytes);
}

void ensure_capacity(uint64_t guest,size_t extra,CPU* caller=nullptr){
 std::string tries;  // for the message: what was asked for and what the callback handed over
 for(unsigned attempt=0;attempt<3;++attempt){
  auto* cb=get<CommandBuffer>(guest);if(!cb)fatal("native command buffer is invalid");uint64_t callback=0,data=0,event=0,minimum=0;CPU* cpu=nullptr;
  {std::lock_guard guard(cb->lock);const auto n=cb->recording->cmds.size()+extra;if(n>UINT64_MAX/kCommandBytes)fatal("native command count overflow");
   const auto command_need=uint64_t(n)*kCommandBytes,control_need=cb->control_full?0:uint64_t(n)*kControlBytes;
   if(cb->command_base<=cb->command_size&&command_need<=cb->command_size-cb->command_base&&cb->control_base<=cb->control_size&&control_need<=cb->control_size-cb->control_base)return;
   event=(cb->command_base>cb->command_size||command_need>cb->command_size-cb->command_base)?0:1;minimum=event?control_need:command_need;
   if(event&&!cb->callback){cb->control_full=true;continue;}
   callback=cb->callback;data=cb->callback_data;cpu=caller?caller:cb->recording_cpu;
   if(!callback||!cpu||cb->callback_active||cb->recording_thread!=std::this_thread::get_id())fatal("native command memory cannot be replenished");cb->callback_active=true;
  }
  guest_call(*cpu,callback,{guest,event,minimum,data});
  {std::lock_guard guard(cb->lock);if(get<CommandBuffer>(guest)!=cb)fatal("command buffer changed during callback");cb->callback_active=false;
   if(event&&cb->control_base+minimum>cb->control_size)cb->control_full=true;
   char line[200];std::snprintf(line,sizeof line,"; %s %llu, then command %llu of %llu at %llx, control %llu of %llu, %zu recorded",event?"control":"command",
    (unsigned long long)minimum,(unsigned long long)cb->command_base,(unsigned long long)cb->command_size,(unsigned long long)cb->command_memory,
    (unsigned long long)cb->control_base,(unsigned long long)cb->control_size,cb->recording->cmds.size());tries+=line;}
 }
 fatal("native command memory callback did not supply required capacity: cb=%llx%s",(unsigned long long)guest,tries.c_str());
}

void SetShaderScratchMemory(CPU& c){
 auto* cb=get<CommandBuffer>(c.x[0]);if(!cb)throw std::invalid_argument("scratch binding requires a native command buffer");
 const auto pool_key=c.x[1],offset=c.x[2],bytes=c.x[3];
 if(pool_key||offset||bytes){auto* pool=get<MemoryPool>(pool_key);if(!pool||offset>pool->size||bytes>pool->size-offset||(offset&4095)||(bytes&4095))throw std::invalid_argument("native shader scratch binding extent/alignment");}
 std::lock_guard guard(cb->lock);cb->scratch_pool=pool_key;cb->scratch_offset=offset;cb->scratch_size=bytes;
 // NVN's opaque application reservation is retained; SPIR-V execution uses
 // the native Vulkan driver's private shader-spill allocation.
 if(trace_calls())log("nvn: native shader scratch reservation bound bytes=%llu",(unsigned long long)bytes);
}

void SetMemoryCallback(CPU& c){auto* cb=get<CommandBuffer>(c.x[0]);if(!cb||(c.x[1]&&!compiled_callback_target(c.x[1])))fatal("invalid compiled command memory callback");std::lock_guard guard(cb->lock);cb->callback=c.x[1];if(trace_calls())log("nvn: command memory callback registered");}
void SetMemoryCallbackData(CPU& c){auto* cb=get<CommandBuffer>(c.x[0]);if(!cb)fatal("invalid native command buffer");std::lock_guard guard(cb->lock);cb->callback_data=c.x[1];}
void GetMemoryCallback(CPU& c){auto* cb=get<CommandBuffer>(c.x[0]);if(!cb)fatal("invalid native command buffer");std::lock_guard guard(cb->lock);c.x[0]=cb->callback;}
void GetMemoryCallbackData(CPU& c){auto* cb=get<CommandBuffer>(c.x[0]);if(!cb)fatal("invalid native command buffer");std::lock_guard guard(cb->lock);c.x[0]=cb->callback_data;}

// A handle lives as long as its command memory: on the GPU a list is valid until the game records over the memory it
// used, so a newer list recorded over the same bytes (our usage estimate, command_base) drops the older ones. Engines
// record some lists once and call them for a long time: Wonder's file select called handles 0x77a/0x77b recorded ~100k
// lists earlier, and every character's draw lists are recorded when a course loads and first called only after the
// intro (a count limit dropped them before that and the characters were never drawn, docs/nvn/DEBUG.md #26).
// kKeepHandles is only a safety net: past it the oldest lists that were used but not since they were queued go.
struct HandleEntry {
    std::shared_ptr<CmdList> list;
    uint64_t queued = 0, used = 0;  // g_handle_clock values
    uint64_t start = 0, end = 0;    // command memory bytes: memory address + usage estimate
    uint64_t pool = 0;              // the NVNmemoryPool* of that memory
    uint64_t cb = 0;                // the NVNcommandBuffer* it was recorded in
    double t = 0;                   // seconds since the first list, when it was recorded
    uint64_t calls = 0;             // lookups (replays and submits)
};
uint64_t g_cross_pool_drops = 0;  // lists dropped by a list recorded in another pool (only with NX_CMD_REGION_OLD)

// Where command memory is, for the overlap rule above: the pool's GPU address plus the offset. It was the
// NVNmemoryPool* (the guest struct's address) plus the offset: pool structs sit a few hundred bytes apart while the
// offsets reach megabytes, so a list recorded in one pool "overlapped" lists of another and dropped them. Wonder records
// its draw lists when a course loads; a dropped one left its draws on the vertex buffers bound before them (exploded
// geometry at course 1-1's start for the session, DEBUG-2 #90). NX_CMD_REGION_OLD=1: the old key.
uint64_t command_memory_address(uint64_t pool, uint64_t offset) {
    static const bool old = std::getenv("NX_CMD_REGION_OLD") != nullptr;
    if (!old)
        if (auto* p = get<MemoryPool>(pool)) return p->gpu + offset;
    return pool + offset;
}
std::map<uint64_t, std::pair<uint64_t, uint64_t>> g_regions;  // start -> (end, handle)
std::mutex g_handles_lock;
std::unordered_map<uint64_t, HandleEntry> g_handles;  // found by handle only: nothing walks it in order
std::deque<std::pair<uint64_t, uint64_t>> g_handle_order;  // (handle, queued at), oldest first
constexpr size_t kKeepHandles = 1 << 18;
std::atomic<uint64_t> g_handle_clock{0};  // written under g_handles_lock, read by linked_list without it
std::atomic<uint64_t> g_next_handle{1};

// The safety net counted g_handle_order, which keeps an entry for every list recorded, also those already dropped by
// the overlap rule: past 2^18 lists ever recorded (2-3 minutes of play) it ran on every EndRecording and dropped any
// live list not called in the last 2^18 recordings. The world map's lists, recorded at its first visit and not called
// while Mario was in a course for 3 minutes, were gone on the way back: the map lavender with black wedges for good
// (DEBUG-2 #77, #91). Now it counts live lists (g_handles) and stale queue entries are compacted away.
// NX_HANDLES_OLD=1: the old count. NX_KEEP_HANDLES=<n>: the limit (to reproduce it quickly).
bool handles_old() {
    static const bool on = std::getenv("NX_HANDLES_OLD") != nullptr;
    return on;
}
size_t keep_handles() {
    static const size_t n = [] {
        const char* e = std::getenv("NX_KEEP_HANDLES");
        return e ? size_t(std::strtoull(e, nullptr, 0)) : kKeepHandles;
    }();
    return n;
}
double seconds_now() {
    static const auto t0 = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// NX_CMD_DROPS=1: what dropped each list (a ring by handle), told when a dropped handle is called (explain_handle).
struct Dropped {
    uint64_t handle = 0, by = 0;  // by: the list recorded over it; 0: the safety net
    uint64_t start = 0, end = 0, pool = 0, cb = 0, calls = 0;
    uint64_t by_start = 0, by_end = 0, by_pool = 0, by_cb = 0;
    float t = 0, t_drop = 0;
};
constexpr size_t kDropRing = 1 << 19;
std::vector<Dropped> g_dropped;
std::map<uint64_t, Dropped> g_aged_lists;  // the safety net's drops, by handle
uint64_t g_aged = 0, g_aged_called = 0, g_overlap_drops = 0, g_pool_drops = 0;
bool drops_on() {
    static const bool on = std::getenv("NX_CMD_DROPS") != nullptr;
    return on;
}
void note_drop(uint64_t h, const HandleEntry& e, uint64_t by, uint64_t by_start, uint64_t by_end, uint64_t by_pool,
               uint64_t by_cb) {
    if (by == ~0ull) g_pool_drops++;
    else if (by) g_overlap_drops++;
    else g_aged++, g_aged_called += e.calls != 0;
    Dropped d{h,     by,       e.start, e.end,   e.pool, e.cb, e.calls, by_start, by_end, by_pool,
              by_cb, float(e.t), float(seconds_now())};
    if (!by) {  // few: kept by handle (the ring below is overwritten by later handles' overlap drops)
        if (g_aged_lists.size() > 100000) g_aged_lists.clear();
        g_aged_lists[h] = d;
    }
    if (!drops_on()) return;
    if (g_dropped.empty()) g_dropped.resize(kDropRing);
    g_dropped[h % kDropRing] = d;
}

// A list used through call links (CmdList::links) is stamped on the list, not in its table entry: brought together
// before the entry's use is judged or told. The stamp is the clock's next value: later than every list queued before
// the use and not later than one queued after it, as a lookup's own tick was.
void take_link_use(HandleEntry& e) {
    e.used = std::max(e.used, e.list->link_used.load(std::memory_order_relaxed));
    e.calls += e.list->link_calls.exchange(0, std::memory_order_relaxed);
}
std::atomic<uint64_t> g_drops{0};  // written under g_handles_lock
// Before an entry leaves g_handles (under g_handles_lock).
void entry_leaves(HandleEntry& e) {
    take_link_use(e);
    e.list->dropped_at.store(g_drops.fetch_add(1, std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    e.list->dropped.store(true, std::memory_order_release);
}
bool call_links_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_CALL_LINKS");
        const char* table = std::getenv("NX_CALL_TABLE");  // 0: every call looks up
        return !(e && e[0] == '0') && !(table && table[0] == '0');
    }();
    return on;
}


void CommandBufferInitialize(CPU& c) {  // NVNboolean (NVNcommandBuffer*, NVNdevice*)
    if(!native_device_alive(c.x[1])||!native_guest_span(c.x[0],8,3)){c.x[0]=0;return;}
    make<CommandBuffer>(c.x[0]);
    c.x[0] = 1;
}

void CommandBufferFinalize(CPU& c) { destroy(c.x[0]); }

void CommandBufferBeginRecording(CPU& c) {
    if (auto* cb = get<CommandBuffer>(c.x[0])) {
        std::lock_guard lk(cb->lock);
        cb->recording = std::make_shared<CmdList>();
        cb->recording_cpu=&c;cb->recording_thread=std::this_thread::get_id();
    }
}

void AddCommandMemory(CPU& c) {  // (cmd, const NVNmemoryPool*, ptrdiff_t offset, size_t size)
    if (auto* cb = get<CommandBuffer>(c.x[0])) {
        std::lock_guard lk(cb->lock);
        if(!cb->recording->cmds.empty())fatal("native multi-arena recording is not integrated");
        const auto* pool=get<MemoryPool>(c.x[1]);
        const auto backed=pool&&c.x[2]<=pool->size?pool->size-c.x[2]:0;
        // The original wrapper advertises at least512 bytes even for a smaller
        // final suballocation. Our native recorder uses only the backed tail;
        // size/free queries and ensure_capacity expose/enforce that actual limit.
        const bool padded_minimum=pool&&backed&&c.x[3]==512&&c.x[3]>backed;
        if(!pool||c.x[2]>pool->size||(c.x[3]>backed&&!padded_minimum)){
            const auto owner=c.x[19];
            if(native_guest_span(owner,0x158,1))
                log("native arena caller x19=%llx pool=%llx offset=%llx aux=%llx available=%x control=%llx control-size=%x control-used=%x cb=%llx backing=%llx flags=%x",
                    (unsigned long long)owner,(unsigned long long)ld<uint64_t>(owner+8),(unsigned long long)ld<uint64_t>(owner+0x10),
                    (unsigned long long)ld<uint64_t>(owner+0x18),ld<uint32_t>(owner+0x20),(unsigned long long)ld<uint64_t>(owner+0x38),
                    ld<uint32_t>(owner+0x148),ld<uint32_t>(owner+0x14c),(unsigned long long)ld<uint64_t>(owner+0x150),
                    (unsigned long long)(pool?pool->memory:0),pool?pool->flags:0);
            uint64_t fp=c.x[29];
            for(unsigned depth=0;depth<10&&fp&&!(fp&7)&&native_guest_span(fp,16,1);++depth){
                const auto next=ld<uint64_t>(fp),lr=ld<uint64_t>(fp+8);
                log("native arena caller depth=%u fp=%llx lr=%s",depth,(unsigned long long)fp,describe(lr).c_str());
                if(next<=fp)break;fp=next;
            }
            fatal("native command arena exceeds memory pool: cb=%llx pool=%llx offset=%llx bytes=%llx live=%u pool-bytes=%llx pool-gpu=%llx base=%llx arena-bytes=%llx callback-active=%u lr=%s",
                (unsigned long long)c.x[0],(unsigned long long)c.x[1],(unsigned long long)c.x[2],(unsigned long long)c.x[3],
                unsigned(pool!=nullptr),(unsigned long long)(pool?pool->size:0),(unsigned long long)(pool?pool->gpu:0),
                (unsigned long long)cb->command_base,(unsigned long long)cb->command_size,unsigned(cb->callback_active),describe(c.x[30]).c_str());
        }
        cb->command_size = padded_minimum?backed:c.x[3];
        if(padded_minimum){static std::atomic<uint64_t> reported=0;if(reported.fetch_add(1,std::memory_order_relaxed)<16)
            log("native command arena: advertised minimum512, bounded tail=%llu offset=%llx",(unsigned long long)backed,(unsigned long long)c.x[2]);}
        cb->command_base = 0;
        cb->command_memory = command_memory_address(c.x[1], c.x[2]);
        cb->command_pool = c.x[1];
    }
}

void AddControlMemory(CPU& c) {  // (cmd, void* memory, size_t size)
    if (auto* cb = get<CommandBuffer>(c.x[0])) {
        std::lock_guard lk(cb->lock);
        if(!cb->recording->cmds.empty())fatal("native multi-arena recording is not integrated");
        if(!native_guest_span(c.x[1],c.x[2],3))fatal("native control arena is not writable");
        cb->control_size = c.x[2];
        cb->control_base = 0;
        cb->control_full = false;
    }
}

template <bool Command, int What>  // What: 0 used, 1 size, 2 free
void memory_query(CPU& c) {
    auto* cb = get<CommandBuffer>(c.x[0]);
    if (!cb) {
        c.x[0] = 0;
        return;
    }
    std::lock_guard lk(cb->lock);
    uint64_t size = Command ? cb->command_size : cb->control_size;
    uint64_t u = Command ? used(size, cb->command_base, cb->recording->cmds.size(), kCommandBytes)
                         : control_used(*cb, cb->recording->cmds.size());
    c.x[0] = What == 0 ? u : What == 1 ? size : size - u;
}

std::atomic<uint64_t> g_ends{0}, g_end_cmds{0}, g_calls{0}, g_no_cb{0};
std::atomic<uint64_t> g_skin_lists{0}, g_skin_calls{0}, g_skin_replays{0};

bool skinned_program(uint64_t program) {
    if (const auto* sh = program_shaders(program))
        for (const ShaderInfo* s : *sh)
            if (s->stage == ShaderStage::Vertex)
                for (const ShaderIo& in : s->refl.inputs)
                    if (in.location == 6) return true;
    return false;
}

void CommandBufferEndRecording(CPU& c) {  // NVNcommandHandle
    ensure_capacity(c.x[0],1,&c);
    std::shared_ptr<CmdList> list = std::make_shared<CmdList>();
    uint64_t start = 0, end = 0, pool = 0;
    const uint64_t cb_guest = c.x[0];
    if (auto* cb = get<CommandBuffer>(c.x[0])) {
        std::lock_guard lk(cb->lock);
        size_t n = cb->recording->cmds.size() + 1;  // + the end of the list, so even an empty one used something
        start = cb->command_memory + cb->command_base;
        pool = cb->command_pool;
        cb->command_base = used(cb->command_size, cb->command_base, n, kCommandBytes);
        end = std::max(cb->command_memory + cb->command_base, start + 1);
        cb->control_base = control_used(*cb, n);
        list.swap(cb->recording);cb->recording_cpu=nullptr;
    }
    uint32_t dispatches = 0;
    for (const Cmd& k : list->cmds) {
        if (k.op == Cmd::FenceSync) list->syncs.push_back(k.a[0]);
        else if (k.op == Cmd::CallList) list->callees.push_back(k.a[0]);
        else if (k.op == Cmd::DispatchCompute) dispatches++;
    }
    note_condition_events(*list);
    list->epoch = current_epoch();
    g_ends++;
    g_end_cmds += list->cmds.size();
    uint64_t h = g_next_handle++;
    list->handle = h;
    if (skin_lists_on()) {
        size_t draws = 0, calls = 0;
        for (const Cmd& k : list->cmds) {
            list->skinned += k.op == Cmd::BindProgram && skinned_program(k.a[0]);
            draws += k.op == Cmd::DrawArrays || k.op == Cmd::DrawElements;
            calls += k.op == Cmd::CallList;
        }
        if (list->skinned && g_skin_lists++ < 40)
            log("skinlists: recorded handle %llx in cmd %llx: %u skinned binds, %zu draws, %zu calls, %zu cmds",
                (unsigned long long)h, (unsigned long long)c.x[0], list->skinned, draws, calls, list->cmds.size());
    }
    if ((g_ends & 4095) == 0)
        log("nvn: %llu lists ended (%llu commands), %llu CallCommands, %llu records into unknown command buffers%s",
            (unsigned long long)g_ends.load(), (unsigned long long)g_end_cmds.load(), (unsigned long long)g_calls.load(),
            (unsigned long long)g_no_cb.load(),
            skin_lists_on() ? (" ; skinned lists " + std::to_string(g_skin_lists.load()) + " recorded, " +
                               std::to_string(g_skin_calls.load()) + " calls to them recorded, " +
                               std::to_string(g_skin_replays.load()) + " replays")
                                  .c_str()
                            : "");
    static const bool trace_lists = std::getenv("NX_NVN_LISTS") != nullptr;
    if (trace_lists && g_ends > 20000 && g_ends < 20200) {
        size_t draws = 0, calls = 0;
        for (auto& k : list->cmds) {
            draws += k.op == Cmd::DrawArrays || k.op == Cmd::DrawElements;
            calls += k.op == Cmd::CallList;
        }
        log("nvn list: end %llx -> handle %llu: %zu cmds, %zu draws, %zu calls, lr %s", (unsigned long long)c.x[0],
            (unsigned long long)h, list->cmds.size(), draws, calls, describe(c.x[30]).c_str());
    }
    // Lists dropped below are freed after the lock: the replay waits on it, and a list holds many allocations.
    std::vector<std::shared_ptr<CmdList>> doomed;
    {
        std::lock_guard lk(g_handles_lock);
        if (call_links_on() && !list->callees.empty()) {
            list->links.reserve(list->callees.size());
            for (const uint64_t callee : list->callees) {
                const auto it = g_handles.find(callee);
                list->links.push_back(it == g_handles.end() ? nullptr : it->second.list);
            }
        }
        if (list->links.size() == list->callees.size()) {
            list->own_dispatches = dispatches, list->summed = true;
            for (uint32_t call = 0; call < list->links.size(); call++) {
                const CmdList* l = list->links[call].get();
                const bool known = l && l->summed;
                if (!known || l->own_dispatches || !l->dispatch_calls.empty()) list->dispatch_calls.push_back(call);
                if (!known || !l->syncs.empty() || !l->sync_calls.empty()) list->sync_calls.push_back(call);
            }
        }
        uint64_t now = ++g_handle_clock;
        // Older lists recorded over these bytes are gone.
        auto r = g_regions.lower_bound(start);
        if (r != g_regions.begin()) --r;
        while (r != g_regions.end() && r->first < end) {
            if (r->second.first > start) {
                if (auto old = g_handles.find(r->second.second); old != g_handles.end()) {
                    if (old->second.pool != pool && ++g_cross_pool_drops <= 5)
                        log("nvn: list %llx (pool %llx) dropped by list %llx recorded in pool %llx",
                            (unsigned long long)old->first, (unsigned long long)old->second.pool, (unsigned long long)h,
                            (unsigned long long)pool);
                    entry_leaves(old->second);
                    note_drop(old->first, old->second, h, start, end, pool, cb_guest);
                    doomed.push_back(std::move(old->second.list));
                    g_handles.erase(old);
                }
                r = g_regions.erase(r);
            } else {
                ++r;
            }
        }
        g_regions[start] = {end, h};
        g_handles[h] = {list, now, 0, start, end, pool, cb_guest, seconds_now(), 0};
        g_handle_order.push_back({h, now});
        // The safety net (see handles_old): over the limit of live lists, the oldest not called since they were
        // queued go. The queue's entries of lists already dropped are compacted away when they outnumber the live.
        const bool old_rule = handles_old();
        if (!old_rule && g_handle_order.size() > 2 * g_handles.size() + 4096) {
            std::deque<std::pair<uint64_t, uint64_t>> live;
            for (auto& e : g_handle_order)
                if (auto it = g_handles.find(e.first); it != g_handles.end() && it->second.queued == e.second)
                    live.push_back(e);
            g_handle_order.swap(live);
        }
        const size_t keep = keep_handles();
        for (size_t turns = g_handle_order.size();
             (old_rule ? g_handle_order.size() : g_handles.size()) > keep && turns && !g_handle_order.empty(); turns--) {
            auto [old, queued] = g_handle_order.front();
            g_handle_order.pop_front();
            auto it = g_handles.find(old);
            if (it == g_handles.end() || it->second.queued != queued) continue;  // dropped, or queued again later
            take_link_use(it->second);
            if (it->second.used > queued || !it->second.used) {  // in use, or not called yet: queue it again
                it->second.queued = ++g_handle_clock;
                g_handle_order.push_back({old, it->second.queued});
            } else {
                auto reg = g_regions.find(it->second.start);
                if (reg != g_regions.end() && reg->second.second == old) g_regions.erase(reg);
                entry_leaves(it->second);
                note_drop(old, it->second, 0, 0, 0, 0, 0);
                doomed.push_back(std::move(it->second.list));
                g_handles.erase(it);
            }
        }
        if ((g_ends & 4095) == 0)
            log("nvn: handles: %zu live, %zu queued, %llu dropped by overlap, %llu with their pool, %llu by the safety "
                "net (%llu of them called before)",
                g_handles.size(), g_handle_order.size(), (unsigned long long)g_overlap_drops,
                (unsigned long long)g_pool_drops, (unsigned long long)g_aged, (unsigned long long)g_aged_called);
    }
    c.x[0] = h;
}

void SetRenderTargets(CPU& c) {
    perf::Scope perf_scope(perf::Region::TargetRecording);
    Cmd cmd{Cmd::SetRenderTargets};
    const uint32_t n = uint32_t(c.x[1]);
    if (!command_buffer_recording_thread(c.x[0]) || n > 8 ||
        (n && !native_guest_span(c.x[2], uint64_t(n) * 8, 1)))
        throw std::invalid_argument("native render-target command arguments");
    cmd.n = n;
    std::array<RecordedShape, 9> shapes{};
    {
        std::shared_lock guard(objects_lock());
        auto record_target = [&](uint32_t index, uint64_t descriptor) {
            if (!descriptor) return;
            const auto owner = native_texture_identity_locked(descriptor);
            static std::atomic<uint64_t> copies{0};
            if (owner != descriptor && copies.fetch_add(1, std::memory_order_relaxed) < 16)
                log("nvn: copied render-target descriptor resolved to native texture");
            cmd.a[index] = owner;
            // The resolved key can be reinitialized by another recording
            // thread as soon as the registry lock is released.
            shapes[index] = recorded_shape_of(objects().at(owner)->as_texture());
        };
        for (uint32_t k = 0; k < n; ++k) record_target(k, ld<uint64_t>(c.x[2] + 8 * k));
        record_target(8, c.x[4]);  // depth/stencil
    }
    // The views pick the level and layer rendered to (a bloom chain renders each mip of one texture in turn).
    TargetViews tv;
    for (uint32_t k = 0; k < n && c.x[3]; k++) {
        ViewInfo v = read_view(c, ld<uint64_t>(c.x[3] + 8 * k));
        tv.level[k] = uint8_t(v.base_level), tv.layer[k] = uint16_t(v.min_layer), tv.format[k] = uint16_t(v.format);
    }
    ViewInfo dv = read_view(c, c.x[5]);
    tv.level[8] = uint8_t(dv.base_level), tv.layer[8] = uint16_t(dv.min_layer), tv.format[8] = uint16_t(dv.format);
    // The views, then the shape each target's struct has now (native_recorded_shape.h): read by the replay.
    uint8_t blob[sizeof(TargetViews) + 9 * sizeof(RecordedShape)];
    std::memcpy(blob, &tv, sizeof tv);
    std::memcpy(blob + sizeof tv, shapes.data(), 9 * sizeof(RecordedShape));
    record(c.x[0], cmd, blob, sizeof blob);
}

void ClearColor(CPU& c) {
    Cmd cmd{Cmd::ClearColor};
    cmd.n = uint32_t(c.x[1]);
    if (c.x[2]) std::memcpy(cmd.f, reinterpret_cast<const void*>(c.x[2]), 16);
    cmd.mask = uint32_t(c.x[3]);
    record(c.x[0], cmd);
}

void ClearDepthStencil(CPU& c) {
    Cmd cmd{Cmd::ClearDepthStencil};
    cmd.f[0] = c.v[0].f32[0];
    cmd.mask = (c.x[1] & 1) | ((uint32_t(c.x[3]) & 0xFF) << 8);  // depth mask, stencil mask
    cmd.i[0] = int32_t(c.x[2]);
    record(c.x[0], cmd);
}

void SetViewport(CPU& c) {
    Cmd cmd{Cmd::SetViewport};
    for (int k = 0; k < 4; k++) cmd.i[k] = int32_t(c.x[1 + k]);
    record(c.x[0], cmd);
    static std::atomic<int> logged{0};
    if ((cmd.i[3] < 0 || cmd.i[2] < 0) && logged++ < 10)
        log("nvn: SetViewport with a negative size: %d %d %d %d", cmd.i[0], cmd.i[1], cmd.i[2], cmd.i[3]);
}

void ClearTexture(CPU& c) {
    auto* buffer=get<CommandBuffer>(c.x[0]);if(!buffer)throw std::invalid_argument("native texture clear command buffer");
    {std::lock_guard lock(buffer->lock);if(!buffer->recording_cpu||buffer->recording_thread!=std::this_thread::get_id())throw std::invalid_argument("native texture clear requires active recording");}
    if(!native_guest_span(c.x[3],24,1)||!native_guest_span(c.x[4],16,1))throw std::invalid_argument("native texture clear input is unreadable");
    TextureClearInfo info;info.view=read_view(c,c.x[2]);std::memcpy(info.region.data(),reinterpret_cast<void*>(c.x[3]),24);
    Cmd command{Cmd::ClearTexture};command.mask=uint32_t(c.x[5]);std::memcpy(command.f,reinterpret_cast<void*>(c.x[4]),16);for(float color:command.f)if(!std::isfinite(color))throw std::invalid_argument("native texture clear color is not finite");
    {std::shared_lock lock(objects_lock());command.a[0]=native_texture_identity_locked(c.x[1]);const auto* texture=static_cast<const Texture*>(objects().at(command.a[0]).get());
     if(texture->target!=1&&texture->target!=4&&texture->target!=8&&texture->target!=9)throw std::invalid_argument("native texture clear target profile");
     const auto block=native_texture_block(texture->format);if(format_aspect(texture->format)||!native_float_color_format(texture->format)||block.block_w!=1||block.block_h!=1||texture->samples>1||!native_texture_clear_view_compatible(texture->format,info.view.format,command.f)){log("nvn: clear profile rejected target=%u format=%u view_format=%u aspect=%u samples=%u block=%ux%u size=%ux%ux%u levels=%u view=%u+%u layers=%u+%u region=%d,%d,%d %dx%dx%d color=%g,%g,%g,%g",texture->target,texture->format,info.view.format,format_aspect(texture->format),texture->samples,block.block_w,block.block_h,texture->width,texture->height,texture->depth,texture->levels,info.view.base_level,info.view.levels,info.view.min_layer,info.view.layers,info.region[0],info.region[1],info.region[2],info.region[3],info.region[4],info.region[5],double(command.f[0]),double(command.f[1]),double(command.f[2]),double(command.f[3]));throw std::invalid_argument("native texture clear format profile");}
     (void)native_texture_clear_range(texture->width,texture->height,texture->levels,texture->depth,info.view.base_level,info.view.levels,info.view.min_layer,info.view.layers,info.region,command.mask);
    }
    record(c.x[0],command,&info,sizeof info);
}

void SetPointSize(CPU& c) {
    auto* buffer=get<CommandBuffer>(c.x[0]);if(!buffer)throw std::invalid_argument("native point size requires command buffer");
    {std::lock_guard lock(buffer->lock);if(!buffer->recording_cpu||buffer->recording_thread!=std::this_thread::get_id())throw std::invalid_argument("native point size requires active recording");}
    const float size=c.v[0].f32[0];if(!std::isfinite(size)||size<=0)throw std::invalid_argument("native point size must be positive and finite");
    Cmd command{Cmd::SetPointSize};command.f[0]=size;record(c.x[0],command);
}

void SetLineWidth(CPU& c) {
    auto* buffer=get<CommandBuffer>(c.x[0]);if(!buffer)throw std::invalid_argument("native line width requires command buffer");
    {std::lock_guard lock(buffer->lock);if(!buffer->recording_cpu||buffer->recording_thread!=std::this_thread::get_id())throw std::invalid_argument("native line width requires active recording");}
    const float width=c.v[0].f32[0];if(width!=1.0f)throw std::invalid_argument("native raster pipeline supports unit line width");
    Cmd command{Cmd::SetLineWidth};command.f[0]=width;record(c.x[0],command);
}

void SetScissor(CPU& c) {
    Cmd cmd{Cmd::SetScissor};
    for (int k = 0; k < 4; k++) cmd.i[k] = int32_t(c.x[1 + k]);
    record(c.x[0], cmd);
}

void CallCommands(CPU& c) {
    uint32_t n = uint32_t(c.x[1]);
    g_calls += n;
    for (uint32_t k = 0; k < n; k++) {
        Cmd cmd{Cmd::CallList};
        cmd.a[0] = ld<uint64_t>(c.x[2] + 8 * k);
        record(c.x[0], cmd);
        if (skin_lists_on())
            if (auto l = peek_list(cmd.a[0]); l && l->skinned && g_skin_calls++ < 40)
                log("skinlists: handle %llx called from cmd %llx", (unsigned long long)cmd.a[0],
                    (unsigned long long)c.x[0]);
    }
}

}  // namespace

void record(uint64_t guest, Cmd cmd, const void* blob, size_t size) {
    auto* cb = get<CommandBuffer>(guest);
    if (!cb) {
        g_no_cb++;
        return;
    }
    auto append = [&] {
        if (blob) {
            cmd.blob = uint32_t(cb->recording->blobs.size());
            auto* p = static_cast<const uint8_t*>(blob);
            cb->recording->blobs.emplace_back(p, p + size);
        }
        cb->recording->cmds.push_back(cmd);
    };
    static const bool fast = [] { const auto* e=std::getenv("NX_RECORD_CAPACITY_FAST");return !e||e[0]!='0'; }();
    if (fast) {
        std::lock_guard lk(cb->lock);
        const auto count = cb->recording->cmds.size();
        if (count > UINT64_MAX / kCommandBytes - 2) fatal("native command count overflow");
        const auto reserved = uint64_t(count) + 2; // Command plus its eventual end marker.
        if (cb->command_base <= cb->command_size && reserved * kCommandBytes <= cb->command_size - cb->command_base &&
            (cb->control_full || (cb->control_base <= cb->control_size && reserved * kControlBytes <= cb->control_size - cb->control_base))) {
            append();
            return;
        }
    }
    // Replenishment can invoke guest code. Keep the original callback,
    // owner-thread, retry and resource-identity checks outside the buffer lock.
    ensure_capacity(guest,2);
    std::lock_guard lk(cb->lock);
    append();
}

// A handle's list for the traces, without marking it used (which would keep it from being dropped).
bool command_buffer_recording_thread(uint64_t key){auto* buffer=get<CommandBuffer>(key);if(!buffer)return false;std::lock_guard lock(buffer->lock);return buffer->recording_cpu&&buffer->recording_thread==std::this_thread::get_id();}

std::shared_ptr<CmdList> peek_list(uint64_t handle) {
    std::lock_guard lk(g_handles_lock);
    auto it = g_handles.find(handle);
    return it == g_handles.end() ? nullptr : it->second.list;
}

bool skin_lists_on() {
    static const bool on = std::getenv("NX_TRACE_SKINLISTS") != nullptr;
    return on;
}

void skin_list_replayed(const CmdList& list, int depth) {
    if (list.skinned && g_skin_replays++ < 40)
        log("skinlists: handle %llx replayed at depth %d", (unsigned long long)list.handle, depth);
    // The first skinned lists' commands: P<vs> program binds (* skinned), D draws, C<handle> calls, op numbers else.
    static int dumped = 0;
    if (!list.skinned || dumped >= 3) return;
    dumped++;
    std::string s;
    for (const Cmd& k : list.cmds) {
        char b[64];
        if (k.op == Cmd::BindProgram) {
            const auto* sh = program_shaders(k.a[0]);
            const ShaderInfo* vs = nullptr;
            for (const ShaderInfo* x : sh ? *sh : std::vector<const ShaderInfo*>{})
                if (x->stage == ShaderStage::Vertex) vs = x;
            std::snprintf(b, sizeof b, " P%s%.8s/%x", skinned_program(k.a[0]) ? "*" : "", vs ? vs->hash.c_str() : "-",
                          k.mask);
        } else if (k.op == Cmd::DrawArrays || k.op == Cmd::DrawElements) {
            std::snprintf(b, sizeof b, " D%u", uint32_t(k.op == Cmd::DrawElements ? k.i[0] : k.i[1]));
        } else if (k.op == Cmd::CallList) {
            auto l = peek_list(k.a[0]);
            size_t draws = 0, progs = 0;
            for (const Cmd& j : l ? l->cmds : std::vector<Cmd>{})
                draws += j.op == Cmd::DrawArrays || j.op == Cmd::DrawElements, progs += j.op == Cmd::BindProgram;
            if (l)
                std::snprintf(b, sizeof b, " C%llx(%zuc%zud%zup)", (unsigned long long)k.a[0], l->cmds.size(),
                              draws, progs);
            else
                std::snprintf(b, sizeof b, " C%llx(GONE)", (unsigned long long)k.a[0]);
        } else {
            std::snprintf(b, sizeof b, " %u", unsigned(k.op));
        }
        s += b;
        if (s.size() > 3000) {
            log("skinlists: %llx:%s", (unsigned long long)list.handle, s.c_str());
            s.clear();
        }
    }
    log("skinlists: %llx:%s", (unsigned long long)list.handle, s.c_str());
}

std::shared_ptr<CmdList> command_list(uint64_t handle) {
    std::lock_guard lk(g_handles_lock);
    auto it = g_handles.find(handle);
    if (it == g_handles.end()) return nullptr;
    it->second.used = ++g_handle_clock;
    it->second.calls++;
    return it->second.list;
}

uint64_t list_drops() { return g_drops.load(std::memory_order_acquire); }

CmdList* linked_list(const CmdList& list, size_t call) {
    if (call >= list.links.size()) return nullptr;
    CmdList* l = list.links[call].get();
    if (!l || l->dropped.load(std::memory_order_acquire)) return nullptr;
    // A shared line is written only when the clock moved since: many calls of one list find it stamped.
    const uint64_t now = g_handle_clock.load(std::memory_order_relaxed) + 1;
    if (l->link_used.load(std::memory_order_relaxed) != now) l->link_used.store(now, std::memory_order_relaxed);
    l->link_calls.fetch_add(1, std::memory_order_relaxed);
    return l;
}

// A memory pool finalized: the lists recorded in its memory are gone with it (on the GPU they are invalid). GPU
// addresses are never reused (gpu_alloc), so without this nothing records over them again and every course load's
// lists stayed live for the session (+3,000-7,000 per course entry), until the safety net had to run again
// (DEBUG-2 #91). NX_CMD_POOL_DROP=0: they stay.
void command_memory_released(uint64_t gpu, uint64_t size) {
    static const bool off = [] {
        const char* e = std::getenv("NX_CMD_POOL_DROP");
        return e && e[0] == '0';
    }();
    if (off || !gpu) return;
    std::vector<std::shared_ptr<CmdList>> doomed;  // freed after the lock, as in EndRecording
    std::lock_guard lk(g_handles_lock);
    size_t n = 0;
    for (auto r = g_regions.lower_bound(gpu); r != g_regions.end() && r->first < gpu + size;) {
        if (auto it = g_handles.find(r->second.second); it != g_handles.end()) {
            entry_leaves(it->second);
            note_drop(it->first, it->second, ~0ull, gpu, gpu + size, 0, 0);
            doomed.push_back(std::move(it->second.list));
            g_handles.erase(it), n++;
        }
        r = g_regions.erase(r);
    }
    static int logged = 0;
    if (n && logged++ < 20)
        log("nvn: memory pool at gpu %llx (%llu KB) finalized: %zu command lists in it dropped", (unsigned long long)gpu,
            (unsigned long long)(size >> 10), n);
}

// For the "handle ... is unknown" lines: what dropped it (NX_CMD_DROPS=1), or why that is not known.
std::string explain_handle(uint64_t handle) {
    std::lock_guard lk(g_handles_lock);
    char b[400];
    if (handle >= g_next_handle.load()) return "never recorded";
    auto aged = g_aged_lists.find(handle);
    if (aged == g_aged_lists.end() &&
        (!drops_on() || g_dropped.empty() || g_dropped[handle % kDropRing].handle != handle))
        return drops_on() ? "dropped by overlap (not in the ring any more)" : "dropped (NX_CMD_DROPS=1 tells by what)";
    const Dropped& d = aged != g_aged_lists.end() ? aged->second : g_dropped[handle % kDropRing];
    if (d.by == ~0ull)
        std::snprintf(b, sizeof b, "its memory pool (gpu %llx-%llx) was finalized at %.1f s (recorded at %.1f s in cmd "
                      "%llx, %llu calls)", (unsigned long long)d.by_start, (unsigned long long)d.by_end, d.t_drop, d.t,
                      (unsigned long long)d.cb, (unsigned long long)d.calls);
    else if (!d.by)
        std::snprintf(b, sizeof b,
                      "aged out by the safety net at %.1f s (recorded at %.1f s in cmd %llx, %llu calls, memory %llx-%llx "
                      "pool %llx)",
                      d.t_drop, d.t, (unsigned long long)d.cb, (unsigned long long)d.calls, (unsigned long long)d.start,
                      (unsigned long long)d.end, (unsigned long long)d.pool);
    else
        std::snprintf(b, sizeof b,
                      "dropped at %.1f s by list %llx (cmd %llx, memory %llx-%llx pool %llx); it was recorded at %.1f s "
                      "in cmd %llx, %llu calls, memory %llx-%llx pool %llx",
                      d.t_drop, (unsigned long long)d.by, (unsigned long long)d.by_cb, (unsigned long long)d.by_start,
                      (unsigned long long)d.by_end, (unsigned long long)d.by_pool, d.t, (unsigned long long)d.cb,
                      (unsigned long long)d.calls, (unsigned long long)d.start, (unsigned long long)d.end,
                      (unsigned long long)d.pool);
    return b;
}

NX_HLE("nvnCommandBufferInitialize", CommandBufferInitialize);
NX_HLE("nvnCommandBufferFinalize", CommandBufferFinalize);
NX_HLE("nvnCommandBufferBeginRecording", CommandBufferBeginRecording);
NX_HLE("nvnCommandBufferEndRecording", CommandBufferEndRecording);
NX_HLE("nvnCommandBufferSetRenderTargets", SetRenderTargets);
NX_HLE("nvnCommandBufferClearColor", ClearColor);
NX_HLE("nvnCommandBufferClearDepthStencil", ClearDepthStencil);
NX_HLE("nvnCommandBufferSetViewport", SetViewport);
NX_HLE("nvnCommandBufferSetScissor", SetScissor);
NX_HLE("nvnCommandBufferSetLineWidth", SetLineWidth);
NX_HLE("nvnCommandBufferSetPointSize", SetPointSize);
NX_HLE("nvnCommandBufferClearTexture", ClearTexture);
NX_HLE("nvnCommandBufferCallCommands", CallCommands);
NX_HLE("nvnCommandBufferAddCommandMemory", AddCommandMemory);
NX_HLE("nvnCommandBufferAddControlMemory", AddControlMemory);
NX_HLE("nvnCommandBufferGetCommandMemoryUsed", (memory_query<true, 0>));
NX_HLE("nvnCommandBufferGetCommandMemorySize", (memory_query<true, 1>));
NX_HLE("nvnCommandBufferGetCommandMemoryFree", (memory_query<true, 2>));
NX_HLE("nvnCommandBufferGetControlMemoryUsed", (memory_query<false, 0>));
NX_HLE("nvnCommandBufferGetControlMemorySize", (memory_query<false, 1>));
NX_HLE("nvnCommandBufferGetControlMemoryFree", (memory_query<false, 2>));

}  // namespace nx::nvn

NX_HLE("nvnCommandBufferSetMemoryCallback",nx::nvn::SetMemoryCallback);
NX_HLE("nvnCommandBufferSetMemoryCallbackData",nx::nvn::SetMemoryCallbackData);
NX_HLE("nvnCommandBufferGetMemoryCallback",nx::nvn::GetMemoryCallback);
NX_HLE("nvnCommandBufferGetMemoryCallbackData",nx::nvn::GetMemoryCallbackData);

NX_HLE("nvnCommandBufferSetShaderScratchMemory",nx::nvn::SetShaderScratchMemory);
