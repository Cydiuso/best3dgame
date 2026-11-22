#include "renderer/Renderer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <fstream>
#include <vector>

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
    return mode == ShadowMode::Ray ? "Raytracing" : mode == ShadowMode::Map ? "Shadow Maps" : "aus";
}

// Farbabstimmung je Stimmung: textures/grading*.png|jpg|bmp neben dem Programm, sonst die eingebaute (ColorGrading.h)
GradingLut loadGrading(GradingMood mood) {
    const std::filesystem::path dir = executableDir() / "textures";
    for (const char* extension : {".png", ".jpg", ".bmp"}) {
        const std::filesystem::path path = dir / (std::string(gradingFileStem(mood)) + extension);
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) continue;
        GradingLut lut = loadGradingLut(path);
        if (lut.valid()) {
            logInfo("Farbabstimmung aus {} ({}er-Tabelle)", path.string(), lut.size);
            return lut;
        }
        logInfo("Farbabstimmung {} hat nicht das Streifenformat (Breite = Hoehe^2), nehme die eingebaute",
                path.string());
    }
    return buildGradingLut(mood);
}

std::array<GradingLut, kGradingMoods> loadGradings() {
    return {loadGrading(GradingMood::Day), loadGrading(GradingMood::Golden), loadGrading(GradingMood::Night)};
}

} // namespace

void Renderer::init(const Window& window, const RendererSettings& settings) {
    ctx_.init(window);
    VkDevice device = ctx_.device();
    terrain_.init(ctx_);     // vor createLayouts (Set-Layout fürs Gelände)
    clouds_.init(ctx_);      // ebenso (Set-Layout der Wolken)
    lightShafts_.init(ctx_); // ebenso (Set-Layout der Lichtstrahlen)
    models_.init(ctx_);      // ebenso (Set-Layout der Modell-Texturen)
    ao_.init(ctx_);          // ebenso (Set-Layout der Umgebungsverdeckung)
    post_.init(ctx_, loadGradings()); // vor createTargets
    sceneCopy_.init(device); // vor createTargets (dort werden die Bilder ins Descriptor-Set geschrieben)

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
    // Bildformat der Szene: auf Handy-GPUs 32 statt 64 Bit je Pixel, wenn die GPU darin zeichnen und mischen kann –
    // jeder Durchgang lädt und speichert dort das ganze Bild (Kacheln), halbe Größe = halbe Speicherlast
    hdrFormat_ = kHdrFormat;
    if (settings.compactHdr < 0 ? mobilePath_ : settings.compactHdr != 0) {
        VkFormatProperties format;
        vkGetPhysicalDeviceFormatProperties(ctx_.physicalDevice(), kCompactHdrFormat, &format);
        const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                                            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if ((format.optimalTilingFeatures & needed) == needed) hdrFormat_ = kCompactHdrFormat;
        logInfo("Bildformat der Szene: {}", hdrFormat_ == kCompactHdrFormat ? "32 Bit (R11G11B10)"
                                                                            : "64 Bit (die GPU kann nicht in 32 Bit HDR zeichnen)");
    }
    coarseShading_ = ctx_.shadingRateSupported() &&
                     (settings.coarseShading < 0 ? mobilePath_ : settings.coarseShading != 0);
    if (coarseShading_) logInfo("Schattierung: je 2x2 Pixel (Gelaende, Laub, Kleinkram)");
    renderScale_ = settings.renderScale == kAutoRenderScale ? kAutoRenderScale
                                                            : std::clamp(settings.renderScale, kMinRenderScale, 100);
    clouds_.setQuality((int)cloudQuality_);
    swapchainDirty_ = !swapchain_.init(ctx_, window, settings.vsync);
    if (!swapchainDirty_) createTargets();

    probe_.init(ctx_, hdrFormat_, depthFormat_, samples_);
    reflections_ = settings.reflections;
    probe_.setMode((int)reflections_);
    sceneCopy_.setProbe(device, probe_.cubeView(), probe_.depthCubeView(), probe_.dataBuffer());
    if (ctx_.rayQuerySupported()) shadow_.init(ctx_);
    shadowMode_ = settings.shadows == ShadowMode::Ray && !ctx_.rayQuerySupported() ? ShadowMode::Map : settings.shadows;
    shadowMaps_.setLowDetail(settings.lowShadowDetail);
    if (shadowMode_ == ShadowMode::Map) shadowMaps_.init(ctx_, depthFormat_);
    const VkDescriptorSetLayoutCreateInfo emptyInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VK_CHECK(vkCreateDescriptorSetLayout(device, &emptyInfo, nullptr, &emptySetLayout_));
    terrainShadow_.init(ctx_, terrain_.setLayout(), emptySetLayout_); // vor createLightResources (Set 0, Binding 2)
    grassContact_.init(ctx_);                                         // ebenso (Set 0, Binding 3)
    noiseLattice_.create(ctx_);                                       // ebenso (Set 0, Binding 5)
    leafAtlas_.create(ctx_, PatternAtlas::Kind::Leaves);              // ebenso (Set 0, Binding 4)
    grassAtlas_.create(ctx_, PatternAtlas::Kind::Grass);              // ebenso (Set 0, Binding 6)
    createLightResources();
    // Schattenwerfer: nur die Konstanten und Set 0 – daraus liest das Laub sein Blattmuster (treeshadow.frag)
    casterLayout_ = createPipelineLayout(device, sizeof(SceneConstants), lightLayout_);
    createLayouts();
    hud_.init(ctx_);
    createPipelines();
    createFrameResources();
    logInfo("Kantenglaettung: {}", samples_ == VK_SAMPLE_COUNT_1_BIT ? std::string("aus") : std::format("{}x MSAA", (int)samples_));
    logInfo("Schatten: {}{}{}", shadowModeName(shadowMode_),
            shadowMode_ == ShadowMode::Map && shadowMaps_.lowDetail() ? " (niedrig)" : "",
            ctx_.rayQuerySupported() ? "" : " (GPU ohne Raytracing)");
}

