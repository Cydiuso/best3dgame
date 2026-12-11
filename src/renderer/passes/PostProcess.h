#pragma once

#include <vulkan/vulkan.h>

#include <array>

#include "math/Math.h"
#include "renderer/ColorGrading.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Post-processing of the finished HDR image (after scene, water, clouds and particles, before the HUD):
//
// 1. Bloom (recordBloom): bright things above the threshold glow softly into the surroundings (sun, torches, glowing
// eyes, glitter on the water). A chain of kLevels images, each half the size of the previous: bloomdown.frag
// downsamples (13 samples, the first level with threshold and Karis average against flicker), bloomup.frag upsamples
// backwards and adds every level onto the next larger one. The largest (half resolution) is blended in.
// 2. Final pass (recordComposite, post.frag) into the swapchain image: image + bloom -> shoulder (tonemap.glsl) ->
// color grading from three 3D tables (day, golden hour, night; ColorGrading.h), mixed by the position of the sun ->
// very slight vignette -> dithering.
//
// Performance: bloom only reads/writes small images (half resolution and smaller, together ~1/3 of the pixels of the
// image) – under 0.3 ms even at 2560x1440; the final pass is one read + write per pixel.
class PostProcess {
public:
    static constexpr int   kLevels = 6;             // levels of the bloom chain (half to 1/64 resolution)
    static constexpr float kBloomThreshold = 1.0f;  // from this linear brightness (HDR) on it glows over
    static constexpr float kBloomKnee = 0.6f;       // soft transition around the threshold
    static constexpr float kBloomStrength = 0.35f;  // share of the glow in the image
    static constexpr float kVignette = 0.10f;       // darkening in the outermost corners (very slight)

    // Sampler, layouts, tables (index = GradingMood)
    void init(const VulkanContext& ctx, const std::array<GradingLut, kGradingMoods>& luts);
    void destroy(VkDevice device);

    // Images matching the window size; hdrView = the finished HDR image of the scene (Renderer)
    // nearest: the window shows the scene image with hard pixel edges (a pixel look: Renderer::setPixelSize)
    void createTargets(const VulkanContext& ctx, VkExtent2D extent, VkImageView hdrView, bool nearest = false);
    void destroyTargets(VkDevice device);

    // outputFormat: format of the swapchain image (final pass)
    void createPipelines(VkDevice device, VkFormat outputFormat);
    void destroyPipelines(VkDevice device);

    // The HDR image must be readable (SHADER_READ_ONLY_OPTIMAL); outside a render pass
    void recordBloom(VkCommandBuffer cmd);

    struct CompositeSettings {
        bool  bloom = true;    // false: do not blend bloom (recordBloom did not run)
        bool  grading = true;  // color grading from the tables
        float golden = 0.0f;   // share of the mood golden hour 0..1 (morning, evening)
        float night = 0.0f;    // share of the mood night 0..1 (rest: day)
        int   view = 0;        // 2 = only show the bloom (Renderer::setPostView)
        bool  studio = false;  // model viewer: background (alpha 0) raw, no vignette
        Vec3  background{};    // its color (linear)
        float aspect = 1.0f;   // width / height
        float sharpen = 0.0f;  // sharpening when upscaling (render resolution below 100 %), 0 = off, up to ~0.5
    };
    // In the running render pass onto the swapchain image (viewport set)
    void recordComposite(VkCommandBuffer cmd, const CompositeSettings& settings);

private:
    struct Lut {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
    };
    static Lut createLut(const VulkanContext& ctx, const GradingLut& lut);

    VkSampler             linearSampler_ = VK_NULL_HANDLE;
    VkSampler             nearestSampler_ = VK_NULL_HANDLE; // (the composite of a pixel look)
    // 0 = source or HDR image, 1 = bloom, 2..4 = tables day, golden hour, night
    static constexpr uint32_t kBindings = 2 + kGradingMoods;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       compositeSet_ = VK_NULL_HANDLE;
    // sourceSets_[0] reads the HDR image, sourceSets_[k + 1] the bloom level k
    VkDescriptorSet       sourceSets_[kLevels + 1] = {};

    AttachmentImage       levels_[kLevels];
    VkExtent2D            levelExtent_[kLevels] = {};
    VkExtent2D            extent_{};

    Lut                   luts_[kGradingMoods];

    VkPipeline            downPipeline_ = VK_NULL_HANDLE;
    VkPipeline            upPipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
