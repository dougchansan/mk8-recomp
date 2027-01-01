// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "native_texture_format.h"
#include <array>
#include <algorithm>
#include <cstdint>
#include <stdexcept>
namespace nx::nvn {
inline uint64_t native_buffer_texture_bytes(uint32_t width,uint32_t height,uint32_t levels,uint32_t format,uint32_t samples,const ViewInfo& view,const std::array<int32_t,6>& r,uint32_t flags){
 const auto block=native_texture_block(format);
 if(flags||!width||!height||!levels||levels>32||view.base_level>=levels||view.base_level>=32||view.levels>1||view.min_layer||view.layers>1||view.swizzle||(view.format&&view.format!=format)||samples>1||block.block_w!=1||block.block_h!=1||(block.bytes!=1&&block.bytes!=2&&block.bytes!=4&&block.bytes!=8&&block.bytes!=16))throw std::invalid_argument("native buffer-to-texture view/format/flags profile");
 const auto w=std::max(1u,width>>view.base_level),h=std::max(1u,height>>view.base_level);
 if(r[0]<0||r[1]<0||r[2]!=0||r[3]<=0||r[4]<=0||r[5]!=1||uint32_t(r[0])>=w||uint32_t(r[1])>=h||uint32_t(r[3])>w-uint32_t(r[0])||uint32_t(r[4])>h-uint32_t(r[1]))throw std::invalid_argument("native buffer-to-texture region");
 const uint64_t bytes=uint64_t(uint32_t(r[3]))*uint32_t(r[4])*block.bytes;if(!bytes||bytes>256ull*1024*1024)throw std::invalid_argument("native buffer-to-texture byte extent");return bytes;
}
}