void Renderer::createLayouts() {
    VkDevice device = ctx_.device();
    // Set 0 = Licht des Frames, Set 1 = Schatten des Modus (ohne Schatten ein leeres Set als Platzhalter), beim
    // Wasser Set 2 = SceneCopy. Die ersten beiden Sets sehen überall gleich aus, so bleiben sie gebunden gültig.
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
    vkDeviceWaitIdle(ctx_.device()); // der Wasser-Shader liest die Stufe aus einem Puffer, den die GPU gerade nutzt
    reflections_ = level;
    probe_.setMode((int)level);
    if (level != Reflections::Off) probe_.invalidate(); // war bei "aus" nicht aktuell gehalten
}

void Renderer::setCloudQuality(CloudQuality level) {
    if (level == cloudQuality_) return;
    vkDeviceWaitIdle(ctx_.device()); // das Wolkenbild wird gerade noch gelesen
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
    vkDeviceWaitIdle(ctx_.device());
    destroyPipelines();
    destroyLayouts();
    shadowMode_ = mode;
    if (mode == ShadowMode::Map && !shadowMaps_.image()) shadowMaps_.init(ctx_, depthFormat_);
    shadowMapsFresh_ = true;
    createLayouts();
    createPipelines();
    probe_.invalidate(); // Schatten gehören auch ins Spiegelbild
    logInfo("Schatten: {}", shadowModeName(shadowMode_));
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
    vkDeviceWaitIdle(ctx_.device());
    samples_ = wanted;
    destroyPipelines();
    createPipelines();
    if (!swapchainDirty_) {
        destroyTargets();
        createTargets();
    }
    probe_.setSamples(ctx_, samples_);
    logInfo("Kantenglaettung: {}", samples_ == VK_SAMPLE_COUNT_1_BIT ? std::string("aus") : std::format("{}x MSAA", (int)samples_));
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
    destroyPipelines();
    createPipelines();
    probe_.invalidate(); // das Spiegelbild sieht danach anders aus
    logInfo("Shaderdetail: {}", simple ? "einfach" : "voll");
}

