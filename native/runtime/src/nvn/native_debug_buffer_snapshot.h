// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn_vk.h"

namespace nx::nvn {
// Diagnostic only: copy a checked, bound GPU buffer into fence-retired readback.
bool debug_buffer_snapshot(VkCommandBuffer command, const VkDescriptorBufferInfo& source, uint64_t tag);
}
