#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "renderer/Buffer.h"
#include "renderer/GrassData.h"

class VulkanContext;
struct Camera;

// Zeichnet die Gras-Sprites im Umkreis der Kamera (Chunk-Culling auf der CPU, instanziertes Zeichnen).
class GrassRenderer {
public:
    static constexpr float kDrawDistance = kGrassDrawDistance;

    void init(VkDevice device, VkPipelineLayout sceneLayout, VkFormat colorFormat, VkFormat depthFormat);
    void destroy(VkDevice device);

    void upload(const VulkanContext& ctx, const GrassData& data);

    // Erwartet gesetzte SceneConstants
    void record(VkCommandBuffer cmd, const Camera& camera) const;

private:
    VkPipeline              pipeline_ = VK_NULL_HANDLE;
    GpuBuffer               instances_;
    std::vector<GrassChunk> chunks_;
};
