#pragma once

#include <vulkan/vulkan.h>

#include <span>
#include <vector>

#include "renderer/vulkan/Buffer.h"
#include "renderer/MeshData.h"
#include "renderer/ModelMotion.h"
#include "renderer/TreeData.h"

class VulkanContext;

// Scene for ray-traced shadows (shaders/shadow.glsl): acceleration structures against which the fragment shaders shoot
// a ray to the sun via ray query.
//   - per tree model one BLAS of bark (opaque) and leaves (cards; at the hit point the shader checks the leaf pattern
//   so light falls through the gaps) – near detail level – and one for the stump alone
//   - one BLAS for the terrain
//   - one BLAS for the player figures, rebuilt every frame
//   - per model from a file (ModelRenderer, e.g. the bed) a fixed BLAS
//   - one BLAS for the surfaces of a map that stand (shapes covered with a material); those of the frame (what moves
//   or is being edited) are a second geometry in the BLAS of the figures
//   - on top a TLAS with terrain, all trees (as instances of their model), the figures and the placed models, rebuilt
//   every frame
// The trees only sway in the wind in the picture, the shadow geometry stands still. Falling trees tip in the shadow
// too, felled ones only cast the shadow of their stump.
// Per frame in flight there are separate TLAS, figure BLAS and descriptor set.
class ShadowScene {
public:
    static constexpr int kSlots = 2; // = frames in flight of the renderer

    void init(const VulkanContext& ctx); // only if ctx.rayQuerySupported()
    void destroy(VkDevice device);

    // Set 0 of the scene pipelines: TLAS, tree vertices, tree indices
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Replace the static geometry (waits for the GPU)
    void setTerrain(const VulkanContext& ctx, const MeshData& terrain);
    void setTrees(const VulkanContext& ctx, const TreeData& trees);
    // Only the placements (same models): the TLAS arises anew from them every frame
    void setTreePlacements(std::span<const TreePlacement> trees) { trees_.assign(trees.begin(), trees.end()); }
    // Index = GPU slot; replaces the models from first on, the ones before stay (like ModelRenderer::upload)
    void setModels(const VulkanContext& ctx, std::span<const ModelDraw> models, size_t first = 0);
    // The surfaces that stand (Renderer::uploadSurfaces; an empty mesh: none). Waits for the GPU
    void setSurfaces(const VulkanContext& ctx, const SurfaceMesh& surfaces);

    // Builds figure BLAS and TLAS for this frame; record before vkCmdBeginRendering. The slot must be free (fence of
    // the frame waited for).
    // Of dynamicObjects only the first shadowIndexCount indices cast shadows (behind them e.g. the axe in front of the
    // own camera). Trees only within kTreeRange around camera: farther away a tree only casts pixel shadows, and tens
    // of thousands of instances cost many milliseconds per frame when building. Models likewise only within kTreeRange.
    static constexpr float kTreeRange = 300.0f;
    // movingSurfaces: the surfaces of this frame (FrameData::surfaces). onlyTrees: of the trees only these (FrameData::
    // studioOnly), empty = all
    void build(const VulkanContext& ctx, VkCommandBuffer cmd, int slot, const MeshData* dynamicObjects,
               size_t shadowIndexCount, const TreeMotionTable& motions, std::span<const ModelInstance> models,
               const Vec3& camera, const SurfaceMesh* movingSurfaces = nullptr, std::span<const uint32_t> onlyTrees = {});
    VkDescriptorSet descriptorSet(int slot) const { return slots_[slot].set; }

private:
    struct AccelStruct {
        VkAccelerationStructureKHR handle = VK_NULL_HANDLE;
        GpuBuffer                  buffer;
        VkDeviceAddress            address = 0;
        VkDeviceSize               capacity = 0;
    };
    struct Slot {
        AccelStruct tlas;
        uint32_t    tlasInstances = 0; // what the TLAS is created for
        GpuBuffer   instances;         // VkAccelerationStructureInstanceKHR, visible to the CPU
        void*       instancesMapped = nullptr;
        GpuBuffer   tlasScratch;

        AccelStruct dynamicBlas;
        GpuBuffer   dynamicVertices, dynamicIndices; // visible to the CPU
        void*       verticesMapped = nullptr;
        void*       indicesMapped = nullptr;
        GpuBuffer   surfaceVertices, surfaceIndices; // the surfaces of the frame, likewise
        void*       surfaceVerticesMapped = nullptr;
        void*       surfaceIndicesMapped = nullptr;
        GpuBuffer   dynamicScratch;

        VkDescriptorSet set = VK_NULL_HANDLE;
        bool            descriptorsDirty = true;
    };

    AccelStruct createAccelStruct(const VulkanContext& ctx, VkAccelerationStructureTypeKHR type, VkDeviceSize size);
    void        destroyAccelStruct(VkDevice device, AccelStruct& as);
    // Builds a BLAS immediately (when loading)
    AccelStruct buildStaticBlas(const VulkanContext& ctx, const std::vector<VkAccelerationStructureGeometryKHR>& geometries,
                                const std::vector<uint32_t>& primitiveCounts);
    // mesh (its first indexCount indices) and surfaces: either may be missing, not both
    void        buildDynamicBlas(const VulkanContext& ctx, VkCommandBuffer cmd, Slot& s, const MeshData* mesh,
                                 size_t indexCount, const SurfaceMesh* surfaces);
    void        buildTlas(const VulkanContext& ctx, VkCommandBuffer cmd, Slot& s, const Vec3& camera, bool withDynamic,
                          const TreeMotionTable& motions, std::span<const ModelInstance> models,
                          std::span<const uint32_t> onlyTrees);
    void        destroyModels(VkDevice device);
    void        updateDescriptors(VkDevice device, Slot& s);
    VkDeviceSize alignScratch(VkDeviceSize size) const { return size + scratchAlignment_; }
    VkDeviceAddress scratchAddress(VkDevice device, const GpuBuffer& b) const;

    PFN_vkCreateAccelerationStructureKHR           createAs_ = nullptr;
    PFN_vkDestroyAccelerationStructureKHR          destroyAs_ = nullptr;
    PFN_vkGetAccelerationStructureBuildSizesKHR    buildSizes_ = nullptr;
    PFN_vkCmdBuildAccelerationStructuresKHR        cmdBuild_ = nullptr;
    PFN_vkGetAccelerationStructureDeviceAddressKHR asAddress_ = nullptr;
    VkDeviceSize                                   scratchAlignment_ = 256;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    GpuBuffer             dummy_; // placeholder while no trees are loaded

    GpuBuffer   terrainVertices_, terrainIndices_;
    AccelStruct terrainBlas_;

    GpuBuffer                treeVertices_, treeIndices_;
    std::vector<AccelStruct> treeBlas_;          // per model
    std::vector<AccelStruct> stumpBlas_;         // per model
    std::vector<AccelStruct> trunkBlas_;         // per model: main trunk above the cut face (crown broken apart)
    std::vector<float>       cutHeights_;        // per model
    std::vector<uint32_t>    leafFirstTriangle_; // per model, for the shader (instance index)
    std::vector<TreePlacement> trees_;

    // Models from files: per ModelId position buffer, indices and BLAS (empty = not loaded)
    struct ModelBlas {
        GpuBuffer   vertices, indices;
        AccelStruct blas;
    };
    std::vector<ModelBlas> models_;
    ModelBlas              surfaces_; // the surfaces that stand, in world coordinates

    Slot slots_[kSlots];
};
