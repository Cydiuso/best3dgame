#pragma once

#include <vulkan/vulkan.h>

#include <vector>

#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/TreeData.h"

class VulkanContext;

// What the trees are drawn for. Every pass has its own instance buffer so later passes of the same frame do not
// overwrite it (at most one call per pass per frame).
// The far-view cascade of the shadow maps draws no real trees (recordFarShadow), hence only three shadow passes.
// Mirror: planar reflection (like Main, from the mirrored camera)
// Outline: only chosen trees, depth only, from the camera (mask of OutlineRenderer)
enum class TreePass : uint8_t { Main, Probe, Mirror, Shadow0, Shadow1, Shadow2, Outline, Count };

// Draws the trees instanced: per frame the visible trees are determined (frustum, distance), assigned to a detail level
// (both in the transition range, with blending) and drawn with one call per model, level and part (whole tree, tipped
// tree above the stump, stump alone) – first the leaves, then the bark. The search only covers the grid cells (kCell)
// around the camera: the valley has tens of thousands of trees.
//
// Distant trees (from kFarStart, out beyond the valley) are only an impostor: an upright quad with an outline
// (treefar.vert/.frag). For this all trees lie fixed in GPU memory, one draw for all; the shader discards near ones,
// and per frame only one byte per tree is added (felled/falling/growing: do not draw as an impostor). Between kFarStart
// and kMaxDistance real tree and impostor blend into each other with a dither pattern.
class TreeRenderer {
public:
    static constexpr float kLodDistance = 45.0f;  // m, middle of the transition near -> far
    static constexpr float kLodBand = 8.0f;       // m, width of the transition
    // Shader detail "simple": the full level only up to 28 m. A near tree has 5 000-12 000 triangles, a far one 1 300-2
    // 500 – the ~37 near trees of the dense test view were 300 000 of the 500 000 tree triangles
    static constexpr float kSimpleLodDistance = 28.0f;
    static constexpr float kMaxDistance = 340.0f; // m, real trees this far (faded out from kFarStart before that)
    static constexpr float kFarStart = 300.0f;    // m, from here distant trees as impostors (treefar.vert)
    // Shader detail "simple" (TargetFormat::simpleShading): impostors already from 120 m. On phone GPUs real trees
    // mainly cost geometry (Adreno 750: ~18 ms up to 300 m in the dense test view, almost independent of the resolution);
    // treefar.vert likewise
    static constexpr float kSimpleFarStart = 120.0f;
    static constexpr float kSimpleMaxDistance = 160.0f;
    // Lean path for phone GPUs (TargetFormat::mobile): impostors already from 70 m (treefar.vert kTreeVariant 1) –
    // halves the tree triangles there once more
    static constexpr float kMobileFarStart = 70.0f;
    static constexpr float kMobileMaxDistance = 100.0f;
    static constexpr float kCell = 64.0f;         // m, grid cell for the search

    // Pipelines depend on the target (e.g. MSAA level) and are recreated when it changes.
    // With MSAA the leaves get soft edges via alpha-to-coverage.
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    // Once per frame before recordFar/recordFarShadow: which trees are currently moving (those not as impostor/shape)
    void prepareFar(const VulkanContext& ctx, int frameSlot, const TreeMotionTable& motions);
    // Distant trees as impostors (one draw for all). Expects SceneConstants and sets 0/1 to be set.
    void recordFar(VkCommandBuffer cmd) const;
    // All trees as simple shapes into the depth image of the far-view cascade (treefarshadow.*, one draw)
    void recordFarShadow(VkCommandBuffer cmd) const;
    // Depth only for the shadow maps (without color target, without MSAA, with depth bias); layout without descriptor
    // sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // everything, including the models

    // Replaces models and trees (waits for the GPU first)
    void upload(const VulkanContext& ctx, const TreeData& data);
    // Only the placements anew (the same models as at the last upload): grid and distant trees, without the mesh
    void setPlacements(const VulkanContext& ctx, std::span<const TreePlacement> trees);

    size_t treeCount() const { return trees_.size(); }

    // Expects SceneConstants to be set. motions: trees currently being felled, felled or growing back.
    // cameraPosition picks the detail level (for shadows that of the game camera, so they match the picture).
    // Shadow passes draw with the depth pipelines.
    // only: the trees to draw (numbers as uploaded) – all others are left out; empty: all, with TreePass::Outline none
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Mat4& viewProj,
                const Vec3& cameraPosition, const TreeMotionTable& motions, TreePass pass = TreePass::Main,
                float maxDistance = kMaxDistance, std::span<const uint32_t> only = {});
    // Foot point of a tree (m), e.g. to check whether a moving tree stands at the pond
    Vec3 treePosition(size_t tree) const { return {trees_[tree].x, trees_[tree].y, trees_[tree].z}; }

    // Trees last drawn per level (for statistics)
    int lastDrawn(int lod) const { return drawn_[lod]; }
    // Triangles of all real trees in the main image of the last frame (leaves and bark)
    int lastTriangles() const { return triangles_; }

private:
    struct FarTree { // must match the inputs of treefar.vert
        float x, y, z, height;
        float halfWidth, outline, tint; // outline: FarOutline + half width of the trunk as a share (0..1)
        uint32_t leaf, through, bark;    // PlantLook
    };
    struct Cell {
        uint32_t first = 0, count = 0; // trees cellTrees_[first .. first+count)
        float    lo = 0, hi = 0;       // height min/max (foot to top), for the frustum test
    };

    float      farStart_ = kFarStart;  // depending on the shader detail (createPipelines)
    float      lodDistance_ = kLodDistance;
    float      farEnd_ = kMaxDistance;
    VkPipeline farPipeline_ = VK_NULL_HANDLE;
    VkPipeline farShadowPipeline_ = VK_NULL_HANDLE;
    GpuBuffer  farTrees_;
    DynamicBuffer farHidden_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer   farHiddenFrame_ = VK_NULL_HANDLE; // from prepareFar for this frame
    std::vector<uint8_t> hiddenScratch_;
    int                   gridSide_ = 0;
    float                 gridHalf_ = 0;
    std::vector<Cell>     cells_;
    std::vector<uint32_t> cellTrees_;

    VkPipeline barkPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafPipeline_ = VK_NULL_HANDLE;
    // With TargetFormat::depthPrepass, without MSAA: depth prepass (treedepth.frag), afterwards leaves and bark only
    // where the depth matches (GraphicsPipelineDesc::depthEqual, shaders without discard). Otherwise it stays with the
    // cutout via alpha-to-coverage in one pass (the pipelines here are then empty)
    VkPipeline depthPipeline_ = VK_NULL_HANDLE;
    VkPipeline barkAfterPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafAfterPipeline_ = VK_NULL_HANDLE;
    VkPipeline barkShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafShadowPipeline_ = VK_NULL_HANDLE;
    GpuMesh    mesh_;

    std::vector<TreeModelRanges>           models_;
    std::vector<TreePlacement>             trees_;
    std::vector<std::vector<TreeInstance>> buckets_;   // per model, level and part, reused
    std::vector<TreeInstance>              instances_; // all buckets one after the other
    std::vector<uint32_t>                  firstInstance_; // per bucket: first instance in instances_
    DynamicBuffer instanceBuffers_[(size_t)TreePass::Count] = {
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}};
    int                                    drawn_[kTreeLodCount] = {};
    int                                    triangles_ = 0;
};
