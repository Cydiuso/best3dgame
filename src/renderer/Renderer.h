#pragma once

#include <algorithm>
#include <array>
#include <memory>
#include <optional>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "renderer/Camera.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/passes/GrassRenderer.h"
#include "renderer/passes/ParticleRenderer.h"
#include "renderer/passes/TerrainRenderer.h"
#include "renderer/passes/CloudRenderer.h"
#include "renderer/passes/LightShaftRenderer.h"
#include "renderer/passes/FlatRenderer.h"
#include "renderer/passes/MotionVectors.h"
#include "renderer/passes/HudRenderer.h"
#include "renderer/passes/AmbientOcclusion.h"
#include "renderer/passes/PostProcess.h"
#include "renderer/passes/OutlineRenderer.h"
#include "renderer/OutlineData.h"
#include "renderer/passes/ModelRenderer.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/SceneConstants.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/lighting/ReflectionProbe.h"
#include "renderer/lighting/PlanarReflection.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/lighting/ShadowMaps.h"
#include "renderer/lighting/LightClusters.h"
#include "renderer/LightData.h"
#include "renderer/lighting/SceneCopy.h"
#include "renderer/lighting/ShadowScene.h"
#include "renderer/lighting/GrassContact.h"
#include "renderer/passes/PatternAtlas.h"
#include "renderer/passes/NoiseLattice.h"
#include "renderer/lighting/TerrainShadow.h"
#include "renderer/passes/SkyRenderer.h"
#include "renderer/vulkan/Swapchain.h"
#include "renderer/passes/TreeRenderer.h"
#include "renderer/vulkan/VulkanContext.h"
#include "renderer/passes/WorldRenderer.h"

class Window;

// Light and sky (all colors linear)
// Sky and light of a frame (different every frame during day-night changes, see game/SkyLight.h)
struct Environment {
    Vec3  horizonColor; // also the fog color
    Vec3  zenithColor;
    // Main light source: the sun during the day, the moon at night. Direction (normalized, points towards the light)
    // also applies to the shadows; color linear and with strength (noon sun ~ (1, 0.87, 0.68)).
    Vec3  sunDirection;
    Vec3  lightColor{1.0f, 0.87f, 0.68f};
    Vec3  ambientSky{0.32f, 0.37f, 0.46f};    // sky light from above
    Vec3  ambientGround{0.13f, 0.12f, 0.08f}; // ground light from below
    // Discs in the sky (regardless of who is shining right now)
    Vec3  sunDisc{0, 1, 0};
    float sunVisible = 1;    // 0..1, 0 below the horizon
    Vec3  moonDirection{0, -1, 0};
    float moonPhase = 0.5f;  // 0 new moon, 0.5 full moon
    float moonVisible = 0;
    float night = 0;         // 0..1, for stars
    // Clouds: cover 0 (clear) .. 1 (overcast) and how far the wind has already carried them (m, horizontally)
    std::optional<Vec3> cloudScattering; // override direct cloud illumination for an authored sky
    float cloudCover = 0;
    float cloudOffsetX = 0, cloudOffsetZ = 0;
    float cirrus = 0;        // cirrus 0 (none) .. 1 (many)
    // Wind for trees, grass and leaves of the trees (src/world/Wind.h): direction (where to, normalized), strength 0..1
    // and offset of the gust pattern (m)
    Vec3  windDirection{0.85f, 0.0f, 0.53f};
    float windStrength = 0.3f;
    float windGustX = 0, windGustZ = 0;
    float groundFog = 0.12f; // ground fog in the valley 0 (clear) .. 1 (dense morning fog), common.glsl fogAmount
    float mist = 0;          // mist over the land 0 (clear) .. 1 (about 100 m of sight), common.glsl fogAmount
    float rain = 0;          // rain 0 (dry) .. 1 (downpour): darker, wetter ground (the drops are particles: Ambience)
};

// Water reflection, staggered by cost
enum class Reflections : uint8_t {
    Off,    // only the sky color – costs practically nothing
    Simple, // only the reflection probe (surroundings without figures), one drawing pass
    High,   // plus screen-space reflection (SSR): figures, more precise – second pass if water is in the picture
};

// How detailed the clouds are computed (resolution of the rays, samples per ray, length of the light path)
enum class CloudQuality : uint8_t {
    Low,    // fewer and coarser rays, short light path
    Medium,
    High,   // more rays (sharper), finer steps
};

// Light shafts through trees and clouds (LightShaftRenderer)
enum class LightShafts : uint8_t {
    Off,
    Simple, // screen space only (shafts when the sun is in the picture) – cheap
    High,   // plus volumetric (shafts from every direction, shadow lookup per step) – more expensive
};

