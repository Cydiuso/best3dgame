#include "renderer/passes/ParticleRenderer.h"

#include <cstddef>

#include "renderer/vulkan/VulkanContext.h"

namespace {

const uint32_t kVertSpv[] = {
#include "particle.vert.inc"
};
const uint32_t kVertRtSpv[] = {
#include "particle.vert.rt.inc"
};
const uint32_t kVertSmSpv[] = {
#include "particle.vert.sm.inc"
};
const uint32_t kFragSpv[] = {
#include "particle.frag.inc"
};

const VkVertexInputBindingDescription kBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(ParticleInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT,
     .offset = (uint32_t)offsetof(ParticleInstance, position)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT,
     .offset = (uint32_t)offsetof(ParticleInstance, color)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT,
     .offset = (uint32_t)offsetof(ParticleInstance, kind)},
};

} // namespace

void ParticleRenderer::createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target) {
    // Shadows only in the vertex shader (one value per particle is enough), the fragment shader is the same for all
    // modes
    pipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = shaderFor(target.shadows, kVertSpv, kVertSmSpv, kVertRtSpv),
        .fragmentSpirv = kFragSpv,
        .layout = layout,
        .target = target,
        .vertexInput = {kBindings, kAttributes},
        .depthTest = true,
        .depthWrite = false,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
}

void ParticleRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    pipeline_ = VK_NULL_HANDLE;
}

void ParticleRenderer::destroy(VkDevice device) {
    instances_.destroy(device);
    destroyPipelines(device);
}

void ParticleRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot,
                              std::span<const ParticleInstance> particles) {
    if (particles.empty()) return;
    VkBuffer buffer = instances_.upload(ctx, frameSlot, std::as_bytes(particles));
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &offset);
    vkCmdDraw(cmd, 6, (uint32_t)particles.size(), 0, 0);
}
