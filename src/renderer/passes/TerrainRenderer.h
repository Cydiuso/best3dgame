#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <vector>

#include "math/Math.h"
#include "renderer/TerrainData.h"
#include "renderer/passes/TerrainTextures.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Frustum;

// What the selection is for (one instance buffer per pass, since both are recorded in the same frame)
// Mirror: planar reflection (PlanarReflection), camera below the water surface
enum class TerrainPass : uint8_t { Main, Probe, Mirror, Count };

// Draws the terrain up to the horizon with the CDLOD method ("Continuous Distance-Dependent Level of Detail"):
//
// - The world is a quadtree; every drawn node is the same small grid patch (kPatch × kPatch squares), only of different
// size. Near the camera small nodes (64 m, one point every 2 m), far away large ones (up to 16 km). The CPU picks the
// nodes per frame (a few hundred, with a frustum test via the height min/max per node).
// - The vertex shader reads the height itself from two grids in GPU memory (terrain.vert): fine in the valley, coarse
// for the mountains. The fragment shader reads the normal per pixel from two normal grids (terrain.frag): so the
// lighting shows ribs and gullies even where the vertices lie far apart in the distance.
// - Against cracks and popping: towards the end of its range every node pulls its intermediate points continuously onto
// the grid of the next, coarser level ("morphing"). At the border both levels then match exactly.
//
// Performance: one draw per pass (instanced), a few 100 000 triangles in total up to the horizon.
class TerrainRenderer {
public:
    static constexpr int   kPatch = 32;        // squares per edge of a node
    static constexpr float kLeafSize = 64.0f;  // m, smallest node (one point every 2 m)
    static constexpr int   kLevels = 9;        // 64 m .. 16384 m
    static constexpr float kLodRange = 384.0f; // m, level 0 reaches this far; every level twice as far
    // Lean path for phone GPUs (TargetFormat::mobile): half the range per level = about half as many triangles (~470
    // 000 -> ~230 000 in the valley). The grid is then twice as coarse at every distance (2 m to 192 m instead of to
    // 384 m); the outlines of distant mountains become visibly simpler, the shading stays per pixel (normal grid).
    // Phone GPUs process every triangle twice – the amount counts more there than on the PC, which keeps its fine grid
    static constexpr float kMobileLodRange = 192.0f;

    void init(const VulkanContext& ctx); // the ground textures (still empty), descriptor set layout (set 2: grids, textures)
    void prepareWorld(const VulkanContext& ctx) { textures_.prepareWorld(ctx); } // fills them if something is new
    void setPictures(const GroundPictures& pictures) { textures_.setPictures(pictures); }
    void destroy(VkDevice device);
    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    // Set 2 with the grids (also for the terrain shadow map); VK_NULL_HANDLE while no terrain is loaded
    VkDescriptorSet descriptorSet() const { return data_[0].buffer ? set_ : VK_NULL_HANDLE; }
    float           maxHeight() const; // highest point of the terrain (m)

    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    void upload(const VulkanContext& ctx, const TerrainData& data);
    // After Terrain::updateRenderData: load only the rows that changed (the buffers of upload stay). Without waiting
    // for the GPU: the rows are copied at the start of the next frame (recordUpdates)
    void update(const VulkanContext& ctx, const TerrainData& data, const TerrainRows& rows);
    // Start of a frame, outside of render passes: copy the rows of update into the buffers
    void recordUpdates(VkDevice device, VkCommandBuffer cmd);

    // Select the nodes for a camera and draw them. frustum = nullptr: all directions (probe); maxDistance limits how
    // far is drawn. Expects SceneConstants and sets 0/1 to be set.
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, VkPipelineLayout layout, int frameSlot,
                TerrainPass pass, const Vec3& camera, const Frustum* frustum, float maxDistance);

    int lastNodeCount() const { return lastNodes_; }

private:
    // Must match the instance inputs of terrain.vert
    struct Node {
        float x, z;  // corner with the smallest x/z (m)
        float size;  // edge length (m)
        float level; // level 0..kLevels-1 (determines the morph range)
    };

    void  select(int level, int ix, int iz, const Vec3& camera, const Frustum* frustum, float maxDistance);
    float rangeOf(int level) const { return lodRange_ * (float)(1 << level); }
    // Range of the finest level (createPipelines): kLodRange, in the lean path for phone GPUs kMobileLodRange –
    // terrain.vert reads the same choice from bit 1 of its variant
    float lodRange_ = kLodRange;
    // Height min/max of a node (from the pyramid)
    struct Range {
        float lo, hi;
    };
    Range minMax(int level, int ix, int iz) const;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    // The same shaders without the branch for the mountains (terrain.frag kTerrainZone = 1): for nodes lying completely
    // below kValleyTop. The decision thus falls per node instead of per pixel – otherwise phone GPUs computed the
    // mountain part in every pixel too (Adreno 750: ~10 of the 25 ms of the terrain at 2 MPixel)
    VkPipeline            valleyPipeline_ = VK_NULL_HANDLE;
    static constexpr float kValleyTop = 30.0f; // m, as in terrain.frag ("height > 30.0")

    static constexpr uint32_t kBuffers = 7; // set 2: heights, info, normals, trunk feet (TerrainData, shaders/terrain.glsl)
    GpuBuffer data_[kBuffers];
    TerrainTextures textures_; // bindings kBuffers, kBuffers + 1
    GpuBuffer patchVertices_, patchIndices_;
    uint32_t  patchIndexCount_ = 0;
    std::array<DynamicBuffer, (size_t)TerrainPass::Count> instances_{
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}};

    // Height min/max per node, level 0 (64 m) to kLevels-1; level l has (256 >> l)² nodes
    std::array<std::vector<Range>, kLevels> minMax_;
    void computeMinMax(const TerrainData& data, int firstRow, int lastRow); // rows of smallest nodes
    // Rows of update: in a staging buffer until the next frame copies them; the staging buffer lives until no frame in
    // flight reads it any more
    struct PendingUpdate {
        GpuBuffer                                      staging;
        std::vector<std::pair<uint32_t, VkBufferCopy>> copies; // binding (index into data_), region
    };
    struct Retired {
        GpuBuffer staging;
        int       frames = 0; // frames until it is destroyed
    };
    std::vector<PendingUpdate> pending_;
    std::vector<Retired>       retired_;
    void dropUpdates(VkDevice device);
    std::vector<Node> nodes_;       // nodes with mountains (or all together when drawing: valley first)
    std::vector<Node> valleyNodes_; // nodes completely below kValleyTop
    int               lastNodes_ = 0;
};
