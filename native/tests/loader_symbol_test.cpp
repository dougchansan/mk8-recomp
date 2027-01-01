// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise real module relocation and indirect dispatch with an authored module image.
#include <nx/runtime.h>
#include "platform.h"
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cstdlib>
#include <chrono>
namespace {alignas(4096) std::array<uint8_t,4096> memory{};struct FatalExit{};uint64_t focus_calls{};}
namespace nx {
void mk8_focus_gate(){++focus_calls;}
bool commit(uint64_t a,uint64_t n){return a==reinterpret_cast<uint64_t>(memory.data())&&n<=memory.size();}
void vm_set(uint64_t,uint64_t,uint32_t,uint32_t){}
VmInfo vm_query(uint64_t addr){
 const auto base=reinterpret_cast<uint64_t>(memory.data());
 return addr>=base&&addr-base<memory.size()?VmInfo{base,memory.size(),kMemStatic,3}:VmInfo{addr,0,kMemFree,0};
}
void backtrace(CPU&){}
}
namespace nx::plat {
std::string data_root(){return ".";}
int64_t current_thread_id(){return 1;}
void log_line(const char* s){std::cerr<<s<<'\n';}
[[noreturn]]void exit_process(int){throw FatalExit{};}
}
namespace {void actual_export(nx::CPU& c){c.x[0]=99;}void native_hle(nx::CPU& c){c.x[0]=77;}}
int main(){try{
 unsigned checks=0;auto check=[&](bool ok){++checks;if(!ok)throw std::runtime_error("loader symbol assertion");};
 const auto path=std::filesystem::current_path()/"authored-loader-input";std::filesystem::create_directory(path);
 {std::ofstream f(path/"fixture.bin",std::ios::binary);std::array<char,512> bytes{};f.write(bytes.data(),bytes.size());}
 const nx::Symbol symbols[]={
 {"optional_function",0,0,2,2,1},{"optional_notype",0,0,0,2,1},{"optional_data",0,0,1,2,1},
 {"required_function",0,0,2,1,1},{"native_hle",0,0,2,2,1},{"actual_export",0,0,2,2,1},
 {"actual_export",4,4,2,1,0}};
 const nx::Reloc relocs[]={{128,1026,0,0},{136,1025,1,0},{144,257,2,0},{152,1026,3,0},
 {160,1026,4,0},{168,1026,5,0},{176,257,0,8}};
 const nx::FuncEntry funcs[]={{4,actual_export}};
 const nx::ModuleInfo module={"fixture",reinterpret_cast<uint64_t>(memory.data()),0,64,64,64,128,384,512,32,
 funcs,1,relocs,7,symbols,7,nullptr,0,nullptr,0};
 nx::HleRegistrar hle("native_hle",native_hle);const nx::ModuleInfo* mods[]={&module};nx::load_modules(mods,1,path.string());
 auto slot=[&](size_t off){uint64_t v;std::memcpy(&v,memory.data()+off,8);return v;};
 check(slot(128)==0);check(slot(136)==0);check(slot(144)==0);check(slot(176)==8);
 check(slot(152)!=0);check(slot(160)!=0);check(slot(168)==module.base+4);
 nx::CPU c{};nx::call(c,slot(160));check(c.x[0]==77);nx::call(c,slot(168));check(c.x[0]==99);
 check(focus_calls==2);
 if(const auto* value=std::getenv("NX_DISPATCH_BENCH")){
  const auto count=std::strtoull(value,nullptr,10);check(count>0&&count<=100000000);
  for(const auto target:{slot(168),slot(160)}){
   const auto before=focus_calls;c.x[1]=0x12345678;
   const auto begin=std::chrono::steady_clock::now();
   for(uint64_t i=0;i<count;++i)nx::call(c,target);
   const auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-begin).count();
   check(focus_calls-before==count);check(c.x[1]==0x12345678);check(c.x[0]==(target==slot(168)?99:77));
   std::cout<<"dispatch_bench "<<(target==slot(168)?"compiled":"hle")<<" calls="<<count<<" ns_per_call="<<double(ns)/count<<'\n';
  }
 }
 if(std::getenv("NX_CPU_CALL_PROFILE")){
  for(unsigned count=0;count<4093*8;++count){if(count==4093*7)nx::g_frame=120;nx::call(c,slot(168));}
  check(c.x[0]==99);
 }
 bool rejected=false;try{nx::call(c,slot(152));}catch(const FatalExit&){rejected=true;}check(rejected);
 std::cout<<"loader_symbols checks="<<checks<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
