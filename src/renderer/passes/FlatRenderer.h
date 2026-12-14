#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "renderer/overlay/FlatLayer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class Overlay;
class VulkanContext;

// Draws the picture of a map in 2D (FlatLayer; game/FlatView fills it): pixel pictures from the sprite atlas, plain
// rectangles and the haze of the depth, lit by the light of the layer (flat.vert/.frag). A layer lies between the
// quads of an Overlay; Renderer::recordOverlay draws the interface up to it (HudRenderer), then the layer, then the
// rest. The light, the lamps and the shadow mask of a layer go to the shader in a buffer of their own.
class FlatRenderer {
public:
    // target: as for the HudRenderer (0 = the main window, 1.. = further windows); an overlay shows at most
    // kMaxLayers maps (the editor's own view or that of the game it plays - more are not drawn)
    static constexpr int kMaxTargets = 5;
    static constexpr int kMaxLayers = 2;

    void init(const VulkanContext& ctx);
    void destroy(VkDevice device);
    // The pipeline depends on the target and is recreated when it changes
    void createPipelines(VkDevice device, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // The layers of the overlay into the buffers of the target: once per frame and target, before the pass that draws
    // them. sprites: the sprite atlas as it is now (HudRenderer::spritesView)
    void prepare(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, int target, VkImageView sprites,
                 VkSampler sampler);
    // Draws layer `index` of what prepare took, clipped to its rectangle; the scissor is the whole screen afterwards
    void draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t index);

    // What flat.frag reads of a layer (std430), followed by the words of the shadow mask: the plane of what is solid,
    // then the plane of what only shades the sun
    struct LayerData {
        float   origin[4];       // screen pixels of the plane's origin, screen pixels per m, number of lamps
        float   depth[4];        // top, bottom (m)
        float   ambient[4];
        float   sunDirection[4];
        float   sun[4];
        int32_t mask[4];         // first column and row, columns and rows
        struct Lamp {
            float place[4];      // x, y, radius (pixels), strength
            float color[4];
        } lamps[FlatLayer::kMaxLights];
    };
    static_assert(sizeof(LayerData) == 608, "LayerData must match the block Layer of flat.frag");

private:
    struct Shown { // a layer of this frame
        uint32_t        first = 0, count = 0; // its quads in the buffer of the target
        VkRect2D        clip{};
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    struct Target {
        VkBuffer quads = VK_NULL_HANDLE;
        Shown    layers[kMaxLayers];
        int      count = 0;
    };

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    // One set per target, frame slot and layer - written anew each frame (the buffers may have grown, the atlas may
    // be another), and only for the slot whose last frame is done
    VkDescriptorSet       sets_[kMaxTargets][DynamicBuffer::kMaxSlots][kMaxLayers] = {};
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    bool                  srgbTarget_ = false;
    Target                targets_[kMaxTargets];
    std::vector<DynamicBuffer> quadBuffers_; // one per target
    std::vector<DynamicBuffer> dataBuffers_; // one per target and layer
    std::vector<FlatQuad>      quads_;       // reused
    std::vector<std::byte>     data_;        // reused
};