// Settings at startup
struct RendererSettings {
    int  msaaSamples = 1;    // 1 (off), 2 or 4; clamped to what the GPU can do
    ShadowMode shadows = ShadowMode::Map; // ray tracing only if the GPU can do it (otherwise shadow maps)
    bool lowShadowDetail = false; // shadow maps "low": smaller cascades, distant ones redrawn less often (ShadowMaps)
    Reflections reflections = Reflections::High;
    CloudQuality clouds = CloudQuality::Medium;
    LightShafts  shafts = LightShafts::Simple;
    bool bloom = true;            // bright things glow softly (PostProcess)
    bool ambientOcclusion = true; // screen-space ambient occlusion (AmbientOcclusion)
    bool colorGrading = true;     // color grading from the 3D table (ColorGrading.h)
    int  renderScale = 100;       // render resolution: percent of the window size (kMinRenderScale..100, 0 = automatic)
    bool simpleShading = false;   // shader detail "simple" (TargetFormat::simpleShading): weak GPUs, phone
    int  mobilePath = -1;         // lean path for phone GPUs (TargetFormat::mobile): -1 = by GPU, 0, 1 (test on the PC)
    int  compactHdr = -1;         // scene in 32 instead of 64 bits (kCompactHdrFormat): -1 = by GPU (phone GPU: on), 0, 1
    int  coarseShading = -1;      // shading per 2x2 pixels (TargetFormat::coarseShading): -1 = by GPU (phone GPU: on),
                                  // 0 off, 1 on – only if the GPU can do it
    int  depthPrepass = -1;       // depth prepass for the leaves (TargetFormat::depthPrepass): 0 = off (measuring), otherwise on
    bool vsync = true;      // false: do not tie the frame rate to the monitor (measuring)
};

// Everything the game passes to the renderer per frame
struct FrameData {
    Camera           camera;
    Environment      environment;
    float            time = 0;                   // seconds since start (animations)
    const MeshData*  dynamicObjects = nullptr;   // e.g. other players, in world coordinates
    size_t           dynamicShadowIndices = SIZE_MAX; // only this many indices of it cast shadows (behind them e.g.
                                                      // the axe in front of the own camera)
    const MeshData*  toonObjects = nullptr;      // figures in anime style (toon.frag), world coordinates, cast shadows
    std::span<const ModelInstance> models;       // placed models from files (uploadModels)
    // Surfaces of this frame covered with materials of the project (uploadMaterials): what moves (live objects of a
    // match) or is being edited - what stands is uploaded once (uploadSurfaces)
    const SurfaceMesh* surfaces = nullptr;
    // Studio (model viewer): only the figures in front of this color (linear) – without sky, terrain, trees, grass,
    // water, clouds and particles. Light and shadows of the figures stay
    std::optional<Vec3> studioBackground;
    bool             studioTrees = false; // ... and the uploaded trees too (preview of a plant in the editor)
    std::span<const uint32_t> studioOnly; // ... or of them only these (a plant of the world in the model viewer)
    // A game in 2D (camera view "Only the HUD"): no scene at all – the image is cleared and only the overlay drawn
    // (no shadows, no post-processing: almost nothing for the GPU)
    bool             screenOnly = false;
    std::span<const TreeMotion> treeMotions;     // trees currently being felled, felled or growing back
    std::span<const ParticleInstance> decals;    // on opaque surfaces, before water and translucent objects
    std::span<const ParticleInstance> particles; // ambience (fog, leaves, birds, ...), back to front
    std::span<const FogVolumeInstance> fogVolumes; // boxes of mist of the map (an abyss without end)
    std::span<const PointLight> lights;          // point lights (torches ...), clustered forward (LightClusters)
    std::span<const GrassBender> grassBenders;   // the grass gives way here (figures, effects/GrassTrail)
    const OutlineData* outline = nullptr;        // objects with an outline (editor: the selection), OutlineData.h
    const Overlay*   overlay = nullptr;          // 2D UI (menus, HUD)
    // Interface of further windows (Renderer::addOverlayWindow; editor: a tab in its own window)
    struct WindowOverlay {
        int            window = -1;       // as addOverlayWindow returned it
        const Overlay* overlay = nullptr;
    };
    std::span<const WindowOverlay> windowOverlays;
};

// Owns the Vulkan context, swapchain, depth buffer and all drawing passes; takes care of frames in flight.
// The scene is drawn into an HDR intermediate image (hdr_, RGBA16F, linear, values above 1 are preserved); the
// post-processing (PostProcess: bloom, tonemapping, color grading, vignette) writes it into the swapchain image, the
// HUD goes on top. Antialiasing via MSAA: with 2 or 4 samples per pixel it is drawn into its own multisample color
// target and resolved (averaged) into the HDR image at the end.
// If water, clouds, light shafts, fog, decals or ambient occlusion need depth, the scene is drawn in two passes: first
// everything opaque, then (after a copy into SceneCopy) occlusion, water, clouds and particles. Otherwise one pass is
// enough. Split over Renderer*.cpp: Frame (flow), Light (FrameLight), Views (shadow maps, probe, mirror), Screenshot.
class Renderer {
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void init(const Window& window, const RendererSettings& settings);
    void destroy();

