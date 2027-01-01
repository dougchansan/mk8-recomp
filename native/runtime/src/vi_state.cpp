// SPDX-License-Identifier: GPL-3.0-or-later
#include "vi_state.h"
#include "platform.h"
#include <nx/runtime.h>
#include <mutex>
#include <stdexcept>
#include "win_compat.h"
namespace nx::native_vi {
namespace {
std::mutex lock;bool initialized=false;uint64_t display{},layer{},generation{};HWND window{};uint32_t mode{};
bool live(){DWORD owner=0;return window&&IsWindow(window)&&GetWindowThreadProcessId(window,&owner)&&owner==GetCurrentProcessId()&&generation==plat::window_generation();}
void require(bool b){if(!b)throw std::runtime_error("invalid or retired owned VI object");}
}
void initialize(){std::lock_guard guard(lock);initialized=true;}
uint64_t open_display(){std::lock_guard guard(lock);require(initialized);if(display){require(live());return display;}window=static_cast<HWND>(plat::create_window());generation=plat::window_generation();require(live());display=kernel_alloc(64,16);return display;}
uint64_t create_layer(uint64_t parent){std::lock_guard guard(lock);require(display&&parent==display&&live());if(layer)throw std::runtime_error("multiple native layers are not supported");layer=kernel_alloc(64,16);mode=0;return layer;}
void* native_window(uint64_t key){std::lock_guard guard(lock);require(layer&&key==layer&&live());return window;}
void set_scaling(uint64_t key,uint32_t requested){std::lock_guard guard(lock);require(layer&&key==layer&&live());if(requested!=2)throw std::runtime_error("native VI supports ScaleToWindow only");const auto* pass=std::getenv("NX_PRESENT_PASS");if(pass&&*pass=='1')throw std::runtime_error("ScaleToWindow requires the native blit presentation path");mode=2;}
uint32_t scaling_mode(){std::lock_guard guard(lock);return mode;}
bool display_valid(uint64_t key){std::lock_guard guard(lock);return display&&key==display&&live();}
void close_layer(uint64_t key){std::lock_guard guard(lock);require(layer&&key==layer);layer=0;mode=0;}
void close_display(uint64_t key){std::lock_guard guard(lock);require(display&&key==display&&!layer);display=0;window=nullptr;generation=0;}
}
