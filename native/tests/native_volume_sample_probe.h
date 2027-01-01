// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/nvn_draw_state.h"
#include <cmath>
template<class Check> void native_volume_sample_probe(uint64_t texture,Check check,uint32_t extent=4,float high_blue=141.0f/255.0f){
 using namespace nx;using namespace nx::nvn;
 // Authored SPIR-V: two explicit-LOD sampler3D lookups at the centers of z=0 and z=3.
 const uint32_t code[]={ 0x07230203u,0x00010000u,0x00000000u,0x00000020u,0x00000000u,0x00020011u,0x00000001u,0x0003000eu,
 0x00000000u,0x00000001u,0x0005000fu,0x00000005u,0x00000019u,0x6e69616du,0x00000000u,0x00060010u,
 0x00000019u,0x00000011u,0x00000001u,0x00000001u,0x00000001u,0x00040047u,0x00000009u,0x00000022u,
 0x00000000u,0x00040047u,0x00000009u,0x00000021u,0x00000000u,0x00040047u,0x00000011u,0x00000022u,
 0x00000000u,0x00040047u,0x00000011u,0x00000021u,0x00000001u,0x00040047u,0x0000000du,0x00000006u,
 0x00000010u,0x00030047u,0x0000000fu,0x00000003u,0x00050048u,0x0000000fu,0x00000000u,0x00000023u,
 0x00000000u,0x00020013u,0x00000001u,0x00030021u,0x00000002u,0x00000001u,0x00030016u,0x00000003u,
 0x00000020u,0x00040017u,0x00000004u,0x00000003u,0x00000004u,0x00040017u,0x00000005u,0x00000003u,
 0x00000003u,0x00090019u,0x00000006u,0x00000003u,0x00000002u,0x00000000u,0x00000000u,0x00000000u,
 0x00000001u,0x00000000u,0x0003001bu,0x00000007u,0x00000006u,0x00040020u,0x00000008u,0x00000000u,
 0x00000007u,0x0004003bu,0x00000008u,0x00000009u,0x00000000u,0x00040015u,0x0000000au,0x00000020u,
 0x00000000u,0x0004002bu,0x0000000au,0x0000000bu,0x00000000u,0x0004002bu,0x0000000au,0x0000000cu,
 0x00000001u,0x0004002bu,0x0000000au,0x0000000eu,0x00000002u,0x0004001cu,0x0000000du,0x00000004u,
 0x0000000eu,0x0003001eu,0x0000000fu,0x0000000du,0x00040020u,0x00000010u,0x00000002u,0x0000000fu,
 0x0004003bu,0x00000010u,0x00000011u,0x00000002u,0x00040020u,0x00000012u,0x00000002u,0x00000004u,
 0x0004002bu,0x00000003u,0x00000013u,0x3e000000u,0x0004002bu,0x00000003u,0x00000015u,0x3f600000u,
 0x0004002bu,0x00000003u,0x00000016u,0x00000000u,0x0006002cu,0x00000005u,0x00000017u,0x00000013u,
 0x00000013u,0x00000013u,0x0006002cu,0x00000005u,0x00000018u,0x00000013u,0x00000013u,0x00000015u,
 0x00050036u,0x00000001u,0x00000019u,0x00000000u,0x00000002u,0x000200f8u,0x0000001au,0x0004003du,
 0x00000007u,0x0000001bu,0x00000009u,0x00070058u,0x00000004u,0x0000001cu,0x0000001bu,0x00000017u,
 0x00000002u,0x00000016u,0x00070058u,0x00000004u,0x0000001du,0x0000001bu,0x00000018u,0x00000002u,
 0x00000016u,0x00060041u,0x00000012u,0x0000001eu,0x00000011u,0x0000000bu,0x0000000bu,0x0003003eu,
 0x0000001eu,0x0000001cu,0x00060041u,0x00000012u,0x0000001fu,0x00000011u,0x0000000bu,0x0000000cu,
 0x0003003eu,0x0000001fu,0x0000001du,0x000100fdu,0x00010038u};
 const auto device=vk_device();std::lock_guard lock(gpu_lock());auto command=frame_begin(false);auto* image=ensure_contents(command,texture);check(image&&image->view_type==VK_IMAGE_VIEW_TYPE_3D&&image->width==extent&&image->height==extent&&image->depth==extent);transition(command,*image,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
 VkSamplerCreateInfo sampler_info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};sampler_info.magFilter=sampler_info.minFilter=VK_FILTER_NEAREST;sampler_info.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;sampler_info.addressModeU=sampler_info.addressModeV=sampler_info.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;sampler_info.maxAnisotropy=1;
 VkSampler sampler=VK_NULL_HANDLE;check(vk::p_vkCreateSampler(device,&sampler_info,nullptr,&sampler)==VK_SUCCESS);
 VkDescriptorSetLayoutBinding bindings[2]={{0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr},{1,VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1,VK_SHADER_STAGE_COMPUTE_BIT,nullptr}};VkDescriptorSetLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};layout_info.bindingCount=2;layout_info.pBindings=bindings;VkDescriptorSetLayout layout=VK_NULL_HANDLE;check(vk::p_vkCreateDescriptorSetLayout(device,&layout_info,nullptr,&layout)==VK_SUCCESS);
 VkPipelineLayoutCreateInfo pipeline_layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};pipeline_layout_info.setLayoutCount=1;pipeline_layout_info.pSetLayouts=&layout;VkPipelineLayout pipeline_layout=VK_NULL_HANDLE;check(vk::p_vkCreatePipelineLayout(device,&pipeline_layout_info,nullptr,&pipeline_layout)==VK_SUCCESS);
 VkShaderModuleCreateInfo module_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};module_info.codeSize=sizeof code;module_info.pCode=code;VkShaderModule module=VK_NULL_HANDLE;check(vk::p_vkCreateShaderModule(device,&module_info,nullptr,&module)==VK_SUCCESS);
 VkComputePipelineCreateInfo pipeline_info{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};pipeline_info.stage={VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};pipeline_info.stage.stage=VK_SHADER_STAGE_COMPUTE_BIT;pipeline_info.stage.module=module;pipeline_info.stage.pName="main";pipeline_info.layout=pipeline_layout;VkPipeline pipeline=VK_NULL_HANDLE;check(vk::p_vkCreateComputePipelines(device,VK_NULL_HANDLE,1,&pipeline_info,nullptr,&pipeline)==VK_SUCCESS);
 auto output=upload_alloc(32,256);std::memset(output.ptr,0xcc,32);const auto set=descriptor_set(layout);VkDescriptorImageInfo sampled{sampler,image->view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};VkDescriptorBufferInfo buffer{output.buffer,output.offset,32};VkWriteDescriptorSet writes[2]{};for(auto& write:writes){write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;write.dstSet=set;write.descriptorCount=1;}writes[0].dstBinding=0;writes[0].descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;writes[0].pImageInfo=&sampled;writes[1].dstBinding=1;writes[1].descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;writes[1].pBufferInfo=&buffer;vk::p_vkUpdateDescriptorSets(device,2,writes,0,nullptr);vk::p_vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline);vk::p_vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_COMPUTE,pipeline_layout,0,1,&set,0,nullptr);vk::p_vkCmdDispatch(command,1,1,1);
 VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};barrier.srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_HOST_READ_BIT;barrier.srcQueueFamilyIndex=barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.buffer=output.buffer;barrier.offset=output.offset;barrier.size=32;vk::p_vkCmdPipelineBarrier(command,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,0,nullptr,1,&barrier,0,nullptr);frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);
 float actual[8];std::memcpy(actual,output.ptr,sizeof actual);const float expected[8]={0,0,0,1,0,0,high_blue,1};for(unsigned n=0;n<8;++n)check(std::isfinite(actual[n])&&std::fabs(actual[n]-expected[n])<1e-6f);
 vk::p_vkDestroyPipeline(device,pipeline,nullptr);vk::p_vkDestroyShaderModule(device,module,nullptr);vk::p_vkDestroyPipelineLayout(device,pipeline_layout,nullptr);vk::p_vkDestroyDescriptorSetLayout(device,layout,nullptr);vk::p_vkDestroySampler(device,sampler,nullptr);
}
