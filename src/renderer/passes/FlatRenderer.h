#pragma once

#include <vulkan/vulkan.h>

#include <functional>
#include <future>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "renderer/overlay/FlatLayer.h"
#include "renderer/passes/ReliefRenderer.h"
#include "renderer/passes/SeaWaves.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class Overlay;
class VulkanContext;

// Draws the picture of a map in 2D (FlatLayer; game/FlatView fills it): pixel pictures from the sprite atlas, plain
// rectangles and the haze of the depth, lit by the light of the layer (flat.vert/.frag). A layer lies between the
// quads of an Overlay; Renderer::recordOverlay draws the interface up to it (HudRenderer), then the layer, then the
// rest. The light, the lamps and the shadow mask of a layer go to the shaders in a buffer of their own.
// The light is worked out in two steps: what needs a ray through the shadow mask (the shadows of the sun, the lamp
// light that solid ground uses up) once per picture pixel of the view into a small light image (flatlight.frag,
// before the pass of the screen: prepare) - the same work at every resolution of the screen; and per pixel of the
// screen only the angle of the surface and the steps of the light (flat.frag).
// The sea (kind Water) reads the island it stands around from a small image of it with mipmaps (Island, made in prepare
// from the picture of the ReliefRenderer, or from the painted ground); sky and far water are not worked out where the
// picture of a ground in depth hides them. PictureQuality (setQuality) says how richly ground, sea and sky are worked out - in
// fewer pixels than the screen has, too: then sea and sky go into images of their own (Soft) and are enlarged with the ground.
// The ground of pixels of a layer (FlatLayer::ground) is an image of its own per target and layer, copied up inside
// the frame (prepare) when its version changes - never with the device waiting.
class FlatRenderer {
public:
    // target: as for the HudRenderer (0 = the main window, 1.. = further windows); an overlay shows at most
    // kMaxLayers maps (the editor's own view or that of the game it plays - more are not drawn)
    static constexpr int kMaxTargets = 5;
    static constexpr int kMaxLayers = 7; // editor, clouds, distant water, ground, two of fires, near water

