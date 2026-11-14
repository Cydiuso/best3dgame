#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Volumetrische Wolken (Schicht kCloudBottom..kCloudTop in common.glsl), Aufbau nach Nubis (Schneider, Guerrilla):
//
// 1. clouds.frag rechnet sie in ein kleines Bild (Viertel der Kantenlänge): je Pixel ein Strahl durch die Schicht
//    (Raymarching), Dichte aus einer 3D-Rauschtextur und der großräumigen Bedeckung (cloudWeather), Licht mit
//    Schritten Richtung Sonne. Der Strahl endet am Gelände (Tiefe aus SceneCopy) – Berge stehen so vor oder in den
//    Wolken. Ergebnis: Farbe (schon mit Deckkraft multipliziert) und Durchlässigkeit.
// 2. cloudresolve.frag rechnet daraus ein Bild in halber Kantenlänge hoch (zeitliches Hochrechnen): jedes Frame zielt
//    der Strahl eines kleinen Pixels auf ein anderes der vier feinen Pixel darin; die übrigen drei kommen aus dem
//    Bild des letzten Frames, an die Stelle verschoben, an der die Wolke damals war (Reprojektion mit
//    FrameLight.cloudPrevViewProj), und werden auf die Werte der Nachbarn begrenzt (kein Nachziehen). Nebenbei mitteln
//    sich so viele Frames: die Schritte des Strahls liegen jedes Frame etwas anders, ihr Rauschen verschwindet.
//    Dafür zwei feine Bilder im Wechsel: eins wird geschrieben, das andere (letztes Frame) gelesen.
// 3. cloudcomposite.frag legt das feine Bild im zweiten Durchgang über die Szene. Beim Vergrößern zählen von den vier
//    nächsten Wolken-Pixeln die mit passender Tiefe mehr – sonst gäbe es an Bergkanten einen Saum.
//
// Leistung: Strahlen nur für 1/16 der Pixel (höchstens 320/480/800 je Zeile nach Detailstufe), Schritte adaptiv (grob durch leeren Himmel), leere Stellen (keine Bedeckung) werden
// werden übersprungen, dichte brechen früh ab. Das Hochrechnen kostet wenig. Ohne Wolken (Bedeckung 0) entfällt alles.
class CloudRenderer {
public:
    static constexpr uint32_t kMarchDownscale = 4; // Strahlen: Viertel der Kantenlänge (hochgerechnet: halbe) ...

    // Detailstufe 0..2 (CloudQuality): ... aber höchstens so viele Strahlen je Zeile (Leistung bei großen Fenstern).
    // Gilt ab dem nächsten createTarget.
    void setQuality(int level) { maxMarchWidth_ = level == 0 ? 320u : level == 1 ? 480u : 800u; }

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
    // Die beiden feinen Wolkenbilder (Lichtstrahlen lesen die Durchlässigkeit) und welches zuletzt geschrieben wurde
    VkImageView imageView(int k) const { return targets_[k].view(); }
    int         current() const { return current_; }
    // 3D-Rauschen der Wolkenform mit seinem Sampler (wiederholend) – die Lichtstrahlen fragen damit ab, ob die Sonne in
    // einer Wolke steckt
    VkImageView noiseView() const { return noiseView_; }
    VkSampler   noiseSampler() const { return repeatSampler_; }

    bool historyReady() const { return !fresh_[current_]; } // das zuletzt geschriebene liest das nächste Frame

    // Wolken rechnen und hochrechnen: außerhalb eines Renderdurchgangs, die Szenenkopie muss lesbar sein. Setzt den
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
    // Feine Bilder im Wechsel; Set k: Bild k wird geschrieben und gemischt, Bild 1-k ist das vom letzten Frame
    VkDescriptorSet       sets_[2] = {};
    AttachmentImage       targets_[2];
    AttachmentImage       march_; // Ergebnis der Strahlen (klein)
    int                   current_ = 0;
    VkExtent2D            extent_{}, marchExtent_{};
    bool                  fresh_[2] = {true, true}; // noch nie beschrieben (Layout UNDEFINED)
    bool                  marchFresh_ = true;
    uint32_t              maxMarchWidth_ = 480;
    VkPipeline            marchPipeline_ = VK_NULL_HANDLE;
    VkPipeline            resolvePipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
