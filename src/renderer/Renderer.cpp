#include "renderer/Renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <vector>

#include "core/Files.h"
#include "core/System.h"
#include "platform/Window.h"
#include "renderer/ColorGrading.h"
#include "renderer/Frustum.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/SceneConstants.h"
#include "renderer/vulkan/VkCheck.h"

#include "renderer/RendererDetail.h"

using namespace renderer_detail;

namespace {

const char* shadowModeName(ShadowMode mode) {
    return mode == ShadowMode::Ray ? "Raytracing" : mode == ShadowMode::Map ? "Shadow Maps" : "off";
}

// Color grading per mood: textures/grading*.png|jpg|bmp next to the program, otherwise the built-in one
// (ColorGrading.h)
GradingLut loadGrading(GradingMood mood) {
    const std::filesystem::path dir = executableDir() / "textures";
    for (const char* extension : {".png", ".jpg", ".bmp"}) {
        const std::filesystem::path path = dir / (std::string(gradingFileStem(mood)) + extension);
        if (!fileExists(path)) continue;
        GradingLut lut = loadGradingLut(path);
        if (lut.valid()) {
            logInfo("Color grading from {} ({} table)", path.string(), lut.size);
            return lut;
        }
        logInfo("Color grading {} does not have the strip format (width = height^2), using the built-in one",
                path.string());
    }
    return buildGradingLut(mood);
}

std::array<GradingLut, kGradingMoods> loadGradings() {
    return {loadGrading(GradingMood::Day), loadGrading(GradingMood::Golden), loadGrading(GradingMood::Night)};
}

} // namespace

void Renderer::init(const Window& window, const RendererSettings& settings) {
    // Only what a picture of the interface needs: device, swapchain, the HUD. Everything a world is drawn with
    // (createScene) waits for the first one - a game of screens never makes it
    ctx_.init(window);
    VkDevice device = ctx_.device();

    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(ctx_.physicalDevice(), &props);
    const VkSampleCountFlags counts =
        props.limits.framebufferColorSampleCounts & props.limits.framebufferDepthSampleCounts;
    maxSamples_ = (counts & VK_SAMPLE_COUNT_4_BIT) ? 4 : (counts & VK_SAMPLE_COUNT_2_BIT) ? 2 : 1;
    samples_ = supportedSamples(settings.msaaSamples);

    depthFormat_ = AttachmentImage::chooseDepthFormat(ctx_.physicalDevice());
    cloudQuality_ = settings.clouds;
    shafts_ = settings.shafts;
    bloom_ = settings.bloom;
    ambientOcclusion_ = settings.ambientOcclusion;
    colorGrading_ = settings.colorGrading;
    simpleShading_ = settings.simpleShading;
    depthPrepass_ = settings.depthPrepass != 0;
    mobilePath_ = settings.mobilePath < 0 ? ctx_.mobileGpu() : settings.mobilePath != 0;
    // Image format of the scene: on phone GPUs 32 instead of 64 bits per pixel if the GPU can draw and blend into it –
    // every pass loads and stores the whole image (tiles) there, half the size = half the memory load
    hdrFormat_ = kHdrFormat;
    if (settings.compactHdr < 0 ? mobilePath_ : settings.compactHdr != 0) {
        VkFormatProperties format;
        vkGetPhysicalDeviceFormatProperties(ctx_.physicalDevice(), kCompactHdrFormat, &format);
        const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                                            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((format.optimalTilingFeatures & needed) == needed) hdrFormat_ = kCompactHdrFormat;
        logInfo("Scene image format: {}", hdrFormat_ == kCompactHdrFormat ? "32 bits (R11G11B10)"
                                                                            : "64 bits (the GPU cannot draw into 32-bit HDR)");
    }
    coarseShading_ = ctx_.shadingRateSupported() &&
                     (settings.coarseShading < 0 ? mobilePath_ : settings.coarseShading != 0);
    if (coarseShading_) logInfo("Shading: per 2x2 pixels (terrain, leaves, props)");
    renderScale_ = settings.renderScale == kAutoRenderScale ? kAutoRenderScale
                                                            : std::clamp(settings.renderScale, kMinRenderScale, 100);
    reflections_ = settings.reflections;
    shadowMode_ = settings.shadows == ShadowMode::Ray && !ctx_.rayQuerySupported() ? ShadowMode::Map : settings.shadows;
    shadowMaps_.setLowDetail(settings.lowShadowDetail);
    swapchainDirty_ = !swapchain_.init(ctx_, window, settings.vsync);
    hud_.init(ctx_);
    hud_.createPipelines(device, {.color = swapchain_.format()}); // into the swapchain image: no MSAA, no depth
    flat_.init(ctx_);
    flat_.timeWith([this](VkCommandBuffer cmd, const char* name) { gpuMark(cmd, name); });
    flat_.createPipelines(device, {.color = swapchain_.format()});
    createFrameResources();
}

