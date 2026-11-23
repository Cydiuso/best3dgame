#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/GrassData.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Camera;

// Draws the grass sprites around the camera (chunk culling on the CPU, instanced drawing).
class GrassRenderer {
public:
    static constexpr float kDrawDistance = kGrassDrawDistance;

    // Pipelines depend on the target (e.g. MSAA level) and are recreated when it changes.
    // With MSAA the blades get soft edges via alpha-to-coverage.
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // everything, including the instances

    // New tufts (game/GrassField streams them around the camera). No waiting for the GPU: every frame slot loads the
    // data into its own buffer at the next draw.
    void setData(const GrassData& data);

    // Expects SceneConstants to be set
    // maxDistance: smaller for the reflection probe (only the grass at the shore counts there)
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Camera& camera,
                float maxDistance = kDrawDistance);

    // All tufts of the chunks in the rectangle (m) with verticesPerTuft vertices per tuft, without thinning; the caller
    // sets pipeline and push constants (GrassContact: one patch per tuft). Instances as in grass.vert
    // Tufts last drawn by record (kVerticesPerTuft vertices each)
    int  lastTufts() const { return lastTufts_; }
    void drawTufts(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, float minX, float minZ, float maxX,
                   float maxZ, uint32_t verticesPerTuft);

private:
    int  lastTufts_ = 0; // tufts last drawn in the picture (statistics)
    void uploadSlot(const VulkanContext& ctx, int frameSlot); // new state: load into the buffer of this slot

    VkPipeline              pipeline_ = VK_NULL_HANDLE;
    GrassData     data_;
    uint64_t      version_ = 0;                        // setData counts up
    DynamicBuffer instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer      slotBuffer_[DynamicBuffer::kMaxSlots] = {};
    uint64_t      slotVersion_[DynamicBuffer::kMaxSlots] = {}; // which state lies in the buffer of the slot
};
