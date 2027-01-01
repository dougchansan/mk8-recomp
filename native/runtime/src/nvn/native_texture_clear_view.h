// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include <cmath>
namespace nx::nvn {
// RGBA8 linear/sRGB views share endpoint encodings. Other converting colors
// require clearing through the view or an explicit transfer-function conversion.
inline bool native_texture_clear_view_compatible(uint32_t storage,uint32_t view,const float* color){
 for(unsigned i=0;i<4;++i)if(!std::isfinite(color[i]))return false;
 if(!view||view==storage)return true;
 if(!((storage==0x38&&view==0x25)||(storage==0x25&&view==0x38)))return false;
 for(unsigned i=0;i<3;++i)if(color[i]!=0.0f&&color[i]!=1.0f)return false;
 return true;
}
}
