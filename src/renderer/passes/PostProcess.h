#pragma once

#include <vulkan/vulkan.h>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct GradingLut;

// Nachbearbeitung des fertigen HDR-Bildes (nach Szene, Wasser, Wolken und Teilchen, vor dem HUD):
//
// 1. Bloom (recordBloom): Helles über der Schwelle leuchtet weich in die Umgebung (Sonne, Fackeln, glühende Augen,
//    Glitzern auf dem Wasser). Eine Kette aus kLevels Bildern, jedes halb so groß wie das vorige: bloomdown.frag
//    verkleinert (13 Abtastungen, erste Stufe mit Schwelle und Karis-Mittel gegen Flackern), bloomup.frag vergrößert
//    rückwärts und addiert jede Stufe auf die nächstgrößere. Die größte (halbe Auflösung) wird gemischt.
// 2. Abschluss (recordComposite, post.frag) in das Swapchain-Bild: Bild + Bloom -> Schulter (tonemap.glsl) ->
//    Farbabstimmung aus der 3D-Tabelle (ColorGrading.h) -> ganz leichte Vignette -> Dithering.
//
// Leistung: Bloom liest/schreibt nur kleine Bilder (halbe Auflösung und kleiner, zusammen ~1/3 der Pixel des
// Bildes) – unter 0,3 ms auch bei 2560x1440; der Abschluss ist ein Lesen + Schreiben je Pixel.
class PostProcess {
public:
    static constexpr int   kLevels = 6;             // Stufen der Bloom-Kette (halbe bis 1/64 Auflösung)
    static constexpr float kBloomThreshold = 1.0f;  // ab dieser linearen Helligkeit (HDR) leuchtet es über
    static constexpr float kBloomKnee = 0.6f;       // weicher Übergang um die Schwelle
    static constexpr float kBloomStrength = 0.35f;  // Anteil des Scheins im Bild
    static constexpr float kVignette = 0.10f;       // Abdunklung in den äußersten Ecken (ganz leicht)

    void init(const VulkanContext& ctx, const GradingLut& lut); // Sampler, Layouts, Tabelle
    void destroy(VkDevice device);

    // Bilder passend zur Fenstergröße; hdrView = das fertige HDR-Bild der Szene (Renderer)
    void createTargets(const VulkanContext& ctx, VkExtent2D extent, VkImageView hdrView);
    void destroyTargets(VkDevice device);

    // outputFormat: Format des Swapchain-Bilds (Abschluss)
    void createPipelines(VkDevice device, VkFormat outputFormat);
    void destroyPipelines(VkDevice device);

    // Das HDR-Bild muss lesbar sein (SHADER_READ_ONLY_OPTIMAL); außerhalb eines Renderdurchgangs
    void recordBloom(VkCommandBuffer cmd);

    struct CompositeSettings {
        bool  bloom = true;    // false: kein Bloom mischen (recordBloom lief nicht)
        bool  grading = true;  // Farbabstimmung aus der Tabelle
        int   view = 0;        // 2 = nur den Bloom zeigen (Renderer::setPostView)
        bool  studio = false;  // Modellbetrachter: Hintergrund (Alpha 0) roh, keine Vignette
        Vec3  background{};    // seine Farbe (linear)
        float aspect = 1.0f;   // Breite / Höhe
    };
    // Im laufenden Renderdurchgang auf das Swapchain-Bild (Viewport gesetzt)
    void recordComposite(VkCommandBuffer cmd, const CompositeSettings& settings);

private:
    void createLut(const VulkanContext& ctx, const GradingLut& lut);

    VkSampler             linearSampler_ = VK_NULL_HANDLE;
    VkSampler             nearestSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE; // 0 = Quelle bzw. HDR-Bild, 1 = Bloom, 2 = Tabelle
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       compositeSet_ = VK_NULL_HANDLE;
    // sourceSets_[0] liest das HDR-Bild, sourceSets_[k + 1] die Bloom-Stufe k
    VkDescriptorSet       sourceSets_[kLevels + 1] = {};

    AttachmentImage       levels_[kLevels];
    VkExtent2D            levelExtent_[kLevels] = {};
    VkExtent2D            extent_{};

    VkImage               lutImage_ = VK_NULL_HANDLE;
    VkDeviceMemory        lutMemory_ = VK_NULL_HANDLE;
    VkImageView           lutView_ = VK_NULL_HANDLE;

    VkPipeline            downPipeline_ = VK_NULL_HANDLE;
    VkPipeline            upPipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
