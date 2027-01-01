// SPDX-License-Identifier: GPL-3.0-or-later
#include "mk8_window_controller.h"
#include "platform.h"
#include "win_compat.h"
#include <iostream>
#include <stdexcept>
namespace {HWND current{};uint64_t generation=1;}
namespace nx::plat {void* create_window(){return current;}uint64_t window_generation(){return generation;}}
namespace nx {void mk8_bind_display(void*,uint64_t){}void log(const char*,...){}[[noreturn]]void fatal(const char*,...){throw std::runtime_error("fatal");}uint32_t Service::handle(IpcCtx&){throw std::runtime_error("unsupported");}}
int main(){try{
 unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("window assertion");};
 WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"Mk8NativeRightsTest";RegisterClassW(&cls);
 current=CreateWindowW(cls.lpszClassName,L"owned hidden fixture",WS_OVERLAPPEDWINDOW,0,0,16,16,nullptr,nullptr,cls.hInstance,nullptr);check(current!=nullptr);check(!IsWindowVisible(current));
 auto service=nx::mk8_window_controller();nx::IpcCtx id;id.cmd=1;check(service->handle(id)==0&&id.out.size()==8);uint64_t value=0;std::memcpy(&value,id.out.data(),8);check(value==GetCurrentProcessId());
 nx::IpcCtx acquire;acquire.cmd=10;check(service->handle(acquire)==0);check(bool(acquire.validate_reply)&&bool(acquire.commit_reply));check(acquire.validate_reply());acquire.commit_reply();
 nx::IpcCtx malformed;malformed.cmd=10;malformed.b.push_back({0x1000,16});check(service->handle(malformed)!=0);check(!malformed.commit_reply);
 ++generation;check(!acquire.validate_reply());bool rejected=false;try{acquire.commit_reply();}catch(const std::exception&){rejected=true;}check(rejected);--generation;
 DestroyWindow(current);check(!acquire.validate_reply());check(service->handle(acquire)!=0);
 current=GetDesktopWindow();auto foreign=nx::mk8_window_controller();nx::IpcCtx request;request.cmd=10;check(foreign->handle(request)!=0);
 std::cout<<"window_controller checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
