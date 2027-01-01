// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/sdk53_texture_builder.h"
#include <array>
#include <iostream>
int main(){try{
 unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("SDK texture builder assertion");};std::array<uint8_t,0x80> bytes{};
 check(!nx::nvn::sdk53_texture_is_packaged(bytes));bytes[0x58]=1;check(nx::nvn::sdk53_texture_is_packaged(bytes));bytes[0x58]=0x10;check(!nx::nvn::sdk53_texture_is_packaged(bytes));bytes[0x58]=0x31;bytes[0x59]=0xab;check(nx::nvn::sdk53_texture_is_packaged(bytes));
 for(size_t size:{size_t(0),size_t(0x58),size_t(0x59)}){bool bad=false;try{nx::nvn::sdk53_texture_is_packaged(std::span<const uint8_t>(bytes).first(size));}catch(const std::exception&){bad=true;}check(bad);}
 std::cout<<"sdk53_texture_builder checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
