#include "renderer/WorldRenderer.h"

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
const uint32_t kObjectFragSpv[] = {
#include "object.frag.inc"
};
const uint32_t kWaterFragSpv[] = {
#include "water.frag.inc"
};
} // namespace

void WorldRenderer::init(VkDevice device, VkPipelineLayout sceneLayout, VkFormat colorFormat, VkFormat depthFormat) {
    GraphicsPipelineDesc opaque{
        .vertexSpirv = kWorldVertSpv,
        .fragmentSpirv = kTerrainFragSpv,
        .layout = sceneLayout,
        .colorFormat = colorFormat,
        .depthFormat = depthFormat,
        .vertexInput = meshVertexInput(),
        .depthTest = true,
        .depthWrite = true,
    };
    terrainPipeline_ = createGraphicsPipeline(device, opaque);

    opaque.fragmentSpirv = kObjectFragSpv;
    objectPipeline_ = createGraphicsPipeline(device, opaque);

    // Wasser: durchsichtig, schreibt keine Tiefe
    GraphicsPipelineDesc water = opaque;
    water.fragmentSpirv = kWaterFragSpv;
    water.depthWrite = false;
    water.alphaBlend = true;
    waterPipeline_ = createGraphicsPipeline(device, water);
}

void WorldRenderer::destroy(VkDevice device) {
    destroyMeshes(device);
    dynamicVertices_.destroy(device);
    dynamicIndices_.destroy(device);
    vkDestroyPipeline(device, waterPipeline_, nullptr);
    vkDestroyPipeline(device, objectPipeline_, nullptr);
    vkDestroyPipeline(device, terrainPipeline_, nullptr);
    waterPipeline_ = objectPipeline_ = terrainPipeline_ = VK_NULL_HANDLE;
}

void WorldRenderer::destroyMeshes(VkDevice device) {
    destroyMesh(device, terrain_);
    destroyMesh(device, objects_);
    destroyMesh(device, water_);
}

void WorldRenderer::upload(const VulkanContext& ctx, const MeshData& terrain, const MeshData& objects,
                           const MeshData& water) {
    vkDeviceWaitIdle(ctx.device());
    destroyMeshes(ctx.device());
    terrain_ = uploadMesh(ctx, terrain);
    objects_ = uploadMesh(ctx, objects);
    water_ = uploadMesh(ctx, water);
}

void WorldRenderer::recordOpaque(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, terrainPipeline_);
    drawMesh(cmd, terrain_);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, objectPipeline_);
    drawMesh(cmd, objects_);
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

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, objectPipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &offset);
    vkCmdBindIndexBuffer(cmd, ib, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, (uint32_t)mesh.indices.size(), 1, 0, 0, 0);
}