void Renderer::createScene(const char* why) {
    if (sceneReady_) return;
    sceneReady_ = true;
    const auto start = std::chrono::steady_clock::now();
    VkDevice device = ctx_.device();
    vkDeviceWaitIdle(device);
    terrain_.init(ctx_);     // before createLayouts (set layout for the terrain)
    clouds_.init(ctx_);      // likewise (set layout of the clouds)
    lightShafts_.init(ctx_); // likewise (set layout of the light shafts)
    models_.init(ctx_);      // likewise (set layout of the model textures)
    ao_.init(ctx_);          // likewise (set layout of the ambient occlusion)
    post_.init(ctx_, loadGradings()); // before createTargets
    outline_.init(ctx_);              // likewise
    sceneCopy_.init(device); // before createTargets (the images are written into the descriptor set there)
    clouds_.setQuality((int)cloudQuality_);
    if (!swapchainDirty_) createTargets();

    probe_.init(ctx_, hdrFormat_, depthFormat_, samples_);
    probe_.setMode((int)reflections_);
    sceneCopy_.setProbe(device, probe_.cubeView(), probe_.depthCubeView(), probe_.dataBuffer());
    if (ctx_.rayQuerySupported()) shadow_.init(ctx_);
    if (shadowMode_ == ShadowMode::Map) shadowMaps_.init(ctx_, depthFormat_);
    const VkDescriptorSetLayoutCreateInfo emptyInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VK_CHECK(vkCreateDescriptorSetLayout(device, &emptyInfo, nullptr, &emptySetLayout_));
    terrainShadow_.init(ctx_, terrain_.setLayout(), emptySetLayout_); // before createLightResources (set 0, binding 2)
    grassContact_.init(ctx_);                                         // likewise (set 0, binding 3)
    noiseLattice_.create(ctx_);                                       // likewise (set 0, binding 5)
    leafAtlas_.create(ctx_, PatternAtlas::Kind::Leaves);              // likewise (set 0, binding 4)
    grassAtlas_.create(ctx_, PatternAtlas::Kind::Grass);              // likewise (set 0, binding 6)
    createLightResources();
    // Shadow casters: only the constants and set 0 – the leaves read their leaf pattern from it (treeshadow.frag)
    casterLayout_ = createPipelineLayout(device, sizeof(SceneConstants), lightLayout_);
    createLayouts();
    createPipelines();
    // The places of models that were asked for before there was a scene (uploadModels)
    if (emptyModelSlots_ > 0) uploadModels(std::vector<ModelData>(emptyModelSlots_));
    // Cloud noise: 0.3 s of computing, unless precomputeWorld() did it beside the start. (The ground textures are filled
    // right before the first picture, drawFrame: by then it is known what the landscape brings)
    clouds_.prepareWorld(ctx_);
    logInfo("Renderer: everything a world is drawn with made in {:.0f} ms (first asked by {})",
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(), why);
    logInfo("Anti-aliasing: {}", samples_ == VK_SAMPLE_COUNT_1_BIT ? std::string("off") : std::format("{}x MSAA", (int)samples_));
    logInfo("Shadows: {}{}{}", shadowModeName(shadowMode_),
            shadowMode_ == ShadowMode::Map && shadowMaps_.lowDetail() ? " (low)" : "",
            ctx_.rayQuerySupported() ? "" : " (GPU without ray tracing)");
}

void Renderer::createLayouts() {
    VkDevice device = ctx_.device();
    // Set 0 = light of the frame, set 1 = shadows of the mode (without shadows an empty set as a placeholder), for
    // water set 2 = SceneCopy. The first two sets look the same everywhere, so they stay validly bound.
    VkDescriptorSetLayout shadowSet = shadowMode_ == ShadowMode::Ray   ? shadow_.setLayout()
                                      : shadowMode_ == ShadowMode::Map ? shadowMaps_.setLayout()
                                                                       : emptySetLayout_;
    const VkDescriptorSetLayout sceneSets[] = {lightLayout_, shadowSet};
    sceneLayout_ = createPipelineLayout(device, sizeof(SceneConstants), sceneSets);
    const VkDescriptorSetLayout waterSets[] = {lightLayout_, shadowSet, sceneCopy_.setLayout()};
    waterLayout_ = createPipelineLayout(device, sizeof(SceneConstants), waterSets);
    const VkDescriptorSetLayout terrainSets[] = {lightLayout_, shadowSet, terrain_.setLayout()};
    terrainLayout_ = createPipelineLayout(device, sizeof(SceneConstants), terrainSets);
    const VkDescriptorSetLayout cloudSets[] = {lightLayout_, shadowSet, clouds_.setLayout()};
    cloudLayout_ = createPipelineLayout(device, sizeof(SceneConstants), cloudSets);
    const VkDescriptorSetLayout shaftSets[] = {lightLayout_, shadowSet, lightShafts_.setLayout()};
    shaftLayout_ = createPipelineLayout(device, sizeof(SceneConstants), shaftSets);
    const VkDescriptorSetLayout modelSets[] = {lightLayout_, shadowSet, models_.setLayout()};
    modelLayout_ = createPipelineLayout(device, sizeof(SceneConstants), modelSets);
    const VkDescriptorSetLayout aoSets[] = {lightLayout_, shadowSet, ao_.setLayout()};
    aoLayout_ = createPipelineLayout(device, sizeof(SceneConstants), aoSets);
}

void Renderer::destroyLayouts() {
    vkDestroyPipelineLayout(ctx_.device(), sceneLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), waterLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), terrainLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), cloudLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), shaftLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), modelLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), aoLayout_, nullptr);
    sceneLayout_ = waterLayout_ = terrainLayout_ = cloudLayout_ = shaftLayout_ = modelLayout_ = aoLayout_ = VK_NULL_HANDLE;
}

void Renderer::bindFrameSets(VkCommandBuffer cmd) const {
    VkDescriptorSet light = lightSlots_[frameIndex_].set;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sceneLayout_, 0, 1, &light, 0, nullptr);
    VkDescriptorSet shadow = shadowMode_ == ShadowMode::Ray   ? shadow_.descriptorSet(frameIndex_)
                             : shadowMode_ == ShadowMode::Map ? shadowMaps_.descriptorSet(frameIndex_)
                                                              : VK_NULL_HANDLE;
    if (shadow) vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, sceneLayout_, 1, 1, &shadow, 0, nullptr);
}

void Renderer::setReflections(Reflections level) {
    if (level == reflections_) return;
    if (!sceneReady_) { // createScene() reads the level
        reflections_ = level;
        return;
    }
    vkDeviceWaitIdle(ctx_.device()); // the water shader reads the level from a buffer the GPU is currently using
    reflections_ = level;
    probe_.setMode((int)level);
    if (level != Reflections::Off) probe_.invalidate(); // was not kept current while "off"
}

void Renderer::setCloudQuality(CloudQuality level) {
    if (level == cloudQuality_) return;
    if (!sceneReady_) {
        cloudQuality_ = level;
        return;
    }
    vkDeviceWaitIdle(ctx_.device()); // the cloud image is still being read
    cloudQuality_ = level;
    clouds_.setQuality((int)level);
    if (!swapchainDirty_) {
        clouds_.destroyTarget(ctx_.device());
        lightShafts_.destroyTarget(ctx_.device());
        createCloudTargets();
    }
}

