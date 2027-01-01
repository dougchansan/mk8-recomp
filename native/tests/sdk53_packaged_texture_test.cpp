// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/sdk53_packaged_texture.h"
#include <array>
#include <iostream>
int main(){unsigned checks=0;auto check=[&](bool ok){++checks;if(!ok)throw std::runtime_error("packaged layout assertion");};std::array<uint8_t,0x60>b{};check(nx::nvn::sdk53_packaged_block_height(b)==0);for(unsigned y=0;y<=5;++y){b[0x58]=1|(y<<4);b[0x59]=0;check(nx::nvn::sdk53_packaged_block_height(b)==(1u<<y));}for(unsigned value:{0x101u,0x1001u,0x61u}){b[0x58]=value;b[0x59]=value>>8;bool bad=false;try{nx::nvn::sdk53_packaged_block_height(b);}catch(const std::invalid_argument&){bad=true;}check(bad);}bool bad=false;try{nx::nvn::sdk53_packaged_block_height(std::span<const uint8_t>(b).first(0x59));}catch(const std::invalid_argument&){bad=true;}check(bad);std::cout<<"packaged layout checks="<<checks<<" PASS\n";}
