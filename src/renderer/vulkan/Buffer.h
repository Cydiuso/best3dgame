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
                       VkMemoryPropertyFlags memoryProperties,
                       VkMemoryPropertyFlags preferredProperties = 0);

// Create a buffer in fast GPU memory and upload the data via a staging buffer
GpuBuffer createDeviceLocalBuffer(const VulkanContext& ctx, VkBufferUsageFlags usage, std::span<const std::byte> data);

// New data for a part of a buffer made by createDeviceLocalBuffer (TerrainRenderer::update collects these and copies
// them at the start of a frame)
struct BufferUpdate {
    const GpuBuffer*           target = nullptr;
    VkDeviceSize               offset = 0; // bytes into the target
    std::span<const std::byte> data;
};

void destroyBuffer(VkDevice device, GpuBuffer& buffer);
