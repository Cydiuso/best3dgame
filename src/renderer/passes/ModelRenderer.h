#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <map>
#include <span>
#include <unordered_map>
#include <vector>

#include "renderer/Frustum.h"
#include "renderer/ModelMotion.h"
#include "renderer/OutlineData.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Camera;

// Models from files (glTF, models/ImportedModels.h): per model a fixed mesh and per part (material) its textures (base
// color, normal map, ORM) in GPU memory. Opaque parts are instanced with one draw per part and one shadow draw per
// model. Translucent parts are drawn individually in depth order and receive shadows without casting them.
//
// An image is in video memory once: parts that name the same one (ModelTexture::id - the files of a project often hold
// the same steel and concrete) share it, and parts with the same three images share their descriptor set.
//
// Surfaces (SurfaceMesh): the shapes of a map covered with materials of the project - drawn the same way (the same
// shaders and shadows), one draw per material. The materials are uploaded once (uploadMaterials), the mesh of what
// stands too (uploadSurfaces); what moves or is being edited comes per frame (prepare).
class ModelRenderer {
public:
    // Farther away a model is not drawn (a piece of furniture is only a few pixels large there, but costs all triangles)
    static constexpr float kMaxDistance = 250.0f; // m

    void init(const VulkanContext& ctx); // before the pipeline layouts (setLayout)
    void destroy(VkDevice device);

    // Set 2 of the model pipelines: base color, normal map, ORM
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // layout = set 0/1 like the world, set 2 = setLayout()
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    // Into the depth image of the sun (depth only); layout without descriptor sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat, bool depthClamp);
    void destroyPipelines(VkDevice device);

    // Replace models from index first on (index = GPU slot; empty ones are not drawn), the ones before stay – so the
    // models of a project come behind the fixed ones without reloading those. Waits for the GPU.
    void upload(const VulkanContext& ctx, std::span<const ModelDraw> models, size_t first = 0);
    // Its opaque triangles, to draw them once more elsewhere (motion vectors)
    struct Geometry {
        VkBuffer vertices = VK_NULL_HANDLE, indices = VK_NULL_HANDLE;
        uint32_t stride = 0, indexCount = 0;
    };
    Geometry geometry(ModelId id) const;
    bool has(ModelId id) const { return (size_t)id < models_.size() && models_[(size_t)id].indexCount > 0; }
    // The materials of the surfaces (index = SurfaceMesh::Part::material); replaces those before, images that stay
    // are not loaded again. Waits for the GPU
    void uploadMaterials(const VulkanContext& ctx, std::span<const SurfaceTextures> materials);
    // The surfaces that stand, until the next call (an empty mesh: none). Waits for the GPU
    void uploadSurfaces(const VulkanContext& ctx, const SurfaceMesh& mesh);

    // Upload the instances of this frame. In the picture (frustum) only visible ones are drawn, into the depth image of
    // the sun and into the reflection all within kMaxDistance around camera. moving: the surfaces of this frame
    void prepare(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                 const Frustum& frustum, const Vec3& camera, const SurfaceMesh* moving = nullptr);
    // Expects SceneConstants to be set and sets 0/1 bound (layout as with createPipelines).
    // visibleOnly: only those in the view frustum of the main image (otherwise all within reach: reflection)
    void record(VkCommandBuffer cmd, VkPipelineLayout layout, bool visibleOnly) const;
    // After opaque geometry and sky. Sort separately for the main and mirrored cameras.
    void recordBlended(VkCommandBuffer cmd, VkPipelineLayout layout, const Camera& camera, bool visibleOnly);
    void recordShadow(VkCommandBuffer cmd) const; // depth image of the sun
    // Mask of the outline (OutlineRenderer): these instances once more, depth only – upload, then draw.
    // surfaceRanges: triangles of the surfaces of this frame (the mesh handed to prepare)
    void prepareOutline(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                        std::span<const OutlineData::Range> surfaceRanges = {});
    void recordOutline(VkCommandBuffer cmd) const;

