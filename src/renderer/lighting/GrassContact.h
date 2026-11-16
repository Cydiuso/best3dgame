#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "math/Math.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;
class GrassRenderer;

// Kontaktschatten der Grasbüschel auf dem Boden: unter jedem Büschel ist der Boden dunkler (die Halme nehmen ihm
// Himmelslicht und etwas Sonne). Bildraum-Verfahren (SSAO) treffen die dünnen, locker stehenden Halme kaum und
// flackerten dort beim Bewegen; diese Karte hängt fest an der Welt und kommt aus denselben Büscheln, die gezeichnet
// werden – bei allen Spielern gleich.
//
// Ein Bild kSize x kSize (R8) über ±kHalfExtent um die Kamera, von oben: jedes Büschel malt einen weichen Fleck
// (grasscontact.vert/.frag), Flecken addieren sich (dichte Wiese dunkler als ein einzelnes Büschel, hohe Horste mehr
// als kurzes Gras). terrain.frag liest sie über Set 0, Binding 3 (FrameLight.grassContact) bis kFadeEnd vor der Kamera.
// Neu gezeichnet wird nur, wenn die Kamera kRecenterDistance gelaufen ist oder neues Gras geladen wurde.
// Leistung: einige tausend kleine Vierecke in ein 1-MB-Bild, nur bei Bedarf (gehend etwa alle 0,5 s); terrain.frag
// liest eine Textur mehr, nur in der Nähe.
class GrassContact {
public:
    static constexpr uint32_t kSize = 1024;
    static constexpr float    kHalfExtent = 18.0f;      // m um den Mittelpunkt (~3,5 cm je Pixel)
    static constexpr float    kRecenterDistance = 2.0f; // m: so weit darf die Kamera vom Mittelpunkt weg
    // Bis hierhin steht das Gras in voller Dichte (kGrassThinStart), die Karte gilt also wie gezeichnet; terrain.frag
    // blendet sie bis 15 m aus (die Karte reicht mit kHalfExtent - kRecenterDistance = 16 m in jede Richtung)
    static constexpr float    kFadeEnd = 15.0f;

    void init(const VulkanContext& ctx);
    void destroy(VkDevice device);

    // Neues Gras geladen: beim nächsten update neu zeichnen
    void invalidate() { dirty_ = true; }

    // Je Frame vor dem Zeichnen (außerhalb eines Renderdurchgangs); zeichnet bei Bedarf neu
    void update(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, GrassRenderer& grass, const Vec3& camera);

    VkImageView view() const { return image_.view(); }
    VkSampler   sampler() const { return sampler_; }
    // xy = Ecke (m), z = 1 / Kantenlänge (1/m), w = 1: gültig
    void        area(float out[4]) const;

private:
    VkSampler        sampler_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline       pipeline_ = VK_NULL_HANDLE;
    AttachmentImage  image_;
    float            originX_ = 0, originZ_ = 0; // Ecke mit kleinstem x/z (m)
    bool             valid_ = false;
    bool             dirty_ = true;
};
