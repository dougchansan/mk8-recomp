// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace nx::nvn {
bool native_device_alive(uint64_t);
bool initialize_native_device(uint64_t,uint32_t flags);
void finalize_native_device(uint64_t);
}
