// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "nvn/native_conditional.h"
#include "nvn/native_counters.h"
#include "nvn/nvn_draw_state.h"
#include <array>
#include <cstring>
#include <stdexcept>

namespace nx::nvn {
void gpu_submit(const std::vector<std::shared_ptr<CmdList>>&, std::shared_ptr<const DeferredValues>);
VkQueue vk_queue();
uint32_t vk_queue_family();
}

template<class Check> void native_conditional_probe(uint64_t device, Check check, bool synchronous_only = false) {
    using namespace nx;
    using namespace nx::nvn;
    check(vk_conditional_rendering());
    auto alloc = [](uint64_t size) {
        const auto address = kernel_alloc(size, 4096);
        vm_set(address, size, kMemHeap, 3);
        return address;
    };
    const auto memory = alloc(4096), pool_key = alloc(256), command_key = alloc(256), control = alloc(4096);
    const auto texture_key = alloc(256), depth_key = alloc(256);
    auto& pool = make<MemoryPool>(pool_key);
    pool.memory = memory; pool.size = 4096; pool.gpu = gpu_alloc(4096); pool_register(&pool);
    auto& texture = make<Texture>(texture_key);
    texture.target = 1; texture.width = texture.height = 4; texture.depth = texture.levels = 1; texture.format = 0x25;
    auto& depth = make<Texture>(depth_key);
    depth.target = 1; depth.width = depth.height = 4; depth.depth = depth.levels = 1; depth.format = 0x34;
    Targets targets{}; targets.color_count = 1; targets.colors[0] = texture_key;
    CPU api{};
    auto call = [&](const char* name) { auto function = hle_lookup(name); check(function != nullptr); function(api); };
    api.x[0] = command_key; api.x[1] = device; call("nvnCommandBufferInitialize"); check(api.x[0] == 1);
    api.x[0] = command_key; api.x[1] = pool_key; api.x[2] = 0; api.x[3] = 4096; call("nvnCommandBufferAddCommandMemory");
    api.x[0] = command_key; api.x[1] = control; api.x[2] = 4096; call("nvnCommandBufferAddControlMemory");
    auto record = [&](bool conditional, uint32_t mode, uint64_t address) {
        api.x[0] = command_key; call("nvnCommandBufferBeginRecording");
        api.x[0] = command_key; api.x[1] = mode; api.x[2] = address;
        call(conditional ? "nvnCommandBufferSetRenderEnableConditional" : "nvnCommandBufferSetRenderEnable");
        api.x[0] = command_key; call("nvnCommandBufferEndRecording");
        auto list = command_list(api.x[0]); check(bool(list)); return list;
    };
    const auto equal = record(true, 0, pool.gpu), unequal = record(true, 1, pool.gpu);
    check(equal->cmds.size() == 1 && equal->cmds[0].op == Cmd::SetRenderEnableConditional && equal->cmds[0].n == 0 && equal->cmds[0].a[0] == pool.gpu);
    check(unequal->cmds.size() == 1 && unequal->cmds[0].n == 1);
    check(record(true, 2, 0)->cmds.empty()); // Original SDK ignores unknown modes.
    const auto off = record(false, 0, 0), on = record(false, 2, 0);
    check(on->cmds.size() == 1 && on->cmds[0].n == 1); // SDK tests the whole low byte.
    for (auto address : {uint64_t(0), pool.gpu + 8, pool.gpu + 4080, uint64_t(0x12340)})
        check(!native_conditional_target_valid(address));
    vm_set(memory, 4096, kMemHeap, 1); check(native_conditional_target_valid(pool.gpu)); vm_set(memory, 4096, kMemHeap, 3);
    vm_set(memory, 4096, kMemHeap, 0); check(!native_conditional_target_valid(pool.gpu)); vm_set(memory, 4096, kMemHeap, 3);
    {
        const auto virtual_key=alloc(256);
        auto& virtual_pool=make<MemoryPool>(virtual_key);
        virtual_pool.size=4096;virtual_pool.gpu=gpu_alloc(4096);pool_register(&virtual_pool);
        virtual_pool.mappings[0]={pool_key,0,16};
        check(!native_conditional_target_valid(virtual_pool.gpu));
        virtual_pool.mappings[16]={pool_key,16,16};
        check(native_conditional_target_valid(virtual_pool.gpu));
        virtual_pool.mappings[16]={pool_key,64,16};
        check(!native_conditional_target_valid(virtual_pool.gpu));
        pool_unregister(&virtual_pool);destroy(virtual_key);
    }
    auto execute = [&](VkCommandBuffer command, const std::shared_ptr<CmdList>& list) {
        Targets ignored{}; replay_list(command, ignored, *list, 0);
    };
    auto initialize_blue = [&](VkCommandBuffer command, GpuImage& image) {
        transition(command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        VkClearColorValue blue{}; blue.float32[2] = blue.float32[3] = 1;
        VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk::p_vkCmdClearColorImage(command, image.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &blue, 1, &range);
        image.rendered = true;
    };
    // Synchronous gpu_submit does not initialize the pipelined frame ring. The
    // fixture's setup/readback transfers therefore own their command pool and fence.
    VkCommandPool transfer_pool=VK_NULL_HANDLE;VkCommandBuffer transfer_command=VK_NULL_HANDLE;
    VkFence transfer_fence=VK_NULL_HANDLE;VkBuffer transfer_buffer=VK_NULL_HANDLE;
    VkDeviceMemory transfer_memory=VK_NULL_HANDLE;uint8_t* transfer_pointer=nullptr;
    if(synchronous_only) {
        VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
        pool_info.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool_info.queueFamilyIndex=vk_queue_family();
        check(vk::p_vkCreateCommandPool(vk_device(),&pool_info,nullptr,&transfer_pool)==VK_SUCCESS);
        VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        allocate.commandPool=transfer_pool;allocate.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocate.commandBufferCount=1;
        check(vk::p_vkAllocateCommandBuffers(vk_device(),&allocate,&transfer_command)==VK_SUCCESS);
        VkFenceCreateInfo fence{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        check(vk::p_vkCreateFence(vk_device(),&fence,nullptr,&transfer_fence)==VK_SUCCESS);
        VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};buffer.size=64;buffer.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        check(vk::p_vkCreateBuffer(vk_device(),&buffer,nullptr,&transfer_buffer)==VK_SUCCESS);
        VkMemoryRequirements requirements{};vk::p_vkGetBufferMemoryRequirements(vk_device(),transfer_buffer,&requirements);
        VkMemoryAllocateInfo memory_info{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};memory_info.allocationSize=requirements.size;
        memory_info.memoryTypeIndex=memory_type(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        check(vk::p_vkAllocateMemory(vk_device(),&memory_info,nullptr,&transfer_memory)==VK_SUCCESS);
        check(vk::p_vkBindBufferMemory(vk_device(),transfer_buffer,transfer_memory,0)==VK_SUCCESS);
        void* mapped=nullptr;check(vk::p_vkMapMemory(vk_device(),transfer_memory,0,VK_WHOLE_SIZE,0,&mapped)==VK_SUCCESS);
        transfer_pointer=static_cast<uint8_t*>(mapped);
    }
    auto begin_transfer=[&] {
        if(!synchronous_only){auto command=frame_begin(false);clears_begin_submit();replay::written_reset();replay::dedup_reset();return command;}
        check(vk::p_vkResetCommandPool(vk_device(),transfer_pool,0)==VK_SUCCESS);
        VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(vk::p_vkBeginCommandBuffer(transfer_command,&begin)==VK_SUCCESS);return transfer_command;
    };
    auto end_transfer=[&](VkCommandBuffer command) {
        if(!synchronous_only){frame_submit(VK_NULL_HANDLE,VK_NULL_HANDLE,{},true);return;}
        check(vk::p_vkEndCommandBuffer(command)==VK_SUCCESS);
        check(vk::p_vkResetFences(vk_device(),1,&transfer_fence)==VK_SUCCESS);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};submit.commandBufferCount=1;submit.pCommandBuffers=&command;
        check(vk::p_vkQueueSubmit(vk_queue(),1,&submit,transfer_fence)==VK_SUCCESS);
        check(vk::p_vkWaitForFences(vk_device(),1,&transfer_fence,VK_TRUE,5000000000ull)==VK_SUCCESS);
    };
    auto copy_image = [&](VkCommandBuffer command, GpuImage& image) {
        const auto result = synchronous_only ? Upload{transfer_buffer,0,transfer_pointer} : upload_alloc(64, 16);
        std::memset(result.ptr,0xcd,64);
        transition(command, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        VkBufferImageCopy copy{}; copy.bufferOffset = result.offset;
        copy.imageSubresource = {image.aspect, 0, 0, 1}; copy.imageExtent = {4, 4, 1};
        vk::p_vkCmdCopyImageToBuffer(command, image.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, result.buffer, 1, &copy);
        VkBufferMemoryBarrier barrier{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer = result.buffer; barrier.offset = result.offset; barrier.size = 64;
        vk::p_vkCmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &barrier, 0, nullptr);
        return result;
    };
    struct Case { uint32_t mode; uint64_t first, second; bool enabled; };
    constexpr Case cases[] = {{0,0,0,true}, {0,7,8,false}, {1,7,8,true}, {1,7,7,false},
        {0,7,0x100000007ull,false}, {1,7,0x100000007ull,true}, {0,0x100000007ull,0x100000007ull,true}};
    if(!synchronous_only) for (const auto& test : cases) {
        std::lock_guard lock(gpu_lock());
        auto command = frame_begin(false); clears_begin_submit(); replay::written_reset(); replay::dedup_reset();
        st<uint64_t>(memory, 77); st<uint64_t>(memory + 16, 88); // Deliberately stale CPU values.
        const auto source = replay::written_bind(command, reinterpret_cast<const uint8_t*>(memory), 32, 32);
        const uint64_t records[] = {test.first, 0x123456789ull, test.second, 0x987654321ull};
        vk::p_vkCmdUpdateBuffer(command, source.buffer, source.offset, sizeof records, records);
        auto* image = image_of(texture_key); check(image != nullptr); initialize_blue(command, *image);
        execute(command, test.mode ? unequal : equal);
        native_counter_reset(command, 1);
        native_conditional_prepare(command, replay::g_state.conditional_address, replay::g_state.conditional_mode);
        pass_begin(command, targets); native_conditional_begin(command);
        if (&test == &cases[0]) {
            bool rejected=false;try{native_conditional_begin(command);}catch(const std::runtime_error&){rejected=true;}check(rejected);
            rejected=false;try{native_conditional_end(VK_NULL_HANDLE);}catch(const std::runtime_error&){rejected=true;}check(rejected);
        }
        const auto query = native_counter_draw_begin(command);
        const float red[] = {1,0,0,1}; check(mask_clear(command, targets, 0, 15, red, {{0,0},{4,4}}));
        native_counter_draw_end(command, query); native_conditional_end(command);
        pass_mark_written(1); draw_end_rendering(command);
        native_counter_report(command, 1, pool.gpu + 64);
        const auto pixels = copy_image(command, *image);
        frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, draw_take_write_backs(), false);
        check(ld<uint64_t>(memory + 64) == (test.enabled ? 16 : 0));
        for (unsigned index = 0; index < 16; ++index) {
            uint32_t pixel; std::memcpy(&pixel, pixels.ptr + index * 4, 4);
            check(pixel == (test.enabled ? 0xff0000ffu : 0xffff0000u));
        }
    }
    // Real native counter reports feed later predicates in the same command buffer.
    if(!synchronous_only) {
        std::lock_guard lock(gpu_lock());
        auto command = frame_begin(false); clears_begin_submit(); replay::written_reset(); replay::dedup_reset();
        st<uint64_t>(memory, 77); st<uint64_t>(memory + 16, 88);
        auto* image = image_of(texture_key); initialize_blue(command, *image);
        native_counter_reset(command, 1);
        native_counter_report(command, 1, pool.gpu);
        native_counter_report(command, 1, pool.gpu + 16);
        execute(command, equal);
        for (unsigned index = 0; index < 2; ++index) {
            native_conditional_prepare(command, pool.gpu, 0);
            pass_begin(command, targets); native_conditional_begin(command);
            const auto query = native_counter_draw_begin(command);
            const float colour[] = {index ? 0.0f : 1.0f, index ? 1.0f : 0.0f, 0, 1};
            check(mask_clear(command, targets, 0, 15, colour, {{0,0},{4,4}}));
            native_counter_draw_end(command, query); native_conditional_end(command);
            pass_mark_written(1); draw_end_rendering(command);
            native_counter_report(command, 1, pool.gpu + 16);
        }
        native_counter_report(command, 1, pool.gpu + 64);
        const auto pixels = copy_image(command, *image);
        frame_submit(VK_NULL_HANDLE, VK_NULL_HANDLE, draw_take_write_backs(), false);
        check(ld<uint64_t>(memory) == 0 && ld<uint64_t>(memory + 16) == 16 && ld<uint64_t>(memory + 64) == 16);
        for (unsigned index = 0; index < 16; ++index) {
            uint32_t pixel; std::memcpy(&pixel, pixels.ptr + index * 4, 4); check(pixel == 0xff0000ffu);
        }
    }
    // Exercise the real submission entry and replayed clear path, including
    // conditional-to-explicit overrides. A timestamp report forces complete retirement.
    for (unsigned variant = 0; variant < 8; ++variant) {
        const bool depth_clear = variant >= 6, masked = variant == 2 || variant == 3;
        const bool enabled = variant == 0 || variant == 2 || variant == 5 || variant == 6;
        {
            std::lock_guard lock(gpu_lock());
            auto command = begin_transfer();
            if (depth_clear) {
                auto* image = image_of(depth_key); check(image && image->format == VK_FORMAT_D32_SFLOAT);
                transition(command, *image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                VkClearDepthStencilValue initial{0.25f, 0}; VkImageSubresourceRange range{VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
                vk::p_vkCmdClearDepthStencilImage(command, image->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &initial, 1, &range);
                image->rendered = true;
            } else initialize_blue(command, *image_of(texture_key));
            end_transfer(command);
        }
        st<uint64_t>(memory, 7); st<uint64_t>(memory + 8, 11);
        st<uint64_t>(memory + 16, enabled ? 7 : 8); st<uint64_t>(memory + 24, 22);
        auto list = std::make_shared<CmdList>();
        Cmd target{Cmd::SetRenderTargets}; target.n = depth_clear ? 0 : 1;
        target.a[0] = depth_clear ? 0 : texture_key; target.a[8] = depth_clear ? depth_key : 0;
        list->cmds.push_back(target); list->cmds.push_back(equal->cmds[0]);
        if (variant == 4 || variant == 5) list->cmds.push_back((variant == 4 ? off : on)->cmds[0]);
        Cmd clear{depth_clear ? Cmd::ClearDepthStencil : Cmd::ClearColor}; clear.n = 0; clear.mask = masked ? 8 : (depth_clear ? 1 : 15);
        clear.f[0] = depth_clear ? 0.75f : 1.0f; clear.f[3] = masked ? 0.0f : 1.0f;
        list->cmds.push_back(clear); Cmd timestamp{Cmd::ReportCounter}; timestamp.n = 16; timestamp.a[0] = pool.gpu + 64; list->cmds.push_back(timestamp);
        gpu_submit({list}, nullptr);
        check(ld<uint64_t>(memory + 72) > 0);
        std::lock_guard lock(gpu_lock()); auto command = begin_transfer();
        const auto pixels = copy_image(command, *image_of(depth_clear ? depth_key : texture_key));
        end_transfer(command);
        for (unsigned index = 0; index < 16; ++index) {
            uint32_t actual; std::memcpy(&actual, pixels.ptr + index * 4, 4);
            const uint32_t expected = depth_clear ? (enabled ? 0x3f400000u : 0x3e800000u) :
                (!enabled ? 0xffff0000u : masked ? 0x00ff0000u : 0xff0000ffu);
            check(actual == expected);
        }
    }
    // A condition set further on in the list is converted before the first pass opens; an inline update of its record in
    // between must still be seen, and a second clear under the same condition finds it converted.
    for (unsigned variant = 0; variant < 4; ++variant) {
        const bool enabled = variant & 1, changed = variant & 2;
        {
            std::lock_guard lock(gpu_lock());
            auto command = begin_transfer(); initialize_blue(command, *image_of(texture_key)); end_transfer(command);
        }
        st<uint64_t>(memory, 7); st<uint64_t>(memory + 16, enabled != changed ? 7 : 8);
        auto list = std::make_shared<CmdList>();
        Cmd target{Cmd::SetRenderTargets}; target.n = 1; target.a[0] = texture_key; list->cmds.push_back(target); list->cmds.push_back(on->cmds[0]);
        Cmd alpha{Cmd::ClearColor}; alpha.mask = 8; alpha.f[3] = 1; list->cmds.push_back(alpha); // Opens a pass.
        if (changed) {
            const uint64_t value = enabled ? 7 : 8;
            const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
            Cmd update{Cmd::UpdateUniformBuffer}; update.a[0] = pool.gpu; update.a[1] = 4096; update.a[2] = 16;
            update.blob = uint32_t(list->blobs.size()); list->blobs.emplace_back(bytes, bytes + 8); list->cmds.push_back(update);
        }
        list->cmds.push_back(equal->cmds[0]);
        Cmd clear{Cmd::ClearColor}; clear.mask = 15; clear.f[0] = clear.f[3] = 1; list->cmds.push_back(clear);
        clear.mask = 8; list->cmds.push_back(clear);
        Cmd timestamp{Cmd::ReportCounter}; timestamp.n = 16; timestamp.a[0] = pool.gpu + 64; list->cmds.push_back(timestamp);
        note_condition_events(*list);
        gpu_submit({list}, nullptr);
        std::lock_guard lock(gpu_lock()); auto command = begin_transfer();
        const auto pixels = copy_image(command, *image_of(texture_key)); end_transfer(command);
        for (unsigned index = 0; index < 16; ++index) {
            uint32_t actual; std::memcpy(&actual, pixels.ptr + index * 4, 4);
            check(actual == (enabled ? 0xff0000ffu : 0xffff0000u));
        }
    }
    if(synchronous_only) {
        vk::p_vkUnmapMemory(vk_device(),transfer_memory);
        vk::p_vkDestroyBuffer(vk_device(),transfer_buffer,nullptr);
        vk::p_vkFreeMemory(vk_device(),transfer_memory,nullptr);
        vk::p_vkDestroyFence(vk_device(),transfer_fence,nullptr);
        vk::p_vkDestroyCommandPool(vk_device(),transfer_pool,nullptr);
    }
    replay::g_state = {};
    api.x[0] = command_key; call("nvnCommandBufferFinalize");
    api.x[0] = pool_key; call("nvnMemoryPoolFinalize"); destroy(texture_key); destroy(depth_key);
}
