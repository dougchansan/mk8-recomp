#include "native_measurement.h"
#include "native_counter_clock.h"
// The GPU's busy time per frame at the real load (NX_GPU_PROFILE=3; docs/nvn/android-perf/PHASE4.md G0). The per-pass
// profile (NX_GPU_PROFILE=1, nvn_debug.cpp) waits for every submit, so the GPU idles between frames and its clock
// drops: it measured a slower GPU than the game runs on. Here each queued part of a submit or present gets a timestamp
// at its start and its end in its slot's own query pool, and the results are read when the slot is retired (its
// fences passed: no wait). Logged every 60 presents: busy = the parts' summed lengths, span = first start to last
// end of each slot, and the GPU clock from sysfs when readable.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "nvn_tween.h"
#include "nvn_vk.h"

namespace nx::nvn {
uint32_t vk_queue_family();

using namespace nx::vk;

namespace {

constexpr uint32_t kSlots = kFrameSlots, kParts = 8;
VkQueryPool g_pools[kSlots] = {};
double g_period_ns = 1.0;
double g_busy_ns = 0, g_span_ns = 0;
uint64_t g_parts = 0, g_not_ready = 0;
bool g_replay[kSlots] = {};
uint64_t g_submit_ids[kSlots]{},g_present_ids[kSlots]{};
double g_class_ns[2] = {};
uint64_t g_class_parts[2] = {};
uint32_t g_trial[kSlots] = {};
double g_trial_ns[5] = {};
uint64_t g_trial_count[5] = {};

// Mode 4 owns query ranges and labels in the same slots/parts as the existing
// coarse timestamps. Recording is serialized by gpu_lock; retirement never
// introduces a wait. A render-pass label names its first shader, not every draw.
constexpr uint32_t kPhaseMarks=1024;
struct Phase {
    VkCommandBuffer cb=VK_NULL_HANDLE;
    uint32_t slot=0,part=0;
    uint64_t sample=0,dropped=0;
    bool selected=false,ended=false,failed=false;
    std::vector<std::string> labels;
};
Phase g_phases[kSlots][kParts];
VkQueryPool g_phase_pools[kSlots]{};
bool g_phase_pool_failed[kSlots]{};
bool g_phase_selected[kSlots]{};
uint64_t g_phase_samples[kSlots]{},g_phase_sequence=0;
uint32_t g_phase_valid_bits=0;
Phase* g_recording_phase=nullptr;

bool phase_on(){static const bool on=[]{const char* e=std::getenv("NX_GPU_PROFILE");return e&&std::atoi(e)==4;}();return on;}
uint64_t phase_every(){static const uint64_t n=[]{const char* e=std::getenv("NX_GPU_PHASE_EVERY");return std::clamp<uint64_t>(e?std::strtoull(e,nullptr,10):127,1,1048576);}();return n;}
uint32_t phase_limit(){static const uint32_t n=[]{const char* e=std::getenv("NX_GPU_PHASE_MARK_LIMIT");return uint32_t(std::clamp<uint64_t>(e?std::strtoull(e,nullptr,10):kPhaseMarks,2,kPhaseMarks));}();return n;}

bool phase_clock(){
    static const bool valid=[] {
        uint32_t count=0;p_vkGetPhysicalDeviceQueueFamilyProperties(vk_physical(),&count,nullptr);
        std::vector<VkQueueFamilyProperties> families(count);
        p_vkGetPhysicalDeviceQueueFamilyProperties(vk_physical(),&count,families.data());
        if(vk_queue_family()<count)g_phase_valid_bits=families[vk_queue_family()].timestampValidBits;
        log("gpu phase: every %llu limit %u bits %u period_ns %.9g",(unsigned long long)phase_every(),phase_limit(),g_phase_valid_bits,g_period_ns);
        return g_phase_valid_bits>0&&g_phase_valid_bits<=64&&std::isfinite(g_period_ns)&&g_period_ns>0;
    }();
    return valid;
}

bool phase_duration_valid(uint64_t ticks){
    const double ns=double(ticks)*g_period_ns;
    return g_period_ns>0&&std::isfinite(ns)&&ns<double(UINT64_MAX);
}

void phase_begin(uint32_t slot,uint32_t part,VkCommandBuffer cb){
    if(!phase_on())return;
    auto& state=g_phases[slot][part];state.cb=cb;state.slot=slot;state.part=part;
    state.sample=g_phase_samples[slot];state.dropped=0;state.ended=state.failed=false;
    state.labels.clear();state.selected=g_phase_selected[slot];g_recording_phase=nullptr;
    const bool clock=phase_clock();
    if(!state.selected)return;
    if(!clock){state.failed=true;return;}
    if(!g_phase_pools[slot]&&!g_phase_pool_failed[slot]){
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType=VK_QUERY_TYPE_TIMESTAMP;qi.queryCount=kParts*kPhaseMarks;
        const auto result=p_vkCreateQueryPool(vk_device(),&qi,nullptr,&g_phase_pools[slot]);
        if(result!=VK_SUCCESS||!g_phase_pools[slot]){
            g_phase_pool_failed[slot]=true;
            log("gpu phase: unavailable query pool slot %u result %d",slot,int(result));
        }
    }
    if(!g_phase_pools[slot]){state.failed=true;return;}
    const auto base=part*kPhaseMarks;
    // Existing part begin is outside rendering and follows this slot's retirement.
    p_vkCmdResetQueryPool(cb,g_phase_pools[slot],base,kPhaseMarks);
    p_vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,g_phase_pools[slot],base);
    state.labels.emplace_back("outside passes (clears, uploads, copies)");
    g_recording_phase=&state;
}

void phase_end(uint32_t slot,uint32_t part,VkCommandBuffer cb){
    if(!phase_on())return;
    auto& state=g_phases[slot][part];
    if(g_recording_phase==&state)g_recording_phase=nullptr;
    if(!state.selected||state.failed||state.cb!=cb||state.labels.empty())return;
    p_vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,g_phase_pools[slot],part*kPhaseMarks+uint32_t(state.labels.size()));
    state.ended=true;
}

