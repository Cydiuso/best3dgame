#include "renderer/passes/SkyRenderer.h"

#include "renderer/vulkan/Pipeline.h"

namespace {
const uint32_t kVertSpv[] = {
#include "sky.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "sky.frag.inc"
};
} // namespace

void SkyRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target) {
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = sceneLayout,
        .target = target,
        // Liegt auf der Fernebene (Tiefe 0, Reversed-Z) und besteht den Test "größer oder gleich" nur dort, wo noch nichts
        // gezeichnet ist: als Letztes gezeichnet rechnet der Himmel nur die Pixel, in denen er zu sehen ist (auf
        // Handy-GPUs spart das einen ganzen Bildschirm voll Shader)
        .depthTest = true,
    });
}

void SkyRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void SkyRenderer::record(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdDraw(cmd, 3, 1, 0, 0); // Dreieck wird im Vertex-Shader erzeugt
}
