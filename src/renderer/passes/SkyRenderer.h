#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/Pipeline.h"

// Himmel als bildschirmfüllendes Dreieck: Farbverlauf Horizont -> Zenit und Sonne.
class SkyRenderer {
public:
    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Erwartet gesetzte SceneConstants
    void record(VkCommandBuffer cmd) const;

private:
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};