void phase_collect(uint32_t slot,uint32_t part){
    if(!phase_on())return;
    auto& state=g_phases[slot][part];if(!state.selected)return;
    struct Result{uint64_t ticks=0,available=0;};
    std::vector<Result> times(state.labels.size()+1);
    bool ready=!state.failed&&state.ended&&!state.labels.empty();
    if(ready)ready=p_vkGetQueryPoolResults(vk_device(),g_phase_pools[slot],part*kPhaseMarks,uint32_t(times.size()),times.size()*sizeof(Result),times.data(),sizeof(Result),VK_QUERY_RESULT_64_BIT|VK_QUERY_RESULT_WITH_AVAILABILITY_BIT)==VK_SUCCESS;
    for(const auto& time:times)ready=ready&&time.available!=0;
    uint64_t total=0;
    if(ready)ready=native_gpu_timestamp_delta(times.front().ticks,times.back().ticks,g_phase_valid_bits,total);
    std::vector<uint64_t> segments(state.labels.size());uint64_t sum=0;
    if(ready)for(size_t k=0;k<segments.size();++k){
        if(!native_gpu_timestamp_delta(times[k].ticks,times[k+1].ticks,g_phase_valid_bits,segments[k])||segments[k]>total-sum){ready=false;break;}
        sum+=segments[k];
    }
    ready=ready&&sum==total&&phase_duration_valid(total);
    if(!measurement::admit())return;
    log("measure gpu phase: submit %llu present %llu slot %u part %u sample %llu ready %u complete %u segments %u dropped %llu duration %llu ticks %llu",
        (unsigned long long)g_submit_ids[slot],(unsigned long long)g_present_ids[slot],slot,part,(unsigned long long)state.sample,
        unsigned(ready),unsigned(ready&&!state.dropped),ready?unsigned(state.labels.size()):0,(unsigned long long)state.dropped,
        ready?(unsigned long long)(double(total)*g_period_ns):0,ready?(unsigned long long)total:0);
    if(!ready)return;
    for(size_t k=0;k<state.labels.size();++k){
        const uint64_t ticks=segments[k];
        if(!measurement::admit())return;
        log("measure gpu phase segment: submit %llu present %llu slot %u part %u sample %llu index %u duration %llu ticks %llu label %s",
            (unsigned long long)g_submit_ids[slot],(unsigned long long)g_present_ids[slot],slot,part,(unsigned long long)state.sample,unsigned(k),
            (unsigned long long)(double(ticks)*g_period_ns),(unsigned long long)ticks,state.labels[k].c_str());
    }
}