float Renderer::renderScaleFactor() const {
    constexpr float kMin = (float)kMinRenderScale / 100.0f;
    if (renderScale_ != kAutoRenderScale) return std::clamp((float)renderScale_ / 100.0f, kMin, 1.0f);
    // Automatisch: Pixelzahl ~ Quadrat des Anteils je Kante
    const VkExtent2D area = sceneArea().extent;
    const float pixels = std::max(1.0f, (float)area.width * (float)area.height);
    return std::clamp(std::sqrt(kAutoScenePixels / pixels), kMin, 1.0f);
}

int Renderer::effectiveRenderScale() const { return (int)std::lround(renderScaleFactor() * 100.0f); }

VkExtent2D Renderer::sceneTargetSize() const {
    const VkExtent2D area = sceneArea().extent;
    const float f = renderScaleFactor();
    if (f >= 1.0f) return area;
    // gerundet; mindestens ein Pixel (winzige Editor-Leisten)
    auto scaled = [&](uint32_t n) { return std::max(1u, (uint32_t)std::lround((float)n * f)); };
    return {scaled(area.width), scaled(area.height)};
}

void Renderer::setRenderScale(int percent) {
    if (percent != kAutoRenderScale) percent = std::clamp(percent, kMinRenderScale, 100);
    if (percent == renderScale_) return;
    renderScale_ = percent;
    if (!swapchainDirty_) {
        VK_CHECK(vkDeviceWaitIdle(ctx_.device()));
        destroyTargets();
        createTargets();
    }
    const VkExtent2D size = sceneTargetSize();
    logInfo("Renderaufloesung: {}{} % ({} x {})", renderScale_ == kAutoRenderScale ? "automatisch, " : "",
            effectiveRenderScale(), size.width, size.height);
}

float Renderer::sceneAspect() const {
    const VkExtent2D e = sceneArea().extent;
    return (float)e.width / (float)std::max(1u, e.height);
}

void Renderer::createTargets() {
    sceneExtent_ = sceneTargetSize();
    sceneSettle_ = 0;
    const VkExtent2D extent = sceneExtent_;
    // TRANSFER_SRC: ohne MSAA wird die Tiefe für die Wasserspiegelung kopiert. Das MSAA-Farbziel ist nicht
    // TRANSIENT, weil es über zwei Durchgänge hinweg erhalten bleiben muss.
    depth_.create(ctx_, depthFormat_, extent, samples_,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                  VK_IMAGE_ASPECT_DEPTH_BIT);
    // HDR-Bild: Ziel der Szene (bzw. ihrer MSAA-Auflösung), Quelle der Kopie (ohne MSAA) und der Nachbearbeitung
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
    post_.createTargets(ctx_, extent, hdr_.view());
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
    // Nachbearbeitung und HUD zeichnen ins Swapchain-Bild: ohne MSAA und ohne Tiefe
    post_.createPipelines(device, swapchain_.format());
    hud_.createPipelines(device, {.color = swapchain_.format()});
    trees_.createShadowPipelines(device, casterLayout_, depthFormat_);
    world_.createShadowPipelines(device, casterLayout_, depthFormat_);
    models_.createShadowPipelines(device, casterLayout_, depthFormat_);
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
    hud_.destroyPipelines(device);
}

void Renderer::destroy() {
    VkDevice device = ctx_.device();
    if (device) {
        vkDeviceWaitIdle(device);
        destroyFrameResources();
        hud_.destroy(device);
        grass_.destroy(device);
        particles_.destroy(device);
        terrain_.destroy(device);
        clouds_.destroy(device);
        lightShafts_.destroy(device);
        ao_.destroy(device);
        post_.destroy(device);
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
        swapchain_.destroy();
    }
    ctx_.destroy();
}

