#include "renderer/Renderer.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>
#include <vector>

#include "platform/Window.h"
#include "renderer/Frustum.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/SceneConstants.h"
#include "renderer/vulkan/VkCheck.h"

namespace {

struct ImageTransition {
    VkImageLayout         from;
    VkImageLayout         to;
    VkPipelineStageFlags2 srcStage;
    VkAccessFlags2        srcAccess;
    VkPipelineStageFlags2 dstStage;
    VkAccessFlags2        dstAccess;
    VkImageAspectFlags    aspect = VK_IMAGE_ASPECT_COLOR_BIT;
    uint32_t              layer = 0; // Ebene (Würfelseite der Reflection Probe)
};

void imageBarrier(VkCommandBuffer cmd, VkImage image, const ImageTransition& t) {
    const VkImageMemoryBarrier2 barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .srcStageMask = t.srcStage,
        .srcAccessMask = t.srcAccess,
        .dstStageMask = t.dstStage,
        .dstAccessMask = t.dstAccess,
        .oldLayout = t.from,
        .newLayout = t.to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = {.aspectMask = t.aspect, .levelCount = 1, .baseArrayLayer = t.layer, .layerCount = 1},
    };
    const VkDependencyInfo dep{
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &barrier,
    };
    vkCmdPipelineBarrier2(cmd, &dep);
}

const char* shadowModeName(ShadowMode mode) {
    return mode == ShadowMode::Ray ? "Raytracing" : mode == ShadowMode::Map ? "Shadow Maps" : "aus";
}

void toArray(const Vec3& v, float w, float out[4]) {
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
    out[3] = w;
}

} // namespace

void Renderer::init(const Window& window, const RendererSettings& settings) {
    ctx_.init(window);
    VkDevice device = ctx_.device();
    terrain_.init(ctx_);     // vor createLayouts (Set-Layout fürs Gelände)
    clouds_.init(ctx_);      // ebenso (Set-Layout der Wolken)
    lightShafts_.init(ctx_); // ebenso (Set-Layout der Lichtstrahlen)
    models_.init(ctx_);      // ebenso (Set-Layout der Modell-Texturen)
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
    clouds_.setQuality((int)cloudQuality_);
    swapchainDirty_ = !swapchain_.init(ctx_, window, settings.vsync);
    if (!swapchainDirty_) createTargets();

    probe_.init(ctx_, swapchain_.format(), depthFormat_, samples_);
    reflections_ = settings.reflections;
    probe_.setMode((int)reflections_);
    sceneCopy_.setProbe(device, probe_.cubeView(), probe_.depthCubeView(), probe_.dataBuffer());
    if (ctx_.rayQuerySupported()) shadow_.init(ctx_);
    shadowMode_ = settings.shadows == ShadowMode::Ray && !ctx_.rayQuerySupported() ? ShadowMode::Map : settings.shadows;
    if (shadowMode_ == ShadowMode::Map) shadowMaps_.init(ctx_, depthFormat_);
    const VkDescriptorSetLayoutCreateInfo emptyInfo{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    VK_CHECK(vkCreateDescriptorSetLayout(device, &emptyInfo, nullptr, &emptySetLayout_));
    casterLayout_ = createPipelineLayout(device, sizeof(SceneConstants));
    createLightResources();
    createLayouts();
    hud_.init(ctx_);
    createPipelines();
    createFrameResources();
    logInfo("Kantenglaettung: {}", samples_ == VK_SAMPLE_COUNT_1_BIT ? std::string("aus") : std::format("{}x MSAA", (int)samples_));
    logInfo("Schatten: {}{}", shadowModeName(shadowMode_), ctx_.rayQuerySupported() ? "" : " (GPU ohne Raytracing)");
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
}

// Muss zu FrameLight in shaders/common.glsl passen (std140: nur vec4)
struct FrameLightData {
    float keyColor[4];      // rgb = Hauptlicht (Sonne oder Mond)
    float ambientSky[4];    // rgb, a = Nacht 0..1
    float ambientGround[4];
    float sunDisc[4];       // xyz Richtung, w Sichtbarkeit
    float moon[4];          // xyz Richtung, w Phase
    float moonVisible[4];   // x Sichtbarkeit
    float clouds[4];        // x Bedeckung, yz Verschiebung durch den Wind (m), w Schleierwolken 0..1
    Mat4  cloudPrevViewProj; // Kamera des letzten Frames (Wolken: zeitliche Glättung)
    float cloudHistory[4];  // x Frame-Zähler 0..63, y 1 = Wolkenbild des letzten Frames gültig, zw Wind seither (m)
    float cloudQuality[4];  // x volle Proben je Strahl, y Schritte des Lichtwegs, z Faktor feine Schrittweite
    float shafts[4];        // x Lichtstrahlen 0 aus / 1 Bildraum / 2 + volumetrisch, y Wolkenbild gültig, z Stärke
    float wind[4];          // xy Richtung (x, z der Welt), z Stärke 0..1, w Verschiebung des Böenmusters x (m)
    float windGust[4];      // x Verschiebung des Böenmusters z (m), y Bodennebel 0..1
    float pond[4];          // x, z Mitte des Teichs, y Wasserspiegel (m), w Radius (0 = kein Teich)
    float debug[4];         // x Wasser-Ansicht (setWaterView)
    float mirror[4];        // planare Spiegelung: x Höhe der Wasserfläche (m), y 1 = Spiegelbild dieses Frames gültig
    float grassBendArea[4]; // Gras weicht aus: Rechteck um alle Punkte (min x, min z, max x, max z; m), leer = keine
    float grassBenders[kMaxGrassBenders][4]; // xyz Fußpunkt (m), w Stärke 0..1
};

void Renderer::createLightResources() {
    VkDevice device = ctx_.device();
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1, .stageFlags = stages},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = stages},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 2,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &lightLayout_));
    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight},
                                              {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramesInFlight}};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kFramesInFlight,
        .poolSizeCount = 2,
        .pPoolSizes = poolSizes,
    };
    VK_CHECK(vkCreateDescriptorPool(device, &poolInfo, nullptr, &lightPool_));
    for (LightSlot& slot : lightSlots_) {
        slot.buffer = createBuffer(ctx_, sizeof(FrameLightData), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK_CHECK(vkMapMemory(device, slot.buffer.memory, 0, VK_WHOLE_SIZE, 0, &slot.mapped));
        slot.points = createBuffer(ctx_, LightClusters::bufferSize(), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                   VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        VK_CHECK(vkMapMemory(device, slot.points.memory, 0, VK_WHOLE_SIZE, 0, &slot.pointsMapped));
        memset(slot.pointsMapped, 0, LightClusters::bufferSize()); // keine Lichter, bis der erste Frame sie setzt
        const VkDescriptorSetAllocateInfo alloc{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = lightPool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &lightLayout_,
        };
        VK_CHECK(vkAllocateDescriptorSets(device, &alloc, &slot.set));
        const VkDescriptorBufferInfo bufferInfo{.buffer = slot.buffer.buffer, .range = VK_WHOLE_SIZE};
        const VkDescriptorBufferInfo pointsInfo{.buffer = slot.points.buffer, .range = VK_WHOLE_SIZE};
        const VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 0, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bufferInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 1, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &pointsInfo},
        };
        vkUpdateDescriptorSets(device, 2, writes, 0, nullptr);
    }
}

