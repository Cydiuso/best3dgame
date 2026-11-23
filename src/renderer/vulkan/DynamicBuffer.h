#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

#include "renderer/vulkan/Buffer.h"

class VulkanContext;

// Buffer that is written anew by the CPU every frame (e.g. player figures, UI).
// One slot per frame in flight; a slot may only be written once the GPU is done with it (the renderer waits for the
// fence of the frame before). Grows when needed.
class DynamicBuffer {
public:
    static constexpr int kMaxSlots = 3;

    explicit DynamicBuffer(VkBufferUsageFlags usage) : usage_(usage) {}

    // Copies data into the slot; returns the buffer (VK_NULL_HANDLE for empty data)
    VkBuffer upload(const VulkanContext& ctx, int slot, std::span<const std::byte> data);
    void     destroy(VkDevice device);

private:
    struct Slot {
        GpuBuffer buffer;
        void*     mapped = nullptr;
    };

    VkBufferUsageFlags usage_;
    Slot               slots_[kMaxSlots];
};
