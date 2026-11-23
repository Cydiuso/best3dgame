#pragma once

#include <vulkan/vulkan.h>

#include "renderer/Camera.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Planar reflection of a water surface: the scene is drawn a second time, from a camera that stands mirrored below the
// water surface (half resolution). The clip distance cuts off everything below the surface (shaders/mirrorclip.glsl).
// The water reads the image at its own screen position, mirrored vertically, and shifts the position with the waves.
//
// Why not only SSR + reflection probe: SSR only knows what can be seen in the picture; the probe sees everything only
// from one point above the pond center – it does not know trunks and crowns from the side the mirrored ray hits (gaps
// or offset ghost images). The planar reflection is exact for a flat surface. Common in games for lakes and sea level
// (Unreal "Planar Reflections", BeamNG, postretro); SSR + probe remain the fallback for further bodies of water and the
// level "simple".
//
// One surface (one height) per frame: now the pond, with several bodies of water the most visible/nearest one.
//
// The mirror camera is a completely normal camera (mirrored position, inverted pitch, same view direction about the
// vertical axis): its image is exactly the mirror image, only upside down. This keeps the winding order of the
// triangles (backface culling as in the main image), and the water simply reads with inverted v.
//
// Performance: second pass with trees, terrain, small details, figures and grass near the shore in 1/4 of the pixels;
// only if the water is in the picture.
class PlanarReflection {
public:
    static constexpr float kGrassDistance = 40.0f; // m: grass is only visibly reflected near the shore

    // Images at half the window size (again after a size or MSAA change, destroy first)
    void create(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkExtent2D windowExtent,
                VkSampleCountFlagBits samples);
    void destroy(VkDevice device);

    VkExtent2D extent() const { return extent_; }
    bool       msaa() const { return samples_ != VK_SAMPLE_COUNT_1_BIT; }
    const AttachmentImage& color() const { return color_; }          // resolved, read by the water
    const AttachmentImage& msaaColor() const { return msaaColor_; }  // only with MSAA
    const AttachmentImage& depth() const { return depth_; }

    // Camera mirrored at the horizontal surface y = height
    static Camera mirrorCamera(const Camera& camera, float height);

private:
    AttachmentImage       color_, msaaColor_, depth_;
    VkExtent2D            extent_{};
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
};
