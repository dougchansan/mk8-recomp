// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/sdk53_window_builder.h"
#include <array>
#include <iostream>
int main(){try{unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("window builder assertion");};std::array<uint8_t,64> bytes{};auto put=[&](size_t p,uint64_t v,unsigned count){for(unsigned i=0;i<count;++i)bytes[p+i]=uint8_t(v>>(8*i));};put(0,0x5012340000,8);put(8,3,4);put(0x10,0x6a00fff000,8);put(0x18,0x123456,8);
 auto a=nx::nvn::sdk53_window_builder(bytes);check(a.device==0x5012340000&&a.count==3&&a.textures==0x6a00fff000&&a.native_window==0x123456&&a.interval==1);
 put(0x20,0xffffffff,4);check(nx::nvn::sdk53_window_builder(bytes).interval==0);put(0x20,3,4);check(nx::nvn::sdk53_window_builder(bytes).interval==4);put(8,0xffffffff,4);check(nx::nvn::sdk53_window_builder(bytes).count==-1);
 bool bad=false;try{nx::nvn::sdk53_window_builder(std::span<const uint8_t>(bytes).first(0x23));}catch(const std::exception&){bad=true;}check(bad);std::cout<<"sdk53_window_builder checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
