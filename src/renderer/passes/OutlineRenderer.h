#pragma once

#include <vulkan/vulkan.h>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Outline around chosen objects (OutlineData.h; editor: the selection), as other editors do it: the objects are drawn
// once more from the camera into a mask of their own, and a pass over the finished image colors every pixel next to
// the mask (outline.frag).
//
// The mask is a depth image, so the pipelines the shadow maps already have for every kind of object (depth only: trees
// with their leaf pattern, figures, models) draw it – no further shader variants. What counts is only whether a pixel
// was drawn (depth < 1), not how deep. The Renderer records the mask (recordOutlineMask), this class owns the image
// and the final pass.
//
// Performance: costs nothing without chosen objects. With them: their geometry once more (depth only) plus one pass
// with 16 texture reads per pixel of the scene.
class OutlineRenderer {
public:
    void init(const VulkanContext& ctx);
    void destroy(VkDevice device);
    // Mask in the size of the scene targets, format = depth format of the shadow pipelines
    void createTarget(const VulkanContext& ctx, VkFormat depthFormat, VkExtent2D extent);
    void destroyTarget(VkDevice device);
    void createPipelines(VkDevice device, VkFormat outputFormat);
    void destroyPipelines(VkDevice device);

    VkImage     maskImage() const { return mask_.image(); }
    VkImageView maskView() const { return mask_.view(); }
    VkExtent2D  extent() const { return extent_; }

    // Into the swapchain image (rendering begun, viewport = rectangle of the scene). pixels: size of that rectangle
    void record(VkCommandBuffer cmd, VkExtent2D pixels, const Vec3& color, float width) const;

private:
    AttachmentImage       mask_;
    VkExtent2D            extent_{};
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
};
