// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn_vk.h"
namespace nx::nvn {
bool native_conditional_target_valid(uint64_t address);
void native_conditional_prepare(VkCommandBuffer command, uint64_t address, uint32_t mode);
// Where no pass is open, before one begins: converts the conditions set from here to the next counter report or reset.
void native_conditional_ahead(VkCommandBuffer command);
void native_conditional_log();
void native_conditional_begin(VkCommandBuffer command);
void native_conditional_end(VkCommandBuffer command);
}
