#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Camera;

// Screen-space ambient occlusion (SSAO): darkens where nearby geometry blocks the light from sky and surroundings –
// corners of building pieces, gaps, the ground under figures, between stones and roots. Terrain and trunk feet already
// have their own contact (trunk foot grid, grass mask), SSAO adds that for everything that moves or is built.
//
// Flow (between the two passes of the scene, reads the depth of the scene copy):
// 1. ssao.frag at half resolution: 12 samples in the hemisphere per pixel, normal from the depth
// 2. ssaoblur.frag: depth-aware average over 4x4 pixels (cancels the pattern of the samples)
// 3. ssaoapply.frag at the start of the second pass: depth-aware upscaled and multiplied onto the opaque things –
// before water, clouds and particles. From kFadeStart on it fades out (too coarse in the distance).
//
// Performance: half resolution, 12 + 4 depth lookups per small pixel – about 0.2–0.4 ms at 1920x1080 on mid-range
// hardware. Needs the scene copy, i.e. two passes of the scene (almost always the case anyway: clouds, light shafts).
class AmbientOcclusion {
public:
    static constexpr float kRadius = 0.8f;      // m: the occlusion reaches this far
    static constexpr float kMaxScreen = 0.06f;  // at most this share of the image height (very close surfaces)
    static constexpr float kFadeStart = 50.0f;  // m: from here it fades out ...
    static constexpr float kFadeEnd = 90.0f;    // ... and is gone from here

    void init(const VulkanContext& ctx);
    void destroy(VkDevice device);
    // Set 2 of ssaoapply.frag (Renderer: layout of light, shadows and this set)
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Images matching the window size; sceneDepth/sceneColor = scene copy
    void createTargets(const VulkanContext& ctx, VkExtent2D extent, VkImageView sceneDepth, VkImageView sceneColor);
    void destroyTargets(VkDevice device);

    // applyLayout: sets 0/1 like the scene, set 2 = setLayout(); target = HDR target of the scene (MSAA as there)
    void createPipelines(VkDevice device, VkPipelineLayout applyLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Compute and smooth the occlusion (outside a render pass; scene copy readable). Sets its own viewport.
    void record(VkCommandBuffer cmd, const Camera& camera, float aspect);
    // Lay it onto the image (in the running second pass, push constants and sets 0/1 of the scene bound)
    // transfer (without MSAA): instead of blending, write the color of the scene copy into the target, with the
    // occlusion included if it applies in this frame (FrameLight.debug.zw)
    void recordApply(VkCommandBuffer cmd, VkPipelineLayout applyLayout, bool transfer);

private:
    VkSampler             linearSampler_ = VK_NULL_HANDLE;
    VkSampler             nearestSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE; // 0 = input, 1 = depth of the copy, 2 = color of the copy
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;    // compute and smooth (set 0 + PostConstants)
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       depthSet_ = VK_NULL_HANDLE;  // input = depth (ssao.frag)
    VkDescriptorSet       rawSet_ = VK_NULL_HANDLE;    // input = raw occlusion (ssaoblur.frag)
    VkDescriptorSet       applySet_ = VK_NULL_HANDLE;  // input = smoothed occlusion (ssaoapply.frag)
    AttachmentImage       raw_;
    AttachmentImage       smooth_;
    VkExtent2D            fullExtent_{};
    VkExtent2D            extent_{};
    VkPipeline            ssaoPipeline_ = VK_NULL_HANDLE;
    VkPipeline            blurPipeline_ = VK_NULL_HANDLE;
    VkPipeline            applyPipeline_ = VK_NULL_HANDLE;
    VkPipeline            transferPipeline_ = VK_NULL_HANDLE;
};
