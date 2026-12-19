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
const uint32_t kFogVertSpv[] = {
#include "fogvolume.vert.inc"
};
const uint32_t kFogFragSpv[] = {
#include "fogvolume.frag.inc"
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

const VkVertexInputBindingDescription kFogBindings[] = {
    {.binding = 0, .stride = (uint32_t)sizeof(FogVolumeInstance), .inputRate = VK_VERTEX_INPUT_RATE_INSTANCE},
};
const VkVertexInputAttributeDescription kFogAttributes[] = {
    {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(FogVolumeInstance, center)},
    {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(FogVolumeInstance, half)},
    {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = (uint32_t)offsetof(FogVolumeInstance, color)},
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
    // Boxes of mist: no depth test (what stands in front of the far side of the box ends the ray in the shader, by the
    // depth of the scene copy), both sides (the shader keeps the far one)
    fogPipeline_ = createGraphicsPipeline(device, {
        .vertexSpirv = kFogVertSpv,
        .fragmentSpirv = kFogFragSpv,
        .layout = layout,
        .target = target,
        .vertexInput = {kFogBindings, kFogAttributes},
        .depthTest = false,
        .depthWrite = false,
        .alphaBlend = true,
        .premultipliedAlpha = true,
    });
}

void ParticleRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, pipeline_, nullptr);
    vkDestroyPipeline(device, fogPipeline_, nullptr);
    pipeline_ = fogPipeline_ = VK_NULL_HANDLE;
}

void ParticleRenderer::destroy(VkDevice device) {
    instances_.destroy(device);
    decalInstances_.destroy(device);
    fogInstances_.destroy(device);
    destroyPipelines(device);
}

void ParticleRenderer::record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot,
                              std::span<const ParticleInstance> particles, bool decals) {
    if (particles.empty()) return;
    VkBuffer buffer = (decals ? decalInstances_ : instances_).upload(ctx, frameSlot, std::as_bytes(particles));
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &offset);
    vkCmdDraw(cmd, 6, (uint32_t)particles.size(), 0, 0);
}

void ParticleRenderer::recordFog(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot,
                                 std::span<const FogVolumeInstance> fogs) {
    if (fogs.empty()) return;
    VkBuffer buffer = fogInstances_.upload(ctx, frameSlot, std::as_bytes(fogs));
    const VkDeviceSize offset = 0;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fogPipeline_);
    vkCmdBindVertexBuffers(cmd, 0, 1, &buffer, &offset);
    vkCmdDraw(cmd, 36, (uint32_t)fogs.size(), 0, 0);
}
