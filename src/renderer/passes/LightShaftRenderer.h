#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Light shafts ("god rays"): sunlight that falls through the air past trees, mountains and cloud edges.
//
// 0. lightshaftmask.frag: sky mask in the small image – share of sunlit sky per 4x4 pixels (sky times transmittance of
// the clouds). Averaged, it changes continuously when leaves move; the screen-space part reads it bilinearly.
// 1. lightshafts.frag computes them into a small image (like the clouds: a quarter of the edge length, at most
// kMaxWidth wide). Two parts, depending on the level (FrameLight.shafts.x):
//    - screen space (levels simple and high): from the pixel towards the sun in the picture; it collects how much free
//    sky is there (depth = sky, times transmittance of the clouds from their image). Behind a tree or a cloud this
//    light is missing – shafts appear. Only if the sun is in the picture or close to it.
//    - volumetric (level high): a ray through the air up to the surface (at most kVolumeRange m), per step the shadow
//    lookup sunVisibility (shadow map, ray tracing or only cloud shadows). Real light shafts between plants, also
//    sideways and with the sun behind you.
//    Both only if the sun is not inside a cloud (ray from the camera to the sun through the cloud shape).
//    What depends on the depth (air in front of the surface, length of the light path) is still missing here – see 3.
//    The steps of both parts are offset per pixel by a fixed 4x4 pattern (against banding);
// 2. lightshaftblur.frag averages over 5x5 pixels in the small image – the pattern cancels out exactly, what remains is
// calm, soft light instead of grain.
// 3. lightshaftcomposite.frag lays the light over the scene in the second pass (added, damped by the brightness of the
// scene as with a screen blend) and computes the amount of air in front with the depth of every single image pixel:
// calm, sharp edges at branches, no fringes.
//
// Needs the depth of the scene copy and the cloud image (CloudRenderer); set 2 therefore exists twice, one per cloud
// image (the clouds write their two images alternately).
// Performance (measured at 3840x2132): simple < 0.1 ms; high +0.1 ms without shadows, +0.3 ms with shadow maps, +0.9 ms
// with ray tracing (one ray query per step).
class LightShaftRenderer {
public:
    static constexpr uint32_t kDownscale = 4;    // edge length of the image: a quarter ...
    static constexpr uint32_t kMaxWidth = 640;   // ... but at most this wide (large windows)

    void init(const VulkanContext& ctx); // sampler, set layout, descriptor sets
    void destroy(VkDevice device);
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Image matching the window size; sceneDepth/sceneColor = scene copy, cloudViews = the two cloud images
    // (CloudRenderer::imageView), noise = the noise of the cloud shape (CloudRenderer::noiseView/noiseSampler)
    void createTarget(const VulkanContext& ctx, VkExtent2D fullExtent, VkImageView sceneDepth, VkImageView sceneColor,
                      const VkImageView cloudViews[2], VkImageView noiseView, VkSampler noiseSampler);
    void destroyTarget(VkDevice device);

    // layout: sets 0/1 like the scene (shadows!), set 2 = setLayout(); target = main image (the shadow mode picks the
    // shader)
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Compute the light into the small image and smooth it (outside a render pass, after the clouds). cloudImage =
    // which of the two cloud images is current right now. Sets the viewport to the small image.
    void recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout, int cloudImage);
    // Lay over the main image (in the running second pass)
    void recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout);

private:
    void drawSmall(VkCommandBuffer cmd, VkPipelineLayout layout, const AttachmentImage& image, VkPipeline pipeline);

    VkSampler             linearSampler_ = VK_NULL_HANDLE;
    VkSampler             nearestSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       sets_[2] = {};
    int                   current_ = 0;
    AttachmentImage       mask_;   // sky mask (lightshaftmask.frag)
    AttachmentImage       raw_;    // light as computed (grainy)
    AttachmentImage       smooth_; // smoothed, this is what gets blended
    VkExtent2D            extent_{};
    VkPipeline            maskPipeline_ = VK_NULL_HANDLE;
    VkPipeline            marchPipeline_ = VK_NULL_HANDLE;
    VkPipeline            blurPipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