ShadowMode Renderer::setShadowMode(ShadowMode mode) {
    if (mode == ShadowMode::Ray && !ctx_.rayQuerySupported()) mode = ShadowMode::Map;
    if (mode == shadowMode_) return shadowMode_;
    if (!sceneReady_) return shadowMode_ = mode;
    vkDeviceWaitIdle(ctx_.device());
    destroyPipelines();
    destroyLayouts();
    shadowMode_ = mode;
    if (mode == ShadowMode::Map && !shadowMaps_.image()) shadowMaps_.init(ctx_, depthFormat_);
    shadowMapsFresh_ = true;
    createLayouts();
    createPipelines();
    probe_.invalidate(); // shadows belong into the mirror image too
    logInfo("Shadows: {}", shadowModeName(shadowMode_));
    return shadowMode_;
}

VkSampleCountFlagBits Renderer::supportedSamples(int wanted) const {
    if (wanted >= 4 && maxSamples_ >= 4) return VK_SAMPLE_COUNT_4_BIT;
    if (wanted >= 2 && maxSamples_ >= 2) return VK_SAMPLE_COUNT_2_BIT;
    return VK_SAMPLE_COUNT_1_BIT;
}

int Renderer::setMsaaSamples(int samples) {
    const VkSampleCountFlagBits wanted = supportedSamples(samples);
    if (wanted == samples_) return (int)samples_;
    if (!sceneReady_) return (int)(samples_ = wanted);
    vkDeviceWaitIdle(ctx_.device());
    samples_ = wanted;
    destroyPipelines();
    createPipelines();
    if (!swapchainDirty_) {
        destroyTargets();
        createTargets();
    }
    probe_.setSamples(ctx_, samples_);
    logInfo("Anti-aliasing: {}", samples_ == VK_SAMPLE_COUNT_1_BIT ? std::string("off") : std::format("{}x MSAA", (int)samples_));
    return (int)samples_;
}

VkRect2D Renderer::sceneArea() const {
    const VkExtent2D full = swapchain_.extent();
    if (sceneRect_.extent.width == 0 || sceneRect_.extent.height == 0) return {{0, 0}, full};
    const int x = std::clamp(sceneRect_.offset.x, 0, (int)full.width - 1);
    const int y = std::clamp(sceneRect_.offset.y, 0, (int)full.height - 1);
    const uint32_t w = std::clamp(sceneRect_.extent.width, 1u, full.width - (uint32_t)x);
    const uint32_t h = std::clamp(sceneRect_.extent.height, 1u, full.height - (uint32_t)y);
    return {{x, y}, {w, h}};
}

void Renderer::setSimpleShading(bool simple) {
    if (simple == simpleShading_) return;
    vkDeviceWaitIdle(ctx_.device());
    simpleShading_ = simple;
    if (!sceneReady_) return;
    destroyPipelines();
    createPipelines();
    probe_.invalidate(); // the mirror image looks different afterwards
    logInfo("Shader detail: {}", simple ? "simple" : "full");
}

void Renderer::setPicture(const PictureQuality& quality, bool wait) {
    if (quality == flat_.quality() && !wait) return;
    flat_.setQuality(ctx_, quality, wait);
}

float Renderer::renderScaleFactor() const {
    constexpr float kMin = (float)kMinRenderScale / 100.0f;
    if (renderScale_ != kAutoRenderScale) return std::clamp((float)renderScale_ / 100.0f, kMin, 1.0f);
    // Automatic: pixel count ~ square of the share per edge
    const VkExtent2D area = sceneArea().extent;
    const float pixels = std::max(1.0f, (float)area.width * (float)area.height);
    return std::clamp(std::sqrt(kAutoScenePixels / pixels), kMin, 1.0f);
}

int Renderer::effectiveRenderScale() const { return (int)std::lround(renderScaleFactor() * 100.0f); }

VkExtent2D Renderer::sceneTargetSize() const {
    const VkExtent2D area = sceneArea().extent;
    if (pixelSize_ > 1) { // pixel look: whole pixels of the window per scene pixel (the edge rounded)
        auto pixels = [&](uint32_t n) { return std::max(1u, (n + (uint32_t)pixelSize_ / 2) / (uint32_t)pixelSize_); };
        return {pixels(area.width), pixels(area.height)};
    }
    const float f = renderScaleFactor();
    if (f >= 1.0f) return area;
    // rounded; at least one pixel (tiny editor panels)
    auto scaled = [&](uint32_t n) { return std::max(1u, (uint32_t)std::lround((float)n * f)); };
    return {scaled(area.width), scaled(area.height)};
}

void Renderer::setRenderScale(int percent) {
    if (percent != kAutoRenderScale) percent = std::clamp(percent, kMinRenderScale, 100);
    if (percent == renderScale_) return;
    renderScale_ = percent;
    if (!swapchainDirty_ && sceneReady_) {
        VK_CHECK(vkDeviceWaitIdle(ctx_.device()));
        destroyTargets();
        createTargets();
    }
    const VkExtent2D size = sceneTargetSize();
    logInfo("Render resolution: {}{} % ({} x {})", renderScale_ == kAutoRenderScale ? "automatic, " : "",
            effectiveRenderScale(), size.width, size.height);
}

void Renderer::setPixelSize(int size) {
    size = std::clamp(size, 1, kMaxPixelSize);
    if (size == pixelSize_) return;
    pixelSize_ = size;
    if (!swapchainDirty_ && sceneReady_) {
        VK_CHECK(vkDeviceWaitIdle(ctx_.device()));
        destroyTargets();
        createTargets();
    }
    const VkExtent2D target = sceneTargetSize();
    logInfo("Pixel look: {} ({} x {})", size > 1 ? std::format("{} window pixels per pixel", size) : "off", target.width,
            target.height);
}

float Renderer::sceneAspect() const {
    const VkExtent2D e = sceneArea().extent;
    return (float)e.width / (float)std::max(1u, e.height);
}

