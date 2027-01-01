// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
namespace nx::nvn {
struct Sdk53WindowBuilder{uint64_t device{},textures{},native_window{};int32_t count{},interval{};};
inline Sdk53WindowBuilder sdk53_window_builder(std::span<const uint8_t> bytes){
 if(bytes.size()<0x24)throw std::invalid_argument("truncated SDK53 window builder");
 auto u32=[&](size_t p){uint32_t v;std::memcpy(&v,bytes.data()+p,4);return v;};auto u64=[&](size_t p){uint64_t v;std::memcpy(&v,bytes.data()+p,8);return v;};
 return {u64(0),u64(0x10),u64(0x18),int32_t(u32(8)),int32_t(u32(0x20)+1u)};
}
}
