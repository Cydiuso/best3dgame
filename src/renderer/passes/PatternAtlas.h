#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

class VulkanContext;

// Baked patterns for cutouts: the leaf pattern of the leaf cards (single leaves, needle twigs, needle clusters) and the
// blade pattern of the grass tufts, one layer of a texture array per kind or variety.
// The patterns are procedural (shaders/leafpattern.glsl, grasspattern.glsl), but are computed on the GPU only once at
// startup (leafbake.frag, grassbake.frag) – afterwards the shaders in the picture only read the texture (set 0, binding
// 4 = leaves, 6 = grass).
//
// Why: leaf cards and grass tufts lie on top of each other many times, in the picture and in the shadow maps. Computing
// the pattern there for every pixel of every card (leaves: three leaf layers, grass: a loop over up to twelve blades)
// cost a good 6 of 15 ms per frame on a Radeon 890M, the grass alone ~9 ms on an Adreno 750.
//
// RGBA8 with mipmaps; the edges are stored as a ramp (like a distance field) and so stay sharp even when strongly
// magnified. Memory: leaves 5 x 1024² ≈ 28 MB, grass 32 x 256² ≈ 11 MB. Baking: a few ms.
class PatternAtlas {
public:
    enum class Kind { Leaves, Grass };
    static constexpr uint32_t kLeafSize = 1024;  // pixels per edge (leafpattern.glsl kLeafTexelUv)
    static constexpr uint32_t kLeafLayers = 5;   // leaf kinds (LeafShape in world/Plants.h, without None)
    static constexpr uint32_t kGrassSize = 256;  // pixels per edge (grasspattern.glsl kGrassTexel)
    static constexpr uint32_t kGrassLayers = 32; // 4 tuft kinds x 8 varieties (grasspattern.glsl)

    void create(const VulkanContext& ctx, Kind kind); // create and bake (waits for the GPU)
    void destroy(VkDevice device);

    VkImageView view() const { return view_; }
    VkSampler   sampler() const { return sampler_; }

private:
    void bake(const VulkanContext& ctx, Kind kind);

    uint32_t       size_ = 0, layers_ = 0, mipLevels_ = 0;
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView    view_ = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
};