void Renderer::destroyLightResources() {
    VkDevice device = ctx_.device();
    for (LightSlot& slot : lightSlots_) {
        if (slot.mapped) vkUnmapMemory(device, slot.buffer.memory);
        if (slot.pointsMapped) vkUnmapMemory(device, slot.points.memory);
        slot.mapped = slot.pointsMapped = nullptr;
        destroyBuffer(device, slot.buffer);
        destroyBuffer(device, slot.points);
        slot.set = VK_NULL_HANDLE;
    }
    vkDestroyDescriptorPool(device, lightPool_, nullptr);
    vkDestroyDescriptorSetLayout(device, lightLayout_, nullptr);
    lightPool_ = VK_NULL_HANDLE;
    lightLayout_ = VK_NULL_HANDLE;
}

void Renderer::writeLight(const FrameData& frame, const Environment& env, const Mat4& viewProj, bool clouds, bool shafts) {
    FrameLightData d{};
    toArray(env.lightColor, 0.0f, d.keyColor);
    toArray(env.ambientSky, env.night, d.ambientSky);
    toArray(env.ambientGround, 0.0f, d.ambientGround);
    toArray(env.sunDisc, env.sunVisible, d.sunDisc);
    toArray(env.moonDirection, env.moonPhase, d.moon);
    d.moonVisible[0] = env.moonVisible;
    d.clouds[0] = env.cloudCover;
    d.clouds[1] = env.cloudOffsetX;
    d.clouds[2] = env.cloudOffsetZ;
    d.clouds[3] = env.cirrus;
    // Wolken knüpfen an das Bild des letzten Frames an, wenn es damals gerechnet wurde (sonst ist es veraltet)
    d.cloudPrevViewProj = cloudPrevViewProj_;
    d.cloudHistory[0] = (float)(cloudFrame_++ % 64);
    d.cloudHistory[1] = clouds && cloudsLastFrame_ && clouds_.historyReady() ? 1.0f : 0.0f;
    d.cloudHistory[2] = env.cloudOffsetX - cloudPrevOffset_[0];
    d.cloudHistory[3] = env.cloudOffsetZ - cloudPrevOffset_[1];
    cloudPrevViewProj_ = viewProj;
    cloudPrevOffset_[0] = env.cloudOffsetX;
    cloudPrevOffset_[1] = env.cloudOffsetZ;
    cloudsLastFrame_ = clouds;
    // Detailstufe der Wolken: niedrig / mittel / hoch
    static constexpr float kCloudQuality[3][3] = {{24, 3, 1.6f}, {40, 5, 1.0f}, {64, 6, 0.75f}};
    for (int i = 0; i < 3; ++i) d.cloudQuality[i] = kCloudQuality[(int)cloudQuality_][i];
    // Lichtstrahlen: nur bei sichtbarer Sonne; tief stehend (morgens, abends) kräftiger – längerer Weg durch dunstige Luft
    d.shafts[0] = shafts ? (float)shafts_ : 0.0f;
    d.shafts[1] = clouds ? 1.0f : 0.0f;
    d.shafts[2] = env.sunVisible * 1.5f * (1.0f + 1.2f * (1.0f - smoothstep(0.1f, 0.6f, env.sunDirection.y)));
    d.wind[0] = env.windDirection.x;
    d.wind[1] = env.windDirection.z;
    d.wind[2] = env.windStrength;
    d.wind[3] = env.windGustX;
    d.windGust[0] = env.windGustZ;
    d.windGust[1] = env.groundFog;
    // Teich: für den nassen Uferstreifen im Gelände (terrain.frag)
    const WaterSurface pond = world_.pond();
    d.pond[0] = pond.center.x;
    d.pond[1] = pond.center.y;
    d.pond[2] = pond.center.z;
    d.pond[3] = pond.radius;
    d.debug[0] = (float)waterView_;
    d.mirror[0] = mirrorLevel_; // eine Spiegelebene je Frame: der Spiegel des wichtigsten ebenen Gewässers im Bild
    d.mirror[1] = mirrorThisFrame_ ? 1.0f : 0.0f;
    // Gras weicht Figuren aus: Punkte und ihr Rechteck (grass.vert rechnet nur darin, sonst kostet es nichts)
    d.grassBendArea[0] = d.grassBendArea[1] = 1e9f;
    d.grassBendArea[2] = d.grassBendArea[3] = -1e9f;
    const size_t benders = std::min(frame.grassBenders.size(), (size_t)kMaxGrassBenders);
    for (size_t i = 0; i < benders; ++i) {
        const GrassBender& b = frame.grassBenders[i];
        toArray(b.position, b.strength, d.grassBenders[i]);
        d.grassBendArea[0] = std::min(d.grassBendArea[0], b.position.x);
        d.grassBendArea[1] = std::min(d.grassBendArea[1], b.position.z);
        d.grassBendArea[2] = std::max(d.grassBendArea[2], b.position.x);
        d.grassBendArea[3] = std::max(d.grassBendArea[3], b.position.z);
    }
    memcpy(lightSlots_[frameIndex_].mapped, &d, sizeof d);

    // Wandert das Licht (Tageszeit), veraltet das Spiegelbild der Probe: dann laufend eine Seite nach der anderen
    // nachzeichnen – jede achte Frame eine, also alle ~0,8 s (bei 60 Bildern/s) eine komplett neue Probe
    const bool moved = length(env.sunDirection - lastLight_.sunDirection) > 1e-5f ||
                       length(env.lightColor - lastLight_.lightColor) > 1e-5f ||
                       length(env.ambientSky - lastLight_.ambientSky) > 1e-5f;
    if (moved && lightFrame_++ % 8 == 0) probe_.invalidateNext();
    lastLight_ = env;
}

