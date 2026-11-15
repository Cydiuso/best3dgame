#pragma once

#include <vulkan/vulkan.h>

#include "renderer/Camera.h"
#include "renderer/vulkan/AttachmentImage.h"

class VulkanContext;

// Planare Spiegelung einer Wasserfläche: die Szene wird ein zweites Mal gezeichnet, aus einer Kamera, die an der
// Wasserfläche gespiegelt unter ihr steht (halbe Auflösung). Alles unter der Fläche schneidet die Clip Distance ab
// (shaders/mirrorclip.glsl). Das Wasser liest das Bild an seiner eigenen Bildschirmstelle, senkrecht gespiegelt, und
// verschiebt die Stelle mit den Wellen.
//
// Warum nicht nur SSR + Reflection Probe: SSR kennt nur, was im Bild zu sehen ist; die Probe sieht alles nur von einem
// Punkt über der Teichmitte – Stämme und Kronen von der Seite, die der gespiegelte Strahl trifft, kennt sie nicht
// (Lücken oder versetzte Geisterbilder). Die planare Spiegelung ist für eine ebene Fläche exakt. Üblich in Spielen für
// Seen und Meeresspiegel (Unreal "Planar Reflections", BeamNG, postretro); SSR + Probe bleiben der Rückfall für
// weitere Gewässer und die Stufe "einfach".
//
// Je Frame eine Fläche (eine Höhe): jetzt der Teich, bei mehreren Gewässern die sichtbarste/nächste.
//
// Die Spiegelkamera ist eine ganz normale Kamera (gespiegelter Ort, Neigung umgekehrt, gleiche Blickrichtung um die
// Hochachse): ihr Bild ist genau das Spiegelbild, nur auf dem Kopf. So bleibt der Umlaufsinn der Dreiecke erhalten
// (Backface-Culling wie im Hauptbild), und das Wasser liest einfach mit umgedrehtem v.
//
// Leistung: zweiter Durchgang mit Bäumen, Gelände, Kleinkram, Figuren und Gras nah am Ufer in 1/4 der Pixel; nur
// wenn das Wasser im Bild ist.
class PlanarReflection {
public:
    static constexpr float kGrassDistance = 40.0f; // m: Gras spiegelt sich nur nah am Ufer sichtbar

    // Bilder in halber Fenstergröße (erneut nach Größen- oder MSAA-Wechsel, vorher destroy)
    void create(const VulkanContext& ctx, VkFormat colorFormat, VkFormat depthFormat, VkExtent2D windowExtent,
                VkSampleCountFlagBits samples);
    void destroy(VkDevice device);

    VkExtent2D extent() const { return extent_; }
    bool       msaa() const { return samples_ != VK_SAMPLE_COUNT_1_BIT; }
    const AttachmentImage& color() const { return color_; }          // aufgelöst, vom Wasser gelesen
    const AttachmentImage& msaaColor() const { return msaaColor_; }  // nur mit MSAA
    const AttachmentImage& depth() const { return depth_; }

    // Kamera an der waagrechten Fläche y = height gespiegelt
    static Camera mirrorCamera(const Camera& camera, float height);

private:
    AttachmentImage       color_, msaaColor_, depth_;
    VkExtent2D            extent_{};
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
};
