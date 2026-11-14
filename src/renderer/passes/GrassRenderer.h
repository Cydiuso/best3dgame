#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "renderer/vulkan/Buffer.h"
#include "renderer/GrassData.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Camera;

// Zeichnet die Gras-Sprites im Umkreis der Kamera (Chunk-Culling auf der CPU, instanziertes Zeichnen).
class GrassRenderer {
public:
    static constexpr float kDrawDistance = kGrassDrawDistance;

    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt.
    // Mit MSAA bekommen die Halme per Alpha-to-Coverage weiche Kanten.
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // alles, auch die Instanzen

    void upload(const VulkanContext& ctx, const GrassData& data);

    // Erwartet gesetzte SceneConstants
    // maxDistance: kleiner für die Reflection Probe (dort zählt nur das Gras am Ufer)
    void record(VkCommandBuffer cmd, const Camera& camera, float maxDistance = kDrawDistance) const;

private:
    VkPipeline              pipeline_ = VK_NULL_HANDLE;
    GpuBuffer               instances_;
    std::vector<GrassChunk> chunks_;
};
