// SPDX-License-Identifier: GPL-3.0-or-later
#include "vi_state.h"
#include "platform.h"
#include <nx/runtime.h>
#include <array>
#include <iostream>
#include <stdexcept>
#include "win_compat.h"
namespace {HWND window{};alignas(16)std::array<uint8_t,512> backing{};size_t cursor=0;}
namespace nx {uint64_t kernel_alloc(uint64_t n,uint64_t a){cursor=(cursor+a-1)&~size_t(a-1);if(n>backing.size()-cursor)throw std::runtime_error("test extent");auto out=reinterpret_cast<uint64_t>(backing.data()+cursor);cursor+=size_t(n);return out;}}
namespace nx::plat {void* create_window(){return window;}uint64_t window_generation(){return 1;}}
int main(){try{
 unsigned n=0;auto check=[&](bool b){++n;if(!b)throw std::runtime_error("VI assertion");};auto reject=[&](auto fn){bool bad=false;try{fn();}catch(const std::exception&){bad=true;}check(bad);};
 reject([]{nx::native_vi::open_display();});
 WNDCLASSW cls{};cls.lpfnWndProc=DefWindowProcW;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"Mk8NativeViTest";RegisterClassW(&cls);window=CreateWindowExW(WS_EX_NOACTIVATE,cls.lpszClassName,L"owned VI fixture",WS_POPUP,0,0,16,16,nullptr,nullptr,cls.hInstance,nullptr);check(window!=nullptr);
 nx::native_vi::initialize();auto display=nx::native_vi::open_display();check(display!=0&&nx::native_vi::display_valid(display));check(nx::native_vi::open_display()==display);
 reject([&]{nx::native_vi::create_layer(display+1);});auto layer=nx::native_vi::create_layer(display);check(layer!=0&&layer!=display);check(nx::native_vi::native_window(layer)==window);
 reject([&]{nx::native_vi::create_layer(display);});reject([&]{nx::native_vi::native_window(layer+1);});reject([&]{nx::native_vi::set_scaling(layer,4);});
 nx::native_vi::set_scaling(layer,2);check(nx::native_vi::scaling_mode()==2);reject([&]{nx::native_vi::close_display(display);});
 nx::native_vi::close_layer(layer);check(nx::native_vi::scaling_mode()==0);reject([&]{nx::native_vi::native_window(layer);});
 nx::native_vi::close_display(display);check(!nx::native_vi::display_valid(display));DestroyWindow(window);
 std::cout<<"vi_state checks="<<n<<" PASS\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