void Renderer::uploadWorld(const TerrainData& terrain, const MeshData& terrainShadowMesh, const MeshData& water,
                           std::span<const WaterSurface> waterSurfaces) {
    world_.upload(ctx_, water, waterSurfaces); // wartet auf die GPU – danach darf die Probe ihre Daten ändern
    terrain_.upload(ctx_, terrain);
    terrainShadow_.invalidate(terrain_.maxHeight());
    // Aufnahmepunkt 2 m über der Mitte des Teichs (etwa Augenhöhe am Ufer); die Kugel für die Parallaxe reicht bis
    // knapp hinter die Uferbäume. Seen und Flüsse nutzen dieselbe Probe als Rückfall (Himmel und ungefähre Umgebung)
    if (const WaterSurface pond = world_.pond(); pond.radius > 0)
        probe_.place(pond.center + Vec3{0, 2.0f, 0}, pond.radius + 10.0f);
    if (ctx_.rayQuerySupported()) shadow_.setTerrain(ctx_, terrainShadowMesh);
}

void Renderer::uploadTrees(const TreeData& trees) {
    trees_.upload(ctx_, trees);
    if (ctx_.rayQuerySupported()) shadow_.setTrees(ctx_, trees);
}

void Renderer::updateTreePlacements(const TreeData& trees) {
    trees_.setPlacements(ctx_, trees.trees);
    if (ctx_.rayQuerySupported()) shadow_.setTreePlacements(trees.trees);
}

void Renderer::uploadGrass(const GrassData& grass) {
    grass_.setData(grass);
    grassContact_.invalidate();
}
void Renderer::uploadProps(const MeshData& props) { world_.uploadProps(ctx_, props); }
void Renderer::uploadWaterfalls(const MeshData& waterfalls) { world_.uploadWaterfalls(ctx_, waterfalls); }
void Renderer::uploadBuildings(const MeshData& buildings) { world_.uploadBuildings(ctx_, buildings); }

void Renderer::uploadModels(std::span<const ModelData> models, size_t first) {
    models_.upload(ctx_, models, first);
    if (ctx_.rayQuerySupported()) shadow_.setModels(ctx_, models, first);
}

void Renderer::setVsync(bool vsync) {
    swapchain_.setVsync(vsync);
    swapchainDirty_ = true;
}

bool Renderer::recreateSwapchain() {
    if (!swapchain_.recreate()) return false; // Fenster hat keine Fläche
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

    // GPU-Zeit je Frame (Leistungsanzeige) und je Abschnitt (gpuMark): bis kMaxGpuMarks Zeitstempel je Slot, nur wenn
    // die Warteschlange sie kann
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
    vkDestroyCommandPool(device, commandPool_, nullptr); // gibt auch die Command Buffer frei
    commandPool_ = VK_NULL_HANDLE;
    if (timestamps_) vkDestroyQueryPool(device, timestamps_, nullptr);
    timestamps_ = VK_NULL_HANDLE;
    gpuMarkCount_.fill(0);
}

void Renderer::gpuMark(VkCommandBuffer cmd, const char* name) {
    uint32_t& count = gpuMarkCount_[frameIndex_];
    if (!timestamps_ || count >= kMaxGpuMarks) return;
    // Nach allem Bisherigen: der Abstand zum vorigen Zeitstempel ist die Zeit dieses Abschnitts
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
        // Mittel über alle gemessenen Frames (auch die, in denen der Abschnitt fehlte – so ergibt die Summe die GPU-Zeit)
        const double avg = s.totalMs / std::max(gpuSectionFrames_, 1);
        text += std::format("{}{} {:.1f}", text.empty() ? "" : " · ", s.name, avg);
    }
    return text;
}

std::string Renderer::treeReport() const {
    return std::format("{} nah, {} fern, {} Dreiecke; Gelaende {} Knoten ({} Dreiecke), Gras {} Bueschel, Kleinkram {} Dreiecke",
                       trees_.lastDrawn(0), trees_.lastDrawn(1), trees_.lastTriangles(), terrain_.lastNodeCount(),
                       terrain_.lastNodeCount() * TerrainRenderer::kPatch * TerrainRenderer::kPatch * 2, grass_.lastTufts(),
                       world_.propTriangles());
}

