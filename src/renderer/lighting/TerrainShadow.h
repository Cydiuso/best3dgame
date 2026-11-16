#pragma once

#include <vulkan/vulkan.h>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Gelände-Schattenkarte: Schatten der Berge und Hügel, die Shadow Maps (~500 m) und die Raytracing-Szene (nur das Tal)
// nicht erfassen. Ohne sie läge ein Tal morgens in voller Sonne, obwohl die Sonne hinter dem Grat steht – und die Luft
// davor leuchtete bei den Lichtstrahlen auf.
//
// Ein Bild kSize x kSize (RG16F) über ±kHalfExtent um die Kamera: je Pixel die Höhe, ab der die Sonne über die Berge
// kommt, und die Entfernung des verdeckenden Bergs (shaders/terrainshadow.frag, liest das Gelände aus Set 2 des
// TerrainRenderer). Gelesen wird es über terrainShade() in common.glsl (Set 0, Binding 2), eingerechnet in
// sunVisibility() – gilt damit für Gelände, Bäume, Figuren, Wasser und Lichtstrahlen.
//
// Neu gerechnet wird, wenn die Sonne um mehr als kRebuildAngle gewandert ist, die Kamera weit vom Mittelpunkt
// weggelaufen ist oder ein neues Gelände geladen wurde – in kStrips Streifen über ebenso viele Frames (keine Spitzen) in
// ein zweites Bild; erst wenn es fertig ist, wird getauscht.
// Leistung: eine volle Karte sind kSize² Pixel x 96 Höhenabfragen; je Frame ein Streifen davon, nur während einer
// Neuberechnung (bei Tag etwa alle 1-2 s für kStrips Frames). Speicher: 2 x 4 MB.
class TerrainShadow {
public:
    static constexpr uint32_t kSize = 1024;
    static constexpr float    kHalfExtent = 4096.0f;            // m um den Mittelpunkt (8 m je Pixel)
    static constexpr uint32_t kStrips = 16;                     // Streifen je Neuberechnung
    static constexpr float    kRebuildAngle = 0.0035f;          // Bogenmaß (0,2°)
    static constexpr float    kRecenterDistance = 1200.0f;      // m: so weit darf die Kamera vom Mittelpunkt weg
    static constexpr float    kCenterSnap = 256.0f;             // m: Mittelpunkt auf dieses Raster

    // terrainSetLayout: Set 2 des TerrainRenderer (Höhengitter); emptySetLayout: Platzhalter für Set 0 und 1
    void init(const VulkanContext& ctx, VkDescriptorSetLayout terrainSetLayout, VkDescriptorSetLayout emptySetLayout);
    void destroy(VkDevice device);

    // Nach dem Laden eines Geländes: Karte ungültig, neu rechnen. maxHeight = höchster Gipfel (m)
    void invalidate(float maxHeight);

    // Je Frame vor dem Zeichnen (außerhalb eines Renderdurchgangs): startet bei Bedarf eine Neuberechnung und zeichnet
    // den nächsten Streifen. light = Richtung zur Lichtquelle (Sonne oder Mond), terrainSet = Set des TerrainRenderer.
    void update(VkCommandBuffer cmd, VkDescriptorSet terrainSet, const Vec3& camera, const Vec3& light);

    // Fertige Karte zum Lesen (Layout SHADER_READ_ONLY_OPTIMAL) und ihre Lage für FrameLight.terrainShadow
    VkImageView view() const { return images_[front_].view(); }
    VkSampler   sampler() const { return sampler_; }
    // xy = Ecke (m), z = 1 / Kantenlänge (1/m), w = 1: gültig
    void        area(float out[4]) const;

private:
    struct Map {
        float originX = 0, originZ = 0; // Ecke mit kleinstem x/z (m)
        Vec3  light{0, 1, 0};           // Lichtrichtung, für die sie gilt
        bool  valid = false;
    };

    VkSampler        sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_ = VK_NULL_HANDLE;
    AttachmentImage  images_[2];
    Map              maps_[2];
    int              front_ = 0;          // diese wird gelesen, die andere ggf. gerechnet
    int              nextStrip_ = -1;     // -1 = keine Neuberechnung im Gang
    float            maxHeight_ = 0;
    bool             dirty_ = true;       // neues Gelände: unbedingt neu rechnen
};
