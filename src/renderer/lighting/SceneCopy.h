#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Copy of the finished opaque image (color + depth, one sample per pixel each) that the water shader reads for
// screen-space reflections.
//
// Flow per frame (Renderer::recordCommands) when something needs the copy (water, clouds, occlusion, fog ...):
//   1st pass: everything opaque. With MSAA color and depth are resolved here at the end; without MSAA the pass draws
//   directly into these images (no copying: in fullscreen this saved ~1.5 ms per frame on a Radeon 890M)
//   2nd pass: water, clouds, particles (read this copy). Without MSAA its target is the HDR image, first the color is
//   transferred here (ssaoapply.frag, together with the ambient occlusion); the depth of this copy also serves it as
//   depth buffer (read-only: kDepthLayout allows both)
// Between the frames the color lies in the layout SHADER_READ_ONLY_OPTIMAL, the depth in kDepthLayout; at first the
// depth is "far" (all sky), so a shader that never gets a real copy simply reflects the sky.
class SceneCopy {
public:
    // Layout of the depth while it is read: in the shader and at the same time as an (unwritten) depth buffer.
    // All descriptor sets that read this depth must state it (occlusion, clouds, light shafts)
    static constexpr VkImageLayout kDepthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    void init(VkDevice device); // sampler, descriptor set layout, pool and set
    void destroy(VkDevice device);

    // Images at window size; call again after a resize (destroyImages first)
    void createImages(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkExtent2D extent);
    void destroyImages(VkDevice device);

    const AttachmentImage& color() const { return color_; }
    const AttachmentImage& depth() const { return depth_; }

    // Enter the reflection probe into the set (binding 2 = cube texture, 3 = probe data, 4 = depth); once after init
    void setProbe(VkDevice device, VkImageView cubeView, VkImageView depthCubeView, VkBuffer data);

    // Enter the planar reflection into the set (binding 5); after every recreation of its images
    void setPlanar(VkDevice device, VkImageView view);

    // Set 2 of the water shader: binding 0 = color, 1 = depth, 2 = probe, 3 = probe data, 4 = probe depth, 5 = planar
    // reflection (see water.frag)
    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    VkDescriptorSet       descriptorSet() const { return set_; }

private:
    AttachmentImage       color_;
    AttachmentImage       depth_;
    VkSampler             linearSampler_ = VK_NULL_HANDLE;  // color: waves distort smoothly
    VkSampler             nearestSampler_ = VK_NULL_HANDLE; // depth: do not filter (not every format can do that)
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
};
