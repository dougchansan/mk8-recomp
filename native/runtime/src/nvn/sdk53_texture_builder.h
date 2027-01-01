// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <span>
#include <stdexcept>
namespace nx::nvn {
// The own-dump SDK53.105 setter sets bit0 of the halfword at +0x58.
inline bool sdk53_texture_is_packaged(std::span<const uint8_t> builder){
 if(builder.size()<0x5a)throw std::invalid_argument("truncated SDK53 texture builder");
 return (builder[0x58]&1)!=0;
}
}
