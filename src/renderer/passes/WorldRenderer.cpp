#include "renderer/passes/WorldRenderer.h"

#include <cmath>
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
const uint32_t kPropsCasterVertSpv[] = { // without wind, for the shadow maps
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
    props.vertexSpirv = kPropsVertSpv; // wind for plants
    props.coarseShading = true;
    propsPipeline_ = createGraphicsPipeline(device, props);

    GraphicsPipelineDesc toon = character;
    toon.vertexSpirv = kToonVertSpv;
    toon.fragmentSpirv = shaderFor(target.shadows, kToonFragSpv, kToonFragSmSpv, kToonFragRtSpv);
    toon.cullMode = VK_CULL_MODE_BACK_BIT;
    toonPipeline_ = createGraphicsPipeline(device, toon);

    // Water: transparent, writes no depth, reads the scene copy (set 1)
    GraphicsPipelineDesc water = character;
    water.layout = waterLayout;
    water.vertexSpirv = kWaterVertSpv; // wind waves raise and lower the grid
    water.fragmentSpirv = shaderFor(target.shadows, kWaterFragSpv, kWaterFragSmSpv, kWaterFragRtSpv);
    water.vertexInput = waterVertexInput(); // plus the river coordinates (flow map along the course)
    water.depthWrite = false;
    water.alphaBlend = true;
    waterPipeline_ = createGraphicsPipeline(device, water);
    GraphicsPipelineDesc waterfall = character; // standard vertex format, transparent like the water
    waterfall.layout = waterLayout;
    waterfall.vertexSpirv = kWaterfallVertSpv;
    waterfall.fragmentSpirv = shaderFor(target.shadows, kWaterfallFragSpv, kWaterfallFragSmSpv, kWaterfallFragRtSpv);
    waterfall.depthWrite = false;
    waterfall.alphaBlend = true;
    waterfallPipeline_ = createGraphicsPipeline(device, waterfall);
}

void WorldRenderer::createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat, bool depthClamp) {
    const GraphicsPipelineDesc desc{
        .vertexSpirv = kWorldVertSpv, // depth only: no fragment shader
        .layout = layout,
        .target = {.depth = depthFormat},
        .vertexInput = meshVertexInput(),
        .depthTest = true,
        .depthWrite = true,
        .depthBiasConstant = 1.5f,
        .depthBiasSlope = 2.0f,
        .depthClamp = depthClamp,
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
        // How large it appears in the picture (roughly): radius divided by the distance to the nearest point of the
        // sphere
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
    propCells_.clear();
    propTriangles_ = 0;
    if (mesh.indices.empty()) return;

    // Sort the triangles into cells (by their centroid): per cell one contiguous index range
    const size_t triangles = mesh.indices.size() / 3;
    const auto cellOf = [&](size_t t) {
        const Vec3 c = (mesh.vertices[mesh.indices[t * 3]].position + mesh.vertices[mesh.indices[t * 3 + 1]].position +
                        mesh.vertices[mesh.indices[t * 3 + 2]].position) * (1.0f / 3.0f);
        return std::pair((int32_t)std::floor(c.z / kPropCell), (int32_t)std::floor(c.x / kPropCell));
    };
    std::vector<uint32_t> order(triangles);
    std::vector<std::pair<int32_t, int32_t>> cells(triangles);
    for (size_t t = 0; t < triangles; ++t) {
        order[t] = (uint32_t)t;
        cells[t] = cellOf(t);
    }
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return cells[a] < cells[b]; });

    MeshData sorted;
    sorted.vertices = mesh.vertices;
    sorted.indices.reserve(mesh.indices.size());
    for (size_t k = 0; k < triangles; ++k) {
        const uint32_t t = order[k];
        if (k == 0 || cells[t] != cells[order[k - 1]])
            propCells_.push_back({(uint32_t)sorted.indices.size(), 0, Vec3{1e9f, 1e9f, 1e9f}, Vec3{-1e9f, -1e9f, -1e9f}});
        PropCell& cell = propCells_.back();
        for (int v = 0; v < 3; ++v) {
            const uint32_t index = mesh.indices[(size_t)t * 3 + v];
            const Vec3& p = mesh.vertices[index].position;
            cell.lo = Vec3{std::min(cell.lo.x, p.x), std::min(cell.lo.y, p.y), std::min(cell.lo.z, p.z)};
            cell.hi = Vec3{std::max(cell.hi.x, p.x), std::max(cell.hi.y, p.y), std::max(cell.hi.z, p.z)};
            sorted.indices.push_back(index);
        }
        cell.indexCount += 3;
    }
    // Margin: plants swing beyond their rest position in the wind (props.vert)
    for (PropCell& cell : propCells_) {
        cell.lo = cell.lo - Vec3{1.0f, 1.0f, 1.0f};
        cell.hi = cell.hi + Vec3{1.0f, 1.0f, 1.0f};
    }
    props_ = uploadMesh(ctx, sorted);
}

void WorldRenderer::recordProps(VkCommandBuffer cmd, const Frustum* frustum, bool shadow) {
    if (props_.indexCount == 0 && buildings_.indexCount == 0) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow ? propsShadowPipeline_ : propsPipeline_);
    if (props_.indexCount > 0) {
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &props_.vertexBuffer.buffer, &offset);
        vkCmdBindIndexBuffer(cmd, props_.indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);
        // Visible cells; merge neighbors in the buffer into one draw
        uint32_t runFirst = 0, runCount = 0, drawn = 0;
        for (const PropCell& cell : propCells_) {
            const bool visible = !frustum || frustum->boxVisible(cell.lo, cell.hi);
            if (visible && runCount > 0 && runFirst + runCount == cell.firstIndex) {
                runCount += cell.indexCount;
                continue;
            }
            if (runCount > 0) vkCmdDrawIndexed(cmd, runCount, 1, runFirst, 0, 0);
            drawn += runCount;
            runFirst = cell.firstIndex;
            runCount = visible ? cell.indexCount : 0;
        }
        if (runCount > 0) vkCmdDrawIndexed(cmd, runCount, 1, runFirst, 0, 0);
        drawn += runCount;
        if (!shadow) propTriangles_ = (int)(drawn / 3);
    }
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

void WorldRenderer::recordDynamicRanges(VkCommandBuffer cmd, std::span<const OutlineData::Range> ranges) const {
    if (dynamicIndexCount_ == 0 || ranges.empty()) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, characterShadowPipeline_);
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &dynamicVertexBuffer_, &offset);
    vkCmdBindIndexBuffer(cmd, dynamicIndexBuffer_, 0, VK_INDEX_TYPE_UINT32);
    for (const OutlineData::Range& r : ranges)
        if (r.indexCount > 0 && r.firstIndex + r.indexCount <= dynamicIndexCount_)
            vkCmdDrawIndexed(cmd, r.indexCount, 1, r.firstIndex, 0, 0);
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
