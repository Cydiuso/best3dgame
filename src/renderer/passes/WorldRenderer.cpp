#include "renderer/passes/WorldRenderer.h"

#include <algorithm>
#include <span>

#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {
const uint32_t kWorldVertSpv[] = {
#include "world.vert.inc"
};
const uint32_t kTerrainFragSpv[] = {
#include "terrain.frag.inc"
};
const uint32_t kTerrainFragRtSpv[] = {
#include "terrain.frag.rt.inc"
};
const uint32_t kTerrainFragSmSpv[] = {
#include "terrain.frag.sm.inc"
};
const uint32_t kCharacterFragSpv[] = {
#include "character.frag.inc"
};
const uint32_t kCharacterFragRtSpv[] = {
#include "character.frag.rt.inc"
};
const uint32_t kCharacterFragSmSpv[] = {
#include "character.frag.sm.inc"
};
const uint32_t kWaterFragSpv[] = {
#include "water.frag.inc"
};
const uint32_t kWaterFragRtSpv[] = {
#include "water.frag.rt.inc"
};
const uint32_t kWaterFragSmSpv[] = {
#include "water.frag.sm.inc"
};
} // namespace

void WorldRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, VkPipelineLayout waterLayout,
                                    const TargetFormat& target) {
    GraphicsPipelineDesc opaque{
        .vertexSpirv = kWorldVertSpv,
        .fragmentSpirv = shaderFor(target.shadows, kTerrainFragSpv, kTerrainFragSmSpv, kTerrainFragRtSpv),
        .layout = sceneLayout,
        .target = target,
        .vertexInput = meshVertexInput(),
        .depthTest = true,
        .depthWrite = true,
    };
    terrainPipeline_ = createGraphicsPipeline(device, opaque);

    GraphicsPipelineDesc character = opaque;
    character.fragmentSpirv = shaderFor(target.shadows, kCharacterFragSpv, kCharacterFragSmSpv, kCharacterFragRtSpv);
    characterPipeline_ = createGraphicsPipeline(device, character);

    // Wasser: durchsichtig, schreibt keine Tiefe, liest die Szenenkopie (Set 1)
    GraphicsPipelineDesc water = opaque;
    water.layout = waterLayout;
    water.fragmentSpirv = shaderFor(target.shadows, kWaterFragSpv, kWaterFragSmSpv, kWaterFragRtSpv);
    water.depthWrite = false;
    water.alphaBlend = true;
    waterPipeline_ = createGraphicsPipeline(device, water);
}

void WorldRenderer::createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat) {
    const GraphicsPipelineDesc desc{
        .vertexSpirv = kWorldVertSpv, // nur Tiefe: kein Fragment-Shader
        .layout = layout,
        .target = {.depth = depthFormat},
        .vertexInput = meshVertexInput(),
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
    };
    characterShadowPipeline_ = createGraphicsPipeline(device, desc);
}

void WorldRenderer::destroy(VkDevice device) {
    destroyMeshes(device);
    dynamicVertices_.destroy(device);
    dynamicIndices_.destroy(device);
    destroyPipelines(device);
}

void WorldRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, characterPipeline_, nullptr);
    vkDestroyPipeline(device, waterPipeline_, nullptr);
    vkDestroyPipeline(device, terrainPipeline_, nullptr);
    vkDestroyPipeline(device, characterShadowPipeline_, nullptr);
    characterPipeline_ = waterPipeline_ = terrainPipeline_ = characterShadowPipeline_ = VK_NULL_HANDLE;
}

void WorldRenderer::destroyMeshes(VkDevice device) {
    destroyMesh(device, terrain_);
    destroyMesh(device, water_);
}

void WorldRenderer::upload(const VulkanContext& ctx, const MeshData& terrain, const MeshData& water) {
    vkDeviceWaitIdle(ctx.device());
    destroyMeshes(ctx.device());
    terrain_ = uploadMesh(ctx, terrain);
    water_ = uploadMesh(ctx, water);

    // Umschließende Kugel: Mitte der Box um alle Punkte, Radius bis zum fernsten Punkt
    waterRadius_ = 0;
    if (water.vertices.empty()) return;
    Vec3 lo = water.vertices[0].position, hi = lo;
    for (const Vertex& v : water.vertices) {
        lo = {std::min(lo.x, v.position.x), std::min(lo.y, v.position.y), std::min(lo.z, v.position.z)};
        hi = {std::max(hi.x, v.position.x), std::max(hi.y, v.position.y), std::max(hi.z, v.position.z)};
    }
    waterCenter_ = (lo + hi) * 0.5f;
    for (const Vertex& v : water.vertices) waterRadius_ = std::max(waterRadius_, length(v.position - waterCenter_));
    waterRadius_ += 0.5f; // Wellen ragen etwas über die Fläche
}

bool WorldRenderer::waterVisible(const Frustum& frustum) const {
    return waterRadius_ > 0 && frustum.sphereVisible(waterCenter_, waterRadius_);
}

void WorldRenderer::recordOpaque(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, terrainPipeline_);
    drawMesh(cmd, terrain_);
}

void WorldRenderer::recordWater(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline_);
    drawMesh(cmd, water_);
}

void WorldRenderer::uploadDynamicObjects(const VulkanContext& ctx, int frameSlot, const MeshData& mesh) {
    dynamicIndexCount_ = (uint32_t)mesh.indices.size();
    if (mesh.indices.empty()) return;
    dynamicVertexBuffer_ = dynamicVertices_.upload(ctx, frameSlot, std::as_bytes(std::span(mesh.vertices)));
    dynamicIndexBuffer_ = dynamicIndices_.upload(ctx, frameSlot, std::as_bytes(std::span(mesh.indices)));
}

void WorldRenderer::recordDynamicObjects(VkCommandBuffer cmd, bool shadow, size_t indexCount) const {
    const uint32_t count = (uint32_t)std::min<size_t>(indexCount, dynamicIndexCount_);
    if (count == 0) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow ? characterShadowPipeline_ : characterPipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &dynamicVertexBuffer_, &offset);
    vkCmdBindIndexBuffer(cmd, dynamicIndexBuffer_, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, count, 1, 0, 0, 0);
}
