// SPDX-License-Identifier: GPL-3.0-or-later
// Pictures shown at even times by a thread of their own (nvn_pacer.cpp). Used with in-between frames only.
#pragma once
#include "nvn_vk.h"

namespace nx::nvn::pacer {
void install();  // once the device's functions are loaded: queue calls from now on are serialized
VkResult acquire(VkDevice device, VkSwapchainKHR swapchain, VkSemaphore semaphore, uint32_t* image);
// `drawn` is signaled when the image is ready. `step`: ns after the picture before it (0: at once).
void present(VkQueue queue, VkSwapchainKHR swapchain, uint32_t image, VkSemaphore drawn, uint64_t step);
uint32_t most_waiting();  // pictures handed over and not shown, at most: NX_PICTURES_WAIT, else those of a step
void drain();             // until all handed over are shown: before a swapchain or surface goes
void log_state(const char* when);  // a fence did not signal: where the submits are
uint32_t lost_waits_for_probe(VkDevice device, VkQueue queue, uint32_t rounds, bool unguarded);  // tests
VkResult take_result();   // of the presents since the last call: the last that was not VK_SUCCESS
}  // namespace nx::nvn::pacer