    struct GpuTexture {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
        VkDeviceSize   bytes = 0; // of video memory
        uint32_t       users = 0; // materials that show it
    };
    // Texture with all mipmaps (also for ReliefRenderer)
    static GpuTexture createTexture(const VulkanContext& ctx, int width, int height, std::span<const uint8_t> pixels, VkFormat format);
    static void       destroyTexture(VkDevice device, GpuTexture& texture);
    // The same without waiting for the GPU: the copy is recorded into cmd (outside a pass of rendering). staging holds
    // the pixels and has to live until cmd has run
    static GpuTexture recordTexture(const VulkanContext& ctx, VkCommandBuffer cmd, int width, int height,
                                    std::span<const uint8_t> pixels, VkFormat format, GpuBuffer& staging);

private:
    static constexpr int kTextures = 3; // base color, normal map, ORM (bindings 0, 1, 2 in model.frag)
    // The three images of a part or material (ModelTexture::id, 0 = none: the standard pixel) and its descriptor set,
    // shared by all that show the same three
    using MaterialKey = std::array<uint64_t, kTextures>;
    struct GpuMaterial {
        VkDescriptorSet set = VK_NULL_HANDLE;
        uint32_t        users = 0;
    };
    struct MaterialUse { // what a part or a material of the surfaces holds (release gives it back)
        MaterialKey     key{};
        VkDescriptorSet set = VK_NULL_HANDLE; // none: no room for more (not drawn)
    };
    struct GpuPart {                    // ModelPart: triangles from firstIndex with their own textures
        uint32_t    firstIndex = 0, indexCount = 0;
        MaterialUse material;
        float       opacity = -1; // negative for opaque parts
        Vec3        center;       // local sort point of a translucent part
    };
    struct GpuModel {
        GpuBuffer            vertices, indices;
        uint32_t             indexCount = 0, shadowIndexCount = 0;
        float                radius = 0;
        Vec3                 center;
        std::vector<GpuPart> parts;
        // Instances of this frame: from firstInstance, the first visibleCount of them in the picture
        uint32_t             firstInstance = 0, visibleCount = 0, instanceCount = 0, skyCount = 0;
    };

    // The set of these three images: the one that is there, otherwise made (images not in video memory yet are
    // loaded). release: one user less - what nobody shows any more is freed
    MaterialUse acquire(const VulkanContext& ctx, const TextureRef& baseColor, const TextureRef& normal,
                        const TextureRef& orm);
    MaterialUse share(const MaterialUse& use); // one user more of a set that is there
    void release(VkDevice device, MaterialUse& use);
    void destroyModel(VkDevice device, GpuModel& model);
    void bindBuffers(VkCommandBuffer cmd, const GpuModel& model) const;
    void logMemory() const;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    VkPipeline            blendPipeline_ = VK_NULL_HANDLE;
    VkPipeline            shadowPipeline_ = VK_NULL_HANDLE;

    std::vector<GpuModel> models_;
    struct BlendDraw {
        uint32_t model, part, instance;
        Vec3 center;
        bool visible;
        float depth = 0;
    };
    std::vector<BlendDraw> blends_;
    DynamicBuffer         instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer              instanceBuffer_ = VK_NULL_HANDLE; // of this frame

    // Images by ModelTexture::id * 2 + (0 = colors, sRGB; 1 = numbers) and the sets of their combinations
    std::unordered_map<uint64_t, GpuTexture> textures_;
    std::map<MaterialKey, GpuMaterial>       materials_;
    GpuTexture                               standard_[kTextures]; // one pixel each, for a part without that image
    size_t                                   loggedTextures_ = 0;

    // Surfaces: their materials, the mesh that stands, the one of this frame. Both are drawn as one instance that
    // stands at the origin unturned (the last one of the instances of the frame)
    struct Surfaces {
        VkBuffer                       vertices = VK_NULL_HANDLE, indices = VK_NULL_HANDLE;
        uint32_t                       indexCount = 0;
        std::vector<SurfaceMesh::Part> parts;
    };
    void recordSurfaceParts(VkCommandBuffer cmd, VkPipelineLayout layout, const Surfaces& surfaces) const;
    std::vector<MaterialUse> surfaceMaterials_;
    GpuBuffer                fixedVertices_, fixedIndices_;
    Surfaces                 fixed_, moving_;
    DynamicBuffer            movingVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer            movingIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    uint32_t                 originInstance_ = 0;       // its index among the instances of this frame
    uint32_t                 outlineOrigin_ = 0;        // ... and among those of the outline
    std::vector<OutlineData::Range> outlineSurfaces_;   // of this frame
    // Instances of the outline: per model (index as models_) first and count in their own buffer
    struct OutlineRange {
        uint32_t first = 0, count = 0;
    };
    std::vector<OutlineRange> outlineRanges_;
    DynamicBuffer             outlineInstances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer                  outlineBuffer_ = VK_NULL_HANDLE; // of this frame
};
