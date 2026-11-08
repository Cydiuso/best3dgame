#include "renderer/SkyRenderer.h"

#include "renderer/Pipeline.h"

namespace {
const uint32_t kVertSpv[] = {
#include "sky.vert.inc"
};
const uint32_t kFragSpv[] = {
#include "sky.frag.inc"
};
} // namespace

void SkyRenderer::init(VkDevice device, VkPipelineLayout sceneLayout, VkFormat colorFormat, VkFormat depthFormat) {
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kVertSpv,
        .fragmentSpirv = kFragSpv,
        .layout = sceneLayout,
        .colorFormat = colorFormat,
        .depthFormat = depthFormat,
    });
}

void SkyRenderer::destroy(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void SkyRenderer::record(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdDraw(cmd, 3, 1, 0, 0); // Dreieck wird im Vertex-Shader erzeugt
}
