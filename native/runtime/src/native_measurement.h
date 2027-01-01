// SPDX-License-Identifier: GPL-3.0-or-later
// Opt-in observations only. IDs correlate jobs, not CPU/GPU clock domains.
#pragma once
#include <atomic>
#include <cstdlib>
#include <cstring>
#include "nx/runtime.h"
#include "platform.h"

namespace nx::measurement {
inline bool frames_on() {
    static const bool on = [] { const char* e=std::getenv("NX_MEASURE_FRAMES"); return e && std::strcmp(e,"1")==0; }();
    return on;
}
inline bool events_on() {
    static const bool on = [] { const char* e=std::getenv("NX_MEASURE_EVENTS"); return e && std::strcmp(e,"1")==0; }();
    return on;
}
inline std::atomic<uint64_t> present_epoch{0}, lines{0};
inline thread_local uint64_t submit_id=0, present_id=0;
inline bool admit() {
    static const uint64_t limit=[] { const char* e=std::getenv("NX_MEASURE_LIMIT"); return e?std::strtoull(e,nullptr,10):2'000'000ull; }();
    const auto n=lines.fetch_add(1,std::memory_order_relaxed);
    if(n==limit) log("measure: truncated limit %llu",(unsigned long long)limit);
    return n<limit;
}
inline void event(const char* kind,uint64_t id,uint64_t start,uint64_t end,uint64_t value=0) {
    if(!events_on()||!admit())return;
    log("measure event: %s id %llu submit %llu present %llu epoch %llu start %llu end %llu value %llu tid %lld",kind,
        (unsigned long long)id,(unsigned long long)submit_id,(unsigned long long)present_id,
        (unsigned long long)present_epoch.load(std::memory_order_relaxed),(unsigned long long)start,
        (unsigned long long)end,(unsigned long long)value,(long long)plat::current_thread_id());
}
struct Context {
    uint64_t old_submit=submit_id,old_present=present_id;
    Context(uint64_t submit,uint64_t present){submit_id=submit;present_id=present;}
    ~Context(){submit_id=old_submit;present_id=old_present;}
};
struct Scope {
    const char* kind;uint64_t id,value,start;
    Scope(const char* k,uint64_t i=0,uint64_t v=0):kind(k),id(i),value(v),start(events_on()?plat::monotonic_ns():0){}
    ~Scope(){if(start)event(kind,id,start,plat::monotonic_ns(),value);}
};
inline uint64_t asset_id(const char* path){uint64_t h=14695981039346656037ull;while(*path){h^=uint8_t(*path++);h*=1099511628211ull;}return h;}
}
