// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
namespace nx {
struct NativeFontRegion{uint32_t offset,size;};
struct NativeFontLayout{uint32_t memory_size,count;std::array<NativeFontRegion,7> regions{};};
inline NativeFontLayout native_font_layout(std::span<const uint8_t> bytes){
 if(bytes.size()<0x100||std::memcmp(bytes.data(),"NFB1",4))throw std::invalid_argument("native font bundle header");
 auto read=[&](size_t offset){uint32_t value;std::memcpy(&value,bytes.data()+offset,4);return value;};
 NativeFontLayout result{read(8),read(4)};
 if(!result.count||result.count>7||result.memory_size>0x1100000||result.memory_size<16||result.memory_size!=bytes.size()-0x100)throw std::invalid_argument("native font bundle extent");
 uint64_t previous_end=0;
 for(uint32_t i=0;i<result.count;++i){auto& region=result.regions[i];region={read(16+i*8),read(20+i*8)};if(region.offset<8||region.size<4||region.offset>result.memory_size||region.size>result.memory_size-region.offset||region.offset-8<previous_end)throw std::invalid_argument("native font region range");auto p=bytes.data()+0x100+region.offset;const bool ttf=(p[0]==0&&p[1]==1&&p[2]==0&&p[3]==0)||!std::memcmp(p,"OTTO",4)||!std::memcmp(p,"ttcf",4);if(!ttf)throw std::invalid_argument("native font sfnt header");previous_end=uint64_t(region.offset)+region.size;}
 return result;
}
}
