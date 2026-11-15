#include "renderer/passes/WorldRenderer.h"

#include <algorithm>
#include <span>

#include "renderer/vulkan/Pipeline.h"
#include "renderer/vulkan/VulkanContext.h"

namespace {
const uint32_t kWorldVertSpv[] = {
#include "world.vert.inc"
};
const uint32_t kPropsVertSpv[] = {
#include "props.vert.inc"
};
const uint32_t kPropsCasterVertSpv[] = { // ohne Wind, für die Shadow Maps
#include "props.vert.caster.inc"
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
const uint32_t kToonVertSpv[] = {
#include "toon.vert.inc"
};
const uint32_t kToonFragSpv[] = {
#include "toon.frag.inc"
};
const uint32_t kToonFragRtSpv[] = {
#include "toon.frag.rt.inc"
};
const uint32_t kToonFragSmSpv[] = {
#include "toon.frag.sm.inc"
};
const uint32_t kWaterVertSpv[] = {
#include "water.vert.inc"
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
const uint32_t kWaterfallVertSpv[] = {
#include "waterfall.vert.inc"
};
const uint32_t kWaterfallFragSpv[] = {
#include "waterfall.frag.inc"
};
const uint32_t kWaterfallFragRtSpv[] = {
#include "waterfall.frag.rt.inc"
};
const uint32_t kWaterfallFragSmSpv[] = {
#include "waterfall.frag.sm.inc"
};
} // namespace

void WorldRenderer::createPipelines(VkDevice device, VkPipelineLayout sceneLayout, VkPipelineLayout waterLayout,
                                    const TargetFormat& target) {
    GraphicsPipelineDesc character{
        .vertexSpirv = kWorldVertSpv,
        .fragmentSpirv = shaderFor(target.shadows, kCharacterFragSpv, kCharacterFragSmSpv, kCharacterFragRtSpv),
        .layout = sceneLayout,
        .target = target,
        .vertexInput = meshVertexInput(),
        .depthTest = true,
        .depthWrite = true,
    };
    characterPipeline_ = createGraphicsPipeline(device, character);

    GraphicsPipelineDesc props = character;
    props.vertexSpirv = kPropsVertSpv; // Wind für Pflanzen
    propsPipeline_ = createGraphicsPipeline(device, props);

    GraphicsPipelineDesc toon = character;
    toon.vertexSpirv = kToonVertSpv;
    toon.fragmentSpirv = shaderFor(target.shadows, kToonFragSpv, kToonFragSmSpv, kToonFragRtSpv);
    toon.cullMode = VK_CULL_MODE_BACK_BIT;
    toonPipeline_ = createGraphicsPipeline(device, toon);

    // Wasser: durchsichtig, schreibt keine Tiefe, liest die Szenenkopie (Set 1)
    GraphicsPipelineDesc water = character;
    water.layout = waterLayout;
    water.vertexSpirv = kWaterVertSpv; // Windwellen heben und senken das Gitter
    water.fragmentSpirv = shaderFor(target.shadows, kWaterFragSpv, kWaterFragSmSpv, kWaterFragRtSpv);
    water.vertexInput = waterVertexInput(); // dazu die Flusskoordinaten (Flow-Map entlang des Laufs)
    water.depthWrite = false;
    water.alphaBlend = true;
    waterPipeline_ = createGraphicsPipeline(device, water);
    GraphicsPipelineDesc waterfall = character; // Standard-Vertexformat, durchsichtig wie das Wasser
    waterfall.layout = waterLayout;
    waterfall.vertexSpirv = kWaterfallVertSpv;
    waterfall.fragmentSpirv = shaderFor(target.shadows, kWaterfallFragSpv, kWaterfallFragSmSpv, kWaterfallFragRtSpv);
    waterfall.depthWrite = false;
    waterfall.alphaBlend = true;
    waterfallPipeline_ = createGraphicsPipeline(device, waterfall);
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
    GraphicsPipelineDesc props = desc;
    props.vertexSpirv = kPropsCasterVertSpv;
    propsShadowPipeline_ = createGraphicsPipeline(device, props);
}

void WorldRenderer::destroy(VkDevice device) {
    destroyMeshes(device);
    dynamicVertices_.destroy(device);
    dynamicIndices_.destroy(device);
    toonVertices_.destroy(device);
    toonIndices_.destroy(device);
    destroyPipelines(device);
}

void WorldRenderer::destroyPipelines(VkDevice device) {
    vkDestroyPipeline(device, characterPipeline_, nullptr);
    vkDestroyPipeline(device, waterPipeline_, nullptr);
    vkDestroyPipeline(device, waterfallPipeline_, nullptr);
    vkDestroyPipeline(device, characterShadowPipeline_, nullptr);
    vkDestroyPipeline(device, toonPipeline_, nullptr);
    vkDestroyPipeline(device, propsPipeline_, nullptr);
    vkDestroyPipeline(device, propsShadowPipeline_, nullptr);
    characterPipeline_ = waterPipeline_ = waterfallPipeline_ = characterShadowPipeline_ = toonPipeline_ = VK_NULL_HANDLE;
    propsPipeline_ = propsShadowPipeline_ = VK_NULL_HANDLE;
}

void WorldRenderer::destroyMeshes(VkDevice device) {
    destroyMesh(device, water_);
    destroyMesh(device, waterfalls_);
    destroyMesh(device, props_);
    destroyMesh(device, buildings_);
}

void WorldRenderer::upload(const VulkanContext& ctx, const MeshData& water, std::span<const WaterSurface> surfaces) {
    vkDeviceWaitIdle(ctx.device());
    destroyMesh(ctx.device(), water_);
    water_ = uploadMesh(ctx, water);
    surfaces_.assign(surfaces.begin(), surfaces.end());
}

bool WorldRenderer::waterVisible(const Frustum& frustum) const {
    for (const WaterSurface& s : surfaces_)
        if (s.radius > 0 && frustum.sphereVisible(s.center, s.radius)) return true;
    return false;
}

const WaterSurface* WorldRenderer::mirrorSurface(const Frustum& frustum, const Vec3& camera) const {
    const WaterSurface* best = nullptr;
    float bestSize = 0;
    for (const WaterSurface& s : surfaces_) {
        if (!s.flat || s.radius <= 0 || !frustum.sphereVisible(s.center, s.radius)) continue;
        // Wie groß es im Bild erscheint (grob): Radius durch Abstand zur nächsten Stelle der Kugel
        const float size = s.radius / std::max(length(s.center - camera) - s.radius, 1.0f);
        if (size > bestSize) {
            bestSize = size;
            best = &s;
        }
    }
    return best;
}

void WorldRenderer::recordWater(VkCommandBuffer cmd) const {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline_);
    drawMesh(cmd, water_);
    if (waterfalls_.indexCount > 0) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterfallPipeline_);
        drawMesh(cmd, waterfalls_);
    }
}

