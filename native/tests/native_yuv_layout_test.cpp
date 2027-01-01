// SPDX-License-Identifier: GPL-3.0-or-later
#include "native_yuv_layout.h"
#include <array>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <cstdlib>
#include <string_view>
static std::vector<uint8_t> read(const char* path){std::ifstream file(path,std::ios::binary|std::ios::ate);if(!file)throw std::runtime_error("capture open");const auto size=file.tellg();if(size<0||size>64*1024*1024)throw std::runtime_error("capture extent");std::vector<uint8_t> bytes(size_t(size),0);file.seekg(0);file.read(reinterpret_cast<char*>(bytes.data()),std::streamsize(bytes.size()));if(!file)throw std::runtime_error("capture read");return bytes;}
int main(int argc,char** argv){try{
 if(argc==7&&std::string_view(argv[1])=="--capture-pair"){auto y=read(argv[2]),uv=read(argv[3]),reference=read(argv[4]);y.insert(y.end(),uv.begin(),uv.end());nx::native_i420_to_nv12(y,uint32_t(std::strtoul(argv[5],nullptr,10)),uint32_t(std::strtoul(argv[6],nullptr,10)));if(y!=reference)throw std::runtime_error("converted real capture must match canonical NV12 byte-for-byte");std::cout<<"real captured I420 -> NV12 exact bytes="<<y.size()<<" PASS\n";return 0;}
 unsigned checks=0;auto check=[&](bool valid){++checks;if(!valid)throw std::runtime_error("native YUV layout check");};std::array<uint8_t,26> guarded{};guarded.front()=0xa5;guarded.back()=0x5a;auto pixels=std::span(guarded).subspan(1,24);for(unsigned n=0;n<16;++n)pixels[n]=uint8_t(n);const uint8_t planes[8]={10,20,30,40,110,120,130,140};std::copy(std::begin(planes),std::end(planes),pixels.begin()+16);nx::native_i420_to_nv12(pixels,4,4);check(guarded.front()==0xa5&&guarded.back()==0x5a);for(unsigned n=0;n<16;++n)check(pixels[n]==n);const uint8_t interleaved[8]={10,110,20,120,30,130,40,140};check(std::equal(pixels.begin()+16,pixels.end(),std::begin(interleaved)));
 for(auto dimensions:{std::pair{0u,4u},std::pair{4u,0u},std::pair{3u,4u},std::pair{4u,3u},std::pair{4098u,4u}}){const auto before=guarded;bool rejected=false;try{nx::native_i420_to_nv12(pixels,dimensions.first,dimensions.second);}catch(const std::invalid_argument&){rejected=true;}check(rejected&&guarded==before);}
 const auto before=guarded;bool rejected=false;try{nx::native_i420_to_nv12(pixels.first(23),4,4);}catch(const std::invalid_argument&){rejected=true;}check(rejected&&guarded==before);check(nx::native_yuv420_bytes(512,608)==466944);std::cout<<"native YUV layout checks="<<checks<<" PASS\n";return 0;
 }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