void Renderer::createTargets() {
    sceneExtent_ = sceneTargetSize();
    sceneSettle_ = 0;
    const VkExtent2D extent = sceneExtent_;
    // TRANSFER_SRC: without MSAA the depth is copied for the water reflection. The MSAA color target is not TRANSIENT
    // because it must be preserved across two passes.
    depth_.create(ctx_, depthFormat_, extent, samples_,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                  VK_IMAGE_ASPECT_DEPTH_BIT);
    // HDR image: target of the scene (or of its MSAA resolve), source of the copy (without MSAA) and of the
    // post-processing
    hdr_.create(ctx_, hdrFormat_, extent, VK_SAMPLE_COUNT_1_BIT,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                VK_IMAGE_ASPECT_COLOR_BIT);
    if (samples_ != VK_SAMPLE_COUNT_1_BIT)
        msaaColor_.create(ctx_, hdrFormat_, extent, samples_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
    sceneCopy_.createImages(ctx_, hdrFormat_, depthFormat_, extent);
    planar_.create(ctx_, hdrFormat_, depthFormat_, extent, samples_);
    sceneCopy_.setPlanar(ctx_.device(), planar_.color().view());
    createCloudTargets();
    ao_.createTargets(ctx_, extent, sceneCopy_.depth().view(), sceneCopy_.color().view());
    post_.createTargets(ctx_, extent, hdr_.view(), pixelSize_ > 1);
    outline_.createTarget(ctx_, depthFormat_, extent);
}

void Renderer::createCloudTargets() {
    clouds_.createTarget(ctx_, sceneExtent_, sceneCopy_.depth().view());
    const VkImageView cloudViews[2] = {clouds_.imageView(0), clouds_.imageView(1)};
    lightShafts_.createTarget(ctx_, sceneExtent_, sceneCopy_.depth().view(), sceneCopy_.color().view(),
                              cloudViews, clouds_.noiseView(), clouds_.noiseSampler());
}

void Renderer::destroyTargets() {
    depth_.destroy(ctx_.device());
    hdr_.destroy(ctx_.device());
    msaaColor_.destroy(ctx_.device());
    ao_.destroyTargets(ctx_.device());
    post_.destroyTargets(ctx_.device());
    outline_.destroyTarget(ctx_.device());
    sceneCopy_.destroyImages(ctx_.device());
    planar_.destroy(ctx_.device());
    clouds_.destroyTarget(ctx_.device());
    lightShafts_.destroyTarget(ctx_.device());
}

void Renderer::createPipelines() {
    VkDevice device = ctx_.device();
    const TargetFormat target{hdrFormat_, depthFormat_, samples_, shadowMode_, simpleShading_, depthPrepass_,
                              coarseShading_, mobilePath_};
    sky_.createPipelines(device, sceneLayout_, target);
    world_.createPipelines(device, sceneLayout_, waterLayout_, target);
    models_.createPipelines(device, modelLayout_, target);
    trees_.createPipelines(device, sceneLayout_, target);
    grass_.createPipelines(device, sceneLayout_, target);
    particles_.createPipelines(device, waterLayout_, target);
    terrain_.createPipelines(device, terrainLayout_, target);
    clouds_.createPipelines(device, cloudLayout_, target);
    lightShafts_.createPipelines(device, shaftLayout_, target);
    ao_.createPipelines(device, aoLayout_, target);
    // Post-processing draws into the swapchain image: without MSAA and without depth (the HUD too: init)
    post_.createPipelines(device, swapchain_.format());
    outline_.createPipelines(device, swapchain_.format());
    // Casters beyond the depth range of a cascade (towards the sun) clamped instead of clipped: ShadowMaps. Not the
    // trees: where many stand and the sun is low a long strip of them would fall into every cascade (cost) - they keep the reach
    const bool clamp = ctx_.depthClampSupported();
    trees_.createShadowPipelines(device, casterLayout_, depthFormat_);
    world_.createShadowPipelines(device, casterLayout_, depthFormat_, clamp);
    models_.createShadowPipelines(device, casterLayout_, depthFormat_, clamp);
}

void Renderer::destroyPipelines() {
    VkDevice device = ctx_.device();
    sky_.destroyPipelines(device);
    world_.destroyPipelines(device);
    models_.destroyPipelines(device);
    trees_.destroyPipelines(device);
    grass_.destroyPipelines(device);
    particles_.destroyPipelines(device);
    terrain_.destroyPipelines(device);
    clouds_.destroyPipelines(device);
    lightShafts_.destroyPipelines(device);
    ao_.destroyPipelines(device);
    post_.destroyPipelines(device);
    outline_.destroyPipelines(device);
}

void Renderer::destroy() {
    VkDevice device = ctx_.device();
    if (device) {
        vkDeviceWaitIdle(device);
        for (int i = 0; i < kMaxOverlayWindows; ++i) removeOverlayWindow(i);
        destroyFrameResources();
        hud_.destroyPipelines(device);
        hud_.destroy(device);
        flat_.destroy(device);
        motion_.destroy(device);
        if (sceneReady_) destroyScene();
        swapchain_.destroy();
    }
    ctx_.destroy();
}

void Renderer::destroyScene() {
    VkDevice device = ctx_.device();
    {
        grass_.destroy(device);
        particles_.destroy(device);
        terrain_.destroy(device);
        clouds_.destroy(device);
        lightShafts_.destroy(device);
        ao_.destroy(device);
        post_.destroy(device);
        outline_.destroy(device);
        trees_.destroy(device);
        world_.destroy(device);
        models_.destroy(device);
        sky_.destroyPipelines(device);
        shadow_.destroy(device);
        terrainShadow_.destroy(device);
        grassContact_.destroy(device);
        leafAtlas_.destroy(device);
        grassAtlas_.destroy(device);
        noiseLattice_.destroy(device);
        if (shadowMaps_.image()) shadowMaps_.destroy(device);
        destroyLayouts();
        destroyLightResources();
        vkDestroyPipelineLayout(device, casterLayout_, nullptr);
        vkDestroyDescriptorSetLayout(device, emptySetLayout_, nullptr);
        casterLayout_ = VK_NULL_HANDLE;
        emptySetLayout_ = VK_NULL_HANDLE;
        destroyTargets();
        probe_.destroy(device);
        sceneCopy_.destroy(device);
    }
    sceneReady_ = false;
}

void Renderer::uploadWorld(const TerrainData& terrain, const MeshData& terrainShadowMesh, const MeshData& water,
                           std::span<const WaterSurface> waterSurfaces) {
    createScene();
    groundVisible_ = true;
    world_.upload(ctx_, water, waterSurfaces); // waits for the GPU – after that the probe may change its data
    terrain_.upload(ctx_, terrain);
    terrainShadow_.invalidate(terrain_.maxHeight());
    // Capture point 2 m above the center of the pond (about eye height at the shore); the sphere for the parallax
    // reaches just behind the shore trees. Lakes and rivers use the same probe as a fallback (sky and approximate
    // surroundings)
    if (const WaterSurface pond = world_.pond(); pond.radius > 0)
        probe_.place(pond.center + Vec3{0, 2.0f, 0}, pond.radius + 10.0f);
    if (ctx_.rayQuerySupported()) shadow_.setTerrain(ctx_, terrainShadowMesh);
}

void Renderer::updateTerrain(const TerrainData& terrain, const TerrainRows& rows) {
    createScene();
    terrain_.update(ctx_, terrain, rows);
    terrainShadow_.invalidate(terrain_.maxHeight());
}

void Renderer::uploadTerrainShadowMesh(const MeshData& terrainShadowMesh) {
    createScene();
    if (ctx_.rayQuerySupported()) shadow_.setTerrain(ctx_, terrainShadowMesh);
}

void Renderer::uploadTrees(const TreeData& trees) {
    createScene();
    trees_.upload(ctx_, trees);
    if (ctx_.rayQuerySupported()) shadow_.setTrees(ctx_, trees);
}

void Renderer::updateTreePlacements(const TreeData& trees) {
    createScene();
    trees_.setPlacements(ctx_, trees.trees);
    if (ctx_.rayQuerySupported()) shadow_.setTreePlacements(trees.trees);
}

void Renderer::uploadGrass(const GrassData& grass) {
    if (!sceneReady_ && grass.instances.empty()) return; // nothing to show: no scene is made for it
    createScene();
    grass_.setData(grass);
    grassContact_.invalidate();
}
void Renderer::uploadProps(const MeshData& props) {
    if (!sceneReady_ && props.indices.empty()) return;
    createScene();
    world_.uploadProps(ctx_, props); }
void Renderer::uploadWaterfalls(const MeshData& waterfalls) {
    if (!sceneReady_ && waterfalls.indices.empty()) return;
    createScene();
    world_.uploadWaterfalls(ctx_, waterfalls); }
void Renderer::uploadBuildings(const MeshData& buildings) {
    if (!sceneReady_ && buildings.indices.empty()) return;
    createScene();
    world_.uploadBuildings(ctx_, buildings); }

void Renderer::uploadModels(std::span<const ModelData> models, size_t first) {
    // Only empty places (a game that shows no world yet): no scene is made for them, createScene() puts them there
    if (!sceneReady_ && std::ranges::all_of(models, [](const ModelData& m) { return m.empty(); })) {
        emptyModelSlots_ = first + models.size();
        return;
    }
    createScene();
    const auto upload = modelMotion_.prepare(models, first);
    models_.upload(ctx_, upload.draws, upload.first);
    if (ctx_.rayQuerySupported()) shadow_.setModels(ctx_, upload.draws, upload.first);
}

void Renderer::uploadMaterials(std::span<const SurfaceTextures> materials) {
    if (!sceneReady_ && materials.empty()) return;
    createScene();
    models_.uploadMaterials(ctx_, materials);
}

void Renderer::uploadSurfaces(const SurfaceMesh& surfaces) {
    if (!sceneReady_ && surfaces.empty()) return;
    createScene();
    models_.uploadSurfaces(ctx_, surfaces);
    if (ctx_.rayQuerySupported()) shadow_.setSurfaces(ctx_, surfaces);
}

void Renderer::setVsync(bool vsync) {
    swapchain_.setVsync(vsync);
    swapchainDirty_ = true;
}

bool Renderer::recreateSwapchain() {
    if (!swapchain_.recreate()) return false; // window has no area
    if (!sceneReady_) return true;
    destroyTargets();
    createTargets();
    return true;
}

void Renderer::createFrameResources() {
    VkDevice device = ctx_.device();

    const VkCommandPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = ctx_.queueFamily(),
    };
    VK_CHECK(vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool_));

    for (FrameResources& f : frames_) {
        const VkCommandBufferAllocateInfo allocInfo{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = commandPool_,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1,
        };
        VK_CHECK(vkAllocateCommandBuffers(device, &allocInfo, &f.cmd));

        const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VK_CHECK(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &f.imageAcquired));

        const VkFenceCreateInfo fenceInfo{
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
            .flags = VK_FENCE_CREATE_SIGNALED_BIT,
        };
        VK_CHECK(vkCreateFence(device, &fenceInfo, nullptr, &f.inFlight));
    }

    // GPU time per frame (performance display) and per section (gpuMark): up to kMaxGpuMarks timestamps per slot, only
    // if the queue supports them
    uint32_t familyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(ctx_.physicalDevice(), &familyCount, nullptr);
    std::vector<VkQueueFamilyProperties> families(familyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(ctx_.physicalDevice(), &familyCount, families.data());
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(ctx_.physicalDevice(), &props);
    if (families[ctx_.queueFamily()].timestampValidBits > 0 && props.limits.timestampPeriod > 0) {
        timestampPeriodNs_ = props.limits.timestampPeriod;
        const VkQueryPoolCreateInfo queryInfo{
            .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
            .queryType = VK_QUERY_TYPE_TIMESTAMP,
            .queryCount = kMaxGpuMarks * kFramesInFlight,
        };
        VK_CHECK(vkCreateQueryPool(device, &queryInfo, nullptr, &timestamps_));
    }
}

