// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn_vk.h"
#include "native_counter_clock.h"

namespace nx::nvn {
void native_counter_frame_begin(uint32_t slot,VkCommandBuffer command);
void native_counter_part_begin(VkCommandBuffer command);
// guaranteed_retirement is only set when existing frame fences complete before
// any later replay can observe the counter. Other parts keep GPU resolution.
void native_counter_part_end(VkCommandBuffer command,bool guaranteed_retirement=false);
void native_counter_retired(uint32_t slot,uint32_t queued_parts);
bool native_counter_requires_wait();
bool native_counter_target_valid(uint64_t address);
void native_counter_settle(VkCommandBuffer command);  // the reports kept for later are written (NX_COUNTER_BATCH)
void native_counter_reset(VkCommandBuffer command,uint32_t type);
void native_counter_report(VkCommandBuffer command,uint32_t type,uint64_t address);
uint32_t native_counter_draw_begin(VkCommandBuffer command);
void native_counter_draw_end(VkCommandBuffer command,uint32_t query);
uint64_t native_counter_current_ns();
void native_counter_release();
}
