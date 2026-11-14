#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Volumetrische Wolken (Schicht kCloudBottom..kCloudTop in common.glsl):
//
// 1. clouds.frag rechnet sie in ein eigenes Bild mit einem Viertel der Kantenlänge: je Pixel ein Strahl durch die
//    Schicht (Raymarching), Dichte aus einer 3D-Rauschtextur und der großräumigen Bedeckung (cloudWeather), Licht mit
//    wenigen Schritten Richtung Sonne. Der Strahl endet am Gelände (Tiefe aus SceneCopy) – Berge stehen so vor oder in
//    den Wolken. Ergebnis: Farbe (schon mit Deckkraft multipliziert) und Durchlässigkeit.
//    Zeitliche Glättung: jedes Frame liegen die Schritte des Strahls etwas anders (versetzt), das Ergebnis wird mit
//    dem Wolkenbild des letzten Frames gemischt – an die Stelle, an der die Wolke damals im Bild war (Reprojektion mit
//    der Kamera des letzten Frames, FrameLight.cloudPrevViewProj). So mitteln sich ~10 Frames, das Rauschen der
//    wenigen Schritte verschwindet. Dafür zwei Wolkenbilder im Wechsel: eins wird geschrieben, das andere gelesen.
// 2. cloudcomposite.frag legt das Bild im zweiten Durchgang über die Szene. Beim Vergrößern zählen von den vier
//    nächsten Wolken-Pixeln die mit passender Tiefe mehr – sonst gäbe es an Bergkanten einen Saum.
//
// Leistung: Strahlen nur in Viertel-Auflösung (1/16 der Pixel), höchstens 48 Schritte, leere Stellen (keine Bedeckung)
// werden übersprungen, dichte brechen früh ab. Ohne Wolken (Bedeckung 0) entfällt alles.
class CloudRenderer {
public:
    static constexpr uint32_t kDownscale = 4;

    void init(const VulkanContext& ctx); // Rauschtextur, Sampler, Descriptor-Set
    void destroy(VkDevice device);
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Wolkenbild passend zur Fenstergröße; sceneDepth = Tiefe der Szenenkopie (für beide Schritte)
    void createTarget(const VulkanContext& ctx, VkExtent2D fullExtent, VkImageView sceneDepth);
    void destroyTarget(VkDevice device);

    // layout: Sets 0/1 wie die Szene, Set 2 = setLayout(); target = Ziel des Hauptbilds (fürs Mischen)
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Gibt es ein Wolkenbild vom letzten Frame, an das dieses anknüpfen kann? (nicht nach Größenänderung)
    bool historyReady() const { return !fresh_[current_]; } // das zuletzt geschriebene liest das nächste Frame

    // Wolken in ihr Bild rechnen: außerhalb eines Renderdurchgangs, die Szenenkopie muss lesbar sein. Setzt den
    // Viewport auf das kleine Bild – danach den des Hauptbilds wieder setzen.
    void recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout);
    // Über das Hauptbild legen (im laufenden zweiten Durchgang)
    void recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout);

private:
    void createNoise(const VulkanContext& ctx);

    VkImage               noiseImage_ = VK_NULL_HANDLE;
    VkDeviceMemory        noiseMemory_ = VK_NULL_HANDLE;
    VkImageView           noiseView_ = VK_NULL_HANDLE;
    VkSampler             repeatSampler_ = VK_NULL_HANDLE; // Rauschen: wiederholt sich
    VkSampler             clampSampler_ = VK_NULL_HANDLE;  // Wolkenbild: linear
    VkSampler             nearestSampler_ = VK_NULL_HANDLE; // Tiefe: nicht filtern
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    // Zwei Wolkenbilder im Wechsel; Set k: Bild k wird geschrieben und gemischt, Bild 1-k ist das vom letzten Frame
    VkDescriptorSet       sets_[2] = {};
    AttachmentImage       targets_[2];
    int                   current_ = 0;
    VkExtent2D            extent_{};
    bool                  fresh_[2] = {true, true}; // noch nie beschrieben (Layout UNDEFINED)
    VkPipeline            marchPipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