uint64_t read_sysfs(const char* path) {
    FILE* f = std::fopen(path, "r");
    if (!f) return 0;
    unsigned long long v = 0;
    if (std::fscanf(f, "%llu", &v) != 1) v = 0;
    std::fclose(f);
    return v;
}

}  // namespace

bool gpu_busy_on() {
    static const bool on = [] {
        const char* e = std::getenv("NX_GPU_PROFILE");
        return e && (std::atoi(e) == 3||std::atoi(e)==4);
    }();
    return on;
}

static bool timed() { return gpu_busy_on() || tween::enabled(); }  // tween: how many pictures there is time for
static std::atomic<uint64_t> g_replay_ns{0};
uint64_t gpu_replay_ns() { return g_replay_ns; }

bool gpu_phase_recording(){return g_recording_phase!=nullptr;}
bool gpu_profile_marks_on(){return gpu_profile_on()||gpu_phase_recording();}
void gpu_phase_mark(VkCommandBuffer cb,const std::string& label){
    auto* state=g_recording_phase;if(!state||state->cb!=cb||state->ended)return;
    // Reserve one final timestamp. Once capped, the remaining tail is unknown.
    if(state->labels.size()>=phase_limit()-1){++state->dropped;state->labels.back()="unclassified-capped-tail";return;}
    p_vkCmdWriteTimestamp(cb,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,g_phase_pools[state->slot],state->part*kPhaseMarks+uint32_t(state->labels.size()));
    auto clean=label.substr(0,192);for(auto& ch:clean)if(ch=='\n'||ch=='\r')ch=' ';
    state->labels.push_back(std::move(clean));
}

void gpu_busy_note_kind(uint32_t slot,bool replay) {
    if(timed()&&slot<kSlots){g_replay[slot]=replay;
        g_submit_ids[slot]=measurement::submit_id;g_present_ids[slot]=measurement::present_id;
        g_trial[slot]=tween::g_trial;
        if(phase_on()){
            g_phase_samples[slot]=replay?++g_phase_sequence:0;
            g_phase_selected[slot]=replay&&(g_phase_samples[slot]-1)%phase_every()==0;
        }
    }
}

void gpu_busy_part_begin(uint32_t slot, uint32_t part, VkCommandBuffer cb) {
    if (!timed() || slot >= kSlots || part >= kParts) return;
    if (!g_pools[slot]) {
        VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
        qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
        qi.queryCount = 2 * kParts;
        p_vkCreateQueryPool(vk_device(), &qi, nullptr, &g_pools[slot]);
        static bool once = false;
        if (!once) {
            once = true;
            VkPhysicalDeviceProperties props{};
            p_vkGetPhysicalDeviceProperties(vk_physical(), &props);
            g_period_ns = props.limits.timestampPeriod;
            log("gpu busy: asynchronous timestamps on (NX_GPU_PROFILE=3/4), period %.2f ns", g_period_ns);
        }
    }
    p_vkCmdResetQueryPool(cb, g_pools[slot], 2 * part, 2);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, g_pools[slot], 2 * part);
    phase_begin(slot,part,cb);
}

void gpu_busy_part_end(uint32_t slot, uint32_t part, VkCommandBuffer cb) {
    if (!timed() || slot >= kSlots || part >= kParts || !g_pools[slot]) return;
    phase_end(slot,part,cb);
    p_vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, g_pools[slot], 2 * part + 1);
}