void Renderer::destroyFrameResources() {
    VkDevice device = ctx_.device();
    for (FrameResources& f : frames_) {
        vkDestroyFence(device, f.inFlight, nullptr);
        vkDestroySemaphore(device, f.imageAcquired, nullptr);
        f = FrameResources{};
    }
    vkDestroyCommandPool(device, commandPool_, nullptr); // also frees the command buffers
    commandPool_ = VK_NULL_HANDLE;
    if (timestamps_) vkDestroyQueryPool(device, timestamps_, nullptr);
    timestamps_ = VK_NULL_HANDLE;
    gpuMarkCount_.fill(0);
}

void Renderer::gpuMark(VkCommandBuffer cmd, const char* name) {
    uint32_t& count = gpuMarkCount_[frameIndex_];
    if (!timestamps_ || count >= kMaxGpuMarks) return;
    // After everything so far: the distance to the previous timestamp is the time of this section
    vkCmdWriteTimestamp2(cmd, count == 0 ? VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
                         timestamps_, (uint32_t)frameIndex_ * kMaxGpuMarks + count);
    gpuMarkNames_[frameIndex_][count++] = name;
}

void Renderer::readGpuMarks() {
    const uint32_t count = gpuMarkCount_[frameIndex_];
    if (!timestamps_ || count < 2) return;
    std::array<uint64_t, kMaxGpuMarks> ticks{};
    if (vkGetQueryPoolResults(ctx_.device(), timestamps_, (uint32_t)frameIndex_ * kMaxGpuMarks, count,
                              sizeof ticks, ticks.data(), sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) != VK_SUCCESS)
        return;
    auto ms = [&](uint64_t from, uint64_t to) { return (double)(to - from) * timestampPeriodNs_ * 1e-6; };
    gpuMs_ = (float)ms(ticks[0], ticks[count - 1]);
    for (uint32_t i = 1; i < count; ++i) {
        const char* name = gpuMarkNames_[frameIndex_][i];
        auto it = std::ranges::find_if(gpuSections_, [&](const GpuSection& s) { return std::string_view(s.name) == name; });
        if (it == gpuSections_.end()) it = gpuSections_.insert(gpuSections_.end(), {name, 0.0, 0});
        it->totalMs += ms(ticks[i - 1], ticks[i]);
        ++it->frames;
    }
    ++gpuSectionFrames_;
}

