// SPDX-License-Identifier: GPL-3.0-or-later
#include "module_init.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace{void compiled(nx::CPU&) {}}
int main(){try{
 unsigned checks=0;auto check=[&](bool b){++checks;if(!b)throw std::runtime_error("module init assertion");};
 std::array<uint8_t,512> bytes{};auto put=[&](size_t p,uint64_t v,unsigned n){for(unsigned i=0;i<n;++i)bytes[p+i]=uint8_t(v>>(8*i));};
 nx::FuncEntry entry{0x24,compiled};nx::ModuleInfo m{};m.base=reinterpret_cast<uint64_t>(bytes.data());m.text_size=64;m.data=128;m.data_size=384;m.funcs=&entry;m.func_count=1;
 auto reset=[&]{bytes.fill(0);put(4,64,4);put(64,0x30444f4d,4);put(68,64,4);put(128,12,8);put(136,0x24,8);};
 auto rejects=[&]{bool bad=false;try{nx::module_init_offset(m);}catch(const std::exception&){bad=true;}check(bad);};
 reset();check(nx::module_init_offset(m)==0x24);
 put(136,0x30,8);rejects();reset();put(136,0x25,8);rejects();reset();put(136,0x800,8);rejects();
 reset();put(64,0,4);rejects();reset();put(68,0xffffff80,4);rejects();reset();put(4,510,4);rejects();
 reset();put(144,12,8);put(152,0x24,8);rejects();reset();put(128,0,8);check(nx::module_init_offset(m)==0);
 reset();for(size_t i=144;i<bytes.size();i+=16)put(i,5,8);rejects();reset();entry.fn=nullptr;rejects();entry.fn=compiled;
 std::cout<<"module_init checks="<<checks<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
