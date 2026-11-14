#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <span>

#include "renderer/vulkan/Buffer.h"

class VulkanContext;

// Buffer, der jedes Frame neu von der CPU beschrieben wird (z. B. Spielerfiguren, Oberfläche).
// Ein Slot pro Frame in Flight; ein Slot darf erst beschrieben werden, wenn die GPU mit ihm fertig ist
// (der Renderer wartet vorher auf den Fence des Frames). Wächst bei Bedarf.
class DynamicBuffer {
public:
    static constexpr int kMaxSlots = 3;

    explicit DynamicBuffer(VkBufferUsageFlags usage) : usage_(usage) {}

    // Kopiert data in den Slot; liefert den Buffer (VK_NULL_HANDLE bei leeren Daten)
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
