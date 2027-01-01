#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <vector>

#include "renderer/MotionHistory.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/DynamicBuffer.h"

class VulkanContext;

// A thing of the picture that may have moved by itself: its triangles and where it stands
struct MotionObject {
    uint64_t     kind = 0; // the same for all that are drawn from the same mesh
    Mat4         place;    // model -> world
    VkBuffer     vertices = VK_NULL_HANDLE, indices = VK_NULL_HANDLE; // the position (3 floats) first in each vertex; 32-bit indices
    VkDeviceSize vertexOffset = 0, indexOffset = 0;
    uint32_t     stride = 0, first = 0, count = 0;
};

// What the motion vectors of a picture are made from
struct MotionPicture {
    VkImageView  depth = VK_NULL_HANDLE; // one sample per pixel, reversed (1 = near), in the layout kDepthLayout
    VkExtent2D   extent{};
    Mat4         viewProj;               // world -> clip space, without the offset of an upscaler
    bool         farStands = false;      // where nothing was drawn nothing moves (else: as far away as can be)
    bool         same = false;           // the picture shown last once more
    std::vector<MotionObject> objects;
};

// Motion vectors: for every pixel of a picture how far away in the picture before was what it shows (RG16F; before - now, as a
// share of the width and the height, y down) - what temporal upscalers (FSR, DLSS, XeSS) and temporal anti-aliasing ask for.
// None of them is built in: this prepares them (Renderer::upscalerInput). Off by default, then nothing of it exists.
//
// First the whole picture from its depth (what stands moves with the camera), then the things that have moved once more
// with their places of both pictures. Not in it: figures and trees bent by the CPU or the wind, water, particles and what
// a screen rune draws flat behind and in front of a ground in depth - an upscaler gets those as standing still in the world.
class MotionVectors {
public:
    static constexpr VkFormat      kFormat = VK_FORMAT_R16G16_SFLOAT;
    static constexpr VkImageLayout kDepthLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL; // (as SceneCopy)

    void destroy(VkDevice device); // the GPU must have nothing to do
    // Outside a pass of rendering. offset: of this picture inside the pixel (upscalerJitter), the vectors are without it
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkFormat depthFormat, const MotionPicture& picture,
                PixelOffset offset);
    // The vectors as colours over the whole target (to look at and to test): 128 = stands, 4 steps per pixel it has moved,
    // red to the right, green down. In a pass of rendering; only after record()
    void show(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkFormat target, VkExtent2D extent);

    VkImageView view() const { return motion_.view(); } // readable by fragment and compute shaders after record()
    bool        reset() const { return reset_; }        // no picture before this one that has to do with it
    void        cut() { known_ = false; }               // the next picture shows something else

private:
    void init(const VulkanContext& ctx);
    void resize(const VulkanContext& ctx, VkExtent2D extent);
    VkPipeline pipelineFor(VkDevice device, uint32_t stride);

    AttachmentImage       motion_;
    VkExtent2D            extent_{};
    Mat4                  before_;
    bool                  known_ = false, reset_ = true;
    MotionHistory         history_;
    VkFormat              depthFormat_ = VK_FORMAT_UNDEFINED, shownFormat_ = VK_FORMAT_UNDEFINED;
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       depthSets_[DynamicBuffer::kMaxSlots] = {}, motionSets_[DynamicBuffer::kMaxSlots] = {};
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            wholePipeline_ = VK_NULL_HANDLE, showPipeline_ = VK_NULL_HANDLE;
    std::vector<std::pair<uint32_t, VkPipeline>> objectPipelines_; // by the bytes of a vertex
};
