// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <algorithm>
#include <stdexcept>
namespace nx::nvn {
struct NativeTextureClearRange{uint32_t level,base_layer,layers;};
inline NativeTextureClearRange native_texture_clear_range(uint32_t width,uint32_t height,uint32_t levels,uint32_t layers,uint32_t base_level,uint32_t view_levels,uint32_t min_layer,uint32_t view_layers,const std::array<int32_t,6>& region,uint32_t mask){
 if(!width||!height||!levels||!layers||levels>32||base_level>=32||base_level>=levels||view_levels>1||min_layer>=layers||mask!=15)throw std::invalid_argument("unsupported native texture clear view/mask");
 const auto w=std::max(1u,width>>base_level),h=std::max(1u,height>>base_level),available=layers-min_layer;const auto count=view_layers?view_layers:available;
 if(count>available||region[0]!=0||region[1]!=0||region[2]<0||region[3]<=0||region[4]<=0||region[5]<=0||uint32_t(region[3])!=w||uint32_t(region[4])!=h||uint32_t(region[2])>=count||uint32_t(region[5])>count-uint32_t(region[2]))throw std::invalid_argument("native texture clear requires a complete XY subresource");
 return {base_level,min_layer+uint32_t(region[2]),uint32_t(region[5])};
}
}
