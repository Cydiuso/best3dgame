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
// a white block – so one pipeline and one draw call are enough (one more per map in 2D that lies between them: the
// FlatRenderer draws its picture, Renderer::recordOverlay).
// Where large pictures lie over each other (the sky of a screen rune: clouds, washes of color), drawing one after the other
// would read and write the whole screen for each of them, and on a GPU without memory of its own that is what a picture costs.
// Such a run of quads is worked out in one go instead (join, hudjoined.frag), with the same result.
class HudRenderer {
public:
    void init(const VulkanContext& ctx); // atlas texture, sampler, descriptor set; createPipelines afterwards
    void destroy(VkDevice device);

    // The pipeline depends on the target (e.g. MSAA level) and is recreated when it changes
    void createPipelines(VkDevice device, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Uploads newly rasterized characters as part of the picture being recorded, before anything of it is drawn: no
    // waiting, since a new number or size of text comes up in the middle of a game
    void uploadFont(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot);
    // Color images (Overlay::image): whole atlas kImageAtlasSize² as RGBA bytes (sRGB-encoded); waits for the GPU
    static constexpr uint32_t kImageAtlasSize = 2048;
    static constexpr uint32_t kSpriteAtlasSize = 4096; // (its usual width; a project with many images gets a wider one)
    void uploadImages(const VulkanContext& ctx, std::span<const uint32_t> rgba);
    // Only these rows of it have changed (rgba is still the whole atlas). They go up as part of the next picture that
    // is recorded (recordImageRows), without waiting: rgba must stay as it is until then
    void queueImageRows(const VulkanContext& ctx, std::span<const uint32_t> rgba, uint32_t top, uint32_t rows);
    void recordImageRows(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot);
    // The picture of a film (Overlay::film), RGBA bytes: it goes up as part of the next picture that is recorded, like
    // the rows above. Returns its share of the texture (u, v), {0, 0} when it is too large
    static constexpr uint32_t kFilmWidth = 960, kFilmHeight = 540;
    struct FilmShare {
        float u = 0, v = 0;
    };
    FilmShare queueFilm(const VulkanContext& ctx, std::span<const uint32_t> rgba, uint32_t width, uint32_t height);
    void recordFilm(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot);
    // The images of the screen rune of a project (Overlay::sprite): a second atlas of the same size, so the game
    // inside the editor does not overwrite the editor's thumbnails; waits for the GPU
    // (height rows of rgba.size() / height pixels: the atlas is as large as the sprites need)
    // The same atlas ahead of time, a part with every call, into an image of its own: uploadSprites() of the same
    // pixels then only swaps the two (256 MB at once would hold a picture back for a tenth of a second). True when all
    // of it is there. The pixels must stay as they are until then; dropStagedSprites() when they do not
    bool stageSprites(const VulkanContext& ctx, std::span<const uint32_t> rgba, int height);
    void dropStagedSprites(VkDevice device);
    void uploadSprites(const VulkanContext& ctx, std::span<const uint32_t> rgba, int height);

    // target: 0 = the main window, 1.. = a further window drawn in the same frame (each needs its own buffer)
    static constexpr int kMaxTargets = 5;
    // The quads of the overlay into the buffer of the target: once per frame and target, before its first draw
    void upload(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, VkExtent2D screen, int target = 0);
    // Draws the quads first .. first + count of what upload took, in their order
    // behind: they lie behind a ground in depth, whose picture (a set with one image) hides much of them - a run of large
    // ones is not worked out there. smaller: that picture has fewer pixels than the screen
    struct Behind {
        VkDescriptorSet picture = VK_NULL_HANDLE;
        bool            smaller = false;
    };
    void draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t first, size_t count, const Behind& behind);
    void draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t first, size_t count) { draw(cmd, screen, target, first, count, Behind{}); }

    // The sprite atlas (the FlatRenderer draws the pictures of a map in 2D from it; uploadSprites may replace it)
    VkImageView spritesView() const { return spritesView_; }
    VkSampler   sampler() const { return sampler_; }

    // must match the inputs of hud.vert
    struct Instance {
        float    rect[4]; // x, y, w, h in pixels
        float    uv[4];   // u0, v0, u1, v1 in the atlas
        uint32_t color;   // RGBA8 (sRGB)
        float    angle;   // radians, clockwise about the center of rect
        float    squash[2]; // share pressed flat (0 = none) along a direction (radians, clockwise from the right)
        float    fadeX; // local horizontal edge fade
        float    radius; // px: rounded corners of a sprite
    };
    static_assert(sizeof(Instance) == 56, "Instance must be tightly packed (hud.vert)");