    // Upload static world meshes (when loading)
    // terrainShadowMesh: coarse mesh for ray tracing (hills cast shadows), drawing is done from terrain
    void uploadWorld(const TerrainData& terrain, const MeshData& terrainShadowMesh, const MeshData& water,
                     std::span<const WaterSurface> waterSurfaces);
    // Whether the terrain is drawn (false: a map without a ground, Scene::noGround; every uploadWorld
    // shows it again)
    void showGround(bool shown) { groundVisible_ = shown; }
    // What the ground of the landscape looks like (the standard until it is called): colors from the next frame on; new
    // pictures are loaded before it (waits for the GPU then). Stays until the next call, whatever world is uploaded
    void setGround(const GroundLook& look);
    // Heights of a part have changed (editor: the brush; World::updateTerrainData): load only its rows anew. The mesh
    // for ray-traced shadows is not touched – uploadTerrainShadowMesh when the change is done
    void updateTerrain(const TerrainData& terrain, const TerrainRows& rows);
    void uploadTerrainShadowMesh(const MeshData& terrainShadowMesh);
    void uploadTrees(const TreeData& trees);
    // Only the placements of the trees anew (models as at the last uploadTrees; editor: tree moved) – without mesh and
    // ray-tracing models, hence much faster
    void updateTreePlacements(const TreeData& trees);
    void uploadGrass(const GrassData& grass); // without waiting (grass is streamed continuously around the camera)
    void uploadProps(const MeshData& props);           // small landscape details (PropModels.cpp), waits for the GPU
    void uploadWaterfalls(const MeshData& waterfalls); // curtains of the waterfalls, waits for the GPU
    void uploadBuildings(const MeshData& buildings);   // fixed things of a map and structures that are building pieces; waits for the GPU
    // Models from files (index = ModelId, models/ImportedModels.h), waits for the GPU. Every frame draws what
    // FrameData::models places; hasModel: loaded (otherwise the game takes a fallback model)
    // first > 0: only replace the models from this index on
    void uploadModels(std::span<const ModelData> models, size_t first = 0);
    bool hasModel(ModelId id) const { return models_.has(modelMotion_.slot(id)); }
    // The materials of the project for surfaces (models/Materials.h; SurfaceMesh::Part::material is the index
    // here) – replaces those before, an image that stays is not loaded again. Waits for the GPU
    void uploadMaterials(std::span<const SurfaceTextures> materials);
    // The surfaces of a map that stand (its shapes covered with a material), until the next call. Waits for the GPU
    void uploadSurfaces(const SurfaceMesh& surfaces);

    void onWindowResized() { swapchainDirty_ = swapchainDirty_ || !swapchain_.fitsSurface(); }
    // Draw the scene only into a rectangle of the window (editor: between the panels). Pixels, origin top left; width 0
    // = whole window. All targets of the scene (HDR, depth, copy, clouds, occlusion, bloom ...) have the size of the
    // rectangle – smaller means less work. If the size changes, they are only recreated once it stays the same for
    // kSceneSettleFrames (dragging a panel: until then the last image is stretched instead of waiting for the GPU every
    // frame). Outside, the window stays dark, the UI lies on top.
    void setSceneRect(int x, int y, int width, int height) {
        sceneRect_ = {{x, y}, {(uint32_t)std::max(0, width), (uint32_t)std::max(0, height)}};
    }
    void drawFrame(const FrameData& frame);
    // Starts on other threads what the first picture of a world needs from the processor (cloud noise, the files of
    // the ground textures). Call it before init() when a world is going to be shown; without it that picture waits.
    // groundPlaces: which standard pictures of the ground it needs, a bit per GroundZone
    static void precomputeWorld(uint32_t groundPlaces = ~0u);

    // Saves the next drawn image as BMP (developer tool). overlayWindow >= 0: the picture of that further window
    void requestScreenshot(std::string path, int overlayWindow = -1) {
        screenshotPath_ = std::move(path);
        screenshotWindow_ = overlayWindow;
    }

