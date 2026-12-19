#pragma once

#include <vulkan/vulkan.h>

#include <span>

#include "renderer/ParticleData.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Draws the particles of the ambience (ParticleData.h) instanced: one quad per particle, translucent with premultiplied
// alpha – so both covering (fog, leaves) and glowing (fireflies: alpha 0 = purely additive) particles go into one draw.
// Writes no depth; Ambience determines the order (back to front). Drawn after the water so fog also lies over the pond.
// Also the boxes of mist of a map (FogVolumeInstance, recordFog): 36 vertices each, fogvolume.frag gathers the mist
// along the view ray up to the depth of the scene - one layer over the pixels the box covers, cheap.
class ParticleRenderer {
public:
    // layout: like the water (set 2 = SceneCopy): fog reads the depth for soft transitions
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device);

    // Expects SceneConstants and frame sets (light, shadows) to be set. Decals use their own
    // instance buffer since they are recorded before water, regular particles after it.
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot,
                std::span<const ParticleInstance> particles, bool decals = false);
    // Boxes of mist (needs the depth of SceneCopy in set 2; before the particles)
    void recordFog(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, std::span<const FogVolumeInstance> fogs);

private:
    VkPipeline    pipeline_ = VK_NULL_HANDLE;
    VkPipeline    fogPipeline_ = VK_NULL_HANDLE;
    DynamicBuffer instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer decalInstances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer fogInstances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
};