std::string Renderer::gpuSectionReport() const {
    std::string text;
    for (const GpuSection& s : gpuSections_) {
        // Mean over all measured frames (also those in which the section was missing – so the sum gives the GPU time)
        const double avg = s.totalMs / std::max(gpuSectionFrames_, 1);
        text += std::format("{}{} {:.1f}", text.empty() ? "" : " · ", s.name, avg);
    }
    return text;
}

std::string Renderer::treeReport() const {
    return std::format("{} near, {} far, {} triangles; terrain {} nodes ({} triangles), grass {} tufts, props {} triangles",
                       trees_.lastDrawn(0), trees_.lastDrawn(1), trees_.lastTriangles(), terrain_.lastNodeCount(),
                       terrain_.lastNodeCount() * TerrainRenderer::kPatch * TerrainRenderer::kPatch * 2, grass_.lastTufts(),
                       world_.propTriangles());
}

void Renderer::setDrawSkip(std::string_view names) {
    static constexpr std::pair<std::string_view, DrawSkip> kNames[] = {
        {"sky", kSkipSky},       {"trees", kSkipTrees},     {"far", kSkipFarTrees},
        {"props", kSkipProps},   {"figures", kSkipFigures}, {"grass", kSkipGrass},
        {"terrain", kSkipTerrain}, {"water", kSkipWater},   {"particles", kSkipParticles}, {"hud", kSkipHud},
    };
    drawSkip_ = 0;
    for (size_t pos = 0; pos < names.size();) {
        size_t end = names.find(',', pos);
        if (end == std::string_view::npos) end = names.size();
        const std::string_view name = names.substr(pos, end - pos);
        const auto it = std::ranges::find(kNames, name, &std::pair<std::string_view, DrawSkip>::first);
        if (it != std::end(kNames)) drawSkip_ |= it->second;
        else logInfo("--skip: unknown object kind \"{}\"", name);
        pos = end + 1;
    }
}

void Renderer::resetGpuSections() {
    gpuSections_.clear();
    gpuSectionFrames_ = 0;
}

int Renderer::addOverlayWindow(const Window& window) {
    int index = -1;
    for (int i = 0; i < kMaxOverlayWindows && index < 0; ++i)
        if (!overlayWindows_[(size_t)i]) index = i;
    if (index < 0) return -1;
    VkDevice device = ctx_.device();
    auto added = std::make_unique<OverlayWindow>();
    added->window = &window;
    added->surface = window.createVulkanSurface(ctx_.instance());
    VkBool32 presentable = VK_FALSE;
    vkGetPhysicalDeviceSurfaceSupportKHR(ctx_.physicalDevice(), ctx_.queueFamily(), added->surface, &presentable);
    // (the pipeline of the interface is built for the color format of the main window)
    const bool created = presentable && added->swapchain.init(ctx_, window, true, added->surface, true);
    if (!presentable || (created && added->swapchain.format() != swapchain_.format())) {
        logInfo("A further window cannot be shown: {}", presentable ? "its color format differs from the main window's"
                                                                    : "the GPU cannot present to it");
        added->swapchain.destroy();
        vkDestroySurfaceKHR(ctx_.instance(), added->surface, nullptr);
        return -1;
    }
    added->dirty = !created; // (no area yet: created with the first picture)
    const VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    for (VkSemaphore& semaphore : added->acquired) VK_CHECK(vkCreateSemaphore(device, &semaphoreInfo, nullptr, &semaphore));
    overlayWindows_[(size_t)index] = std::move(added);
    return index;
}

void Renderer::removeOverlayWindow(int index) {
    if (index < 0 || index >= kMaxOverlayWindows || !overlayWindows_[(size_t)index]) return;
    VkDevice device = ctx_.device();
    vkDeviceWaitIdle(device);
    OverlayWindow& gone = *overlayWindows_[(size_t)index];
    for (VkSemaphore semaphore : gone.acquired) vkDestroySemaphore(device, semaphore, nullptr);
    gone.swapchain.destroy();
    vkDestroySurfaceKHR(ctx_.instance(), gone.surface, nullptr);
    overlayWindows_[(size_t)index].reset();
    if (screenshotWindow_ == index) screenshotWindow_ = -1;
}

void Renderer::setMotionVectors(bool on, bool show) {
    motionShown_ = on && show;
    if (on == motionOn_) return;
    motionOn_ = on;
    flat_.groundInDepth().setMotion(on);
    upscaler_ = {};
    if (on) return;
    VK_CHECK(vkDeviceWaitIdle(ctx_.device())); // (frames in flight may still write them)
    motion_.destroy(ctx_.device());
}

