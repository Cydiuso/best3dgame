#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>

#include "math/Math.h"
#include "renderer/vulkan/Buffer.h"

class VulkanContext;
struct Camera;

// Sonnenschatten ohne Raytracing: die Szene wird aus Sicht der Sonne als Tiefenbild gezeichnet; ein Punkt liegt im
// Schatten, wenn dort etwas näher an der Sonne ist (shaders/shadow.glsl, MAP_SHADOWS).
//
// Drei "Kaskaden" (Ebenen eines Bild-Arrays): jede deckt einen Abschnitt des Sichtkegels ab – nah ein kleiner
// Bereich (scharf), fern ein großer (grob). Jede Kaskade ist eine Kugel um ihren Abschnitt, auf das Pixelraster
// eingerastet, damit die Schattenkanten beim Bewegen nicht flimmern. Die nahe Kaskade wird jedes Frame neu
// gezeichnet, mittlere und ferne abwechselnd (Renderer).
//
// Die Bäume stehen darin still (ohne Wind, tree.vert mit -DSHADOW_CASTER) – sonst wanderten die Schattenkanten mit
// jedem Windstoß um einzelne Pixel und flimmerten.
//
// Leistung: Ebenen zu 2048² (48 MB bei 32 Bit). Die nahe Kaskade nutzt die ganze Ebene (~1,5 cm pro Pixel), mittlere
// und ferne nur eine Ecke von 1024² (~10 bzw. ~40 cm) – teuer ist das Zeichnen der vielen übereinanderliegenden
// Laubkarten, und das wächst mit der Pixelzahl. Gezeichnet
// werden nur Bäume und Figuren (Gelände wirft keine Schatten – Hügel sind über ihre Neigung schon dunkler; das spart
// den größten Teil der Geometrie).
class ShadowMaps {
public:
    static constexpr int      kCascades = 3;
    static constexpr uint32_t kSize = 2048;                                // Pixel je Kante einer Ebene
    static constexpr uint32_t kResolution[kCascades] = {2048, 1024, 1024}; // genutzte Ecke je Kaskade (Pixel)
    static constexpr float    kSplits[kCascades] = {10.0f, 35.0f, 130.0f}; // Ende der Kaskaden (m vor der Kamera)
    static constexpr int      kSlots = 2;                                  // Frames in Flight (Uniform je Frame)

    void init(const VulkanContext& ctx, VkFormat depthFormat);
    void destroy(VkDevice device);

    // Kaskaden für diesen Frame aus Kamera und Sonnenrichtung berechnen und in den Uniform-Puffer von slot
    // schreiben. Nur die Kaskaden in redraw (Bit c = Kaskade c) bekommen eine neue Lage – nur sie werden gezeichnet,
    // die anderen behalten Lage und Bild vom letzten Mal.
    void update(int slot, const Camera& camera, float aspect, const Vec3& sunDirection, uint32_t redraw);

    const Mat4& cascade(int c) const { return cascades_[c]; } // Welt -> Tiefenbild der Kaskade c

    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    VkDescriptorSet       descriptorSet(int slot) const { return slots_[slot].set; }
    VkImage               image() const { return image_; }
    VkImageView           layerView(int c) const { return layerViews_[c]; }

private:
    struct Slot {
        GpuBuffer       uniforms;
        void*           mapped = nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };

    VkImage                                image_ = VK_NULL_HANDLE;
    VkDeviceMemory                         memory_ = VK_NULL_HANDLE;
    VkImageView                            arrayView_ = VK_NULL_HANDLE;
    std::array<VkImageView, kCascades>     layerViews_{};
    VkSampler                              sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout                  setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool                       pool_ = VK_NULL_HANDLE;
    std::array<Slot, kSlots>               slots_;
    std::array<Mat4, kCascades>            cascades_{};
    std::array<float, kCascades>           texel_{}; // Kantenlänge eines Pixels in m
};
