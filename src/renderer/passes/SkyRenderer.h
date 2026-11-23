#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/Pipeline.h"

// Sky as a screen-filling triangle: gradient horizon -> zenith and sun.
class SkyRenderer {
public:
    // Pipelines depend on the target (e.g. MSAA level) and are recreated when it changes
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Expects SceneConstants to be set
    void record(VkCommandBuffer cmd) const;

private:
    VkPipeline pipeline_ = VK_NULL_HANDLE;
};
