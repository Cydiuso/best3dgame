#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "renderer/overlay/FlatLayer.h"
#include "renderer/overlay/ReliefData.h"
#include "renderer/passes/ModelRenderer.h"
#include "renderer/passes/MotionVectors.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// How richly a picture drawn by a screen rune is worked out: a ground in depth, the sea and the sky behind it (the graphics
// options for such a game: game/Game.h). Levels ascend by cost; the values here are the level "Medium"
struct PictureQuality {
    int  scale = 100;       // percent of the target per edge; what the interface draws stays sharp
    int  samples = 4;       // 1, 2 or 4 per pixel of the scene in depth
    int  shadows = 2;       // 0 none, 1 small depth image, 2 medium, 3 large, 4 sharp at the foot and softer with the distance
    int  detail = 1;        // of the surfaces, 0..2 (kDetail of relief.frag)
    int  water = 1;         // 0..3 (kSea of flat.frag)
    int  clouds = 0;        // 0..2 (kSky of flat.frag)
    int  shafts = 0;        // shafts of a low sun or the moon: 0 none, 1 simple, 2 finer
    bool bloom = false;     // what shines spreads softly
    bool occlusion = false; // dark joints between the stones
    int  plants = 1;        // how densely things grow, 0..3 (for who builds the scene: the renderer does not read it)
    // The choice "Graphics quality": 0 low .. 3 very high. Measured on a Radeon 890M at 2256 x 1504 (docs/testing/game.md has the
    // times): medium is what it draws in good time for 60 pictures a second
    static PictureQuality level(int level);
    float growth() const;   // the factor `plants` stands for: on the density of what a project strews
    bool operator==(const PictureQuality&) const = default;
};

// Draws the ground of pixels of a layer in depth (FlatLayer::relief, renderer/overlay/ReliefData.h) in the place of its
// painted picture: a depth image of the sun, then the picture as large as the screen with a depth buffer of its own and
// four samples per pixel (prepare, before the pass of the screen), laid over the layers behind it in its turn (draw).
// Models and loose pieces (ReliefPicture::instances) are drawn into the same picture, one draw each.
// FlatRenderer owns it and calls both. One ground in depth per target. Everything is made by the first layer that has one: other
// games pay nothing for it.
class ReliefRenderer {
public:
    static constexpr int      kMaxTargets = 5;    // as FlatRenderer
    std::function<void(VkCommandBuffer, const char*)> timed; // called behind each step of the main window's picture (Renderer::gpuMark)

    // What of the pipelines depends on the levels. Building them takes hundreds of milliseconds (the shaders are compiled
    // for each level), so it may run on any thread: it reads only what init() made
    struct Pipelines {
        VkPipeline pipeline = VK_NULL_HANDLE, model = VK_NULL_HANDLE, seen = VK_NULL_HANDLE, shade = VK_NULL_HANDLE;
        VkPipeline bright = VK_NULL_HANDLE, gather = VK_NULL_HANDLE;
        VkPipeline skinned = VK_NULL_HANDLE; // as pipeline, where the rules have built something
        VkPipeline crafted = VK_NULL_HANDLE; // ... with a pattern of reliefcraft.glsl among it
        VkPipeline cascade = VK_NULL_HANDLE; // falling water
    };
    Pipelines build(VkDevice device, const PictureQuality& quality) const;
    static void destroy(VkDevice device, Pipelines& pipelines);
    bool ready() const { return ready_; } // something was drawn in depth: there are pipelines to build anew
    // Other levels with their pipelines (empty if not ready()): what else depends on them is made anew, the pipelines are
    // taken over. The GPU must have nothing to do
    void setQuality(const VulkanContext& ctx, const PictureQuality& quality, Pipelines& pipelines);

