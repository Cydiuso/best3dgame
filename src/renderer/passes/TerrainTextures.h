#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

class VulkanContext;

// Bodentexturen des Geländes: je Material (shaders/terrainmaterials.glsl: Wiese, Erde, Waldboden, Fels, Geröll,
// Schnee, Schlamm) eine nahtlos kachelbare Kachel, beim Start auf der GPU gebacken (terrainbake.frag) – es gibt keine
// Bilddateien. Zwei Textur-Arrays mit Mipmaps: Farbe + Höhe (sRGB, Höhe im Alpha) und Normale (RG).
//
// Warum gebacken statt im Gelände-Shader gerechnet: aufwendige Muster (Kiesel, Laub, Felsplatten) kosten beim Backen
// einmal, im Bild nur einen Texturzugriff; die Mipmaps und die anisotrope Filterung verhindern Flimmern in der Ferne
// ganz von selbst.
//
// Speicher: 7 Ebenen zu 512² mit Mipmaps, 4 + 2 Byte je Pixel ≈ 14 MB.
class TerrainTextures {
public:
    static constexpr uint32_t kSize = 512;  // Pixel je Kante (terrainbake.frag)
    static constexpr uint32_t kLayers = 7;  // Materialien (terrainmaterials.glsl kMatCount)

    void create(const VulkanContext& ctx); // anlegen und backen (wartet auf die GPU)
    void destroy(VkDevice device);

    VkImageView albedoView() const { return albedo_.arrayView; }
    VkImageView normalView() const { return normal_.arrayView; }
    VkSampler   sampler() const { return sampler_; }

private:
    struct Texture {
        VkFormat       format = VK_FORMAT_UNDEFINED;
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    arrayView = VK_NULL_HANDLE;
    };
    void createTexture(const VulkanContext& ctx, Texture& t, VkFormat format);
    void bake(const VulkanContext& ctx);

    Texture   albedo_, normal_;
    VkSampler sampler_ = VK_NULL_HANDLE;
};
