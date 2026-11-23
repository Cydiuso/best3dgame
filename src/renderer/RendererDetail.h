#pragma once

// Small helpers shared by the files of the renderer (Renderer*.cpp) – not meant for other parts.

#include <vulkan/vulkan.h>

#include "math/Math.h"

namespace renderer_detail {

struct ImageTransition {
    VkImageLayout         from;
    VkImageLayout         to;
    VkPipelineStageFlags2 srcStage;
    VkAccessFlags2        srcAccess;
    VkPipelineStageFlags2 dstStage;
    VkAccessFlags2        dstAccess;
    VkImageAspectFlags    aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t              layer = 0; // layer (cube face of the reflection probe)
};

inline void imageBarrier(VkCommandBuffer cmd, VkImage image, const ImageTransition& t) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = t.srcStage,
        .srcAccessMask = t.srcAccess,
        .dstStageMask = t.dstStage,
        .dstAccessMask = t.dstAccess,
        .oldLayout = t.from,
        .newLayout = t.to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {.aspectMask = t.aspect, .levelCount = 1, .baseArrayLayer = t.layer, .layerCount = 1},
    };
    const VkDependencyInfo dep{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

inline void toArray(const Vec3& v, float w, float out[4]) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = w;
}

} // namespace renderer_detail
