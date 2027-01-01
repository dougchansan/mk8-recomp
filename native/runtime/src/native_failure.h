// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <nx/runtime.h>
namespace nx {
CPU* try_current_cpu() noexcept;
namespace plat {
void install_failure_handlers();
[[noreturn]] void report_current_exception();
}
}