    void destroy(VkDevice device);
    // Another map or game follows, or none: what is kept of the ground shown last is not shown again
    void release();
    // ... and its memory is given back too: the meshes, the pictures of the models and what was drawn into (for a program
    // that goes on without such a game, the editor after playing). The GPU must have nothing to do
    void trim(VkDevice device);
    // Format of the screen (another one: the pipeline that lays the picture over it is made anew)
    void setTarget(VkDevice device, const TargetFormat& target, bool srgb);
    // Returns whether draw() has a picture to show
    // screen: size of the picture made, scale: its pixels per pixel of the target (what the layer counts in)
    bool prepare(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, int target, const FlatLayer& layer, VkExtent2D screen, float scale);
    void draw(VkCommandBuffer cmd, VkExtent2D screen, int target); // over the target, which is as large as `screen` (the scissor is set)
    // The light the picture throws around itself (options "Bloom" and "Light shafts"): after prepare, and laid over the layers in
    // front of it when all are drawn
    struct Shine {
        float x = 0, y = 0, size = 0; // sun or moon: share of the picture (y down), of its height
        float strength = 0;           // of the shafts; 0: none
        float color[3] = {1, 1, 1};   // linear
        float daylight = 1, time = 0;
    };
    void prepareGlow(const VulkanContext& ctx, VkCommandBuffer cmd, int target, const Shine& shine);
    void drawGlow(VkCommandBuffer cmd, VkExtent2D screen, int target);
    void begin(int target) { targets_[target].drawn = false; } // a new picture of this target: perhaps without a ground in depth
    // Keep the depth of the picture of the main window for motion vectors (MotionVectors), and its offset inside the pixel
    void setMotion(bool on);
    void setJitter(PixelOffset offset) { jitter_ = offset; }
    // What they are made from, after prepare(); null: nothing was drawn
    const MotionPicture* motionPicture() const { return motion_ && targets_[0].drawn && motionPicture_.depth ? &motionPicture_ : nullptr; }
    VkFormat depthFormat() const { return depthFormat_; }
    // What prepare() made for this target, to be read by fragment shaders: as large as the screen, colours multiplied by
    // their coverage
    VkImageView pictureView(int target) const { return targets_[target].picture.view(); }
    // The same as a descriptor set (binding 0), for what is drawn behind it; none while it gives way to another one
    VkDescriptorSet pictureSet(int target) const { return targets_[target].drawn && targets_[target].fade >= 1 ? targets_[target].copy : VK_NULL_HANDLE; }
    bool smaller(int target, VkExtent2D screen) const { return targets_[target].extent.width != screen.width || targets_[target].extent.height != screen.height; }

private:
    struct GpuMesh {
        BufferArena::Piece piece; // vertices, behind them the indices
        uint32_t  vertexBytes = 0, indexCount = 0;
        uint64_t  used = 0; // the last picture it was in
    };
    struct Target {
        uint64_t still = 0; // what its picture was drawn from, if nothing in it moved (0: something did)
        AttachmentImage samples, depth, picture;
        AttachmentImage depthOne;     // setMotion: the depth of one sample of each pixel (without several: depth itself is kept)
        bool            anew = false; // its images are to be made again, as large as they are
        AttachmentImage old; // the picture of the ground that goes (ReliefPicture::hold, fade)
        VkDescriptorSet oldCopy = VK_NULL_HANDLE;
        bool            hasPicture = false, held = false, hasOld = false;
        uint64_t        oldUsed = 0; // the last picture old was drawn in
        float           fade = 1;
        VkExtent2D      extent{};
        VkDescriptorSet copy = VK_NULL_HANDLE;
        bool            drawn = false;
        // Occlusion: what the eye sees, half as wide and high, and how open it is to the light (reliefshade.frag)
        AttachmentImage seen, shade;
        VkExtent2D      half{};
        VkDescriptorSet seenSet = VK_NULL_HANDLE;
        // Bloom and shafts: what shines (with mipmaps) and what comes of it, a quarter as wide and high (reliefglow.frag)
        VkImage         bright = VK_NULL_HANDLE;
        VkDeviceMemory  brightMemory = VK_NULL_HANDLE;
        VkImageView     brightLevel = VK_NULL_HANDLE, brightWhole = VK_NULL_HANDLE; // the first level, all
        AttachmentImage glow;
        VkExtent2D      quarter{};
        VkDescriptorSet brightSet = VK_NULL_HANDLE, glowSet = VK_NULL_HANDLE;
        float           waterline = 1;  // share of the height
        bool            glowing = false;
    };
    struct GpuPicture { // a picture on models, with a descriptor set of its own
        ModelRenderer::GpuTexture texture;
        VkDescriptorSet           set = VK_NULL_HANDLE;
        float                     halfTexel[2] = {0, 0};
        uint64_t                  used = 0;
    };
    static constexpr uint32_t kMaxPictures = 64; // more of them at once: those show the first one
    static constexpr size_t   kNewPictureBytes = 2 * 1024 * 1024; // of new pictures copied in one picture
    void init(const VulkanContext& ctx);
    // null: a white pixel. A new one is copied to the GPU by cmd, which must be outside a pass of rendering then
    const GpuPicture& pictureOf(const VulkanContext& ctx, VkCommandBuffer cmd, const TextureRef& image);
    void resize(const VulkanContext& ctx, Target& target, VkExtent2D extent);
    void install(Pipelines& pipelines); // in place of those that depend on the levels
    VkSampleCountFlagBits samplesOf(const PictureQuality& quality) const;
    void createPicture(const VulkanContext& ctx, Target& target);
    void takeOld(const VulkanContext& ctx, Target& target, const ReliefPicture& look);
    void createShadow(const VulkanContext& ctx);
    void resizeShade(const VulkanContext& ctx, Target& target);
    void resizeGlow(const VulkanContext& ctx, Target& target);
    void dropExtras(VkDevice device, Target& target);
    const GpuMesh& meshOf(const VulkanContext& ctx, const ReliefMesh& mesh);