void Renderer::destroyLayouts() {
    vkDestroyPipelineLayout(ctx_.device(), sceneLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), waterLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), terrainLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), cloudLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), shaftLayout_, nullptr);
    vkDestroyPipelineLayout(ctx_.device(), modelLayout_, nullptr);
    sceneLayout_ = waterLayout_ = terrainLayout_ = cloudLayout_ = shaftLayout_ = modelLayout_ = VK_NULL_HANDLE;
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

void Renderer::createTargets() {
    const VkExtent2D extent = swapchain_.extent();
    // TRANSFER_SRC: ohne MSAA wird die Tiefe für die Wasserspiegelung kopiert. Das MSAA-Farbziel ist nicht
    // TRANSIENT, weil es über zwei Durchgänge hinweg erhalten bleiben muss.
    depth_.create(ctx_, depthFormat_, extent, samples_,
                  VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                  VK_IMAGE_ASPECT_DEPTH_BIT);
    if (samples_ != VK_SAMPLE_COUNT_1_BIT)
        msaaColor_.create(ctx_, swapchain_.format(), extent, samples_, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT);
    sceneCopy_.createImages(ctx_, swapchain_.format(), depthFormat_, extent);
    planar_.create(ctx_, swapchain_.format(), depthFormat_, extent, samples_);
    sceneCopy_.setPlanar(ctx_.device(), planar_.color().view());
    createCloudTargets();
}

void Renderer::createCloudTargets() {
    clouds_.createTarget(ctx_, swapchain_.extent(), sceneCopy_.depth().view());
    const VkImageView cloudViews[2] = {clouds_.imageView(0), clouds_.imageView(1)};
    lightShafts_.createTarget(ctx_, swapchain_.extent(), sceneCopy_.depth().view(), cloudViews, clouds_.noiseView(),
                              clouds_.noiseSampler());
}

void Renderer::destroyTargets() {
    depth_.destroy(ctx_.device());
    msaaColor_.destroy(ctx_.device());
    sceneCopy_.destroyImages(ctx_.device());
    planar_.destroy(ctx_.device());
    clouds_.destroyTarget(ctx_.device());
    lightShafts_.destroyTarget(ctx_.device());
}

void Renderer::createPipelines() {
    VkDevice device = ctx_.device();
    const TargetFormat target{swapchain_.format(), depthFormat_, samples_, shadowMode_};
    sky_.createPipelines(device, sceneLayout_, target);
    world_.createPipelines(device, sceneLayout_, waterLayout_, target);
    models_.createPipelines(device, modelLayout_, target);
    trees_.createPipelines(device, sceneLayout_, target);
    grass_.createPipelines(device, sceneLayout_, target);
    particles_.createPipelines(device, waterLayout_, target);
    terrain_.createPipelines(device, terrainLayout_, target);
    clouds_.createPipelines(device, cloudLayout_, target);
    lightShafts_.createPipelines(device, shaftLayout_, target);
    hud_.createPipelines(device, target);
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
        trees_.destroy(device);
        world_.destroy(device);
        models_.destroy(device);
        sky_.destroyPipelines(device);
        shadow_.destroy(device);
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

void Renderer::uploadGrass(const GrassData& grass) { grass_.setData(grass); }
void Renderer::uploadProps(const MeshData& props) { world_.uploadProps(ctx_, props); }
void Renderer::uploadWaterfalls(const MeshData& waterfalls) { world_.uploadWaterfalls(ctx_, waterfalls); }
void Renderer::uploadBuildings(const MeshData& buildings) { world_.uploadBuildings(ctx_, buildings); }

void Renderer::uploadModels(std::span<const ModelData> models) {
    models_.upload(ctx_, models);
    if (ctx_.rayQuerySupported()) shadow_.setModels(ctx_, models);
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

    // GPU-Zeit je Frame (Leistungsanzeige): zwei Zeitstempel je Slot, nur wenn die Warteschlange sie kann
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
            .queryCount = 2 * kFramesInFlight,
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
    for (bool& w : timestampWritten_) w = false;
}

void Renderer::drawFrame(const FrameData& frame) {
    if (swapchainDirty_) {
        if (!recreateSwapchain()) return;
        swapchainDirty_ = false;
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
    if (timestamps_ && timestampWritten_[frameIndex_]) {
        uint64_t ticks[2] = {};
        if (vkGetQueryPoolResults(device, timestamps_, (uint32_t)frameIndex_ * 2, 2, sizeof ticks, ticks,
                                  sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
            gpuMs_ = (float)((double)(ticks[1] - ticks[0]) * timestampPeriodNs_ * 1e-6);
    }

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
    if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) swapchainDirty_ = true;
    else if (r != VK_SUCCESS) VK_CHECK(r);

    if (screenshotBuffer_.buffer) saveScreenshot();

    frameIndex_ = (frameIndex_ + 1) % kFramesInFlight;
}

void Renderer::recordScreenshotCopy(VkCommandBuffer cmd, VkImage image) {
    const VkExtent2D extent = swapchain_.extent();
    screenshotBuffer_ = createBuffer(ctx_, (VkDeviceSize)extent.width * extent.height * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
    });
    const VkBufferImageCopy region{
        .imageSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .imageExtent = {extent.width, extent.height, 1},
    };
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, screenshotBuffer_.buffer, 1, &region);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_NONE,
        .dstAccess = 0,
    });
}

