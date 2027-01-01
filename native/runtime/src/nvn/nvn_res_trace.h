// NX_RES_TRACE=1 (nvn_res_trace.cpp).
#pragma once
#include <cstdlib>

#include "nvn_vk.h"

namespace nx::nvn::res {
inline bool tracing() {
    static const bool on = std::getenv("NX_RES_TRACE") != nullptr;
    return on;
}
void trace_draw(const Targets& t);
void trace_copy(uint64_t src, uint32_t src_level, const int32_t* from, uint64_t dst, uint32_t dst_level, const int32_t* to);
void trace_upload(uint64_t texture, const char* what);
}  // namespace nx::nvn::res