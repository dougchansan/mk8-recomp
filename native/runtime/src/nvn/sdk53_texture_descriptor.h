// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
namespace nx::nvn {
inline bool sdk53_texture_descriptors_equal(std::span<const uint8_t> a,std::span<const uint8_t> b){
 if(a.size()<0x55||b.size()<0x55)throw std::invalid_argument("truncated SDK53 texture descriptor");
 return std::memcmp(a.data()+8,b.data()+8,0x4c)==0&&((a[0x54]^b[0x54])&3)==0;
}
}
