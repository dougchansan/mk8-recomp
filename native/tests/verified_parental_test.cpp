// SPDX-License-Identifier: GPL-3.0-or-later
#include "mk8_verified_services.h"
#include "verified_services/services/addon_content.h"
#include <nx/game.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include "win_compat.h"
namespace nx {
const game::Info game::kInfo={"test","test",7,"test","."};
void log(const char*,...){}[[noreturn]]void fatal(const char*,...){throw std::runtime_error("fatal");}
uint32_t Service::handle(IpcCtx&){throw std::runtime_error("unsupported");}
}
int main(){try{
 unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("parental bridge assertion");};
 std::vector<uint8_t> bytes(192);auto put=[&](size_t p,uint64_t value,unsigned count){for(unsigned i=0;i<count;++i)bytes[p+i]=uint8_t(value>>(8*i));};
 put(0,0x4154454d,4);put(0x70,0x80,4);put(0x74,0x40,4);put(0x80,0x30494341,4);put(0x90,7,8);
 const auto file=std::filesystem::current_path()/"authored-parental.npdm";
 auto install=[&]{std::ofstream f(file,std::ios::binary);f.write(reinterpret_cast<const char*>(bytes.data()),bytes.size());f.close();auto digest=native_services::HashProgramMetadata(bytes);std::string hex;for(auto v:digest){hex+="0123456789abcdef"[v>>4];hex+="0123456789abcdef"[v&15];}_putenv_s("NX_NPDM",file.string().c_str());_putenv_s("NX_NPDM_SHA256",hex.c_str());};install();
 auto manager=nx::mk8_verified_parental("pctl");uint8_t body[8]={};nx::IpcCtx create;create.cmd=1;create.send_pid=true;create.domain_payload=true;create.in=body;create.in_size=8;create.pid=0xdeadbeef;
 check(manager->handle(create)==0);check(create.out_objects.size()==1);check(create.validate_reply());auto child=create.out_objects[0];
 nx::IpcCtx init;init.cmd=1;init.domain_payload=true;bool rejected=false;try{child->handle(init);}catch(const std::exception&){rejected=true;}check(rejected);create.commit_reply();
 nx::IpcCtx ready;ready.cmd=1;ready.domain_payload=true;check(child->handle(ready)==0);check(ready.validate_reply());ready.commit_reply();
 nx::IpcCtx status;status.cmd=1031;status.domain_payload=true;check(child->handle(status)==0&&status.out.size()==1&&status.out[0]==0);check(status.validate_reply());status.commit_reply();
 for(auto name:{"pctl:s","pctl:a","pctl:r"}){
  auto restricted=nx::mk8_verified_parental(name);nx::IpcCtx open;open.cmd=1;open.send_pid=true;open.domain_payload=true;open.in=body;open.in_size=8;
  check(restricted->handle(open)==0&&open.out_objects.size()==1);check(open.validate_reply());open.commit_reply();
  nx::IpcCtx denied;denied.cmd=1;denied.domain_payload=true;check(open.out_objects[0]->handle(denied)==0x1068e);check(denied.commit_error_reply&&denied.validate_reply());denied.commit_reply();
  nx::IpcCtx automatic;automatic.cmd=0;automatic.send_pid=true;automatic.domain_payload=true;automatic.in=body;automatic.in_size=8;
  check(restricted->handle(automatic)==0x1068e&&automatic.out_objects.empty());check(automatic.validate_reply());automatic.commit_reply();
 }
 _putenv_s("NX_NPDM_SHA256",std::string(64,'0').c_str());rejected=false;try{nx::mk8_verified_parental("pctl");}catch(const std::exception&){rejected=true;}check(rejected);
 put(0x90,8,8);install();rejected=false;try{nx::mk8_verified_parental("pctl");}catch(const std::exception&){rejected=true;}check(rejected);
 std::cout<<"verified_parental checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
