// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
namespace nx::native_vi {
void initialize();uint64_t open_display();uint64_t create_layer(uint64_t display);
void* native_window(uint64_t layer);void set_scaling(uint64_t layer,uint32_t mode);
uint32_t scaling_mode();bool display_valid(uint64_t display);
void close_layer(uint64_t layer);void close_display(uint64_t display);
}
