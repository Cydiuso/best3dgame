#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

class VulkanContext;

// Bodentexturen des Geländes: je Material (shaders/terrainmaterials.glsl: Wiese, Erde, Waldboden, Fels, Geröll,
// Schnee, Schlamm) eine nahtlos kachelbare Kachel. Zwei Textur-Arrays mit Mipmaps: Farbe + Höhe (sRGB, Höhe im Alpha)
// und Normale (RG).
//
// Woher: Bilddateien neben dem Programm (textures/terrain/<name>_color|normal|height.jpg, Quelle ambientCG, CC0 –
// siehe assets/terrain/QUELLEN.txt). Fehlt eine, wird das Material beim Start auf der GPU gebacken (terrainbake.frag).
// Die Mipmaps und die anisotrope Filterung verhindern Flimmern in der Ferne.
//
// Speicher: 7 Ebenen zu 1024² mit Mipmaps, 4 + 2 Byte je Pixel ≈ 56 MB. Laden: JPGs parallel (~100 ms).
class TerrainTextures {
public:
    static constexpr uint32_t kSize = 1024; // Pixel je Kante (terrainbake.frag)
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
    struct LayerImages { // aus Dateien, Pixel bereits im Format der Arrays (leer = backen)
        std::vector<uint8_t> albedo; // RGBA: Farbe + Höhe
        std::vector<uint8_t> normal; // RG
    };
    void createTexture(const VulkanContext& ctx, Texture& t, VkFormat format);
    static std::vector<LayerImages> loadFiles();
    void fill(const VulkanContext& ctx, const std::vector<LayerImages>& files);

    Texture   albedo_, normal_;
    VkSampler sampler_ = VK_NULL_HANDLE;
};
