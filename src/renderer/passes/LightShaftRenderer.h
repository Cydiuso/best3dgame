#pragma once

#include <vulkan/vulkan.h>

#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Lichtstrahlen ("God Rays"): Sonnenlicht, das an Bäumen, Bergen und Wolkenrändern vorbei durch die Luft fällt.
//
// 1. lightshafts.frag rechnet sie in ein kleines Bild (wie die Wolken: ein Viertel der Kantenlänge, höchstens
//    kMaxWidth breit). Zwei Teile, je nach Stufe (FrameLight.shafts.x):
//    - Bildraum (Stufe einfach und hoch): vom Pixel aus Richtung Sonne im Bild; gesammelt wird, wie viel freier Himmel
//      dort ist (Tiefe = Himmel, mal Durchlässigkeit der Wolken aus deren Bild). Hinter einem Baum oder einer Wolke
//      fehlt dieses Licht – es entstehen Strahlen. Nur, wenn die Sonne im Bild oder nahe daran steht.
//    - volumetrisch (Stufe hoch): ein Strahl durch die Luft bis zur Oberfläche (höchstens kVolumeRange m), je Schritt
//      die Schattenabfrage sunVisibility (Shadow Map, Raytracing oder nur Wolkenschatten). Echte Lichtschächte im Wald,
//      auch seitlich und mit der Sonne im Rücken.
//    Die Schritte beider Teile sind je Pixel nach einem festen 4x4-Muster versetzt (gegen Streifen);
// 2. lightshaftblur.frag mittelt im kleinen Bild über 5x5 Pixel (nur ähnliche Tiefe) – das Muster hebt sich dabei genau
//    auf, übrig bleibt ruhiges, weiches Licht statt Körnung.
// 3. lightshaftcomposite.frag legt das Licht im zweiten Durchgang über die Szene (addiert), beim Vergrößern zählen
//    Pixel mit passender Tiefe mehr (keine Säume an Ästen).
//
// Braucht die Tiefe der Szenenkopie und das Wolkenbild (CloudRenderer); Set 2 gibt es daher zweimal, eins je
// Wolkenbild (die Wolken schreiben ihre beiden Bilder im Wechsel).
// Leistung (gemessen bei 3840x2132): einfach < 0,1 ms; hoch +0,1 ms ohne Schatten, +0,3 ms mit Shadow Maps, +0,9 ms mit
// Raytracing (eine Ray Query je Schritt).
class LightShaftRenderer {
public:
    static constexpr uint32_t kDownscale = 4;    // Kantenlänge des Bilds: ein Viertel ...
    static constexpr uint32_t kMaxWidth = 640;   // ... aber höchstens so breit (große Fenster)

    void init(const VulkanContext& ctx); // Sampler, Set-Layout, Descriptor-Sets
    void destroy(VkDevice device);
    VkDescriptorSetLayout setLayout() const { return setLayout_; }

    // Bild passend zur Fenstergröße; cloudViews = die beiden Wolkenbilder (CloudRenderer::imageView)
    void createTarget(const VulkanContext& ctx, VkExtent2D fullExtent, VkImageView sceneDepth,
                      const VkImageView cloudViews[2]);
    void destroyTarget(VkDevice device);

    // layout: Sets 0/1 wie die Szene (Schatten!), Set 2 = setLayout(); target = Hauptbild (Schattenmodus wählt den Shader)
    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    // Licht in das kleine Bild rechnen und glätten (außerhalb eines Renderdurchgangs, nach den Wolken). cloudImage =
    // welches der beiden Wolkenbilder gerade aktuell ist. Setzt den Viewport auf das kleine Bild.
    void recordMarch(VkCommandBuffer cmd, VkPipelineLayout layout, int cloudImage);
    // Über das Hauptbild legen (im laufenden zweiten Durchgang)
    void recordComposite(VkCommandBuffer cmd, VkPipelineLayout layout);

private:
    void drawSmall(VkCommandBuffer cmd, VkPipelineLayout layout, const AttachmentImage& image, VkPipeline pipeline);

    VkSampler             linearSampler_ = VK_NULL_HANDLE;
    VkSampler             nearestSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       sets_[2] = {};
    int                   current_ = 0;
    AttachmentImage       raw_;    // Licht, wie gerechnet (körnig)
    AttachmentImage       smooth_; // geglättet, das wird gemischt
    VkExtent2D            extent_{};
    VkPipeline            marchPipeline_ = VK_NULL_HANDLE;
    VkPipeline            blurPipeline_ = VK_NULL_HANDLE;
    VkPipeline            compositePipeline_ = VK_NULL_HANDLE;
};
