// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "ipc.h"
#include <functional>
namespace nx {
void mk8_bind_display(void* window,uint64_t generation);
uint32_t mk8_prepare_focus(IpcCtx&);
void mk8_focus_gate();
void mk8_observe_display();
uint8_t mk8_logical_focus();
void mk8_focus_notification(std::function<void()>);
// A system screen that covered the game has closed: report the focus state again.
void mk8_applet_closed();
struct Mk8FocusSnapshot{bool configured;bool notify;bool background;bool suspend;bool out_of_focus;};
Mk8FocusSnapshot mk8_focus_snapshot();
}
