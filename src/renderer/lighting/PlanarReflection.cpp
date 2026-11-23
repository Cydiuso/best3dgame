#include "renderer/lighting/PlanarReflection.h"

#include <algorithm>

#include "renderer/vulkan/VulkanContext.h"

void PlanarReflection::create(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat,
                              VkExtent2D windowExtent, VkSampleCountFlagBits samples) {
    extent_ = {std::max(1u, windowExtent.width / 2), std::max(1u, windowExtent.height / 2)};
    samples_ = samples;
    // Target of the MSAA resolve or (without MSAA) drawn directly, read in the water afterwards
    color_.create(ctx, colorFormat, extent_, VK_SAMPLE_COUNT_1_BIT,
                  VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                  VK_IMAGE_ASPECT_COLOR_BIT);
    if (msaa())
        msaaColor_.create(ctx, colorFormat, extent_, samples,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
    depth_.create(ctx, depthFormat, extent_, samples,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSIENT_ATTACHMENT_BIT,
                  VK_IMAGE_ASPECT_DEPTH_BIT);

    // Black and readable at first: the descriptor of the water always points at a valid image
    ctx.immediateSubmit([&](VkCommandBuffer cmd) {
        const VkImageSubresourceRange range{.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .levelCount = 1, .layerCount = 1};
        VkImageMemoryBarrier2 barrier{
            .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
            .dstStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT,
            .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
            .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = color_.image(),
            .subresourceRange = range,
        };
        const VkDependencyInfo dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &barrier,
        };
        vkCmdPipelineBarrier2(cmd, &dep);
        const VkClearColorValue black{};
        vkCmdClearColorImage(cmd, color_.image(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black, 1, &range);
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_CLEAR_BIT;
        barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        barrier.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
        barrier.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
        barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vkCmdPipelineBarrier2(cmd, &dep);
    });
}

void PlanarReflection::destroy(VkDevice device) {
    color_.destroy(device);
    msaaColor_.destroy(device);
    depth_.destroy(device);
}

Camera PlanarReflection::mirrorCamera(const Camera& camera, float height) {
    Camera mirror = camera;
    mirror.position.y = 2.0f * height - camera.position.y;
    mirror.pitch = -camera.pitch;
    return mirror;
}