void Renderer::prepareOverlay(VkCommandBuffer cmd, VkExtent2D extent, const Overlay& overlay, int target) {
    hud_.upload(ctx_, frameIndex_, overlay, extent, target);
    const bool maps = flat_.prepare(ctx_, cmd, frameIndex_, overlay, target, extent, hud_.spritesView(), hud_.sampler());
    if (maps && target == 0) gpuMark(cmd, "Light 2D"); // (the light images; the main window's are timed)
}

void Renderer::recordOverlay(VkCommandBuffer cmd, VkExtent2D extent, const Overlay& overlay, int target,
                             const VkRenderingInfo* captureInto, VkImage captured) {
    // In the order of the overlay: its quads up to a map, the map, and so on
    size_t from = 0, index = 0, clip = 0;
    const std::span<const Overlay::Clip> clips = overlay.clips();
    const VkRect2D whole{.extent = extent};
    VkRect2D now = whole; // the scissor
    const FlatRenderer::Behind ground = flat_.behind(target, extent); // (what lies behind it is not worked out where it hides it)
    // Its quads up to here, in pieces where the clip changes (a list that scrolls: whole pixels)
    auto quadsTo = [&](size_t to) {
        while (from < to) {
            while (clip < clips.size() && clips[clip].at <= from) {
                const Overlay::Clip& c = clips[clip++];
                now = whole;
                if (!c.on) continue;
                const float x0 = std::clamp(std::round(c.x), 0.0f, (float)extent.width);
                const float y0 = std::clamp(std::round(c.y), 0.0f, (float)extent.height);
                const float x1 = std::clamp(std::round(c.x + c.w), x0, (float)extent.width);
                const float y1 = std::clamp(std::round(c.y + c.h), y0, (float)extent.height);
                now = {{(int32_t)x0, (int32_t)y0}, {(uint32_t)(x1 - x0), (uint32_t)(y1 - y0)}};
            }
            const size_t end = clip < clips.size() ? std::min(clips[clip].at, to) : to;
            if (!clips.empty()) vkCmdSetScissor(cmd, 0, 1, &now);
            hud_.draw(cmd, extent, target, from, end - from,
                      ground.at >= 0 && index <= (size_t)ground.at ? HudRenderer::Behind{ground.picture, ground.smaller} : HudRenderer::Behind{});
            from = end;
        }
    };
    const Overlay::PictureEnd picture = overlay.pictureEnd();
    auto grab = [&] { // here the interface begins: the image so far is the picture
        quadsTo(std::clamp(picture.quads, from, overlay.quads().size()));
        vkCmdEndRendering(cmd);
        screenshotExtent_ = extent;
        recordScreenshotCopy(cmd, captured, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        VkRenderingAttachmentInfo keep = *captureInto->pColorAttachments;
        keep.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        VkRenderingInfo again = *captureInto;
        again.pColorAttachments = &keep;
        vkCmdBeginRendering(cmd, &again);
        captureInto = nullptr;
    };
    for (const FlatLayer& layer : overlay.flats()) {
        if (captureInto && index >= picture.flats) grab();
        const size_t to = std::clamp(layer.at, from, overlay.quads().size());
        quadsTo(to);
        flat_.draw(cmd, extent, target, index++); // (leaves the scissor at the whole picture)
        if (target == 0) gpuMark(cmd, (int)index <= ground.at ? "Sky 2D" : "Map 2D"); // (what lies behind a ground in depth)
    }
    if (captureInto) grab();
    quadsTo(overlay.quads().size());
    if (!clips.empty()) vkCmdSetScissor(cmd, 0, 1, &whole);
}

// The picture of every further window that gets one in this frame: cleared, its interface, ready to present
void Renderer::recordOverlayWindows(VkCommandBuffer cmd) {
    for (const OverlayShown& shown : overlaysShown_) {
        const VkExtent2D extent = shown.window->swapchain.extent();
        VkImage image = shown.window->swapchain.image(shown.image);
        imageBarrier(cmd, image, {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = 0,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
        const VkRenderingAttachmentInfo color{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = shown.window->swapchain.view(shown.image),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.color = {{0.0035f, 0.0028f, 0.0021f, 1.0f}}}, // dark like the main window around the scene
        };
        const VkRenderingInfo info{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.extent = extent},
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &color,
        };
        prepareOverlay(cmd, extent, *shown.overlay, shown.index + 1);
        vkCmdBeginRendering(cmd, &info);
        const VkViewport viewport{0, 0, (float)extent.width, (float)extent.height, 0, 1};
        const VkRect2D scissor{{0, 0}, extent};
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        recordOverlay(cmd, extent, *shown.overlay, shown.index + 1);
        vkCmdEndRendering(cmd);
        if (!screenshotPath_.empty() && screenshotWindow_ == shown.index && !screenshotBuffer_.buffer) {
            screenshotExtent_ = extent;
            recordScreenshotCopy(cmd, image); // ends in PRESENT_SRC
        } else {
            imageBarrier(cmd, image, {
                .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .to = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                .dstStage = VK_PIPELINE_STAGE_2_NONE,
                .dstAccess = 0,
            });
        }
    }
}

void Renderer::setGround(const GroundLook& look) {
    ground_ = look.palette;
    terrain_.setPictures(look.pictures);
    probe_.invalidate();
}

void Renderer::precomputeWorld(uint32_t groundPlaces) {
    CloudRenderer::precompute();
    TerrainTextures::precompute(groundPlaces);
}

void Renderer::drawFrame(const FrameData& frame) {
    if (swapchainDirty_) {
        if (!recreateSwapchain()) return;
        swapchainDirty_ = false;
    }
    // Everything a world is drawn with is made before the first picture of one - a game of screens never has it
    if (!frame.screenOnly) {
        createScene();
        terrain_.prepareWorld(ctx_); // (the first time, and when the landscape brought other pictures: setGround)
    }
    // Further windows that were resized (or had no area yet): their swapchain anew, before anything is acquired
    for (const FrameData::WindowOverlay& shown : frame.windowOverlays)
        if (shown.window >= 0 && shown.window < kMaxOverlayWindows && overlayWindows_[(size_t)shown.window])
            if (OverlayWindow& extra = *overlayWindows_[(size_t)shown.window]; extra.dirty && !extra.window->isMinimized())
                extra.dirty = !extra.swapchain.recreate();
    // The scene rectangle has a new size: create the targets anew as soon as it stays the same for a while (a game of
    // screens does not draw into them, and would only stand still for it: the first picture of a world does it)
    if (const VkExtent2D wanted = sceneTargetSize();
        sceneReady_ && !frame.screenOnly && (wanted.width != sceneExtent_.width || wanted.height != sceneExtent_.height)) {
        if (++sceneSettle_ >= kSceneSettleFrames) {
            VK_CHECK(vkDeviceWaitIdle(ctx_.device()));
            destroyTargets();
            createTargets();
        }
    } else {
        sceneSettle_ = 0;
    }

    VkDevice device = ctx_.device();
    FrameResources& f = frames_[frameIndex_];
    using WaitClock = std::chrono::steady_clock;
    WaitClock::duration waited{};
    const WaitClock::time_point fenceStart = WaitClock::now();
    VK_CHECK(vkWaitForFences(device, 1, &f.inFlight, VK_TRUE, UINT64_MAX));
    flat_.adoptQuality(ctx_);
    waited += WaitClock::now() - fenceStart;
    // The frame of this slot is finished: read its timestamps (without waiting), and the picture that was to come later
    readGpuMarks();
    if (captureSlot_ == frameIndex_) saveScreenshot(), captureSlot_ = -1;

    uint32_t imageIndex = 0;
    const WaitClock::time_point acquireStart = WaitClock::now();
    VkResult r = vkAcquireNextImageKHR(device, swapchain_.handle(), UINT64_MAX, f.imageAcquired, VK_NULL_HANDLE,
                                       &imageIndex);
    waited += WaitClock::now() - acquireStart;
    if (r == VK_ERROR_OUT_OF_DATE_KHR) {
        swapchainDirty_ = true;
        return;
    }
    if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) VK_CHECK(r);
    VK_CHECK(vkResetFences(device, 1, &f.inFlight)); // only after a successful acquire

    // Further windows: an image for each that has one free right now (never waiting: one that is hidden, covered or
    // being resized simply gets no picture in this frame)
    overlaysShown_.clear();
    for (const FrameData::WindowOverlay& shown : frame.windowOverlays) {
        if (shown.window < 0 || shown.window >= kMaxOverlayWindows || !overlayWindows_[(size_t)shown.window] || !shown.overlay) continue;
        OverlayWindow& extra = *overlayWindows_[(size_t)shown.window];
        if (extra.dirty || !extra.swapchain.handle() || extra.window->isMinimized()) continue;
        uint32_t extraImage = 0;
        const VkResult got = vkAcquireNextImageKHR(device, extra.swapchain.handle(), 0, extra.acquired[frameIndex_], VK_NULL_HANDLE,
                                                   &extraImage);
        if (got == VK_SUCCESS || got == VK_SUBOPTIMAL_KHR) overlaysShown_.push_back({&extra, shown.overlay, extraImage, shown.window});
        else if (got != VK_TIMEOUT && got != VK_NOT_READY) extra.dirty = true; // out of date: anew next frame
    }

    VK_CHECK(vkResetCommandBuffer(f.cmd, 0));
    SlowPart part("drawing: the commands of the picture");
    recordCommands(f.cmd, imageIndex, frame);
    part.next("drawing: handing it to the GPU");

    // One submit and one present for the main window and the further ones
    std::vector<VkSemaphoreSubmitInfo> waits, signals;
    std::vector<VkSemaphore> renderDone{swapchain_.renderDone(imageIndex)};
    std::vector<VkSwapchainKHR> swapchains{swapchain_.handle()};
    std::vector<uint32_t> imageIndices{imageIndex};
    waits.push_back({.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = f.imageAcquired,
                     .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT});
    for (const OverlayShown& shown : overlaysShown_) {
        waits.push_back({.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = shown.window->acquired[frameIndex_],
                         .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT});
        renderDone.push_back(shown.window->swapchain.renderDone(shown.image));
        swapchains.push_back(shown.window->swapchain.handle());
        imageIndices.push_back(shown.image);
    }
    for (VkSemaphore done : renderDone)
        signals.push_back({.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = done,
                           .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT});
    const VkCommandBufferSubmitInfo cmdInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = f.cmd,
    };
    const VkSubmitInfo2 submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = (uint32_t)waits.size(),
        .pWaitSemaphoreInfos = waits.data(),
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdInfo,
        .signalSemaphoreInfoCount = (uint32_t)signals.size(),
        .pSignalSemaphoreInfos = signals.data(),
    };
    VK_CHECK(vkQueueSubmit2(ctx_.queue(), 1, &submit, f.inFlight));

    std::vector<VkResult> results(swapchains.size(), VK_SUCCESS);
    const VkPresentInfoKHR present{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = (uint32_t)renderDone.size(),
        .pWaitSemaphores = renderDone.data(),
        .swapchainCount = (uint32_t)swapchains.size(),
        .pSwapchains = swapchains.data(),
        .pImageIndices = imageIndices.data(),
        .pResults = results.data(),
    };
    part.next({});
    const WaitClock::time_point presentStart = WaitClock::now();
    vkQueuePresentKHR(ctx_.queue(), &present); // can block with VSync (the main window; the others never wait)
    waited += WaitClock::now() - presentStart;
    waitSeconds_ = std::chrono::duration<float>(waited).count();
    r = results[0];
    // SUBOPTIMAL otherwise means: recreate. If the system rotates the image anyway (Swapchain::rotatedByCompositor), it
    // comes with every image – recreating would change nothing
    const bool suboptimal = r == VK_SUBOPTIMAL_KHR && !swapchain_.rotatedByCompositor();
    if (r == VK_ERROR_OUT_OF_DATE_KHR || suboptimal) swapchainDirty_ = true;
    else if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) VK_CHECK(r);
    for (size_t i = 0; i < overlaysShown_.size(); ++i) // (a further window that cannot be presented to: anew, or not shown)
        if (results[i + 1] != VK_SUCCESS) overlaysShown_[i].window->dirty = true;

    if (screenshotBuffer_.buffer && captureSlot_ < 0) {
        if (captureRequested_ && captureLater_ && screenshotPath_.empty()) captureSlot_ = frameIndex_;
        else saveScreenshot();
    }

    frameIndex_ = (frameIndex_ + 1) % kFramesInFlight;
}