void Renderer::saveScreenshot() {
    VkDevice device = ctx_.device();
    VK_CHECK(vkQueueWaitIdle(ctx_.queue()));

    const VkExtent2D extent = swapchain_.extent();
    const uint32_t w = extent.width, h = extent.height;
    const VkFormat format = swapchain_.format();
    const bool bgra = format == VK_FORMAT_B8G8R8A8_SRGB || format == VK_FORMAT_B8G8R8A8_UNORM;

    const uint8_t* src = nullptr;
    VK_CHECK(vkMapMemory(device, screenshotBuffer_.memory, 0, VK_WHOLE_SIZE, 0, (void**)&src));

    // 24-Bit-BMP, Zeilen von unten nach oben, auf 4 Byte aufgefüllt
    const uint32_t rowSize = (w * 3 + 3) & ~3u;
    const uint32_t dataSize = rowSize * h;
    std::vector<uint8_t> file(54 + dataSize, 0);
    auto put32 = [&](size_t at, uint32_t v) { memcpy(&file[at], &v, 4); };
    file[0] = 'B';
    file[1] = 'M';
    put32(2, (uint32_t)file.size());
    put32(10, 54);
    put32(14, 40);
    put32(18, w);
    put32(22, h);
    file[26] = 1;  // Ebenen
    file[28] = 24; // Bit pro Pixel
    put32(34, dataSize);
    for (uint32_t y = 0; y < h; ++y) {
        const uint8_t* row = src + (size_t)(h - 1 - y) * w * 4;
        uint8_t* dst = &file[54 + (size_t)y * rowSize];
        for (uint32_t x = 0; x < w; ++x) {
            const uint8_t* p = row + x * 4;
            dst[x * 3 + 0] = bgra ? p[0] : p[2];
            dst[x * 3 + 1] = p[1];
            dst[x * 3 + 2] = bgra ? p[2] : p[0];
        }
    }
    vkUnmapMemory(device, screenshotBuffer_.memory);
    destroyBuffer(device, screenshotBuffer_);

    if (std::ofstream out(screenshotPath_, std::ios::binary); out.write((const char*)file.data(), (std::streamsize)file.size())) {
        logInfo("Screenshot gespeichert: {}", screenshotPath_);
    } else {
        logInfo("Screenshot konnte nicht gespeichert werden: {}", screenshotPath_);
    }
    screenshotPath_.clear();
}

void Renderer::beginPass(VkCommandBuffer cmd, uint32_t imageIndex, const Environment& env, bool first,
                         bool reflections) {
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    // Nach dem ersten von zwei Durchgängen muss alles erhalten bleiben, was der zweite weiterbenutzt
    const bool keep = first && reflections;
    const VkAttachmentLoadOp load = first ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;

    // Mit MSAA: in das Multisample-Ziel zeichnen und am Ende auflösen (mitteln) – ins Swapchain-Bild, oder nach dem
    // ersten von zwei Durchgängen in die Szenenkopie (das Swapchain-Bild bekommt dann der zweite)
    const VkClearValue clearColor{.color = {{env.horizonColor.x, env.horizonColor.y, env.horizonColor.z, 1.0f}}};
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = swapchain_.view(imageIndex),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = load,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = clearColor,
    };
    if (msaa) {
        color.imageView = msaaColor_.view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = keep ? sceneCopy_.color().view() : swapchain_.view(imageIndex);
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = depth_.view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = load,
        .storeOp = keep ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // Reversed-Z: 0 = unendlich fern
    };
    if (msaa && keep) {
        // Tiefe lässt sich nicht sinnvoll mitteln: der erste Abtastpunkt genügt (von jeder GPU unterstützt)
        depth.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        depth.resolveImageView = sceneCopy_.depth().view();
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    }
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = swapchain_.extent()},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
}

