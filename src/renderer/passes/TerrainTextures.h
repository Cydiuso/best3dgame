#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <future>
#include <vector>

class VulkanContext;

// Ground textures of the terrain: per material (shaders/terrainmaterials.glsl: meadow, earth, forest floor, rock,
// scree, snow, mud) one seamlessly tileable tile. Two texture arrays with mipmaps: color + height (sRGB, height in
// alpha) and normal (RG).
//
// From where: image files next to the program (textures/terrain/<name>_color|normal|height.jpg, source ambientCG, CC0 –
// see assets/terrain/SOURCES.txt). If one is missing, the material is baked on the GPU at startup (terrainbake.frag).
// The mipmaps and the anisotropic filtering prevent flicker in the distance.
//
// Memory: 7 layers of 1024² with mipmaps, 4 + 2 bytes per pixel ≈ 56 MB. Loading: JPGs in parallel (~100 ms).
class TerrainTextures {
public:
    static constexpr uint32_t kSize = 1024; // pixels per edge (terrainbake.frag)
    static constexpr uint32_t kLayers = 7;  // materials (terrainmaterials.glsl kMatCount)

    void create(const VulkanContext& ctx); // the two arrays, still empty
    // Reads the files and bakes what is missing (waits for the GPU), once: before the first picture that shows a
    // ground. A game of screens never pays for it.
    void prepareWorld(const VulkanContext& ctx);
    // Starts reading the image files on other threads. Call it early when a world is going to be shown:
    // prepareWorld() then finds them read instead of waiting for them.
    static void precompute();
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
    struct LayerImages { // from files, pixels already in the format of the arrays (empty = bake)
        std::vector<uint8_t> albedo; // RGBA: color + height
        std::vector<uint8_t> normal; // RG
    };
    void createTexture(const VulkanContext& ctx, Texture& t, VkFormat format);
    static std::vector<LayerImages> loadFiles();
    static inline std::future<std::vector<LayerImages>> earlyFiles; // started by precompute(), taken by create()
    void fill(const VulkanContext& ctx, const std::vector<LayerImages>& files);

    Texture   albedo_, normal_;
    bool      filled_ = false; // prepareWorld() ran
    VkSampler sampler_ = VK_NULL_HANDLE;
};