    // --- Further windows of the program that show only the 2D interface (editor: a tab in its own window). Each has
    // its own swapchain; its picture is drawn into the frame of the main window and presented with it, without ever
    // waiting for that window (a hidden or covered one must not hold up the main window). ---
    static constexpr int kMaxOverlayWindows = HudRenderer::kMaxTargets - 1;
    // Returns its number for FrameData::windowOverlays, -1 if it cannot be shown (no room, the GPU cannot present to
    // it, another color format than the main window)
    int  addOverlayWindow(const Window& window);
    void removeOverlayWindow(int index); // before the window is destroyed
    void overlayWindowResized(int index) {
        if (index >= 0 && index < kMaxOverlayWindows && overlayWindows_[(size_t)index]) overlayWindows_[(size_t)index]->dirty = true;
    }
    // Fetch the next image into memory instead of a file – without the UI (editor: thumbnails of the assets; on the
    // screen it still lies on top, e.g. a loading image. A map or a game in 2D is part of the overlay: up to
    // Overlay::markPicture it counts as the picture) or the whole window as it is shown (withUi).
    // takeCapture returns it as soon as it is there: RGBA bytes (sRGB-encoded as on the screen), rows from the top
    // later: it comes a few pictures afterwards, when the GPU is done with it anyway - nothing stands still for it
    void requestCapture(bool withUi = false, bool later = false) { captureRequested_ = true, captureUi_ = withUi, captureLater_ = later; }
    bool canCapture() const { return swapchain_.canCopyFrom(); } // (not every surface lets its images be read)
    bool takeCapture(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height);
    // Color images for the UI (Overlay::image): RGBA bytes, HudRenderer::kImageAtlasSize² large; waits for the GPU
    void uploadUiImages(std::span<const uint32_t> rgba) { hud_.uploadImages(ctx_, rgba); }
    void uploadUiImageRows(std::span<const uint32_t> rgba, int top, int rows) {
        hud_.queueImageRows(ctx_, rgba, (uint32_t)top, (uint32_t)rows);
    }
    // The next picture of the film the overlay shows (Overlay::film): rgba must stay until this frame is drawn
    HudRenderer::FilmShare showFilmPicture(std::span<const uint32_t> rgba, int width, int height) {
        return hud_.queueFilm(ctx_, rgba, (uint32_t)width, (uint32_t)height);
    }
    // The images a screen rune draws (Overlay::sprite; game/ScreenGraph.h ScreenSprites): the same size; waits for the GPU
    int imageLimit() const {
        VkPhysicalDeviceProperties gpu{};
        vkGetPhysicalDeviceProperties(ctx_.physicalDevice(), &gpu);
        return (int)gpu.limits.maxImageDimension2D;
    }
    // Everything a world is drawn with (pipelines, targets): otherwise made when the first one is asked for, which
    // takes some tenths of a second
    void prepareScene() { createScene("a title"); }
    // The ground in depth of a game that ends or makes way for another map
    void releaseGroundInDepth() { flat_.releaseGroundInDepth(); }
    // The memory of what a game drew in 2D, given back: the atlas of its pictures and its ground in depth - hundreds of MB
    // the editor has no use for after playing
    void releaseGamePictures() {
        vkDeviceWaitIdle(ctx_.device());
        flat_.trimGroundInDepth(ctx_.device());
        const uint32_t clear = 0;
        hud_.uploadSprites(ctx_, std::span(&clear, 1), 1);
    }
    // ... ahead of time, a part with every call (HudRenderer::stageSprites)
    bool stageScreenSprites(std::span<const uint32_t> rgba, int height) { return hud_.stageSprites(ctx_, rgba, height); }
    void dropStagedScreenSprites() { hud_.dropStagedSprites(ctx_.device()); }
    void uploadScreenSprites(std::span<const uint32_t> rgba, int height) { hud_.uploadSprites(ctx_, rgba, height); }

    // Changes the MSAA level (waits for the GPU, recreates targets and pipelines). Returns the level actually set.
    int setMsaaSamples(int samples);
    int msaaSamples() const { return (int)samples_; }
    int maxMsaaSamples() const { return maxSamples_; }

    // Sun shadows: ray tracing (ray queries against ShadowScene), shadow maps or off. Changing waits for the GPU and
    // recreates layouts and pipelines; returns the actual mode (ray tracing without GPU support -> shadow maps).
    bool       rayShadowsAvailable() const { return ctx_.rayQuerySupported(); }
    ShadowMode shadowMode() const { return shadowMode_; }
    ShadowMode setShadowMode(ShadowMode mode);
    // Detail level of the shadow maps (takes effect from the next frame, all cascades are redrawn then)
    bool lowShadowDetail() const { return shadowMaps_.lowDetail(); }
    void setLowShadowDetail(bool low) {
        if (low == shadowMaps_.lowDetail()) return;
        shadowMaps_.setLowDetail(low);
        shadowMapsFresh_ = true;
    }

    // Level of the water reflection (waits for the GPU)
    Reflections reflections() const { return reflections_; }
    void        setReflections(Reflections level);

    // Detail level of the clouds (waits for the GPU, recreates the cloud image)
    CloudQuality cloudQuality() const { return cloudQuality_; }
    void         setCloudQuality(CloudQuality level);

    LightShafts lightShafts() const { return shafts_; }
    void        setLightShafts(LightShafts level) { shafts_ = level; } // takes effect from the next frame
    // Debug: what the water shows – 0 normal, 1 only Fresnel (gray), 2 normals (color), 3 only reflection, 4 SSR
    // confidence (green = SSR, red = probe/sky)
    void        setWaterView(int view) { waterView_ = view; }

    // Post-processing (takes effect from the next frame)
    bool bloom() const { return bloom_; }
    void setBloom(bool on) { bloom_ = on; }
    bool ambientOcclusion() const { return ambientOcclusion_; }
    void setAmbientOcclusion(bool on) { ambientOcclusion_ = on; }
    bool colorGrading() const { return colorGrading_; }
    void setColorGrading(bool on) { colorGrading_ = on; }
    // Debug: 0 normal, 1 only ambient occlusion, 2 only bloom
    void setPostView(int view) { postView_ = view; }

