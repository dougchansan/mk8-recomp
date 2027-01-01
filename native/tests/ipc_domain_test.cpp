// SPDX-License-Identifier: GPL-3.0-or-later
#include "ipc.h"
#include <array>
#include <iostream>
#include <stdexcept>
namespace {std::map<uint32_t,std::shared_ptr<nx::KObject>> handles;uint32_t next=1;}
namespace nx {
std::shared_ptr<KProcess> current_process(){static auto process=std::make_shared<KProcess>(0x1234);return process;}
bool g_trace=false;void log(const char*,...){}[[noreturn]]void fatal(const char*,...){throw std::runtime_error("fatal");}
uint32_t handle_add(std::shared_ptr<KObject> h){auto id=next++;handles.emplace(id,std::move(h));return id;}
std::shared_ptr<KObject> handle_get(uint32_t id){auto it=handles.find(id);return it==handles.end()?nullptr:it->second;}
void handle_close(uint32_t id){handles.erase(id);}
uint64_t kernel_alloc(uint64_t,uint64_t){throw std::runtime_error("unused allocation");}
bool commit(uint64_t,uint64_t){return false;}void vm_set(uint64_t,uint64_t,uint32_t,uint32_t){}
}
int main(){try{
 unsigned checks=0;auto check=[&](bool b){++checks;if(!b)throw std::runtime_error("IPC domain assertion");};
 alignas(16) std::array<uint32_t,64> words{};nx::CPU cpu{};unsigned commits=0;bool reply_seen=false;
 auto service=std::make_shared<nx::Service>("authored");
 service->cmds[10]=[&](nx::IpcCtx& c){check(c.in_size==0);c.validate_reply=[]{return true;};c.commit_reply=[&]{++commits;reply_seen=words[8]==0x4f434653&&words[10]==0;};return 0u;};
 service->cmds[11]=[&](nx::IpcCtx& c){c.validate_reply=[]{return false;};c.commit_reply=[&]{++commits;};return 0u;};
 service->cmds[12]=[&](nx::IpcCtx& c){c.commit_reply=[&]{++commits;};return 0xe401u;};
 service->cmds[13]=[&](nx::IpcCtx& c){check(c.in_size==8);check(c.arg<uint64_t>(0)==0x123456789abcdef0ull);return 0u;};
 service->cmds[14]=[&](nx::IpcCtx& c){check(c.send_pid&&c.pid==nx::current_process()->id);check(c.in_size==0);return 0u;};
 nx::register_service("authored",[&]{return service;});uint64_t handle=0;check(nx::ipc_connect("authored",&handle)==0);
 auto request=[&]{return nx::ipc_request(cpu,handle,reinterpret_cast<uint64_t>(words.data()),sizeof(words));};
 words[0]=4;words[1]=8u|0x80000000u;words[2]=1;words[3]=0xdeadbeef;words[4]=0xfeedface;words[8]=0x49434653;words[10]=14;check(request()==0);words.fill(0);
 words[0]=5;words[1]=8;words[4]=0x49434653;check(request()==0);auto object=words[8];check(object==1);
 auto domain=[&](unsigned cmd,unsigned size=16){words.fill(0xa5a5a5a5);words[0]=4;words[1]=14;words[2]=words[3]=0;words[4]=1|(size<<16);words[5]=object;words[6]=words[7]=0;words[8]=0x49434653;words[9]=0;words[10]=cmd;words[11]=0;};
 domain(10);check(request()==0);check(commits==1&&reply_seen);
 domain(11);auto before=words;bool rejected=false;try{request();}catch(const std::exception&){rejected=true;}check(rejected&&words==before&&commits==1);
 domain(12);check(request()==0);check(words[10]==0xe401&&commits==1);
 domain(13,24);words[12]=0x9abcdef0;words[13]=0x12345678;check(request()==0);
 domain(10,15);before=words;rejected=false;try{request();}catch(const std::exception&){rejected=true;}check(rejected&&words==before);
 domain(10,200);before=words;rejected=false;try{request();}catch(const std::exception&){rejected=true;}check(rejected&&words==before);
 std::cout<<"ipc_domain checks="<<checks<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