void Renderer::setDrawSkip(std::string_view names) {
    static constexpr std::pair<std::string_view, DrawSkip> kNames[] = {
        {"sky", kSkipSky},       {"trees", kSkipTrees},     {"far", kSkipFarTrees},
        {"props", kSkipProps},   {"figures", kSkipFigures}, {"grass", kSkipGrass},
        {"terrain", kSkipTerrain}, {"water", kSkipWater},   {"particles", kSkipParticles},
    };
    drawSkip_ = 0;
    for (size_t pos = 0; pos < names.size();) {
        size_t end = names.find(',', pos);
        if (end == std::string_view::npos) end = names.size();
        const std::string_view name = names.substr(pos, end - pos);
        const auto it = std::ranges::find(kNames, name, &std::pair<std::string_view, DrawSkip>::first);
        if (it != std::end(kNames)) drawSkip_ |= it->second;
        else logInfo("--skip: unbekannte Objektart \"{}\"", name);
        pos = end + 1;
    }
}

void Renderer::resetGpuSections() {
    gpuSections_.clear();
    gpuSectionFrames_ = 0;
}

void Renderer::drawFrame(const FrameData& frame) {
    if (swapchainDirty_) {
        if (!recreateSwapchain()) return;
        swapchainDirty_ = false;
    }
    // Szenen-Rechteck hat eine neue Größe: Ziele neu anlegen, sobald sie eine Weile gleich bleibt
    if (const VkExtent2D wanted = sceneTargetSize();
        wanted.width != sceneExtent_.width || wanted.height != sceneExtent_.height) {
        if (++sceneSettle_ >= kSceneSettleFrames) {
            VK_CHECK(vkDeviceWaitIdle(ctx_.device()));
            destroyTargets();
            createTargets();
        }
    } else {
        sceneSettle_ = 0;
    }

    hud_.uploadFont(ctx_); // nur, wenn neue Schriftgrößen gerastert wurden (selten)

    VkDevice device = ctx_.device();
    FrameResources& f = frames_[frameIndex_];
    using WaitClock = std::chrono::steady_clock;
    WaitClock::duration waited{};
    const WaitClock::time_point fenceStart = WaitClock::now();
    VK_CHECK(vkWaitForFences(device, 1, &f.inFlight, VK_TRUE, UINT64_MAX));
    waited += WaitClock::now() - fenceStart;
    // Der Frame dieses Slots ist fertig: seine Zeitstempel lesen (ohne Warten)
    readGpuMarks();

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
    VK_CHECK(vkResetFences(device, 1, &f.inFlight)); // erst nach erfolgreichem Acquire

    VK_CHECK(vkResetCommandBuffer(f.cmd, 0));
    recordCommands(f.cmd, imageIndex, frame);

    VkSemaphore renderDone = swapchain_.renderDone(imageIndex);

    const VkSemaphoreSubmitInfo wait{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = f.imageAcquired,
        .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    };
    const VkSemaphoreSubmitInfo signal{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = renderDone,
        .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    };
    const VkCommandBufferSubmitInfo cmdInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = f.cmd,
    };
    const VkSubmitInfo2 submit{
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &wait,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &cmdInfo,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos = &signal,
    };
    VK_CHECK(vkQueueSubmit2(ctx_.queue(), 1, &submit, f.inFlight));

    VkSwapchainKHR swapchain = swapchain_.handle();
    const VkPresentInfoKHR present{
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &renderDone,
        .swapchainCount = 1,
        .pSwapchains = &swapchain,
        .pImageIndices = &imageIndex,
    };
    const WaitClock::time_point presentStart = WaitClock::now();
    r = vkQueuePresentKHR(ctx_.queue(), &present); // kann mit VSync blockieren
    waited += WaitClock::now() - presentStart;
    waitSeconds_ = std::chrono::duration<float>(waited).count();
    // SUBOPTIMAL heißt sonst: neu anlegen. Dreht das System das Bild ohnehin (Swapchain::rotatedByCompositor), kommt
    // es bei jedem Bild – neu anlegen würde nichts ändern
    const bool suboptimal = r == VK_SUBOPTIMAL_KHR && !swapchain_.rotatedByCompositor();
    if (r == VK_ERROR_OUT_OF_DATE_KHR || suboptimal) swapchainDirty_ = true;
    else if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) VK_CHECK(r);

    if (screenshotBuffer_.buffer) saveScreenshot();

    frameIndex_ = (frameIndex_ + 1) % kFramesInFlight;
}
