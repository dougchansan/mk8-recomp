// SPDX-License-Identifier: GPL-3.0-or-later
// Optional owner-input probe. Executes compiled SDK verification, not title entry.
#include <nx/runtime.h>
#include "kernel.h"
#include "compiled_callback.h"
#include "native_mii/random.h"
#include <iostream>
#include <map>
#include <cstring>
extern const nx::ModuleInfo nx_module_main,nx_module_sdk,nx_module_subsdk0;
int main(int argc,char** argv){try{
 if(argc!=2)throw std::invalid_argument("supply matching private analysis image directory");
 nx::memory_init();const nx::ModuleInfo* modules[]={&nx_module_main,&nx_module_sdk,&nx_module_subsdk0};nx::load_modules(modules,3,argv[1]);
 const auto verifier=nx::find_symbol("_ZNK2nn3mii6detail11CharInfoRaw6VerifyEv");if(!nx::compiled_callback_target(verifier)||verifier>=nx::kThunkBase)throw std::runtime_error("compiled SDK Mii verifier unavailable");
 const auto constructor=nx::find_symbol("_ZN2nn3mii21ParamCharInfoAccessorC1ERKNS0_8CharInfoE"),accessor_valid=nx::find_symbol("_ZNK2nn3mii21ParamCharInfoAccessor7IsValidEv");if(!nx::compiled_callback_target(constructor)||!nx::compiled_callback_target(accessor_valid))throw std::runtime_error("compiled parameter accessor unavailable");const auto accessor=nx::kernel_alloc(0x100,16);nx::vm_set(accessor,0x100,nx::kMemHeap,3);
 const auto storage=nx::kernel_alloc(sizeof(nx::mii::CharInfo),16),stack=nx::kernel_alloc(0x10000,16);nx::vm_set(storage,sizeof(nx::mii::CharInfo),nx::kMemHeap,3);nx::vm_set(stack,0x10000,nx::kMemHeap,3);
 auto verify=[&](const nx::mii::CharInfo& info){std::memcpy(reinterpret_cast<void*>(storage),&info,sizeof info);nx::CPU cpu{};cpu.x[0]=storage;cpu.x[31]=stack+0x10000;nx::call(cpu,verifier);return uint32_t(cpu.x[0]);};
 unsigned total=0,accepted=0,param_accepted=0;std::map<uint32_t,unsigned> rejected;std::array<uint8_t,16> id{};id[0]=1;
 for(unsigned age=0;age<4;++age)for(unsigned gender=0;gender<3;++gender)for(unsigned race=0;race<4;++race)for(uint64_t seed=0;seed<128;++seed){auto info=nx::mii::build_random(age,gender,race,seed,id);const auto code=verify(info);++total;if(code)++rejected[code];else ++accepted;nx::CPU parameter{};parameter.x[0]=accessor;parameter.x[1]=storage;parameter.x[31]=stack+0x10000;nx::call(parameter,constructor);parameter.x[0]=accessor;nx::call(parameter,accessor_valid);if(parameter.x[0]&1)++param_accepted;}
 unsigned defaults_accepted=0;for(unsigned index=0;index<6;++index){auto info=nx::mii::build_default(index,id);const auto raw=verify(info);nx::CPU parameter{};parameter.x[0]=accessor;parameter.x[1]=storage;parameter.x[31]=stack+0x10000;nx::call(parameter,constructor);parameter.x[0]=accessor;nx::call(parameter,accessor_valid);if(raw==0&&(parameter.x[0]&1))++defaults_accepted;}
 auto bad=nx::mii::build_random(0,0,0,0,id);bad.gender=nx::mii::Gender(3);const bool invalid_rejected=verify(bad)!=0;
 std::cout<<"compiled_sdk_mii total="<<total<<" accepted="<<accepted<<" parameter_accessor_accepted="<<param_accepted<<" defaults_accepted="<<defaults_accepted<<" invalid_rejected="<<invalid_rejected<<" title_entry_executed=0 GPU_initialized=0\n";
 for(const auto& [code,count]:rejected)std::cout<<"SDK validation code="<<code<<" rejected="<<count<<"\n";
 return accepted==total&&param_accepted==total&&defaults_accepted==6&&invalid_rejected?0:1;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
