#pragma once

#include <vulkan/vulkan.h>

// Himmel als bildschirmfüllendes Dreieck: Farbverlauf Horizont -> Zenit und Sonne.
class SkyRenderer {
public:
    void init(VkDevice device, VkPipelineLayout sceneLayout, VkFormat colorFormat, VkFormat depthFormat);
    void destroy(VkDevice device);

    // Erwartet gesetzte SceneConstants
    void record(VkCommandBuffer cmd) const;

private:
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};
