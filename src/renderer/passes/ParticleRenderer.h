#pragma once

#include <vulkan/vulkan.h>

#include <span>

#include "renderer/ParticleData.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Zeichnet die Teilchen der Atmosphäre (ParticleData.h) instanziert: ein Viereck je Teilchen, durchscheinend mit
// vormultipliziertem Alpha – so gehen in einem Draw sowohl abdeckende (Nebel, Blätter) als auch leuchtende
// (Leuchtkäfer: Alpha 0 = rein additiv) Teilchen. Schreibt keine Tiefe; die Reihenfolge (hinten zuerst) legt
// Ambience fest. Gezeichnet nach dem Wasser, damit Nebel auch über dem Teich liegt.
class ParticleRenderer {
public:
    // layout: wie das Wasser (Set 2 = SceneCopy): Nebel liest die Tiefe für weiche Übergänge
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device);

    // Erwartet gesetzte SceneConstants und Frame-Sets (Licht, Schatten)
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot,
                std::span<const ParticleInstance> particles);

private:
    VkPipeline    pipeline_ = VK_NULL_HANDLE;
    DynamicBuffer instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
};
