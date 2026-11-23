#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>

#include "math/Math.h"
#include "renderer/vulkan/Buffer.h"

class VulkanContext;
struct Camera;

// Sun shadows without ray tracing: the scene is drawn from the sun's point of view as a depth image; a point lies in
// shadow if something there is closer to the sun (shaders/shadow.glsl, MAP_SHADOWS).
//
// Four "cascades" (layers of an image array): each covers a section of the view frustum – near a small area (sharp),
// far a large one (coarse). The last one (up to kSplits[3]) is the far view: in it every tree is only a simple shape
// (cone or ellipsoid, treefarshadow.*) – so distant trees cast shadows too, and the border of the finely drawn shadows
// at 130 m does not stand out as an edge. Every cascade is a sphere around its section, snapped to the pixel grid so
// the shadow edges do not flicker when moving. The near cascade is redrawn every frame, the others alternately
// (Renderer).
//
// The trees stand still in it (without wind, tree.vert with -DSHADOW_CASTER) – otherwise the shadow edges would move by
// single pixels with every gust and flicker.
//
// Performance: layers of 2048² (64 MB at 32 bits). The near cascade uses the whole layer (~1.5 cm per pixel), middle
// and far only a corner of 1024² (~10 or ~40 cm), the far view the whole again (~70 cm; cheap, only one draw with one
// quad per tree) – expensive is drawing the many overlapping leaf cards, and that grows with the pixel count. Only
// trees and figures are drawn (terrain casts no shadows – hills are already darker by their slope; this saves most of
// the geometry).
class ShadowMaps {
public:
    static constexpr int      kCascades = 4;
    static constexpr uint32_t kSize = 2048;                                // pixels per edge of a layer
    static constexpr uint32_t kResolution[kCascades] = {2048, 1024, 1024, 2048}; // used corner per cascade (pixels)
    // Level "low" (setLowDetail, for weaker GPUs): all cascades 1024² – the near one ~3 cm instead of ~1.5 cm per
    // pixel; on a Radeon 890M this saves ~3 ms per frame (drawing the leaf cards grows with the pixel count)
    static constexpr uint32_t kLowResolution[kCascades] = {1024, 1024, 1024, 1024};
    static constexpr float    kSplits[kCascades] = {10.0f, 35.0f, 130.0f, 500.0f}; // end of the cascades (m in front of the camera)
    static constexpr int      kSlots = 2;                                  // frames in flight (uniform per frame)

    void init(const VulkanContext& ctx, VkFormat depthFormat);
    void destroy(VkDevice device);

    // Compute the cascades for this frame from camera and sun direction and write them into the uniform buffer of slot.
    // Only the cascades in redraw (bit c = cascade c) get a new position – only they are drawn, the others keep
    // position and image from last time.
    void update(int slot, const Camera& camera, float aspect, const Vec3& sunDirection, uint32_t redraw);

    const Mat4& cascade(int c) const { return cascades_[c]; } // world -> depth image of cascade c

    // Used edge length of cascade c in pixels (depending on the level). After a change redraw all cascades
    uint32_t resolution(int c) const { return lowDetail_ ? kLowResolution[c] : kResolution[c]; }
    void     setLowDetail(bool low) { lowDetail_ = low; }
    bool     lowDetail() const { return lowDetail_; }

    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    VkDescriptorSet       descriptorSet(int slot) const { return slots_[slot].set; }
    VkImage               image() const { return image_; }
    VkImageView           layerView(int c) const { return layerViews_[c]; }

private:
    struct Slot {
        GpuBuffer       uniforms;
        void*           mapped = nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };

    VkImage                                image_ = VK_NULL_HANDLE;
    VkDeviceMemory                         memory_ = VK_NULL_HANDLE;
    VkImageView                            arrayView_ = VK_NULL_HANDLE;
    std::array<VkImageView, kCascades>     layerViews_{};
    VkSampler                              sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout                  setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool                       pool_ = VK_NULL_HANDLE;
    std::array<Slot, kSlots>               slots_;
    std::array<Mat4, kCascades>            cascades_{};
    std::array<float, kCascades>           texel_{}; // edge length of a pixel in m
    bool                                   lowDetail_ = false;
};
