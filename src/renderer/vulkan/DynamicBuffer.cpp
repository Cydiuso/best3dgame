#include "renderer/vulkan/DynamicBuffer.h"

#include <cstring>

#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

VkBuffer DynamicBuffer::upload(const VulkanContext& ctx, int slot, std::span<const std::byte> data) {
    if (data.empty()) return VK_NULL_HANDLE;
    Slot& s = slots_[slot];
    VkDevice device = ctx.device();

    if (s.buffer.size < data.size_bytes()) {
        if (s.buffer.buffer) {
            vkUnmapMemory(device, s.buffer.memory);
            destroyBuffer(device, s.buffer);
        }
        VkDeviceSize size = 64 * 1024;
        while (size < data.size_bytes()) size *= 2;
        s.buffer = createBuffer(ctx, size, usage_, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK_CHECK(vkMapMemory(device, s.buffer.memory, 0, VK_WHOLE_SIZE, 0, &s.mapped));
    }
    memcpy(s.mapped, data.data(), data.size_bytes());
    return s.buffer.buffer;
}

void DynamicBuffer::destroy(VkDevice device) {
    for (Slot& s : slots_) {
        if (s.buffer.buffer) vkUnmapMemory(device, s.buffer.memory);
        destroyBuffer(device, s.buffer);
        s.mapped = nullptr;
    }
}
