// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn_vk.h"
#include <cstdlib>
#include <cstdint>
namespace nx::nvn {
inline void readback_host_barrier(VkCommandBuffer command,VkBuffer buffer) {
 VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
 barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;
 barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
 barrier.buffer=buffer;barrier.size=VK_WHOLE_SIZE;
 vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);
}
inline uint32_t cached_coherent_readback_type(const VkPhysicalDeviceMemoryProperties& properties,uint32_t bits) {
 constexpr auto required=VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT|VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
 for(uint32_t i=0;i<properties.memoryTypeCount;++i)
  if((bits&(1u<<i))&&(properties.memoryTypes[i].propertyFlags&required)==required)return i;
 return UINT32_MAX;
}
inline uint32_t readback_memory_type(uint32_t bits) {
 static const bool cached=[] {const char* e=std::getenv("NX_CACHED_READBACK");return !e||e[0]!='0';}();
 if(cached) {
  VkPhysicalDeviceMemoryProperties properties{};
  vk::p_vkGetPhysicalDeviceMemoryProperties(vk_physical(),&properties);
  const auto selected=cached_coherent_readback_type(properties,bits);
  if(selected!=UINT32_MAX)return selected;
 }
 // Coherence remains mandatory, so no new flush/invalidate requirement exists.
 return memory_type(bits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
}
}