    // Motion vectors for a temporal upscaler (FSR, DLSS; passes/MotionVectors.h): made for the picture of the main window, a
    // scene in 3D or the ground in depth of a game in 2D. Off at first; on they cost about one pass over the picture, and in
    // 3D the scene copy. show: in place of the picture
    void setMotionVectors(bool on, bool show = false);
    // The scene moved by less than a pixel, another way in every picture (upscalerJitter); only with motion vectors
    void setJitter(PixelOffset offset) { jitter_ = offset, flat_.groundInDepth().setJitter(offset); }
    // The next picture shows another place or another time: nothing of the ones before may be used
    void cutMotion() { motion_.cut(); }
    // What an upscaler asks for, of the picture recorded last; motion is empty if there are none. All images can be read by
    // shaders (the depth in MotionVectors::kDepthLayout, the others in SHADER_READ_ONLY_OPTIMAL)
    struct UpscalerInput {
        VkImageView color = VK_NULL_HANDLE;  // linear, before the post-processing (2D: multiplied by its coverage)
        VkImageView depth = VK_NULL_HANDLE;  // reversed: 1 = near
        VkImageView motion = VK_NULL_HANDLE; // before - now, share of the picture, without the offset
        VkExtent2D  size{}, output{};        // of these images; of the picture to be made
        PixelOffset offset;
        float       zNear = 0, zFar = 0, fovY = 0; // m, m, radians (3D)
        bool        reset = true;            // start anew: nothing to do with the picture before
    };
    const UpscalerInput& upscalerInput() const { return upscaler_; }

    // Render resolution in percent: the scene is computed smaller (pixel work drops with the square) and scaled up to
    // the window and sharpened at the end; the UI stays at full resolution.
    // kAutoRenderScale (0) = automatic: so much that the scene has about kAutoScenePixels (large window -> fewer
    // percent, same GPU load), between kMinRenderScale and 100 %. Changing recreates the scene targets
    static constexpr int   kAutoRenderScale = 0;
    // Lower bound: phones have very dense displays (~500 ppi), there even a third of the resolution is still sharp
    // enough
    static constexpr int   kMinRenderScale = 35;
    static constexpr float kAutoScenePixels = 750'000.0f; // ~1150 x 650; Radeon 890M: ~15 ms per frame (economical)
    int  renderScale() const { return renderScale_; }
    int  effectiveRenderScale() const; // percent currently in effect (also with "automatic")
    void setRenderScale(int percent);
    // Pixel look (the camera of a project, CameraStyle::pixels): the scene is drawn at 1/size of the window in each
    // direction and shown with hard pixel edges; 1 = off (the render resolution applies). Changing recreates the
    // scene targets - a camera sets it once, not per frame
    void setPixelSize(int size);
    int  pixelSize() const { return pixelSize_; }
    static constexpr int kMaxPixelSize = 16;
    bool integratedGpu() const { return ctx_.integratedGpu(); }
    // Lean path for phone GPUs active (RendererSettings::mobilePath, otherwise by the GPU): own preset of the graphics
    // levels (Game::chooseMobileGpuPreset), scene in 32 bits, coarse shading, less geometry
    bool mobilePath() const { return mobilePath_; }

    // Shader detail: "simple" leaves out expensive details in the pixel shaders (terrain: fine noise layers, flowers,
    // rock structure, at most two ground materials; softer shadow edges with fewer lookups). Large-scale colors,
    // textures and light stay. Changing recreates the pipelines (waits for the GPU). (Pictures of a screen rune: setPicture)
    bool simpleShading() const { return simpleShading_; }
    void setSimpleShading(bool simple);

    // Pictures a screen rune draws: a ground in depth, the sea and the sky (ReliefRenderer, FlatRenderer). Their levels are
    // others than those of a world in 3D: there is no scene. Changing them waits for the GPU
    const PictureQuality& picture() const { return flat_.quality(); }
    void                  setPicture(const PictureQuality& quality, bool wait = false); // (wait: FlatRenderer::setQuality)
    // The level for this GPU as long as nothing was chosen (PictureQuality::level): a phone low, an integrated GPU medium, others
    // high - richer than medium on purpose
    int                   pictureLevelByGpu() const { return mobilePath() ? 0 : integratedGpu() ? 1 : 2; }

    int validationErrorCount() const { return ctx_.validationErrorCount(); }
    // Performance display: GPU time of the last finished frame (ms, from timestamps; < 0 = not measurable) and how long
    // drawFrame last waited for the GPU or the display (s) – the rest of the frame time is CPU work
    float gpuMilliseconds() const { return gpuMs_; }
    // GPU time per section of the frame (shadow maps, scene, clouds, ...), averaged since resetGpuSections: "name ms ·
    // name ms ..." – test runs print it at the end (investigating performance on weak GPUs)
    std::string gpuSectionReport() const;
    // Geometry in the main image of the last frame: real trees "N near, M far, D triangles", plus terrain, grass and
    // small details (test runs: estimate the geometry load)
    std::string treeReport() const;
    void        resetGpuSections();
    // Test tool (--skip): do not draw these object kinds in the main image, to measure their share of the GPU time.
    // Names separated by commas: sky, trees (near), far (tree impostors), props, figures, grass, terrain, water,
    // particles
    void setDrawSkip(std::string_view names);
    void  setVsync(bool vsync); // the swapchain is recreated before the next frame
    float lastWaitSeconds() const { return waitSeconds_; }

private:
    static constexpr int kFramesInFlight = 2;

    struct FrameResources {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkSemaphore     imageAcquired = VK_NULL_HANDLE;
        VkFence         inFlight = VK_NULL_HANDLE;
    };