void gpu_busy_retired(uint32_t slot, uint32_t queued, uint32_t runs) {
    if (!timed() || slot >= kSlots || !g_pools[slot] || !queued) return;
    uint64_t first = UINT64_MAX, last = 0;
    double whole = 0;
    for (uint32_t p = 0; p < kParts; p++) {
        if (!(queued >> p & 1)) continue;
        phase_collect(slot,p);
        uint64_t t[2] = {};
        if (p_vkGetQueryPoolResults(vk_device(), g_pools[slot], 2 * p, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) !=
            VK_SUCCESS) {
            g_not_ready++;
            if(measurement::frames_on()&&measurement::admit())
                log("measure gpu: submit %llu present %llu slot %u part %u ready 0 duration 0",
                    (unsigned long long)g_submit_ids[slot],(unsigned long long)g_present_ids[slot],slot,p);
            continue;
        }
        uint64_t elapsed=t[1]-t[0];
        if(phase_on()){
            if(!native_gpu_timestamp_delta(t[0],t[1],g_phase_valid_bits,elapsed)||!phase_duration_valid(elapsed)){
                ++g_not_ready;
                if(measurement::frames_on()&&measurement::admit())log("measure gpu: submit %llu present %llu slot %u part %u ready 0 duration 0",
                    (unsigned long long)g_submit_ids[slot],(unsigned long long)g_present_ids[slot],slot,p);
                continue;
            }
        }else if(t[1]<t[0])continue;
        if(measurement::frames_on()&&measurement::admit())
            log("measure gpu: submit %llu present %llu slot %u part %u ready 1 duration %llu",
                (unsigned long long)g_submit_ids[slot],(unsigned long long)g_present_ids[slot],slot,p,
                (unsigned long long)(double(elapsed)*g_period_ns));
        whole += double(elapsed) * g_period_ns;
        g_busy_ns += double(elapsed) * g_period_ns * runs, g_parts++;
        const auto kind=g_replay[slot]?0u:1u;
        g_class_ns[kind]+=double(elapsed)*g_period_ns*runs;
        ++g_class_parts[kind];
        if(phase_on()){if(first==UINT64_MAX)first=t[0];last=t[1];}
        else{first=std::min(first,t[0]);last=std::max(last,t[1]);}
    }
    if (g_replay[slot] && whole > 0) g_replay_ns = uint64_t(whole);
    static const bool trial = std::getenv("NX_GPU_TRIAL") != nullptr;
    if (trial && g_replay[slot] && whole > 0 && runs > 1) {  // the last run's time: the first may have more to do
        g_trial_ns[g_trial[slot]] += whole, g_trial_count[g_trial[slot]]++;
        static uint64_t n = 0;
        if (++n % 750 == 0) {
            double ms[5];
            for (int k = 0; k < 5; k++) ms[k] = g_trial_count[k] ? g_trial_ns[k] / 1e6 / double(g_trial_count[k]) : 0, g_trial_ns[k] = 0, g_trial_count[k] = 0;
            log("gpu trial: a later picture takes %.3f ms, reports once %.3f, late barriers %.3f, both %.3f, no pass barriers %.3f", ms[0], ms[1], ms[2], ms[3], ms[4]);
        }
    }
    if(phase_on()&&first!=UINT64_MAX){uint64_t span=0;if(native_gpu_timestamp_delta(first,last,g_phase_valid_bits,span))g_span_ns+=double(span)*g_period_ns;}
    else if(last>first)g_span_ns+=double(last-first)*g_period_ns;
}

void gpu_busy_log(uint64_t frames) {
    if (!gpu_busy_on() || !frames) return;
    uint64_t clk = read_sysfs("/sys/class/kgsl/kgsl-3d0/gpuclk");
    uint64_t busy_pct = read_sysfs("/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage");
    log("gpu busy: %.2f ms/frame (%.1f parts/frame), span %.2f ms/frame, %llu not ready; clock %llu MHz, busy %llu%%",
        g_busy_ns / 1e6 / double(frames), double(g_parts) / double(frames), g_span_ns / 1e6 / double(frames),
        (unsigned long long)g_not_ready, (unsigned long long)(clk / 1000000), (unsigned long long)busy_pct);
    log("gpu busy classes: replay %.2f ms/frame (%.1f parts/frame), present %.2f ms/frame (%.1f parts/frame)",
        g_class_ns[0]/1e6/double(frames),double(g_class_parts[0])/double(frames),
        g_class_ns[1]/1e6/double(frames),double(g_class_parts[1])/double(frames));
    g_class_ns[0]=g_class_ns[1]=0;g_class_parts[0]=g_class_parts[1]=0;
    g_busy_ns = g_span_ns = 0, g_parts = g_not_ready = 0;
}

}  // namespace nx::nvn
