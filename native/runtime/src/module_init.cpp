// SPDX-License-Identifier: GPL-3.0-or-later
#include "module_init.h"
#include <cstring>
#include <span>
#include <stdexcept>
namespace nx {
uint64_t module_init_offset(const ModuleInfo& m){
 if(m.data>UINT64_MAX-m.data_size)throw std::runtime_error("module image overflow");
 const auto size=m.data+m.data_size;if(size<8||size>0x30000000||m.base>UINT64_MAX-size)throw std::runtime_error("module image extent");
 std::span<const uint8_t> image(reinterpret_cast<const uint8_t*>(m.base),size_t(size));
 auto u32=[&](uint64_t p){if(p>size||4>size-p)throw std::runtime_error("MOD0 read bound");uint32_t v;std::memcpy(&v,image.data()+p,4);return v;};
 auto u64=[&](uint64_t p){if(p>size||8>size-p)throw std::runtime_error("dynamic read bound");uint64_t v;std::memcpy(&v,image.data()+p,8);return v;};
 const uint64_t mod=u32(4);if(u32(mod)!=0x30444f4d)throw std::runtime_error("MOD0 initializer metadata magic");
 const int64_t dynamic=int64_t(mod)+int32_t(u32(mod+4));if(dynamic<0||uint64_t(dynamic)>size)throw std::runtime_error("dynamic metadata offset");
 bool found=false,ended=false;uint64_t init=0;
 for(uint64_t p=uint64_t(dynamic);p<=size&&16<=size-p;p+=16){
  const auto tag=u64(p),value=u64(p+8);if(!tag){ended=true;break;}
  if(tag==12){if(found)throw std::runtime_error("duplicate DT_INIT");found=true;init=value;}
 }
 if(!ended)throw std::runtime_error("unterminated module dynamic table");
 if(!init)return 0;
 if(init<m.text||init-m.text>=m.text_size||(init&3))throw std::runtime_error("DT_INIT outside executable text");
 for(size_t i=0;i<m.func_count;++i)if(m.funcs[i].offset==init&&m.funcs[i].fn)return init;
 throw std::runtime_error("DT_INIT has no static compiled entry");
}
}
