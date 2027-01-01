// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
namespace nx::nvn {
struct ShaderInfo;
bool native_shader_uses_compute_profile(const ShaderInfo*);
inline bool native_compute_group_valid(std::array<uint32_t,3> control,std::array<uint32_t,3> reflected,uint32_t shared) {
    return control==reflected&&control[0]>0&&control[1]>0&&control[2]>0&&control[0]<=1024&&control[1]<=1024&&control[2]<=64&&uint64_t(control[0])*control[1]*control[2]<=1024&&shared<=65536&&shared%4==0;
}
inline bool native_compute_buffer_extent_valid(uint64_t offset,uint64_t bytes,uint64_t pool_size,uint64_t limit) {
    return bytes>0&&bytes<=limit&&offset<=pool_size&&bytes<=pool_size-offset;
}
}