    void init(const VulkanContext& ctx);
    void timeWith(std::function<void(VkCommandBuffer, const char*)> mark) { relief_.timed = std::move(mark); } // (ReliefRenderer::timed)
    // The ground in depth of this target, as prepare() left it: what the overlay draws before the layer `at` lies behind it
    struct Behind {
        int             at = -1; // none
        VkDescriptorSet picture = VK_NULL_HANDLE;
        bool            smaller = false; // it has fewer pixels than the screen
    };
    Behind behind(int target, VkExtent2D screen) const;
    void releaseGroundInDepth() { relief_.release(); } // (ReliefRenderer::release)
    void trimGroundInDepth(VkDevice device) { relief_.trim(device); }
    ReliefRenderer&       groundInDepth() { return relief_; } // (motion vectors of its picture)
    const ReliefRenderer& groundInDepth() const { return relief_; }
    void destroy(VkDevice device);
    // The pipeline depends on the target and is recreated when it changes
    void createPipelines(VkDevice device, const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    // Other graphics levels: takes effect with the next picture (the GPU must have nothing to do)
    // Other levels. The pipelines they need are built on a thread of their own while the picture goes on as it was; the
    // levels change in the picture after they are there (adoptQuality). wait: at once (before the first picture, pictures
    // of test runs)
    void setQuality(const VulkanContext& ctx, const PictureQuality& quality, bool wait);
    void adoptQuality(const VulkanContext& ctx); // between two pictures
    const PictureQuality& quality() const { return wanted_; } // those asked for last

    // The layers of the overlay into the buffers of the target and their light images: once per frame and target,
    // outside of any pass, before the pass that draws them. sprites: the sprite atlas as it is now
    // (HudRenderer::spritesView). screen: size of the picture it will lie on. Returns whether there was a layer
    bool prepare(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Overlay& overlay, int target,
                 VkExtent2D screen, VkImageView sprites, VkSampler sampler);
    // Draws layer `index` of what prepare took, clipped to its rectangle; the scissor is the whole screen afterwards
    void draw(VkCommandBuffer cmd, VkExtent2D screen, int target, size_t index);

    // What flat.frag reads of a layer (std430), followed by the words of the shadow mask: the plane of what is solid,
    // then the plane of what only shades the sun
    struct LayerData {
        float   origin[4];       // screen pixels of the plane's origin, screen pixels per m, number of lamps
        float   depth[4];        // top, bottom (m), thickness of the haze
        float   ambient[4];
        float   sunDirection[4];
        float   sun[4];
        float   hazeTint[4];
        float   voidColor[4];    // sRGB; w: length of the view over water, 0 = built in
        int32_t mask[4];         // first column and row, columns and rows
        int32_t lightMap[4];     // first column and row, columns and rows of the light image
        int32_t fillRect[4];     // atlas pixels x, y, width, height
        float   fillParams[4];   // plane origin in texels, fill scale and relief
        float   sky[4];          // light direction or position, daylight, cloud cover
        float   waves[4];        // wave displacement in metres, signed wind strength, blend shore tiles, shimmer
        float   island[4];       // size of the target (pixels), hidden by a ground in depth, the small image is there
        float   toneA[4], toneB[4], cave[4]; // FlatLayer
        float   look[4];         // size of the light, surf, swirl, stars
        float   seaLost[SeaWaves::kTiles * SeaWaves::kLevels]; // SeaWaves::lostSlope
        struct Lamp {
            float place[4];      // x, y, radius (pixels), strength
            float color[4];
            float line[4];       // xy: from the middle of a tube of light to one end (pixels), else 0
        } lamps[FlatLayer::kMaxLights];
    };
    static_assert(sizeof(LayerData) == 3456, "LayerData must match the block Layer of flat.glsl");

    // The sides of a light image at most, in picture pixels of the view (two fields side by side must fit into an
    // image of the device; a view of more would be lit by its edge - no screen comes near it: 16384 pixels wide on
    // most devices). From the limits of the device (init)
    int maxLightCols_ = 2048, maxLightRows_ = 2048;

private:
    struct Shown { // a layer of this frame
        uint32_t        first = 0, count = 0; // its quads in the buffer of the target
        bool            relief = false;       // its first quad is drawn in depth (ReliefRenderer)
        VkRect2D        clip{};
        VkRect2D        reliefClip{}; // of the scene in depth
        VkDescriptorSet set = VK_NULL_HANDLE;
        bool            soft = false; // sea or sky, drawn into an image of fewer pixels before
    };
    struct Target {
        VkBuffer quads = VK_NULL_HANDLE;
        Shown    layers[kMaxLayers];
        int      count = 0;
        int      last = -1, glowOf = 0; // the last layer of the scene with a ground in depth, over which its glow lies; that ground
    };
    // A layer of sea or sky at the render resolution (only while that is below 100 %)
    struct Soft {
        AttachmentImage image;
        VkExtent2D      extent{};
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    void drawSoft(const VulkanContext& ctx, VkCommandBuffer cmd, int target, int index, VkExtent2D screen, VkExtent2D small);
    void dropSoft(VkDevice device);
    // The light image of a layer of a target (RGBA16F, two fields side by side: flatlight.frag); it grows with the
    // view and is kept over the frames - commands run in order, so the next frame may write it again
    struct LightImage {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
        uint32_t       width = 0, height = 0;
    };
    void ensureLight(const VulkanContext& ctx, LightImage& light, uint32_t width, uint32_t height);
    // The image of a ground of pixels (RGBA8, sRGB-encoded as the pictures) on the GPU, and the version it holds
    struct GroundImage {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
        uint32_t       width = 0, height = 0;
        uint64_t       version = 0;
        bool           ready = false; // (it has been written once: its layout is that of reading)
    };
    // Makes it as large as the ground (anew when another size) and copies the colours up in cmd if their version
    // changed; staging: the buffer for this frame slot
    void updateGround(const VulkanContext& ctx, VkCommandBuffer cmd, GroundImage& ground, const FlatGroundImage& from,
                      DynamicBuffer& staging, int frameSlot);

    // The waves of a sea at the time of this frame: an image of three layers with mipmaps per target, copied up inside
    // the frame while a layer of it shows water (and once before, so the binding is never empty)
    struct SeaImage {
        VkImage        image = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        VkImageView    view = VK_NULL_HANDLE;
        double         time = -1;
        float          wind = 0;
    };
    void updateSea(const VulkanContext& ctx, VkCommandBuffer cmd, int target, int frameSlot, double time, float wind);

    // The island as the sea sees it: a quarter of the target wide and high, colours (linear) multiplied by the coverage in
    // alpha, with mipmaps for soft mirror images and wide questions ("is there rock around here?")
    struct Island {
        VkImage         image = VK_NULL_HANDLE;
        VkDeviceMemory  memory = VK_NULL_HANDLE;
        VkImageView     view = VK_NULL_HANDLE, whole = VK_NULL_HANDLE; // the first level (drawn into), all levels
        VkExtent2D      extent{};
        VkDescriptorSet source[DynamicBuffer::kMaxSlots] = {}; // the picture it is made from
    };
    static constexpr uint32_t kIslandLevels = 7;
    void ensureIsland(const VulkanContext& ctx, Island& island, VkExtent2D screen);
    void dropIsland(VkDevice device, Island& island);
    // Fills it from layer `ground` of what prepare took
    void shrinkIsland(VkDevice device, VkCommandBuffer cmd, int frameSlot, int target, int ground, VkExtent2D screen, VkExtent2D small);

    PictureQuality            quality_; // those of what is drawn
    PictureQuality            wanted_;
    // What is built for other levels
    struct Built {
        PictureQuality          quality;
        bool                    flat = false; // sea and sky have other levels: the three pipelines below are new
        VkPipeline              pipeline = VK_NULL_HANDLE, soft = VK_NULL_HANDLE, enlarge = VK_NULL_HANDLE;
        ReliefRenderer::Pipelines relief;
    };
    Built build(VkDevice device, const PictureQuality& quality) const;
    void  adopt(const VulkanContext& ctx, Built built);
    static void destroy(VkDevice device, Built& built);
    std::future<Built> building_;
    TargetFormat              target_; // of the screen
    Soft                      softs_[kMaxTargets][kMaxLayers];
    VkPipeline                softPipeline_ = VK_NULL_HANDLE;    // flat.frag into such an image
    VkPipeline                enlargePipeline_ = VK_NULL_HANDLE; // it onto the screen (reliefcopy.frag)
    VkPipelineLayout          enlargeLayout_ = VK_NULL_HANDLE;
    ReliefRenderer            relief_; // the ground in depth
    Island                    islands_[kMaxTargets];
    VkSampler                 islandSampler_ = VK_NULL_HANDLE; // (edge repeated, all levels)
    VkDescriptorSetLayout     islandSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout          islandLayout_ = VK_NULL_HANDLE;
    VkPipeline                islandPipeline_ = VK_NULL_HANDLE;  // from the picture of a ground in depth
    VkPipeline                paintedPipeline_ = VK_NULL_HANDLE; // flat.frag: from a painted ground
    std::unique_ptr<SeaWaves> waves_;
    SeaImage                  seas_[kMaxTargets];
    VkSampler                 seaSampler_ = VK_NULL_HANDLE; // (repeats, all levels)
    std::vector<DynamicBuffer> seaStaging_; // one per target

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    // One set per target, frame slot and layer - written anew each frame (the buffers may have grown, the atlas may
    // be another), and only for the slot whose last frame is done
    VkDescriptorSet       sets_[kMaxTargets][DynamicBuffer::kMaxSlots][kMaxLayers] = {};
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    // The pass of the light image: its set holds the data of the layer only (the image itself is its target)
    VkDescriptorSetLayout lightSetLayout_ = VK_NULL_HANDLE;
    VkDescriptorSet       lightSets_[kMaxTargets][DynamicBuffer::kMaxSlots][kMaxLayers] = {};
    VkPipelineLayout      lightLayout_ = VK_NULL_HANDLE;
    VkPipeline            lightPipeline_ = VK_NULL_HANDLE;
    LightImage            lights_[kMaxTargets][kMaxLayers];
    GroundImage           grounds_[kMaxTargets][kMaxLayers];
    GroundImage           noGround_; // 1 x 1, see-through: for a layer without a ground (binding 3 is never empty)
    std::vector<DynamicBuffer> groundStaging_; // one per target and layer, and one for noGround_
    bool                  srgbTarget_ = false;
    Target                targets_[kMaxTargets];
    std::vector<DynamicBuffer> quadBuffers_; // one per target
    std::vector<DynamicBuffer> dataBuffers_; // one per target and layer
    std::vector<FlatQuad>      quads_;       // reused
    std::vector<std::byte>     data_;        // reused
};
