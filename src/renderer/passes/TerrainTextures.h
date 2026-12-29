#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <future>
#include <memory>
#include <span>
#include <vector>

#include "renderer/GroundLook.h"

class VulkanContext;

// Ground textures of the terrain: per place of the ground (GroundZone, shaders/terrainmaterials.glsl) one seamlessly
// tileable tile. Two texture arrays with mipmaps: color + height (sRGB, height in
// alpha) and normal (RG).
//
// From where: the landscape of the project may bring the picture of a place (setPictures). The others show the standard
// one: image files next to the program (textures/terrain/<name>_color|normal|height.jpg, source ambientCG, CC0 – see
// assets/terrain/SOURCES.txt). If one is missing, it is baked on the GPU (terrainbake.frag).
// The mipmaps and the anisotropic filtering prevent flicker in the distance.
//
// Memory: 7 layers of 1024² with mipmaps, 4 + 2 bytes per pixel ≈ 56 MB. Loading: JPGs in parallel (~100 ms).
class TerrainTextures {
public:
    static constexpr uint32_t kSize = 1024; // pixels per edge (terrainbake.frag)
    static constexpr uint32_t kLayers = (uint32_t)kGroundZones;
    static constexpr uint32_t kAllLayers = (1u << kLayers) - 1;

    void create(const VulkanContext& ctx); // the two arrays, still empty
    // The pictures of the landscape (nullptr = the standard one): in place with the next prepareWorld(). One that is in
    // place already stays (its pixels are freed)
    void setPictures(const GroundPictures& pictures);
    // Fills the layers that show something new - the first time all of them (reads files, waits for the GPU): before
    // every frame that shows a ground. A game of screens never pays for it.
    void prepareWorld(const VulkanContext& ctx);
    // Starts reading the image files on other threads. Call it early when a world is going to be shown:
    // prepareWorld() then finds them read instead of waiting for them. places: a bit for each one it needs
    static void precompute(uint32_t places = kAllLayers);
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
    using LayerImages = GroundPicture; // pixels in the format of the arrays (empty = bake)
    void createTexture(const VulkanContext& ctx, Texture& t, VkFormat format);
    static std::vector<LayerImages> loadFiles(uint32_t places); // the standard pictures; bit per place
    static inline std::future<std::vector<LayerImages>> earlyFiles; // started by precompute(), taken by prepareWorld()
    static inline uint32_t earlyPlaces = 0; // ... which ones
    void fill(const VulkanContext& ctx, std::span<const LayerImages* const> layers); // (nullptr: the layer stays)

    Texture   albedo_, normal_;
    GroundPictures pictures_;            // of the landscape
    uint32_t       stale_ = kAllLayers;  // bit per layer prepareWorld() has to fill
    VkSampler sampler_ = VK_NULL_HANDLE;
};
