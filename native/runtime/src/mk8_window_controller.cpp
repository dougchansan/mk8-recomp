// SPDX-License-Identifier: GPL-3.0-or-later
#include "mk8_window_controller.h"
#include "platform.h"
#include "mk8_focus_policy.h"
#include "win_compat.h"
#include <algorithm>
namespace nx {
namespace {
struct WindowController final:Service {
 WindowController():Service("IWindowController"){}
 HWND window{};DWORD process=GetCurrentProcessId();uint64_t generation{};bool acquired=false;
 bool valid()const {DWORD owner=0;return window&&IsWindow(window)&&GetWindowThreadProcessId(window,&owner)&&owner==process&&process==GetCurrentProcessId()&&generation==plat::window_generation();}
 uint32_t handle(IpcCtx& c)override {
  if(c.cmd!=1&&c.cmd!=10)return Service::handle(c);
  log("am: native window request command=%u body=%llu descriptors=%llu/%llu/%llu/%llu pid=%llu",c.cmd,(unsigned long long)c.in_size,(unsigned long long)c.a.size(),(unsigned long long)c.b.size(),(unsigned long long)c.x.size(),(unsigned long long)c.c.size(),(unsigned long long)c.pid);
  if(c.in_size>8||!c.a.empty()||!c.b.empty()||!c.x.empty()||!c.c.empty()||!c.in_copy.empty()||!c.in_move.empty()||!c.in_objects.empty()||c.pid)
   return 0xE401;
  if(c.in_size&&(!c.in||std::any_of(c.in,c.in+c.in_size,[](uint8_t b){return b!=0;})))return 0xE401;
  if(c.cmd==1){c.push<uint64_t>(process);return 0;}
  if(!window){window=static_cast<HWND>(plat::create_window());generation=plat::window_generation();}
  if(!valid())return 0xE401;
  auto self=std::static_pointer_cast<WindowController>(shared_from_this());
  c.validate_reply=[self]{return self->valid();};
  c.commit_reply=[self]{if(!self->valid())fatal("native window lease lost after response write");self->acquired=true;mk8_bind_display(self->window,self->generation);log("am: native window rights committed process=%lu generation=%llu",self->process,(unsigned long long)self->generation);};
  return 0;
 }
};
}
std::shared_ptr<Service> mk8_window_controller(){return std::make_shared<WindowController>();}
}
