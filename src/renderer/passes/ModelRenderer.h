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

// Modelle aus Dateien (glTF, models/ImportedModels.h): je Modell ein festes Mesh und je Teil (Material) seine Texturen
// (Grundfarbe, Normal Map, ORM) im GPU-Speicher, gezeichnet als Instanzen (ein Draw je Teil, egal wie viele
// aufgestellt sind; ins Tiefenbild der Sonne ein Draw je Modell). Anders als die jedes
// Frame neu gebauten Figuren (dynamicObjects) kostet ein Modell so keine CPU-Zeit je Frame – auch bei vielen
// Dreiecken. Beleuchtet wie die Figuren (characterlight.glsl), mit Schatten in allen drei Modi.
class ModelRenderer {
public:
    // Weiter weg wird ein Modell nicht gezeichnet (ein Bett ist dort nur noch wenige Pixel groß, kostet aber alle
    // Dreiecke)
    static constexpr float kMaxDistance = 250.0f; // m

    void init(const VulkanContext& ctx); // vor den Pipeline-Layouts (setLayout)
    void destroy(VkDevice device);

    // Set 2 der Modell-Pipelines: Grundfarbe, Normal Map, ORM
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // layout = Set 0/1 wie die Welt, Set 2 = setLayout()
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    // Ins Tiefenbild der Sonne (nur Tiefe); layout ohne Descriptor-Sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat);
    void destroyPipelines(VkDevice device);

    // Modelle ab Index first ersetzen (Index = ModelId; leere werden nicht gezeichnet), die davor bleiben – so
    // kommen die Modelle eines Projekts hinter die festen, ohne diese neu zu laden. Wartet auf die GPU.
    void upload(const VulkanContext& ctx, std::span<const ModelData> models, size_t first = 0);
    bool has(ModelId id) const { return (size_t)id < models_.size() && models_[(size_t)id].indexCount > 0; }

    // Instanzen dieses Frames hochladen. Im Bild (frustum) werden nur sichtbare gezeichnet, ins Tiefenbild der Sonne
    // und in die Spiegelung alle bis kMaxDistance um camera
    void prepare(const VulkanContext& ctx, int frameSlot, std::span<const ModelInstance> instances,
                 const Frustum& frustum, const Vec3& camera);
    // Erwartet gesetzte SceneConstants und gebundene Sets 0/1 (layout wie bei createPipelines).
    // visibleOnly: nur die im Sichtkegel des Hauptbilds (sonst alle in Reichweite: Spiegelung)
    void record(VkCommandBuffer cmd, VkPipelineLayout layout, bool visibleOnly) const;
    void recordShadow(VkCommandBuffer cmd) const; // Tiefenbild der Sonne

private:
    struct GpuTexture {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
    };
    static constexpr int kTextures = 3; // Grundfarbe, Normal Map, ORM (Bindings 0, 1, 2 in model.frag)
    struct GpuPart {                    // ModelPart: Dreiecke ab firstIndex mit eigenen Texturen
        uint32_t        firstIndex = 0, indexCount = 0;
        GpuTexture      textures[kTextures];
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    struct GpuModel {
        GpuBuffer            vertices, indices;
        uint32_t             indexCount = 0; // alle Teile (Schatten: ein Draw ohne Texturen)
        float                radius = 0;
        Vec3                 center;
        std::vector<GpuPart> parts;
        // Instanzen dieses Frames: ab firstInstance, die ersten visibleCount davon im Bild
        uint32_t             firstInstance = 0, visibleCount = 0, instanceCount = 0;
    };

    // Textur mit allen Mipmaps; leeres Bild: ein Pixel in fallback (RGBA), damit der Shader immer etwas lesen kann
    GpuTexture createTexture(const VulkanContext& ctx, const ModelTexture& data, VkFormat format,
                             const uint8_t (&fallback)[4]);
    void destroyModels(VkDevice device, size_t first = 0); // ab Index first
    VkDescriptorSet createSet(VkDevice device, const GpuTexture (&textures)[kTextures]);
    void bindBuffers(VkCommandBuffer cmd, const GpuModel& model) const;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    VkPipeline            shadowPipeline_ = VK_NULL_HANDLE;

    std::vector<GpuModel> models_;
    DynamicBuffer         instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer              instanceBuffer_ = VK_NULL_HANDLE; // dieses Frames
};
