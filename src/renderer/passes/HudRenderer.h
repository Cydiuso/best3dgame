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

// Draws the 2D UI (Overlay): rectangles and text, one rectangle per instance.
// All rectangles read from the font atlas (gray-level texture, see Font.h): characters their coverage, plain rectangles
// a white block – so one pipeline and one draw call are enough.
class HudRenderer {
public:
    void init(const VulkanContext& ctx); // atlas texture, sampler, descriptor set; createPipelines afterwards
    void destroy(VkDevice device);

    // The pipeline depends on the target (e.g. MSAA level) and is recreated when it changes
    void createPipelines(VkDevice device, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Upload newly rasterized characters. Call before recording the frame; then waits for the GPU because running
    // frames still read the atlas (only happens when a new font size is needed).
    void uploadFont(const VulkanContext& ctx);
    // Color images (Overlay::image): whole atlas kImageAtlasSize² as RGBA bytes (sRGB-encoded); waits for the GPU
    static constexpr uint32_t kImageAtlasSize = 2048;
    void uploadImages(const VulkanContext& ctx, std::span<const uint32_t> rgba);
    // The images of the screen rune of a project (Overlay::sprite): a second atlas of the same size, so the game
    // inside the editor does not overwrite the editor's thumbnails; waits for the GPU
    // (kImageAtlasSize wide and height rows high: the atlas is as high as the sprites need)
    void uploadSprites(const VulkanContext& ctx, std::span<const uint32_t> rgba, int height);

    // target: 0 = the main window, 1.. = a further window drawn in the same frame (each needs its own buffer)
    static constexpr int kMaxTargets = 5;
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkExtent2D screen,
                const Overlay& overlay, int target = 0);

    // must match the inputs of hud.vert
    struct Instance {
        float    rect[4]; // x, y, w, h in pixels
        float    uv[4];   // u0, v0, u1, v1 in the atlas
        uint32_t color;   // RGBA8 (sRGB)
        float    angle;   // radians, clockwise about the center of rect
        float    light;   // lit by the light block at instance light - 1 (0: not lit; OverlayQuad::light)
        float    flags;   // 1: the picture is mirrored (its normals turn with it)
        float    fx[4];   // a haze: plane point at the top left (m), pixels per m, time (OverlayQuad::fx)
    };
    // (the fragment shader also reads the instances as a storage buffer - std430: 64 bytes, fx on 16 bytes)
    static_assert(sizeof(Instance) == 64, "Instance must be tightly packed (hud.frag struct Instance)");

private:
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
    // Set 1: the instances of the frame as a storage buffer (hud.frag reads the light block of a map in 2D from them),
    // one per target and frame slot - written anew each frame, as the buffer may have grown
    VkDescriptorSetLayout instanceLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      instancePool_ = VK_NULL_HANDLE;
    VkDescriptorSet       instanceSets_[kMaxTargets][DynamicBuffer::kMaxSlots] = {};
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    VkImage               atlas_ = VK_NULL_HANDLE;
    VkDeviceMemory        atlasMemory_ = VK_NULL_HANDLE;
    VkImageView           atlasView_ = VK_NULL_HANDLE;
    VkSampler             sampler_ = VK_NULL_HANDLE;
    VkImage               images_ = VK_NULL_HANDLE; // image atlas (RGBA8), set 0 binding 1
    VkDeviceMemory        imagesMemory_ = VK_NULL_HANDLE;
    VkImageView           imagesView_ = VK_NULL_HANDLE;
    VkImage               sprites_ = VK_NULL_HANDLE; // sprite atlas (RGBA8), set 0 binding 2
    VkDeviceMemory        spritesMemory_ = VK_NULL_HANDLE;
    VkImageView           spritesView_ = VK_NULL_HANDLE;
    bool                  imagesFull_ = false; // the image atlas has its full size (else one texel)
    uint32_t              spritesHeight_ = 0;  // rows of the sprite atlas (0: one texel)
    bool                  atlasInitialized_ = false; // layout already transitioned from UNDEFINED once
    bool                  srgbTarget_ = false;
    std::vector<Instance> instances_; // reused
    DynamicBuffer         buffers_[kMaxTargets] = {DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}};
};
