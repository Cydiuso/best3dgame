#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Buffer.h"

class VulkanContext;

// All-round image of the surroundings of the pond as a cube texture ("reflection probe"): six images (90° field of view
// each: +X, -X, +Y, -Y, +Z, -Z) from a point above the pond center. The water reads its reflection from it wherever the
// screen-space reflection (SSR) finds nothing – for example because a leaf in the foreground hides the shore trees. So
// no holes with bare sky appear.
//
// For every pixel the depth is kept too (second cube texture). So the water knows how far every thing is from the
// capture point and can trace the mirrored ray through the probe – trees land in the mirror image at their real spot,
// no matter whether close to the shore or far behind it.
//
// Drawing uses the same pipelines as the main image (same format, same MSAA level; with MSAA into a small multisample
// target and then resolved into the cube face). At most one face per frame, and only if something is outdated (new
// world, other settings, a tree at the pond moves).
//
// Performance: 6 × 512² pixels (color 6 MB + depth 6 MB); one face costs about as much as a small image without
// figures.
class ReflectionProbe {
public:
    // Pixels per cube face. 512: with 256 the mirror image at the far shore had jagged edges (the depth of the probe is
    // read unfiltered). Costs ~12 MB instead of ~3 MB and four times as many pixels per redrawn face
    static constexpr uint32_t kSize = 512;
    static constexpr int      kFaces = 6;

    void init(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkSampleCountFlagBits samples);
    void destroy(VkDevice device);
    // New MSAA level: recreate the drawing targets (does not wait – the renderer has waited for the GPU before)
    void setSamples(const VulkanContext& ctx, VkSampleCountFlagBits samples);

    // Capture point and radius of the sphere at which the water aligns its view direction (parallax). Only call when
    // the GPU reads nothing anymore (e.g. after uploading a world).
    void place(const Vec3& center, float radius);
    void invalidate() { dirtyFaces_ = (1u << kFaces) - 1; } // redraw all faces
    void invalidateNext() { dirtyFaces_ |= 1u << nextFace_; } // redraw the next face in turn
    // Level of the water reflection for the shader (Reflections in Renderer.h as a number). Only call when the GPU
    // reads nothing anymore.
    void setMode(int mode);
    bool hasDirtyFace() const { return dirtyFaces_ != 0 && placed_; }
    int  takeDirtyFace(); // next outdated face, counts as current afterwards

    Mat4  faceViewProj(int face) const;
    Vec3  faceForward(int face) const; // view direction of the face
    Vec3  center() const { return center_; }
    float radius() const { return radius_; }

    VkImage     cubeImage() const { return color_.image; }
    VkImageView faceView(int face) const { return color_.faceViews[face]; }
    VkImageView cubeView() const { return color_.cubeView; }
    VkImage     depthCubeImage() const { return depthCube_.image; }
    VkImageView depthFaceView(int face) const { return depthCube_.faceViews[face]; }
    VkImageView depthCubeView() const { return depthCube_.cubeView; }
    // Uniform: vec4(center xyz, radius), vec4(near, far plane of the faces in m, reflection level, 0) – water.frag
    VkBuffer    dataBuffer() const { return data_.buffer; }
    const AttachmentImage& msaaColor() const { return msaaColor_; } // only with MSAA
    const AttachmentImage& msaaDepth() const { return msaaDepth_; } // only with MSAA

private:
    struct Cube { // image with 6 layers: readable as a cube, writable per face as a 2D target
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    cubeView = VK_NULL_HANDLE;
        VkImageView    faceViews[kFaces]{};
    };
    static Cube createCube(const VulkanContext& ctx, VkFormat format, VkImageUsageFlags usage,
                           VkImageAspectFlags aspect);
    static void destroyCube(VkDevice device, Cube& cube);
    void        createTargets(const VulkanContext& ctx, VkSampleCountFlagBits samples);

    Cube            color_;
    Cube            depthCube_;
    VkFormat        colorFormat_ = VK_FORMAT_UNDEFINED, depthFormat_ = VK_FORMAT_UNDEFINED;
    AttachmentImage msaaColor_;
    AttachmentImage msaaDepth_;
    GpuBuffer       data_;
    void*           dataMapped_ = nullptr;
    Vec3            center_;
    float           radius_ = 1;
    int             mode_ = 2;
    uint32_t        dirtyFaces_ = 0;
    int             nextFace_ = 0; // in turn, so with continuous updating every face gets its turn
    bool            placed_ = false;
};
