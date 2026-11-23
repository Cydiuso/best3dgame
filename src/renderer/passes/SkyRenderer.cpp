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
        // Lies on the far plane (depth 0, reversed-Z) and passes the test "greater or equal" only where nothing has
        // been drawn yet: drawn last, the sky only computes the pixels in which it can be seen (on phone GPUs this
        // saves a whole screen full of shader work)
        .depthTest = true,
    });
}

void SkyRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void SkyRenderer::record(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdDraw(cmd, 3, 1, 0, 0); // the triangle is generated in the vertex shader
}