void Renderer::prepareSceneCopy(VkCommandBuffer cmd, uint32_t imageIndex) {
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    // Auflösungen schreiben je nach Treiber in einer dieser Stufen
    const VkPipelineStageFlags2 resolveStages = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | depthStages;
    const VkAccessFlags2 resolveWrites =
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    if (samples_ != VK_SAMPLE_COUNT_1_BIT) {
        // Die Auflösung am Ende des ersten Durchgangs hat die Kopie schon geschrieben
        imageBarrier(cmd, sceneCopy_.color().image(), {
            .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = resolveStages,
            .srcAccess = resolveWrites,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        });
        imageBarrier(cmd, sceneCopy_.depth().image(), {
            .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = resolveStages,
            .srcAccess = resolveWrites,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
        // Der zweite Durchgang lädt MSAA-Farbe und Tiefe wieder
        imageBarrier(cmd, msaaColor_.image(), {
            .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
        imageBarrier(cmd, depth_.image(), {
            .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = depthStages,
            .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStage = depthStages,
            .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
        return;
    }

    // Ohne MSAA: Swapchain-Bild und Tiefenpuffer in die Kopie übertragen und danach weiter als Ziel benutzen
    VkImage image = swapchain_.image(imageIndex);
    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
    });
    imageBarrier(cmd, depth_.image(), {
        .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .srcStage = depthStages,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    // Die Kopie liegt seit dem letzten Frame lesbar da; dessen Wasser-Shader muss fertig sein (Inhalt verworfen)
    imageBarrier(cmd, sceneCopy_.color().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
    });
    imageBarrier(cmd, sceneCopy_.depth().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .dstAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });

    const VkExtent2D extent = swapchain_.extent();
    const VkImageCopy colorRegion{
        .srcSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .dstSubresource = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .layerCount = 1},
        .extent = {extent.width, extent.height, 1},
    };
    VkImageCopy depthRegion = colorRegion;
    depthRegion.srcSubresource.aspectMask = depthRegion.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vkCmdCopyImage(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sceneCopy_.color().image(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &colorRegion);
    vkCmdCopyImage(cmd, depth_.image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, sceneCopy_.depth().image(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &depthRegion);

    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    imageBarrier(cmd, depth_.image(), {
        .from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = 0,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    for (VkImage copy : {sceneCopy_.color().image(), sceneCopy_.depth().image()}) {
        imageBarrier(cmd, copy, {
            .from = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COPY_BIT,
            .srcAccess = VK_ACCESS_2_TRANSFER_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            // Der Ternär-Ausdruck hat den Enum-Typ (int unter MSVC) – ausdrücklich in den Flag-Typ wandeln,
            // sonst meldet MSVC eine einschränkende Konvertierung in der Klammer-Initialisierung
            .aspect = VkImageAspectFlags(copy == sceneCopy_.depth().image() ? VK_IMAGE_ASPECT_DEPTH_BIT
                                                                              : VK_IMAGE_ASPECT_COLOR_BIT),
        });
    }
}

bool Renderer::checkProbeMotions(std::span<const TreeMotion> motions) {
    // Signatur aller Bewegungen in der Nähe; ändert sie sich, ist das Spiegelbild veraltet (ein liegender
    // Stamm, der sich nicht mehr rührt, kostet so nichts)
    float signature = 0;
    for (const TreeMotion& m : motions) {
        if (m.tree >= trees_.treeCount()) continue;
        if (length(trees_.treePosition(m.tree) - probe_.center()) > probe_.radius() + 15.0f) continue;
        signature += (float)(m.tree + 1) * 0.001f + m.tilt + m.fade + m.grow + (m.crown ? 1.0f : 0.0f);
    }
    const bool changed = signature != probeMotionSignature_;
    if (changed) probe_.invalidate();
    probeMotionSignature_ = signature;
    return changed;
}

void Renderer::recordShadowMaps(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene) {
    static_assert(ShadowMaps::kSlots == kFramesInFlight);
    // Die nahe Kaskade jedes Frame, die anderen abwechselnd: dort fällt ein Frame Verzögerung nicht auf, und es spart
    // etwa ein Drittel der Kosten
    static_assert(ShadowMaps::kCascades == 4);
    const uint32_t redraw = shadowMapsFresh_ ? 0b1111u : (shadowFrame_++ % 2 == 0 ? 0b0011u : 0b1101u);
    shadowMapsFresh_ = false;
    shadowMaps_.update(frameIndex_, frame.camera, swapchain_.aspectRatio(), frame.environment.sunDirection, redraw);

    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkPipelineStageFlags2 readers = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    for (int c = 0; c < ShadowMaps::kCascades; ++c) {
        if (!(redraw & (1u << c))) continue;
        // Jede Kaskade liegt in der Ecke ihrer Ebene, so groß wie ihre Auflösung (Rest der Ebene ungenutzt)
        const VkExtent2D extent{ShadowMaps::kResolution[c], ShadowMaps::kResolution[c]};
        const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
        const VkRect2D scissor{.extent = extent};
        // Die Shader des letzten Frames lesen evtl. noch – darauf warten; alter Inhalt wird verworfen
        imageBarrier(cmd, shadowMaps_.image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = readers,
            .srcAccess = 0,
            .dstStage = depthStages,
            .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
            .layer = (uint32_t)c,
        });
        const VkRenderingAttachmentInfo depth{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = shadowMaps_.layerView(c),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = {.depthStencil = {.depth = 1.0f}},
        };
        const VkRenderingInfo renderingInfo{
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {.offset = {0, 0}, .extent = extent},
            .layerCount = 1,
            .pDepthAttachment = &depth,
        };
        vkCmdBeginRendering(cmd, &renderingInfo);
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        SceneConstants caster = scene; // Zeit (Wind) wie im Bild, nur aus Sicht der Sonne
        caster.viewProj = shadowMaps_.cascade(c);
        vkCmdPushConstants(cmd, casterLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                           sizeof caster, &caster);
        const bool studio = frame.studioBackground.has_value(); // dort gibt es keine Bäume
        if (c == ShadowMaps::kCascades - 1) {
            if (!studio) trees_.recordFarShadow(cmd); // Weitsicht: Bäume nur als einfache Formen
        } else {
            // Detailstufe nach der Spielkamera, damit der Schatten zum sichtbaren Baum passt
            if (!studio)
                trees_.record(ctx_, cmd, frameIndex_, caster.viewProj, frame.camera.position, treeMotions_,
                              (TreePass)((int)TreePass::Shadow0 + c));
            if (!studio) world_.recordProps(cmd, true);
            if (frame.dynamicObjects) world_.recordDynamicObjects(cmd, true, frame.dynamicShadowIndices);
            if (frame.toonObjects) world_.recordToonObjects(cmd, true);
            models_.recordShadow(cmd);
        }
        vkCmdEndRendering(cmd);
        imageBarrier(cmd, shadowMaps_.image(), {
            .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            .srcStage = depthStages,
            .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStage = readers,
            .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
            .layer = (uint32_t)c,
        });
    }
}

void Renderer::recordProbeFace(VkCommandBuffer cmd, const SceneConstants& frame, const Environment& env) {
    const int face = probe_.takeDirtyFace();
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

    // Seite war lesbar (Wasser der letzten Frames) -> Zeichenziel; alter Inhalt wird verworfen
    imageBarrier(cmd, probe_.cubeImage(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .layer = (uint32_t)face,
    });
    if (msaa) {
        imageBarrier(cmd, probe_.msaaColor().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
    }
    // Tiefe der Seite: wie die Farbe vom Lesen (Wasser) zum Zeichnen; mit MSAA zusätzlich das Multisample-Ziel
    imageBarrier(cmd, probe_.depthCubeImage(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = depthStages | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        .layer = (uint32_t)face,
    });
    if (msaa) {
        imageBarrier(cmd, probe_.msaaDepth().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = depthStages,
            .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .dstStage = depthStages,
            .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
    }

    const VkClearValue clearColor{.color = {{env.horizonColor.x, env.horizonColor.y, env.horizonColor.z, 1.0f}}};
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = probe_.faceView(face),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = clearColor,
    };
    if (msaa) { // ins kleine Multisample-Ziel zeichnen, am Ende in die Würfelseite auflösen
        color.imageView = probe_.msaaColor().view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = probe_.faceView(face);
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    // Die Tiefe bleibt erhalten: das Wasser liest daraus, wie weit jedes Pixel vom Aufnahmepunkt entfernt ist
    VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = probe_.depthFaceView(face),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // Reversed-Z (wie das Hauptbild)
    };
    if (msaa) {
        // Tiefe lässt sich nicht mitteln. Nächster Abtastpunkt (Reversed-Z: größter Wert), nicht der erste: die Farbe
        // ist gemittelt – ein Texel zu einem Teil Laub, dessen Tiefe aber "Himmel" sagte, gab im Wasser blasse
        // Umrisse naher Kronen (water.frag nimmt fernes Probe-Licht nur dort, wo die Tiefe fern ist).
        // MAX ist in Vulkan optional; SAMPLE_ZERO immer da
        static const VkResolveModeFlagBits probeDepthResolve = [&] {
            VkPhysicalDeviceDepthStencilResolveProperties resolve{
                .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES};
            VkPhysicalDeviceProperties2 props{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &resolve};
            vkGetPhysicalDeviceProperties2(ctx_.physicalDevice(), &props);
            return (resolve.supportedDepthResolveModes & VK_RESOLVE_MODE_MAX_BIT) ? VK_RESOLVE_MODE_MAX_BIT
                                                                                    : VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        }();
        depth.imageView = probe_.msaaDepth().view();
        depth.resolveMode = probeDepthResolve;
        depth.resolveImageView = probe_.depthFaceView(face);
        depth.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    const VkExtent2D extent{ReflectionProbe::kSize, ReflectionProbe::kSize};
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    // Gleiche Konstanten wie das Hauptbild, nur aus Sicht der Probe
    SceneConstants scene = frame;
    scene.viewProj = probe_.faceViewProj(face);
    toArray(probe_.center(), frame.cameraPosTime[3], scene.cameraPosTime);
    // -1: Probe – Bäume und Gras ohne Wind (common.glsl windActive). Die Seiten werden nur ab und zu neu gezeichnet;
    // mit Wind spränge das Spiegelbild dann sichtbar von einer Lage in die nächste. Szenenkopie gilt hier nicht.
    scene.sunDir[3] = -1.0f;
    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Ohne Figuren (bewegen sich ständig) und ohne Wasser (spiegelt sich nicht selbst)
    sky_.record(cmd);
    // Bäume nur bis 200 m: dahinter liegt über 80 % Nebel, im kleinen Spiegelbild nicht zu unterscheiden
    trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, probe_.center(), treeMotions_, TreePass::Probe, 200.0f);
    world_.recordProps(cmd); // Schilf und Steine am Ufer spiegeln sich (ohne Wind, wie die Bäume)
    Camera grassCamera; // Gras nur nah am Ufer; die Blickrichtung zählt beim Gras nur waagrecht
    grassCamera.position = probe_.center();
    const Vec3 forward = probe_.faceForward(face);
    grassCamera.yaw = std::atan2(forward.x, -forward.z);
    grassCamera.pitch = 0;
    grass_.record(ctx_, cmd, frameIndex_, grassCamera, probe_.radius() + 10.0f);
    // Gelände bis 3 km: auch die Berge spiegeln sich im Teich
    const Frustum faceFrustum(scene.viewProj);
    terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Probe, probe_.center(), &faceFrustum, 3000.0f);
    vkCmdEndRendering(cmd);

    imageBarrier(cmd, probe_.cubeImage(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .layer = (uint32_t)face,
    });    imageBarrier(cmd, probe_.depthCubeImage(), { // Auflösung schreibt je nach Treiber in einer dieser Stufen
        .from = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = depthStages | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        .layer = (uint32_t)face,
    });
}

void Renderer::recordMirror(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& mainScene) {
    const bool msaa = planar_.msaa();
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;

    // Das Wasser des letzten Frames hat das Bild gelesen -> Zeichenziel (alter Inhalt verworfen)
    imageBarrier(cmd, planar_.color().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    if (msaa) {
        imageBarrier(cmd, planar_.msaaColor().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
    }
    imageBarrier(cmd, planar_.depth().image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = depthStages,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });

    const Environment& env = frame.environment;
    VkRenderingAttachmentInfo color{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = planar_.color().view(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = {.color = {{env.horizonColor.x, env.horizonColor.y, env.horizonColor.z, 1.0f}}},
    };
    if (msaa) {
        color.imageView = planar_.msaaColor().view();
        color.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
        color.resolveImageView = planar_.color().view();
        color.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    }
    const VkRenderingAttachmentInfo depth{
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = planar_.depth().view(),
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = {.depthStencil = {.depth = 0.0f}}, // Reversed-Z
    };
    const VkExtent2D extent = planar_.extent();
    const VkRenderingInfo renderingInfo{
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = {.offset = {0, 0}, .extent = extent},
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(cmd, &renderingInfo);
    const VkViewport viewport{.width = (float)extent.width, .height = (float)extent.height, .maxDepth = 1.0f};
    const VkRect2D scissor{.extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    // Gleiche Konstanten wie das Hauptbild, aus der gespiegelten Kamera; -2 schaltet das Abschneiden unter der
    // Wasserfläche ein (mirrorclip.glsl). Nebel nach dem Abstand zur Spiegelkamera = Länge des gespiegelten Wegs
    const Camera camera = PlanarReflection::mirrorCamera(frame.camera, mirrorLevel_);
    SceneConstants scene = mainScene;
    scene.viewProj = camera.projection(swapchain_.aspectRatio()) * camera.view();
    toArray(camera.position, mainScene.cameraPosTime[3], scene.cameraPosTime);
    scene.sunDir[3] = -2.0f;
    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Wie das Hauptbild, ohne Wasser und Teilchen. Figuren ohne das eigene Werkzeug vor der Kamera (wirft auch keinen
    // Schatten: dieselbe Grenze)
    sky_.record(cmd);
    trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, camera.position, treeMotions_, TreePass::Mirror);
    trees_.recordFar(cmd);
    world_.recordProps(cmd);
    if (frame.dynamicObjects) world_.recordDynamicObjects(cmd, false, frame.dynamicShadowIndices);
    models_.record(cmd, modelLayout_, false); // alle in Reichweite (der Sichtkegel der Spiegelkamera ist ein anderer)
    grass_.record(ctx_, cmd, frameIndex_, camera, PlanarReflection::kGrassDistance);
    const Frustum frustum(scene.viewProj);
    terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Mirror, camera.position, &frustum,
                    camera.zFar);
    vkCmdEndRendering(cmd);

    imageBarrier(cmd, planar_.color().image(), {
        .from = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .to = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccess = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    });
}

void Renderer::recordCommands(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame) {
    const VkCommandBufferBeginInfo beginInfo{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    VK_CHECK(vkBeginCommandBuffer(cmd, &beginInfo));
    if (timestamps_) {
        vkCmdResetQueryPool(cmd, timestamps_, (uint32_t)frameIndex_ * 2, 2);
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, timestamps_, (uint32_t)frameIndex_ * 2);
    }

    VkImage image = swapchain_.image(imageIndex);
    VkExtent2D extent = swapchain_.extent();
    // Studio: keine Wolken (auch kein Wolkenschatten auf der Figur), gelöscht wird mit der Hintergrundfarbe
    const bool studio = frame.studioBackground.has_value();
    Environment studioEnv = frame.environment;
    if (studio) {
        studioEnv.cloudCover = 0;
        studioEnv.cirrus = 0;
        studioEnv.horizonColor = *frame.studioBackground;
    }
    const Environment& env = studioEnv;

    // Gemeinsame Konstanten für Himmel und Welt (gleiches Layout -> einmal setzen)
    SceneConstants scene{
        .viewProj = frame.camera.projection(swapchain_.aspectRatio()) * frame.camera.view(),
    };
    toArray(frame.camera.position, frame.time, scene.cameraPosTime);
    toArray(env.horizonColor, frame.camera.zNear, scene.fogColor);
    toArray(normalize(env.sunDirection), 0.0f, scene.sunDir); // w: siehe unten (Szenenkopie gültig)
    toArray(env.zenithColor, frame.camera.zFar, scene.zenithColor);

    // Spiegelungen kosten eine Kopie des Bildes; nur machen, wenn der Teich im Sichtkegel liegt. Ohne MSAA wird
    // aus dem Swapchain-Bild kopiert – kann es das nicht, spiegelt das Wasser nur den Himmel.
    const bool msaa = samples_ != VK_SAMPLE_COUNT_1_BIT;
    // Bei "einfach" und "aus" reicht ein Durchgang (der Wasser-Shader liest die Kopie dann nicht).
    // Nebelschwaden blenden dort aus, wo sie Boden, Bäume oder Wasser berühren ("Soft Particles"): dafür brauchen sie
    // die Tiefe des Bildes, also dieselbe Kopie wie die Spiegelung – nur wenn Nebel da ist (morgens, nachts)
    const bool fog = std::ranges::any_of(frame.particles,
                                         [](const ParticleInstance& p) { return p.kind == (float)ParticleKind::Fog; });
    const bool canCopy = msaa || swapchain_.canCopyFrom();
    // Wolken brauchen die Tiefe ebenfalls (der Strahl endet am Gelände)
    const bool clouds = !studio && canCopy && (env.cloudCover > 0.01f || env.cirrus > 0.01f);
    // Lichtstrahlen lesen die Tiefe (und das Wolkenbild); nur bei sichtbarer Sonne
    const bool shafts = !studio && canCopy && shafts_ != LightShafts::Off && env.sunVisible > 0.01f;
    const bool reflections = !studio && canCopy &&
                             ((reflections_ == Reflections::High && world_.waterVisible(Frustum(scene.viewProj))) || fog ||
                              clouds || shafts);
    scene.sunDir[3] = reflections ? 1.0f : 0.0f; // Kopie in diesem Frame gültig (particle.frag)

    // Schattenszene dieses Frames (Figuren bewegen sich) – vor dem Rendern
    treeMotions_.set(trees_.treeCount(), frame.treeMotions);
    trees_.prepareFar(ctx_, frameIndex_, treeMotions_);
    // Planare Spiegelung: Stufe "hoch", nur wenn das Wasser im Bild ist (sonst kostet sie nichts)
    // – auf das ebene Gewässer, das im Bild am größten ist (Flüsse fallen ab: dort SSR und Probe)
    const WaterSurface* mirror = studio || reflections_ != Reflections::High
                                     ? nullptr
                                     : world_.mirrorSurface(Frustum(scene.viewProj), frame.camera.position);
    mirrorThisFrame_ = mirror != nullptr;
    if (mirror) mirrorLevel_ = mirror->level;
    writeLight(frame, env, scene.viewProj, clouds, shafts);
    // Punktlichter den Clustern der Kamera zuordnen (CPU, direkt in den Puffer dieses Frames)
    clusters_->build(frame.camera, swapchain_.aspectRatio(), frame.studioBackground ? std::span<const PointLight>{}
                                                                                    : frame.lights,
                     lightSlots_[frameIndex_].pointsMapped);
    if (frame.dynamicObjects) world_.uploadDynamicObjects(ctx_, frameIndex_, *frame.dynamicObjects);
    if (frame.toonObjects) world_.uploadToonObjects(ctx_, frameIndex_, *frame.toonObjects);
    models_.prepare(ctx_, frameIndex_, frame.models, Frustum(scene.viewProj), frame.camera.position);
    if (shadowMode_ == ShadowMode::Ray)
        shadow_.build(ctx_, cmd, frameIndex_, frame.dynamicObjects, frame.dynamicShadowIndices, treeMotions_,
                      frame.models, frame.camera.position);
    if (shadowMode_ == ShadowMode::Map) recordShadowMaps(cmd, frame, scene);

    // Reflection Probe: höchstens eine veraltete Seite pro Frame nachzeichnen
    // Füllen nach dem Laden in jedem Frame; während sich ein Baum am Teich bewegt nur jedes dritte (spart
    // zwei Drittel der Kosten, die Spiegelung hinkt höchstens ~0,15 s hinterher)
    const bool moving = checkProbeMotions(frame.treeMotions);
    ++probeFrame_;
    // Nur für die Stufe "einfach": auf "hoch" spiegelt der Teich planar (die Probe wäre erst für weitere Gewässer nötig)
    if (!studio && reflections_ == Reflections::Simple && probe_.hasDirtyFace() && (!moving || probeFrame_ % 3 == 0))
        recordProbeFace(cmd, scene, env);
    if (mirrorThisFrame_) recordMirror(cmd, frame, scene);

    imageBarrier(cmd, image, {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccess = 0,
        .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    });
    // Tiefenpuffer und MSAA-Farbziel werden von beiden Frames in Flight benutzt: auf die Schreibzugriffe des
    // Vorgängers warten (Inhalt wird verworfen, daher UNDEFINED)
    if (msaa) {
        imageBarrier(cmd, msaaColor_.image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
    }
    const VkPipelineStageFlags2 depthStages =
        VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    imageBarrier(cmd, depth_.image(), {
        .from = VK_IMAGE_LAYOUT_UNDEFINED,
        .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .srcStage = depthStages | VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStage = depthStages,
        .dstAccess = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
    });
    if (reflections && msaa) {
        // Ziele der Auflösung; der Wasser-Shader des letzten Frames muss sie fertig gelesen haben
        imageBarrier(cmd, sceneCopy_.color().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .srcAccess = 0,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        });
        imageBarrier(cmd, sceneCopy_.depth().image(), {
            .from = VK_IMAGE_LAYOUT_UNDEFINED,
            .to = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .srcStage = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            .srcAccess = 0,
            .dstStage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | depthStages,
            .dstAccess = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
            .aspect = VK_IMAGE_ASPECT_DEPTH_BIT,
        });
    }

    beginPass(cmd, imageIndex, env, true, reflections);

    const VkViewport viewport{
        .x = 0,
        .y = 0,
        .width = (float)extent.width,
        .height = (float)extent.height,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    const VkRect2D scissor{.offset = {0, 0}, .extent = extent};
    vkCmdSetViewport(cmd, 0, 1, &viewport);
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    vkCmdPushConstants(cmd, sceneLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof scene,
                       &scene);
    bindFrameSets(cmd);

    // Reihenfolge: was viel verdeckt, zuerst (Bäume, Gras) – dann fallen verdeckte Pixel von Gelände und Rinde
    // schon vor dem Fragment-Shader weg; das spart dort vor allem die Schattenstrahlen
    if (!studio) {
        sky_.record(cmd);
        trees_.record(ctx_, cmd, frameIndex_, scene.viewProj, frame.camera.position, treeMotions_);
        trees_.recordFar(cmd);
    }
    if (!studio) world_.recordProps(cmd);
    if (frame.dynamicObjects) world_.recordDynamicObjects(cmd);
    if (frame.toonObjects) world_.recordToonObjects(cmd);
    models_.record(cmd, modelLayout_, true); // bindet Set 2 (Textur); Gelände und Wasser binden ihr eigenes
    if (!studio) {
        grass_.record(ctx_, cmd, frameIndex_, frame.camera);
        const Frustum frustum(scene.viewProj);
        terrain_.record(ctx_, cmd, terrainLayout_, frameIndex_, TerrainPass::Main, frame.camera.position, &frustum,
                        frame.camera.zFar);
    }

    // Wasser ist durchsichtig und spiegelt das bisher Gezeichnete: daher nach allem Undurchsichtigen, bei
    // Spiegelungen in einem zweiten Durchgang (Viewport, Push-Constants und Sets bleiben über ihn hinweg gültig)
    if (reflections) {
        vkCmdEndRendering(cmd);
        prepareSceneCopy(cmd, imageIndex);
        // Wolken zwischen den Durchgängen in ihr kleines Bild rechnen (lesen die Tiefe der Kopie)
        if (clouds) clouds_.recordMarch(cmd, cloudLayout_);
        if (shafts) lightShafts_.recordMarch(cmd, shaftLayout_, clouds_.current()); // liest das Wolkenbild
        beginPass(cmd, imageIndex, env, false, true);
        vkCmdSetViewport(cmd, 0, 1, &viewport); // das Wolkenbild hatte einen eigenen
        vkCmdSetScissor(cmd, 0, 1, &scissor);
    }
    VkDescriptorSet copySet = sceneCopy_.descriptorSet();
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    if (!studio) world_.recordWater(cmd);
    // Wolken über die Szene legen (vor den Teilchen: Vögel und Nebel liegen davor), danach die Kopie wieder an Set 2
    if (clouds) {
        clouds_.recordComposite(cmd, cloudLayout_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    }
    // Lichtstrahlen über Szene und Wolken (vor den Teilchen), danach die Kopie wieder an Set 2
    if (shafts) {
        lightShafts_.recordComposite(cmd, shaftLayout_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterLayout_, 2, 1, &copySet, 0, nullptr);
    }
    // Atmosphäre: durchscheinend über allem, auch über dem Wasser (Nebel auf dem Teich)
    if (!studio) particles_.record(ctx_, cmd, frameIndex_, frame.particles);
    if (frame.overlay) hud_.record(ctx_, cmd, frameIndex_, extent, *frame.overlay);

    vkCmdEndRendering(cmd);

    if (!screenshotPath_.empty()) {
        recordScreenshotCopy(cmd, image); // endet ebenfalls in PRESENT_SRC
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
    if (timestamps_) {
        vkCmdWriteTimestamp2(cmd, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, timestamps_, (uint32_t)frameIndex_ * 2 + 1);
        timestampWritten_[frameIndex_] = true;
    }
    VK_CHECK(vkEndCommandBuffer(cmd));
}
