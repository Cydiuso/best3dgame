#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

class VulkanContext;

struct GpuBuffer {
    VkBuffer       buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize   size = 0;
};

GpuBuffer createBuffer(const VulkanContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags memoryProperties);

// Buffer im schnellen GPU-Speicher anlegen und die Daten über einen Staging-Buffer hochladen
GpuBuffer createDeviceLocalBuffer(const VulkanContext& ctx, VkBufferUsageFlags usage, std::span<const std::byte> data);

void destroyBuffer(VkDevice device, GpuBuffer& buffer);
