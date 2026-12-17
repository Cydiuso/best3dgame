#pragma once

#include <vulkan/vulkan.h>

#include <span>
#include <vector>

#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/Frustum.h"
#include "renderer/OutlineData.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Water in world coordinates and the player figures (terrain: TerrainRenderer, trees: TreeRenderer).
class WorldRenderer {
public:
    // Pipelines depend on the target (e.g. MSAA level) and are recreated when it changes.
    // waterLayout: like sceneLayout, plus set 1 = SceneCopy (screen-space reflections)
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, VkPipelineLayout waterLayout,
                         const TargetFormat& target);
    // Figures into the depth image of the sun (depth only, without MSAA); layout without descriptor sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat, bool depthClamp);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // everything, including the meshes

    // Replaces the water mesh (waits for the GPU first)
    // surfaces: per body of water sphere and water level (Terrain::buildWaterMesh), the pond first
    void upload(const VulkanContext& ctx, const MeshData& water, std::span<const WaterSurface> surfaces);

    // Expects SceneConstants to be set. Water is transparent and comes after everything opaque.
    void recordWater(VkCommandBuffer cmd) const;    // set 1 (SceneCopy) must be bound; the waterfalls afterwards

    // Curtains of the waterfalls (Terrain::buildWaterfallMesh): one fixed mesh, uploaded once when loading (waits for
    // the GPU); recordWater draws them after the water (transparent, waterfall.frag)
    void uploadWaterfalls(const VulkanContext& ctx, const MeshData& mesh);

    // Is a body of water in the view frustum? Otherwise the renderer can skip the scene copy for the reflection.
    bool waterVisible(const Frustum& frustum) const;
    // Flat body of water for the planar reflection: the visible one that appears largest in the picture (radius divided
    // by distance); nullptr = none in the picture
    const WaterSurface* mirrorSurface(const Frustum& frustum, const Vec3& camera) const;
    // The pond at the start (reflection probe, wet shore strip); radius 0 = none
    WaterSurface pond() const { return surfaces_.empty() ? WaterSurface{} : surfaces_.front(); }

    // Player figures rebuilt every frame in world coordinates (material in the red channel, see character.frag): upload
    // once per frame, then draw as often as needed – for the picture or (shadow) into the depth image of the sun, there
    // only the first indexCount indices (behind them e.g. the axe in front of the own camera)
    void uploadDynamicObjects(const VulkanContext& ctx, int frameSlot, const MeshData& mesh);
    void recordDynamicObjects(VkCommandBuffer cmd, bool shadow = false, size_t indexCount = SIZE_MAX) const;
    // Only these triangles of the moving things, depth only (mask of the outline, OutlineRenderer)
    void recordDynamicRanges(VkCommandBuffer cmd, std::span<const OutlineData::Range> ranges) const;

    // Figures in anime style (cel shading, outlines; material in the red channel, see toon.frag): as above, but with
    // back-face culling – the outline is a copy pushed outwards and wound the other way (toon.vert).
    // In the depth image of the sun without culling (the same shadow pipeline as the other figures).
    void uploadToonObjects(const VulkanContext& ctx, int frameSlot, const MeshData& mesh);
    void recordToonObjects(VkCommandBuffer cmd, bool shadow = false) const;

    // Small landscape details (stones, ferns, branches, reed; PropModels.cpp): one fixed mesh, uploaded once when
    // loading (waits for the GPU); plants swing in the wind (props.vert). The triangles are sorted into cells
    // (kPropCell) when uploading, only the cells in the view frustum frustum are drawn (nullptr = all) – otherwise the
    // whole mesh would go through every pass, also behind the camera and into every shadow cascade (phone GPUs process
    // every triangle twice: the largest unnecessary item there)
    static constexpr float kPropCell = 32.0f; // m
    void uploadProps(const VulkanContext& ctx, const MeshData& mesh);
    int  propTriangles() const { return propTriangles_; } // last drawn in the main image
    void recordProps(VkCommandBuffer cmd, const Frustum* frustum, bool shadow = false); // small details and building pieces
    // Building pieces among the structures (models/StructureModels.h): like the small details, but rebuilt on every change
    // (waits for the GPU – building is rare enough)
    void uploadBuildings(const VulkanContext& ctx, const MeshData& mesh);

private:
    void destroyMeshes(VkDevice device);

    VkPipeline waterPipeline_ = VK_NULL_HANDLE;
    VkPipeline waterfallPipeline_ = VK_NULL_HANDLE;
    VkPipeline characterPipeline_ = VK_NULL_HANDLE;
    VkPipeline characterShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline toonPipeline_ = VK_NULL_HANDLE;
    VkPipeline propsPipeline_ = VK_NULL_HANDLE;
    VkPipeline propsShadowPipeline_ = VK_NULL_HANDLE;

    GpuMesh water_;
    GpuMesh waterfalls_;
    GpuMesh props_;
    struct PropCell { // index range of the triangles of a cell and its box (m, with margin for the wind)
        uint32_t firstIndex = 0, indexCount = 0;
        Vec3     lo, hi;
    };
    std::vector<PropCell> propCells_;
    int                   propTriangles_ = 0;
    GpuMesh buildings_;
    std::vector<WaterSurface> surfaces_; // per body of water sphere and water level

    DynamicBuffer dynamicVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer dynamicIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VkBuffer      dynamicVertexBuffer_ = VK_NULL_HANDLE; // of this frame (uploadDynamicObjects)
    VkBuffer      dynamicIndexBuffer_ = VK_NULL_HANDLE;
    uint32_t      dynamicIndexCount_ = 0;

    DynamicBuffer toonVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer toonIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VkBuffer      toonVertexBuffer_ = VK_NULL_HANDLE;
    VkBuffer      toonIndexBuffer_ = VK_NULL_HANDLE;
    uint32_t      toonIndexCount_ = 0;
};
