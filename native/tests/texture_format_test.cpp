// SPDX-License-Identifier: GPL-3.0-or-later
#include "nvn/native_texture_format.h"
#include <iostream>
int main(){try{
 unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("texture format assertion");};
 for(auto [format,bytes]:{std::pair{1u,1u},{5u,2u},{10u,4u},{0x19u,3u},{0x1du,6u},{0x22u,12u},{0x25u,4u},{0x29u,8u},{0x2eu,16u},{0x31u,1u},{0x32u,2u},{0x33u,4u},{0x35u,4u},{0x36u,8u},{0x3fu,4u},{0x95u,2u},{0x99u,4u}}){auto b=nx::nvn::native_texture_block(format);check(b.block_w==1&&b.block_h==1&&b.bytes==bytes);}
 for(uint32_t format=0x41;format<=0x50;++format){auto b=nx::nvn::native_texture_block(format);check(b.block_w==4&&b.block_h==4);check(b.bytes==((format==0x41||format==0x42||format==0x45||format==0x46||format==0x49||format==0x4a)?8:16));}
 auto a=nx::nvn::native_texture_block(0x79),z=nx::nvn::native_texture_block(0x94);check(a.block_w==4&&a.block_h==4&&a.bytes==16);check(z.block_w==12&&z.block_h==12&&z.bytes==16);
 for(uint32_t i=0;i<14;++i){auto x=nx::nvn::native_texture_block(0x79+i),y=nx::nvn::native_texture_block(0x87+i);check(x.block_w==y.block_w&&x.block_h==y.block_h&&x.bytes==y.bytes);}
 for(auto invalid:{0u,0x51u,0x78u,0x9du,0xffffffffu}){bool rejected=false;try{nx::nvn::native_texture_block(invalid);}catch(const std::exception&){rejected=true;}check(rejected);}
 std::cout<<"texture_format checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
