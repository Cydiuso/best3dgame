#pragma once

#include <vulkan/vulkan.h>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Terrain shadow map: shadows of the mountains and hills that the shadow maps (~500 m) and the ray-tracing scene (only
// the valley) do not capture. Without it a valley would lie in full sun in the morning although the sun is behind the
// ridge – and the air in front of it would light up with the light shafts.
//
// One image kSize x kSize (RG16F) over ±kHalfExtent around the camera: per pixel the height from which the sun comes
// over the mountains, and the distance of the occluding mountain (shaders/terrainshadow.frag, reads the terrain from
// set 2 of the TerrainRenderer). It is read via terrainShade() in common.glsl (set 0, binding 2), included in
// sunVisibility() – so it applies to terrain, trees, figures, water and light shafts.
//
// It is recomputed when the sun has moved by more than kRebuildAngle, the camera has moved far from the center or a new
// terrain was loaded – in kStrips strips over as many frames (no spikes) into a second image; only when it is finished
// are they swapped.
// Performance: a full map is kSize² pixels x 96 height lookups; one strip of it per frame, only during a recomputation
// (during the day about every 1-2 s for kStrips frames). Memory: 2 x 4 MB.
class TerrainShadow {
public:
    static constexpr uint32_t kSize = 1024;
    static constexpr float    kHalfExtent = 4096.0f;            // m around the center (8 m per pixel)
    static constexpr uint32_t kStrips = 16;                     // strips per recomputation
    static constexpr float    kRebuildAngle = 0.0035f;          // radians (0.2°)
    static constexpr float    kRecenterDistance = 1200.0f;      // m: the camera may move this far from the center
    static constexpr float    kCenterSnap = 256.0f;             // m: center onto this grid

    // terrainSetLayout: set 2 of the TerrainRenderer (height grids); emptySetLayout: placeholder for sets 0 and 1
    void init(const VulkanContext& ctx, VkDescriptorSetLayout terrainSetLayout, VkDescriptorSetLayout emptySetLayout);
    void destroy(VkDevice device);

    // After loading a terrain: map invalid, recompute. maxHeight = highest peak (m)
    void invalidate(float maxHeight);

    // Per frame before drawing (outside a render pass): starts a recomputation if needed and draws the next strip.
    // light = direction to the light source (sun or moon), terrainSet = set of the TerrainRenderer.
    void update(VkCommandBuffer cmd, VkDescriptorSet terrainSet, const Vec3& camera, const Vec3& light);

    // Finished map for reading (layout SHADER_READ_ONLY_OPTIMAL) and its position for FrameLight.terrainShadow
    VkImageView view() const { return images_[front_].view(); }
    VkSampler   sampler() const { return sampler_; }
    // xy = corner (m), z = 1 / edge length (1/m), w = 1: valid
    void        area(float out[4]) const;

private:
    struct Map {
        float originX = 0, originZ = 0; // corner with the smallest x/z (m)
        Vec3  light{0, 1, 0};           // light direction it applies to
        bool  valid = false;
    };

    VkSampler        sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_ = VK_NULL_HANDLE;
    AttachmentImage  images_[2];
    Map              maps_[2];
    int              front_ = 0;          // this one is read, the other one possibly computed
    int              nextStrip_ = -1;     // -1 = no recomputation in progress
    float            maxHeight_ = 0;
    bool             dirty_ = true;       // new terrain: definitely recompute
};
