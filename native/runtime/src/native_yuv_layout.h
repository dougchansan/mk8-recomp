// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <span>
#include <vector>
#include <stdexcept>
namespace nx {
inline uint64_t native_yuv420_bytes(uint32_t width,uint32_t height){if(!width||!height||(width&1)||(height&1)||width>4096||height>4096)throw std::invalid_argument("native YUV420 dimensions");return uint64_t(width)*height*3/2;}
inline void native_i420_to_nv12(std::span<uint8_t> pixels,uint32_t width,uint32_t height){
 const auto size=native_yuv420_bytes(width,height);if(pixels.size()!=size)throw std::invalid_argument("native YUV420 output extent");const size_t luma=size_t(width)*height,chroma=luma/4;
 // Preserve the luma and both real chroma planes before their in-place interleave.
 const std::vector<uint8_t> planes(pixels.begin()+luma,pixels.end());for(size_t n=0;n<chroma;++n){pixels[luma+2*n]=planes[n];pixels[luma+2*n+1]=planes[chroma+n];}
}
}
