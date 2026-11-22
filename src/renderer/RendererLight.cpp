#include "renderer/Renderer.h"

#include <algorithm>
#include <cstring>

#include "renderer/RendererDetail.h"
#include "renderer/vulkan/VkCheck.h"

// Licht des Frames (Set 0 aller Welt-Shader): Uniform FrameLight und die Punktlichter je Cluster

using namespace renderer_detail;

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
    float debug[4];         // x Wasser-Ansicht (setWaterView), y Bildansicht (setPostView), z/w: ssaoapply.frag
    float mirror[4];        // planare Spiegelung: x Höhe der Wasserfläche (m), y 1 = Spiegelbild dieses Frames gültig
    float grassBendArea[4]; // Gras weicht aus: Rechteck um alle Punkte (min x, min z, max x, max z; m), leer = keine
    float terrainShadow[4]; // Gelände-Schattenkarte: Ecke x, z (m), 1 / Kantenlänge (1/m), 1 = gültig
    float grassContact[4];  // Kontaktschatten des Grases: Ecke x, z (m), 1 / Kantenlänge (1/m), 1 = gültig
    float grassBenders[kMaxGrassBenders][4]; // xyz Fußpunkt (m), w Stärke 0..1
};

void Renderer::createLightResources() {
    VkDevice device = ctx_.device();
    const VkShaderStageFlags stages = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    const VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .descriptorCount = 1, .stageFlags = stages},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = stages},
        {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = stages},
        {.binding = 3, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = stages},
        {.binding = 4, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = stages},
        {.binding = 5, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = stages},
        {.binding = 6, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1,
         .stageFlags = stages},
    };
    const VkDescriptorSetLayoutCreateInfo layoutInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 7,
        .pBindings = bindings,
    };
    VK_CHECK(vkCreateDescriptorSetLayout(device, &layoutInfo, nullptr, &lightLayout_));
    const VkDescriptorPoolSize poolSizes[] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, kFramesInFlight},
                                              {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kFramesInFlight},
                                              {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5 * kFramesInFlight}};
    const VkDescriptorPoolCreateInfo poolInfo{
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = kFramesInFlight,
        .poolSizeCount = 3,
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
        // Kontaktschatten des Grases: immer dasselbe Bild (nur seine Lage wechselt, FrameLight.grassContact)
        const VkDescriptorImageInfo contactInfo{grassContact_.sampler(), grassContact_.view(),
                                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        // Laub-Atlas: das gebackene Blattmuster (leafpattern.glsl), ändert sich nie
        const VkDescriptorImageInfo leafInfo{leafAtlas_.sampler(), leafAtlas_.view(),
                                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        // Zufallswerte des Wertrauschens (latticeNoise in common.glsl), ändern sich nie
        const VkDescriptorImageInfo noiseInfo{noiseLattice_.sampler(), noiseLattice_.view(),
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        // Gras-Atlas: das gebackene Halmmuster (grasspattern.glsl), ändert sich nie
        const VkDescriptorImageInfo grassInfo{grassAtlas_.sampler(), grassAtlas_.view(),
                                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        const VkWriteDescriptorSet writes[] = {
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 0, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, .pBufferInfo = &bufferInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 1, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &pointsInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 3, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &contactInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 4, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &leafInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 5, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &noiseInfo},
            {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = slot.set, .dstBinding = 6, .descriptorCount = 1,
             .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &grassInfo},
        };
        vkUpdateDescriptorSets(device, 6, writes, 0, nullptr);
        bindTerrainShadow(slot);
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
    // Gelände-Schattenkarte: die fertige Karte in Set 0 dieses Frames (der Slot ist frei: sein Fence ist durch) und
    // ihre Lage; ohne Schatten (Modus "aus") und im Modellbetrachter ungültig = keine Bergschatten
    bindTerrainShadow(lightSlots_[frameIndex_]);
    terrainShadow_.area(d.terrainShadow);
    if (shadowMode_ == ShadowMode::Off || frame.studioBackground) d.terrainShadow[3] = 0.0f;
    grassContact_.area(d.grassContact);
    if (frame.studioBackground) d.grassContact[3] = 0.0f;
    d.debug[0] = (float)waterView_;
    d.debug[1] = (float)postView_; // ssaoapply.frag: 1 = nur Umgebungsverdeckung
    // ssaoapply.frag: ohne MSAA überträgt es die Szenenkopie ins HDR-Bild (z), mit oder ohne Verdeckung (w)
    d.debug[2] = samples_ == VK_SAMPLE_COUNT_1_BIT ? 1.0f : 0.0f;
    d.debug[3] = ambientOcclusion_ && !frame.studioBackground ? 1.0f : 0.0f;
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

void Renderer::bindTerrainShadow(LightSlot& slot) {
    if (slot.terrainShadow == terrainShadow_.view()) return;
    slot.terrainShadow = terrainShadow_.view();
    const VkDescriptorImageInfo info{terrainShadow_.sampler(), slot.terrainShadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkWriteDescriptorSet write{
        .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = slot.set,
        .dstBinding = 2,
        .descriptorCount = 1,
        .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &info,
    };
    vkUpdateDescriptorSets(ctx_.device(), 1, &write, 0, nullptr);
}