    bool recreateSwapchain();
    // Everything a world is drawn with: the passes with their pipelines, the images of the scene, shadows, the
    // reflection probe, ground textures, cloud noise (0.15 s and some 100 MB). Made by the first upload of a part of
    // a world or the first frame that shows one, never for a game of screens (FrameData::screenOnly).
    void createScene(const char* why = __builtin_FUNCTION()); // why: who asked first, for the log
    void destroyScene();
    void createTargets();  // depth buffer and MSAA color target at swapchain size
    void destroyTargets();
    void createPipelines();
    void destroyPipelines();
    VkSampleCountFlagBits supportedSamples(int wanted) const;
    void createFrameResources();
    void destroyFrameResources();
    void recordCommands(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame);
    // Begins a drawing pass into the HDR image. first: clear the targets (otherwise load the content); reflections: a
    // second pass follows, so keep the content and (with MSAA) resolve into SceneCopy instead of the HDR image. studio:
    // clear with alpha 0 (the final pass recognizes the background of the model viewer by it)
    void beginPass(VkCommandBuffer cmd, const Environment& env, bool first, bool reflections, bool studio);
    // Between the passes: make the scene copy readable or (without MSAA) copy it first
    void prepareSceneCopy(VkCommandBuffer cmd);
    // After the scene: bloom, then final pass and HUD into the swapchain image
    void recordPostAndHud(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame);
    void recordScreenOnly(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame); // FrameData::screenOnly
    void finishCommands(VkCommandBuffer cmd, uint32_t imageIndex); // screenshot or present, further windows, end
    // Pipeline layouts of the world: set 0 depends on the shadow mode (shadow scene, shadow maps or empty)
    void createLayouts();
    void destroyLayouts();
    // Bind set 0 (light of this frame) and set 1 (shadows, if the mode has any) for sceneLayout_
    void bindFrameSets(VkCommandBuffer cmd) const;
    void createLightResources();
    void destroyLightResources();
    // Fill the uniform of this frame; viewProj and clouds (clouds are computed) for the temporal smoothing of the
    // clouds, shafts: light shafts are computed
    void writeLight(const FrameData& frame, const Environment& env, const Mat4& viewProj, bool clouds, bool shafts);
    void createCloudTargets(); // cloud and shaft images matching the window (shafts read the cloud images)
    // Draw the depth images of the sun (shadow maps; before probe and main image). scene: constants of the main image
    void recordShadowMaps(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene);
    // Mask of the objects with an outline (FrameData::outline), from the camera of the picture
    void recordOutlineMask(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene);
    // Draw one outdated face of the reflection probe (before the main image). frame: constants of the main image
    void recordProbeFace(VkCommandBuffer cmd, const SceneConstants& frame, const Environment& env);
    void recordMirror(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene);
    // Has a tree at the pond moved since the last frame? Then the probe is outdated (returns true).
    bool checkProbeMotions(std::span<const TreeMotion> motions);
    // after: layout afterwards (PRESENT_SRC at the end of the frame, COLOR_ATTACHMENT if the UI still follows)
    void recordScreenshotCopy(VkCommandBuffer cmd, VkImage image, VkImageLayout after = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    struct OverlayWindow {
        const Window* window = nullptr;
        VkSurfaceKHR  surface = VK_NULL_HANDLE;
        Swapchain     swapchain;
        VkSemaphore   acquired[kFramesInFlight] = {}; // "image acquired" per frame in flight
        bool          dirty = false;                  // resized: create the swapchain anew
    };
    struct OverlayShown { // a further window that gets a picture in this frame
        OverlayWindow* window = nullptr;
        const Overlay* overlay = nullptr;
        uint32_t       image = 0;
        int            index = 0;
    };
    void recordOverlayWindows(VkCommandBuffer cmd); // at the end of the frame's commands
    // An overlay into the pass that is open: the interface (HudRenderer) and, where they lie between its quads, the
    // maps in 2D (FlatRenderer). target: 0 = the main window, 1.. = a further window. prepareOverlay before that
    // pass begins, outside of any pass (it uploads and draws the light images of the maps)
    void prepareOverlay(VkCommandBuffer cmd, VkExtent2D extent, const Overlay& overlay, int target);
    // captureInto: the pass that is open, if the picture without the interface is to be grabbed on the way (the pass
    // ends for the copy and goes on)
    void recordOverlay(VkCommandBuffer cmd, VkExtent2D extent, const Overlay& overlay, int target,
                       const VkRenderingInfo* captureInto = nullptr, VkImage captured = VK_NULL_HANDLE);
    std::array<std::unique_ptr<OverlayWindow>, kMaxOverlayWindows> overlayWindows_;
    std::vector<OverlayShown> overlaysShown_;
    VkExtent2D       screenshotExtent_{}; // size of the image being captured
    int              screenshotWindow_ = -1; // requestScreenshot: of this further window (-1 = the main window)
    void saveScreenshot();

    // Format of the HDR intermediate image and of all images the scene draws into (copy, mirror, probe): half float
    // with alpha (background in the model viewer), linear. Twice the memory of 8 bits, but bright values above 1 for
    // bloom and tonemapping at the end
    static constexpr VkFormat kHdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    // Economical alternative for phone GPUs (RendererSettings::compactHdr): 32 bits per pixel, without alpha (the model
    // viewer then shows its background graded like the scene), somewhat coarser steps in the dark
    static constexpr VkFormat kCompactHdrFormat = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkFormat hdrFormat_ = kHdrFormat; // the chosen one of the two (init)

    VulkanContext    ctx_;
    Swapchain        swapchain_;
    AttachmentImage  depth_;
    AttachmentImage  hdr_;       // the scene (resolved), read by the post-processing
    AttachmentImage  msaaColor_; // only with MSAA
    VkFormat         depthFormat_ = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    int              maxSamples_ = 1; // highest supported level up to 4
    VkPipelineLayout sceneLayout_ = VK_NULL_HANDLE; // shared by sky and world (set 0: shadow scene)
    VkPipelineLayout waterLayout_ = VK_NULL_HANDLE; // like sceneLayout_, plus set 2: SceneCopy
    VkPipelineLayout terrainLayout_ = VK_NULL_HANDLE; // like sceneLayout_, plus set 2: height grid of the terrain
    VkPipelineLayout cloudLayout_ = VK_NULL_HANDLE;   // like sceneLayout_, plus set 2: clouds (CloudRenderer)
    VkPipelineLayout shaftLayout_ = VK_NULL_HANDLE;   // like sceneLayout_, plus set 2: light shafts (LightShaftRenderer)
    VkPipelineLayout modelLayout_ = VK_NULL_HANDLE;   // like sceneLayout_, plus set 2: texture of a model (ModelRenderer)
    VkPipelineLayout aoLayout_ = VK_NULL_HANDLE;      // like sceneLayout_, plus set 2: ambient occlusion (apply)
    VkPipelineLayout casterLayout_ = VK_NULL_HANDLE; // shadow casters (push constants + set 0 for the leaf atlas)
    VkDescriptorSetLayout emptySetLayout_ = VK_NULL_HANDLE; // placeholder for set 1 without shadows
    // Set 0 of all world shaders: light of the frame (FrameLight in shaders/common.glsl, binding 0), the point lights
    // by clusters (PointLights, binding 1) and the terrain shadow map (binding 2), per frame in flight
    VkDescriptorSetLayout lightLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      lightPool_ = VK_NULL_HANDLE;
    struct LightSlot {
        GpuBuffer       buffer;
        void*           mapped = nullptr;
        GpuBuffer       points; // GpuPointLights
        void*           pointsMapped = nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkImageView     terrainShadow = VK_NULL_HANDLE; // which terrain shadow map is in binding 2
    };
    std::unique_ptr<LightClusters> clusters_ = std::make_unique<LightClusters>(); // ~120 KB of memory
    LightSlot             lightSlots_[kFramesInFlight];
    void bindTerrainShadow(LightSlot& slot); // current terrain shadow map in set 0 of the slot (if changed)
    Environment           lastLight_;      // light of the last frame (if it moves, the probe gets outdated)
    uint32_t              lightFrame_ = 0; // with moving light: redraw probe faces one after the other
    Mat4                  cloudPrevViewProj_;       // camera of the last frame (cloud reprojection)
    float                 cloudPrevOffset_[2] = {}; // wind offset of the clouds in the last frame (m)
    uint32_t              cloudFrame_ = 0;          // counts frames: offset of the cloud steps changes
    bool                  cloudsLastFrame_ = false; // were clouds computed in the last frame?
    SceneCopy        sceneCopy_;
    Reflections      reflections_ = Reflections::High;
    CloudQuality     cloudQuality_ = CloudQuality::Medium;
    LightShafts      shafts_ = LightShafts::Simple;
    int              waterView_ = 0; // setWaterView
    bool             bloom_ = true;
    bool             ambientOcclusion_ = true;
    bool             colorGrading_ = true;
    int              postView_ = 0;  // setPostView
    MotionVectors    motion_;        // setMotionVectors
    bool             motionOn_ = false, motionShown_ = false;
    PixelOffset      jitter_;
    Vec3             motionEye_;     // of the picture before: a leap is a cut
    enum class MotionOf : uint8_t { Nothing, Scene, Flat };
    MotionOf         motionOf_ = MotionOf::Nothing; // what the picture before was: another one is a cut
    void startMotion(MotionOf of) {
        if (of != motionOf_) motion_.cut();
        motionOf_ = of;
    }
    UpscalerInput    upscaler_;
    void recordSceneMotion(VkCommandBuffer cmd, const FrameData& frame, std::span<const ModelInstance> placed);
    void recordFlatMotion(VkCommandBuffer cmd);
    ReflectionProbe  probe_;
    PlanarReflection planar_;
    bool             mirrorThisFrame_ = false; // planar reflection drawn in this frame (FrameLight.mirror)
    float            mirrorLevel_ = 0;         // its height (water level of the chosen body of water, m)
    float            probeMotionSignature_ = 0; // sum of the motions at the pond in the last frame
    uint32_t         probeFrame_ = 0;           // counts frames: with continuous updating only every third
    ShadowScene      shadow_;                       // only with a ray-tracing capable GPU
    ShadowMaps       shadowMaps_;                   // only created when the mode is needed
    TerrainShadow    terrainShadow_;                // shadows of the mountains (all shadow modes except "off")
    GrassContact     grassContact_;                 // contact shadows of the grass tufts on the ground
    NoiseLattice     noiseLattice_;                 // random values of the value noise as a texture (set 0, binding 5)
    PatternAtlas     leafAtlas_;                    // baked leaf pattern of the leaf cards (set 0, binding 4)
    PatternAtlas     grassAtlas_;                   // baked blade pattern of the grass tufts (set 0, binding 6)
    ShadowMode       shadowMode_ = ShadowMode::Off;
    uint32_t         shadowFrame_ = 0;              // far cascade only every second frame
    bool             shadowMapsFresh_ = true;       // redraw all cascades (new mode, new world)

    SkyRenderer      sky_;
    WorldRenderer    world_;
    ModelMotion      modelMotion_;
    ModelRenderer    models_;
    TreeRenderer     trees_;
    TreeMotionTable  treeMotions_;
    GrassRenderer    grass_;
    ParticleRenderer particles_;
    TerrainRenderer  terrain_;
    CloudRenderer    clouds_;
    bool             sceneReady_ = false;  // createScene() ran: everything a world is drawn with exists
    GroundPalette    ground_;               // setGround
    bool             groundVisible_ = true; // uploadWorld: the terrain is drawn (not on a map with a hidden ground)
    size_t           emptyModelSlots_ = 0; // places of models asked for before that (uploadModels)
    LightShaftRenderer lightShafts_;
    HudRenderer      hud_;
    FlatRenderer     flat_; // the picture of a map in 2D, between the quads of the interface
    AmbientOcclusion ao_;
    PostProcess      post_;
    OutlineRenderer  outline_;
    bool             outlineThisFrame_ = false; // the mask was drawn: lay the outline over the image

    VkCommandPool    commandPool_ = VK_NULL_HANDLE;
    FrameResources   frames_[kFramesInFlight];
    // GPU timestamps per frame slot: start, then after every section (gpuMark) – only set between render passes, within
    // a pass they are not meaningful on phone GPUs (tiles)
    static constexpr uint32_t kMaxGpuMarks = 24;
    struct GpuSection {
        const char* name;
        double      totalMs;
        int         frames;
    };
    void gpuMark(VkCommandBuffer cmd, const char* name);
    void readGpuMarks(); // timestamps of the finished frame of this slot -> gpuMs_, gpuSections_
    VkQueryPool      timestamps_ = VK_NULL_HANDLE;
    std::array<std::array<const char*, kMaxGpuMarks>, kFramesInFlight> gpuMarkNames_{};
    std::array<uint32_t, kFramesInFlight> gpuMarkCount_{}; // timestamps written in the slot
    std::vector<GpuSection> gpuSections_;                  // sum per section since resetGpuSections
    int              gpuSectionFrames_ = 0;
    enum DrawSkip : uint32_t {
        kSkipSky = 1, kSkipTrees = 2, kSkipFarTrees = 4, kSkipProps = 8, kSkipFigures = 16, kSkipGrass = 32,
        kSkipTerrain = 64, kSkipWater = 128, kSkipParticles = 256, kSkipHud = 512,
    };
    uint32_t         drawSkip_ = 0; // setDrawSkip
    bool             drawn(DrawSkip kind) const { return (drawSkip_ & kind) == 0; }
    float            timestampPeriodNs_ = 0;       // ns per counter step
    float            gpuMs_ = -1.0f;
    float            waitSeconds_ = 0;
    int              frameIndex_ = 0;
    bool             swapchainDirty_ = false;
    // Scene rectangle (setSceneRect): requested, size of the created targets, frames with the same new size
    static constexpr int kSceneSettleFrames = 8;
    VkRect2D         sceneRect_{};
    VkExtent2D       sceneExtent_{};
    int              sceneSettle_ = 0;
    int              renderScale_ = 100;     // percent or kAutoRenderScale (setRenderScale)
    int              pixelSize_ = 1;         // setPixelSize: window pixels per scene pixel (1 = no pixel look)
    bool             simpleShading_ = false; // setSimpleShading
    bool             depthPrepass_ = false;  // TargetFormat::depthPrepass (RendererSettings)
    bool             mobilePath_ = false;    // TargetFormat::mobile
    bool             coarseShading_ = false; // TargetFormat::coarseShading (RendererSettings, if the GPU can do it)
    float            renderScaleFactor() const; // valid share 0.5..1 per edge
    VkRect2D         sceneArea() const;      // sceneRect_ in the swapchain image (whole if none is set)
    VkExtent2D       sceneTargetSize() const; // size of the scene targets: sceneArea times render resolution
    float            sceneAspect() const;    // aspect ratio of the rectangle (projection)

    std::string      screenshotPath_;
    bool                  captureRequested_ = false, captureUi_ = false, captureLater_ = false, captureReady_ = false;
    int                   captureSlot_ = -1; // the frame in flight that copies a picture which may come later
    std::vector<uint32_t> capture_;
    uint32_t              captureW_ = 0, captureH_ = 0;
    GpuBuffer        screenshotBuffer_; // only occupied during a capture
};
