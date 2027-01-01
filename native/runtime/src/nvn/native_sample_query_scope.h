// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn_vk.h"
namespace nx::nvn {
void native_counter_end_render_pass(VkCommandBuffer);
void native_counter_before_helper_draw(VkCommandBuffer);
void native_counter_log_queries(uint64_t frames);
}
