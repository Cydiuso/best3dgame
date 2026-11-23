#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

class VulkanContext;

// Random values of the value noise as a texture: per grid cell the value hash12() in common.glsl returns there.
// latticeNoise() (common.glsl) reads the four corners of a cell with one access (textureGather) and blends them like
// valueNoise() – the same pattern, only without the four integer hashes per call.
//
// Why: the terrain shader calls the noise six to forty times per pixel (ground colors, moisture, edges). On a Radeon
// 890M this cost about 5 of the 9 ms of the terrain in fullscreen (2256 x 1504).
//
// One image kSize x kSize (R8, 4 MB), cell (x, y) is at texel (x mod kSize, y mod kSize): for grid coordinates within
// ±kSize/2 exactly the pattern of valueNoise, farther out it repeats seamlessly (every cell is independently random
// anyway) – at the scales used only beyond ~4 km.
class NoiseLattice {
public:
    static constexpr uint32_t kSize = 2048; // cells per edge (common.glsl kNoiseLatticeSize)

    void create(const VulkanContext& ctx); // compute and upload (waits for the GPU)
    void destroy(VkDevice device);

    VkImageView view() const { return view_; }
    VkSampler   sampler() const { return sampler_; }

private:
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView    view_ = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
};
