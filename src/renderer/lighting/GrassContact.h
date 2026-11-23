#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;
class GrassRenderer;

// Contact shadows of the grass tufts on the ground: under every tuft the ground is darker (the blades take sky light
// and some sun from it). Screen-space methods (SSAO) hardly hit the thin, loosely standing blades and flickered there
// when moving; this map is fixed to the world and comes from the same tufts that are drawn – the same for all players.
//
// One image kSize x kSize (R8) over ±kHalfExtent around the camera, from above: every tuft paints a soft patch
// (grasscontact.vert/.frag), patches add up (dense meadow darker than a single tuft, tall tussocks more than short
// grass). terrain.frag reads it via set 0, binding 3 (FrameLight.grassContact) up to kFadeEnd in front of the camera.
// It is only redrawn when the camera has moved kRecenterDistance or new grass was loaded.
// Performance: a few thousand small quads into a 1 MB image, only when needed (about every 0.5 s while walking);
// terrain.frag reads one more texture, only nearby.
class GrassContact {
public:
    static constexpr uint32_t kSize = 1024;
    static constexpr float    kHalfExtent = 18.0f;      // m around the center (~3.5 cm per pixel)
    static constexpr float    kRecenterDistance = 2.0f; // m: the camera may move this far from the center
    // Up to here the grass stands at full density (kGrassThinStart), so the map applies as drawn; terrain.frag fades it
    // out up to 15 m (the map reaches kHalfExtent - kRecenterDistance = 16 m in every direction)
    static constexpr float    kFadeEnd = 15.0f;

    void init(const VulkanContext& ctx);
    void destroy(VkDevice device);

    // New grass loaded: redraw at the next update
    void invalidate() { dirty_ = true; }

    // Per frame before drawing (outside a render pass); redraws if needed
    void update(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, GrassRenderer& grass, const Vec3& camera);

    VkImageView view() const { return image_.view(); }
    VkSampler   sampler() const { return sampler_; }
    // xy = corner (m), z = 1 / edge length (1/m), w = 1: valid
    void        area(float out[4]) const;

private:
    VkSampler        sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_ = VK_NULL_HANDLE;
    AttachmentImage  image_;
    float            originX_ = 0, originZ_ = 0; // corner with the smallest x/z (m)
    bool             valid_ = false;
    bool             dirty_ = true;
};
