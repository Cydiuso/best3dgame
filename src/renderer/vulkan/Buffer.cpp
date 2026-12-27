#include "renderer/vulkan/Buffer.h"

#include <cstring>

#include "renderer/vulkan/VkCheck.h"
#include "renderer/vulkan/VulkanContext.h"

GpuBuffer createBuffer(const VulkanContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage,
                       VkMemoryPropertyFlags memoryProperties,
                       VkMemoryPropertyFlags preferredProperties) {
    VkDevice device = ctx.device();
    GpuBuffer b{.size = size};

    const VkBufferCreateInfo bufferInfo{
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VK_CHECK(vkCreateBuffer(device, &bufferInfo, nullptr, &b.buffer));

    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(device, b.buffer, &req);
    // Buffers whose GPU address is needed (ray tracing) need specially flagged memory for that
    const VkMemoryAllocateFlagsInfo flagsInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO,
        .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT,
    };
    VkMemoryAllocateInfo allocInfo{
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .pNext = (usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ? &flagsInfo : nullptr,
        .allocationSize = req.size,
        .memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, memoryProperties, preferredProperties),
    };
    VkResult got = vkAllocateMemory(device, &allocInfo, nullptr, &b.memory);
    // The memory one would like best may be small (256 MB of the GPU's own that the processor sees): the usual one then
    if (got == VK_ERROR_OUT_OF_DEVICE_MEMORY && preferredProperties) {
        allocInfo.memoryTypeIndex = ctx.findMemoryType(req.memoryTypeBits, memoryProperties);
        got = vkAllocateMemory(device, &allocInfo, nullptr, &b.memory);
    }
    VK_CHECK(got);
    VK_CHECK(vkBindBufferMemory(device, b.buffer, b.memory, 0));
    return b;
}

GpuBuffer createDeviceLocalBuffer(const VulkanContext& ctx, VkBufferUsageFlags usage, std::span<const std::byte> data) {
    VkDevice device = ctx.device();
    const VkDeviceSize size = data.size_bytes();

    GpuBuffer staging = createBuffer(ctx, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    void* mapped = nullptr;
    VK_CHECK(vkMapMemory(device, staging.memory, 0, size, 0, &mapped));
    memcpy(mapped, data.data(), (size_t)size);
    vkUnmapMemory(device, staging.memory);

    GpuBuffer target =
        createBuffer(ctx, size, usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkBufferCopy region{.size = size};
        vkCmdCopyBuffer(cmd, staging.buffer, target.buffer, 1, &region);

        // The copy must be finished and visible before vertex/index data is read
        const VkMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
            .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT,
            .dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT,
        };
        const VkDependencyInfo dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .memoryBarrierCount = 1,
            .pMemoryBarriers = &barrier,
        };
        vkCmdPipelineBarrier2(cmd, &dep);
    });

    destroyBuffer(device, staging);
    return target;
}

void destroyBuffer(VkDevice device, GpuBuffer& buffer) {
    if (buffer.buffer) vkDestroyBuffer(device, buffer.buffer, nullptr);
    if (buffer.memory) vkFreeMemory(device, buffer.memory, nullptr);
    buffer = GpuBuffer{};
}