void WorldRenderer::uploadWaterfalls(const VulkanContext& ctx, const MeshData& mesh) {
    vkDeviceWaitIdle(ctx.device());
    destroyMesh(ctx.device(), waterfalls_);
    waterfalls_ = uploadMesh(ctx, mesh);
}

void WorldRenderer::uploadProps(const VulkanContext& ctx, const MeshData& mesh) {
    vkDeviceWaitIdle(ctx.device());
    destroyMesh(ctx.device(), props_);
    if (!mesh.indices.empty()) props_ = uploadMesh(ctx, mesh);
}

void WorldRenderer::recordProps(VkCommandBuffer cmd, bool shadow) const {
    if (props_.indexCount == 0 && buildings_.indexCount == 0) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow ? propsShadowPipeline_ : propsPipeline_);
    drawMesh(cmd, props_);
    drawMesh(cmd, buildings_);
}

void WorldRenderer::uploadBuildings(const VulkanContext& ctx, const MeshData& mesh) {
    vkDeviceWaitIdle(ctx.device());
    destroyMesh(ctx.device(), buildings_);
    buildings_ = uploadMesh(ctx, mesh);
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

void WorldRenderer::uploadToonObjects(const VulkanContext& ctx, int frameSlot, const MeshData& mesh) {
    toonIndexCount_ = (uint32_t)mesh.indices.size();
    if (mesh.indices.empty()) return;
    toonVertexBuffer_ = toonVertices_.upload(ctx, frameSlot, std::as_bytes(std::span(mesh.vertices)));
    toonIndexBuffer_ = toonIndices_.upload(ctx, frameSlot, std::as_bytes(std::span(mesh.indices)));
}

void WorldRenderer::recordToonObjects(VkCommandBuffer cmd, bool shadow) const {
    if (toonIndexCount_ == 0) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow ? characterShadowPipeline_ : toonPipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &toonVertexBuffer_, &offset);
    vkCmdBindIndexBuffer(cmd, toonIndexBuffer_, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, toonIndexCount_, 1, 0, 0, 0);
}
