#pragma once

#include <vulkan/vulkan.h>

#include <span>
#include <vector>

#include "renderer/Frustum.h"
#include "renderer/ModelData.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Models from files (glTF, models/ImportedModels.h): per model a fixed mesh and per part (material) its textures (base
// color, normal map, ORM) in GPU memory, drawn as instances (one draw per part, no matter how many are placed; one draw
// per model into the depth image of the sun). Unlike the figures rebuilt every frame (dynamicObjects), a model thus
// costs no CPU time per frame – even with many triangles. Lit like the figures (characterlight.glsl), with shadows in
// all three modes.
class ModelRenderer {
public:
    // Farther away a model is not drawn (a bed is only a few pixels large there, but costs all triangles)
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

    // Replace models from index first on (index = ModelId; empty ones are not drawn), the ones before stay – so the
    // models of a project come behind the fixed ones without reloading those. Waits for the GPU.
    void upload(const VulkanContext& ctx, std::span<const ModelData> models, size_t first = 0);
    bool has(ModelId id) const { return (size_t)id < models_.size() && models_[(size_t)id].indexCount > 0; }

    // Upload the instances of this frame. In the picture (frustum) only visible ones are drawn, into the depth image of
    // the sun and into the reflection all within kMaxDistance around camera
    void prepare(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                 const Frustum& frustum, const Vec3& camera);
    // Expects SceneConstants to be set and sets 0/1 bound (layout as with createPipelines).
    // visibleOnly: only those in the view frustum of the main image (otherwise all within reach: reflection)
    void record(VkCommandBuffer cmd, VkPipelineLayout layout, bool visibleOnly) const;
    void recordShadow(VkCommandBuffer cmd) const; // depth image of the sun
    // Mask of the outline (OutlineRenderer): these instances once more, depth only – upload, then draw
    void prepareOutline(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances);
    void recordOutline(VkCommandBuffer cmd) const;

private:
    struct GpuTexture {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
    };
    static constexpr int kTextures = 3; // base color, normal map, ORM (bindings 0, 1, 2 in model.frag)
    struct GpuPart {                    // ModelPart: triangles from firstIndex with their own textures
        uint32_t        firstIndex = 0, indexCount = 0;
        int             sharedMaterial = -1; // index of a preceding GPU model, or own textures
        GpuTexture      textures[kTextures];
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    struct GpuModel {
        GpuBuffer            vertices, indices;
        uint32_t             indexCount = 0; // all parts (shadows: one draw without textures)
        float                radius = 0;
        Vec3                 center;
        std::vector<GpuPart> parts;
        // Instances of this frame: from firstInstance, the first visibleCount of them in the picture
        uint32_t             firstInstance = 0, visibleCount = 0, instanceCount = 0, skyCount = 0;
    };

    // Texture with all mipmaps; empty image: one pixel in fallback (RGBA), so the shader can always read something
    GpuTexture createTexture(const VulkanContext& ctx, const ModelTexture& data, VkFormat format,
                             const uint8_t (&fallback)[4]);
    void destroyModels(VkDevice device, size_t first = 0); // from index first
    VkDescriptorSet createSet(VkDevice device, const GpuTexture (&textures)[kTextures]);
    void bindBuffers(VkCommandBuffer cmd, const GpuModel& model) const;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    VkPipeline            shadowPipeline_ = VK_NULL_HANDLE;

    std::vector<GpuModel> models_;
    DynamicBuffer         instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer              instanceBuffer_ = VK_NULL_HANDLE; // of this frame
    // Instances of the outline: per model (index as models_) first and count in their own buffer
    struct OutlineRange {
        uint32_t first = 0, count = 0;
    };
    std::vector<OutlineRange> outlineRanges_;
    DynamicBuffer             outlineInstances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer                  outlineBuffer_ = VK_NULL_HANDLE; // of this frame
};