    bool                  ready_ = false;
    VkSampleCountFlagBits sampleCount_ = VK_SAMPLE_COUNT_1_BIT;
    VkFormat              depthFormat_ = VK_FORMAT_UNDEFINED;
    TargetFormat          screenTarget_;
    bool                  srgb_ = true;
    PictureQuality        quality_;
    VkSampleCountFlagBits mostSamples_ = VK_SAMPLE_COUNT_1_BIT;
    AttachmentImage       shadow_;
    uint32_t              shadowSize_ = 0; // pixels per edge of the depth image of the sun
    VkPipeline            seenPipeline_ = VK_NULL_HANDLE, shadePipeline_ = VK_NULL_HANDLE;
    VkPipeline            brightPipeline_ = VK_NULL_HANDLE, gatherPipeline_ = VK_NULL_HANDLE, glowPipeline_ = VK_NULL_HANDLE;
    VkPipeline            cascadePipeline_ = VK_NULL_HANDLE; // falling water
    VkPipelineLayout      glowLayout_ = VK_NULL_HANDLE;
    void uploadNoise(const VulkanContext& ctx, VkCommandBuffer cmd); // the first time
    VkImage               noise_ = VK_NULL_HANDLE; // reliefNoise
    VkDeviceMemory        noiseMemory_ = VK_NULL_HANDLE;
    VkImageView           noiseView_ = VK_NULL_HANDLE;
    GpuBuffer             noiseStaging_;
    bool                  noiseReady_ = false;
    VkSampler             shadowSampler_ = VK_NULL_HANDLE, copySampler_ = VK_NULL_HANDLE, noiseSampler_ = VK_NULL_HANDLE, pictureSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE, copySetLayout_ = VK_NULL_HANDLE, pictureSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       sets_[kMaxTargets][DynamicBuffer::kMaxSlots] = {};
    VkPipelineLayout      layout_ = VK_NULL_HANDLE, copyLayout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE, skinnedPipeline_ = VK_NULL_HANDLE, craftedPipeline_ = VK_NULL_HANDLE, shadowPipeline_ = VK_NULL_HANDLE, copyPipeline_ = VK_NULL_HANDLE, modelPipeline_ = VK_NULL_HANDLE;
    Target                targets_[kMaxTargets];
    std::vector<DynamicBuffer> blocks_; // one per target
    BufferArena           arena_; // holds meshes_
    std::unordered_map<uint64_t, GpuMesh> meshes_;
    std::unordered_map<uint64_t, GpuPicture> images_; // by ModelTexture::id
    uint64_t              pictures_ = 0;
    bool                  motion_ = false;
    PixelOffset           jitter_;
    MotionPicture         motionPicture_;
    std::vector<std::pair<uint64_t, GpuBuffer>> staged_; // pixels on their way to the GPU, with the picture they left in
};
