#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Volumetric clouds (layer kCloudBottom..kCloudTop in common.glsl), structure after Nubis (Schneider, Guerrilla):
//
// 1. clouds.frag computes them into a small image (a quarter of the edge length): per pixel one ray through the layer
// (raymarching), density from a 3D noise texture and the large-scale cover (cloudWeather), light with steps towards the
// sun. The ray ends at the terrain (depth from SceneCopy) – so mountains stand in front of or inside the clouds.
// Result: color (already multiplied by opacity) and transmittance.
// 2. cloudresolve.frag upscales it into an image at half the edge length (temporal upscaling): every frame the ray of a
// small pixel aims at a different one of the four fine pixels in it; the other three come from the image of the last
// frame, shifted to the spot where the cloud was then (reprojection with FrameLight.cloudPrevViewProj), and are clamped
// to the values of the neighbors (no ghosting). Along the way many frames are averaged this way: the steps of the ray
// lie somewhat differently every frame, their noise disappears. For this two fine images alternate: one is written, the
// other (last frame) read.
// 3. cloudcomposite.frag lays the fine image over the scene in the second pass. When enlarging, of the four nearest
// cloud pixels those with a matching depth count more – otherwise there would be a fringe at mountain edges.
//
// Performance: rays only for 1/16 of the pixels (at most 320/480/800 per row by detail level), steps adaptive (coarse
// through empty sky), empty spots (no cover) are skipped, dense ones terminate early. The upscaling costs little.
// Without clouds (cover 0) everything is skipped.
class CloudRenderer {
public:
    static constexpr uint32_t kMarchDownscale = 4; // rays: a quarter of the edge length (upscaled: half) ...

    // Detail level 0..2 (CloudQuality): ... but at most this many rays per row (performance with large windows).
    // Applies from the next createTarget.
    void setQuality(int level) { maxMarchWidth_ = level == 0 ? 320u : level == 1 ? 480u : 800u; }

    void init(const VulkanContext& ctx); // noise texture (still empty), sampler, descriptor set
    // Fills the noise texture, once: before the first picture that shows a sky. A game of screens never pays for it.
    void prepareWorld(const VulkanContext& ctx);
    void destroy(VkDevice device);
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Cloud image matching the window size; sceneDepth = depth of the scene copy (for both steps)
    void createTarget(const VulkanContext& ctx, VkExtent2D fullExtent, VkImageView sceneDepth);
    void destroyTarget(VkDevice device);

    // layout: sets 0/1 like the scene, set 2 = setLayout(); target = target of the main image (for blending)
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Is there a cloud image from the last frame this one can continue from? (not after a resize)
    // The two fine cloud images (light shafts read the transmittance) and which one was written last
    VkImageView imageView(int k) const { return targets_[k].view(); }
    int         current() const { return current_; }
    // 3D noise of the cloud shape with its sampler (repeating) – the light shafts use it to check whether the sun is
    // inside a cloud
    VkImageView noiseView() const { return noiseView_; }
    VkSampler   noiseSampler() const { return repeatSampler_; }

    bool historyReady() const { return !fresh_[current_]; } // the one written last is read by the next frame

    // Compute and upscale the clouds: outside a render pass, the scene copy must be readable. Sets the viewport to the
    // small image – set that of the main image again afterwards.
    void recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout);
    // Lay over the main image (in the running second pass)
    void recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout);

    // Starts computing the noise texture on other threads. Call it early when a world is going to be shown: the
    // window and the GPU take longer to set up than the noise, so prepareWorld() finds it done (else 0.25 s).
    static void precompute();

private:
    void createNoise(const VulkanContext& ctx);

    VkImage               noiseImage_ = VK_NULL_HANDLE;
    VkDeviceMemory        noiseMemory_ = VK_NULL_HANDLE;
    VkImageView           noiseView_ = VK_NULL_HANDLE;
    bool                  noiseFilled_ = false; // prepareWorld() ran
    VkSampler             repeatSampler_ = VK_NULL_HANDLE; // noise: repeats
    VkSampler             clampSampler_ = VK_NULL_HANDLE;  // cloud image: linear
    VkSampler             nearestSampler_ = VK_NULL_HANDLE; // depth: do not filter
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    // Fine images alternating; set k: image k is written and blended, image 1-k is the one from the last frame
    VkDescriptorSet       sets_[2] = {};
    AttachmentImage       targets_[2];
    AttachmentImage       march_; // result of the rays (small)
    int                   current_ = 0;
    VkExtent2D            extent_{}, marchExtent_{};
    bool                  fresh_[2] = {true, true}; // never written yet (layout UNDEFINED)
    bool                  marchFresh_ = true;
    uint32_t              maxMarchWidth_ = 480;
    VkPipeline            marchPipeline_ = VK_NULL_HANDLE;
    VkPipeline            resolvePipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