private:
    // Runs of large quads that are worked out in one go: the screen in tiles, each with a list of the quads that touch it
    struct Run {
        size_t   first = 0, count = 0;   // quads of the overlay
        uint32_t firstTile = 0, tiles = 0;
    };
    struct Picture { // must match hudjoined.frag
        float across[4], down[4], uv[4], color[4], footprint[4], edges[4];
    };
    struct Tile { // must match hudjoined.vert
        uint32_t x, y, w, h, first, count;
    };
    void join(const VulkanContext& ctx, int frameSlot, const Overlay& overlay, VkExtent2D screen, int target);
    void drawQuads(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t first, size_t count);

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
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
    VkImage               film_ = VK_NULL_HANDLE; // the picture of a film (RGBA8), set 0 binding 3
    VkDeviceMemory        filmMemory_ = VK_NULL_HANDLE;
    VkImageView           filmView_ = VK_NULL_HANDLE;
    bool                  filmFull_ = false; // it has its full size (else one texel)
    bool                  imagesFull_ = false; // the image atlas has its full size (else one texel)
    VkImage               staged_ = VK_NULL_HANDLE; // the next sprite atlas while it is filled
    VkDeviceMemory        stagedMemory_ = VK_NULL_HANDLE;
    VkImageView           stagedView_ = VK_NULL_HANDLE;
    const uint32_t*       stagedSource_ = nullptr;
    uint32_t              stagedHeight_ = 0, stagedRows_ = 0;
    uint32_t              stagedWidth_ = 0;
    uint32_t              spritesWidth_ = 0, spritesHeight_ = 0; // of the sprite atlas (0: one texel)
    bool                  atlasInitialized_ = false; // layout already transitioned from UNDEFINED once
    bool                  srgbTarget_ = false;
    std::vector<Instance> instances_; // reused
    VkDescriptorSetLayout joinedLayout_ = VK_NULL_HANDLE, pictureLayout_ = VK_NULL_HANDLE; // sets 1 and 2 (Behind::picture)
    VkPipelineLayout      joinedPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline            joinedPipeline_ = VK_NULL_HANDLE, joinedBehindPipeline_ = VK_NULL_HANDLE;
    std::vector<Run>      runs_[kMaxTargets];
    std::vector<Picture>  pictures_; // these reused
    std::vector<uint32_t> list_;
    std::vector<Tile>     tiles_;
    std::vector<std::byte> joined_;
    std::vector<size_t>   cuts_;
    struct Box { float x0, y0, x1, y1; }; // px, around a quad
    std::vector<Box>      boxes_;
    DynamicBuffer         joinedBuffers_[kMaxTargets] = {DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
                                                         DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT},
                                                         DynamicBuffer{VK_BUFFER_USAGE_STORAGE_BUFFER_BIT}};
    VkDescriptorSet       joinedSets_[kMaxTargets][DynamicBuffer::kMaxSlots] = {}; // one per frame on its way
    VkDescriptorSet       joinedNow_[kMaxTargets] = {};
    DynamicBuffer         fontStaging_{VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    DynamicBuffer         imageStaging_{VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    DynamicBuffer         filmStaging_{VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    std::span<const uint32_t> queuedFilm_; // the picture that waits (empty: none) and its width
    uint32_t              queuedFilmWidth_ = 0;
    std::span<const uint32_t> queuedImages_; // the whole atlas of queueImageRows, and which rows of it wait
    uint32_t              queuedTop_ = 0, queuedBottom_ = 0;
    DynamicBuffer         buffers_[kMaxTargets] = {DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
                                                   DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}};
    VkBuffer              uploaded_[kMaxTargets] = {}; // what upload put there this frame (none: nothing to draw)
};
