#pragma once

#include <span>

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class Overlay;
class VulkanContext;

// Zeichnet die 2D-Oberfläche (Overlay): Rechtecke und Text, ein Rechteck pro Instanz.
// Alle Rechtecke lesen aus dem Schrift-Atlas (Graustufen-Textur, siehe Font.h): Zeichen ihre Abdeckung,
// einfarbige Rechtecke einen weißen Block – so reicht eine Pipeline und ein Draw Call.
class HudRenderer {
public:
    void init(const VulkanContext& ctx); // Atlas-Textur, Sampler, Descriptor-Set; danach createPipelines
    void destroy(VkDevice device);

    // Pipeline hängt vom Ziel ab (z. B. MSAA-Stufe) und wird bei dessen Wechsel neu erzeugt
    void createPipelines(VkDevice device, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Neu gerasterte Zeichen hochladen. Vor dem Aufzeichnen des Frames aufrufen; wartet dann auf die GPU,
    // weil laufende Frames den Atlas noch lesen (kommt nur vor, wenn eine neue Schriftgröße gebraucht wird).
    void uploadFont(const VulkanContext& ctx);
    // Farbbilder (Overlay::image): ganzer Atlas kImageAtlasSize² als RGBA-Bytes (sRGB-kodiert); wartet auf die GPU
    static constexpr uint32_t kImageAtlasSize = 1024;
    void uploadImages(const VulkanContext& ctx, std::span<const uint32_t> rgba);

    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkExtent2D screen,
                const Overlay& overlay);

    // muss zu den Eingängen von hud.vert passen
    struct Instance {
        float    rect[4]; // x, y, w, h in Pixeln
        float    uv[4];   // u0, v0, u1, v1 im Atlas
        uint32_t color;   // RGBA8 (sRGB)
    };
    static_assert(sizeof(Instance) == 36, "Instance muss dicht gepackt sein");

private:
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    VkImage               atlas_ = VK_NULL_HANDLE;
    VkDeviceMemory        atlasMemory_ = VK_NULL_HANDLE;
    VkImageView           atlasView_ = VK_NULL_HANDLE;
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkImage               images_ = VK_NULL_HANDLE; // Bild-Atlas (RGBA8), Set 0 Binding 1
    VkDeviceMemory        imagesMemory_ = VK_NULL_HANDLE;
    VkImageView           imagesView_ = VK_NULL_HANDLE;
    bool                  atlasInitialized_ = false; // Layout schon einmal von UNDEFINED überführt
    bool                  srgbTarget_ = false;
    std::vector<Instance> instances_; // wiederverwendet
    DynamicBuffer         buffer_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
};
