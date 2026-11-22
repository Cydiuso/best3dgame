#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Camera;

// Umgebungsverdeckung im Bildraum (SSAO): dunkelt ab, wo naher Geometrie das Licht von Himmel und Umgebung fehlt –
// Ecken von Bauteilen, Spalten, der Boden unter Figuren, zwischen Steinen und Wurzeln. Gelände und Stammfüße haben
// schon eigenen Kontakt (Stammfuß-Raster, Grasmaske), SSAO ergänzt das für alles, was sich bewegt oder gebaut wird.
//
// Ablauf (zwischen den beiden Durchgängen der Szene, liest die Tiefe der Szenenkopie):
// 1. ssao.frag in halber Auflösung: 12 Proben in der Halbkugel je Pixel, Normale aus der Tiefe
// 2. ssaoblur.frag: tiefenrichtiges Mittel über 4x4 Pixel (hebt das Muster der Proben auf)
// 3. ssaoapply.frag zu Beginn des zweiten Durchgangs: tiefenrichtig vergrößert und multiplizierend auf das
//    Undurchsichtige gelegt – vor Wasser, Wolken und Teilchen. Ab kFadeStart blendet sie aus (in der Ferne zu grob).
//
// Leistung: halbe Auflösung, 12 + 4 Tiefenabfragen je kleines Pixel – etwa 0,2–0,4 ms bei 1920x1080 auf der
// Mittelklasse. Braucht die Szenenkopie, also zwei Durchgänge der Szene (fast immer ohnehin: Wolken, Lichtstrahlen).
class AmbientOcclusion {
public:
    static constexpr float kRadius = 0.8f;      // m: so weit reicht die Verdeckung
    static constexpr float kMaxScreen = 0.06f;  // höchstens dieser Anteil der Bildhöhe (sehr nahe Flächen)
    static constexpr float kFadeStart = 50.0f;  // m: ab hier blendet sie aus ...
    static constexpr float kFadeEnd = 90.0f;    // ... und fehlt ab hier

    void init(const VulkanContext& ctx);
    void destroy(VkDevice device);
    // Set 2 von ssaoapply.frag (Renderer: Layout aus Licht, Schatten und diesem Set)
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Bilder passend zur Fenstergröße; sceneDepth/sceneColor = Szenenkopie
    void createTargets(const VulkanContext& ctx, VkExtent2D extent, VkImageView sceneDepth, VkImageView sceneColor);
    void destroyTargets(VkDevice device);

    // applyLayout: Sets 0/1 wie die Szene, Set 2 = setLayout(); target = HDR-Ziel der Szene (MSAA wie dort)
    void createPipelines(VkDevice device, VkPipelineLayout applyLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Verdeckung rechnen und glätten (außerhalb eines Renderdurchgangs; Szenenkopie lesbar). Setzt eigenen Viewport.
    void record(VkCommandBuffer cmd, const Camera& camera, float aspect);
    // Auf das Bild legen (im laufenden zweiten Durchgang, Push-Constants und Sets 0/1 der Szene gebunden)
    // transfer (ohne MSAA): statt zu mischen die Farbe der Szenenkopie ins Ziel schreiben, mit der Verdeckung
    // eingerechnet, falls sie in diesem Frame gilt (FrameLight.debug.zw)
    void recordApply(VkCommandBuffer cmd, VkPipelineLayout applyLayout, bool transfer);

private:
    VkSampler             linearSampler_ = VK_NULL_HANDLE;
    VkSampler             nearestSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE; // 0 = Eingabe, 1 = Tiefe der Kopie, 2 = Farbe der Kopie
    VkPipelineLayout      layout_ = VK_NULL_HANDLE;    // Rechnen und Glätten (Set 0 + PostConstants)
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       depthSet_ = VK_NULL_HANDLE;  // Eingabe = Tiefe (ssao.frag)
    VkDescriptorSet       rawSet_ = VK_NULL_HANDLE;    // Eingabe = rohe Verdeckung (ssaoblur.frag)
    VkDescriptorSet       applySet_ = VK_NULL_HANDLE;  // Eingabe = geglättete Verdeckung (ssaoapply.frag)
    AttachmentImage       raw_;
    AttachmentImage       smooth_;
    VkExtent2D            fullExtent_{};
    VkExtent2D            extent_{};
    VkPipeline            ssaoPipeline_ = VK_NULL_HANDLE;
    VkPipeline            blurPipeline_ = VK_NULL_HANDLE;
    VkPipeline            applyPipeline_ = VK_NULL_HANDLE;
    VkPipeline            transferPipeline_ = VK_NULL_HANDLE;
};
