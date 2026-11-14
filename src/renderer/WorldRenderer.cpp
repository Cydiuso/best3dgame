#include "renderer/WorldRenderer.h"

#include <algorithm>
#include <span>

#include "renderer/Pipeline.h"
#include "renderer/VulkanContext.h"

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
const uint32_t kCharacterFragSpv[] = {
#include "character.frag.inc"
};
const uint32_t kCharacterFragRtSpv[] = {
#include "character.frag.rt.inc"
};
const uint32_t kWaterFragSpv[] = {
#include "water.frag.inc"
};
const uint32_t kWaterFragRtSpv[] = {
#include "water.frag.rt.inc"
};
} // namespace

void WorldRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, VkPipelineLayout waterLayout,
                                    const TargetFormat& target) {
    GraphicsPipelineDesc opaque{
        .vertexSpirv = kWorldVertSpv,
        .fragmentSpirv = target.rayShadows ? std::span<const uint32_t>(kTerrainFragRtSpv) : kTerrainFragSpv,
        .layout = sceneLayout,
        .target = target,
        .vertexInput = meshVertexInput(),
        .depthTest = true,
        .depthWrite = true,
    };
    terrainPipeline_ = createGraphicsPipeline(device, opaque);

    GraphicsPipelineDesc character = opaque;
    character.fragmentSpirv = target.rayShadows ? std::span<const uint32_t>(kCharacterFragRtSpv) : kCharacterFragSpv;
    characterPipeline_ = createGraphicsPipeline(device, character);

    // Wasser: durchsichtig, schreibt keine Tiefe, liest die Szenenkopie (Set 1)
    GraphicsPipelineDesc water = opaque;
    water.layout = waterLayout;
    water.fragmentSpirv = target.rayShadows ? std::span<const uint32_t>(kWaterFragRtSpv) : kWaterFragSpv;
    water.depthWrite = false;
    water.alphaBlend = true;
    waterPipeline_ = createGraphicsPipeline(device, water);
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
    characterPipeline_ = waterPipeline_ = terrainPipeline_ = VK_NULL_HANDLE;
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

void WorldRenderer::recordDynamicObjects(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot,
                                         const MeshData& mesh) {
    if (mesh.indices.empty()) return;
    VkBuffer vb = dynamicVertices_.upload(ctx, frameSlot, std::as_bytes(std::span(mesh.vertices)));
    VkBuffer ib = dynamicIndices_.upload(ctx, frameSlot, std::as_bytes(std::span(mesh.indices)));

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, characterPipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
    vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, (uint32_t)mesh.indices.size(), 1, 0, 0, 0);
}
