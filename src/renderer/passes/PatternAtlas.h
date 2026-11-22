#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

class VulkanContext;

// Gebackene Muster für Ausgeschnittenes: das Blattmuster der Laubkarten (einzelne Blätter, Nadelzweige,
// Nadelbüschel) und das Halmmuster der Grasbüschel, je Art bzw. Spielart eine Ebene eines Textur-Arrays.
// Die Muster sind prozedural (shaders/leafpattern.glsl, grasspattern.glsl), werden aber nur einmal beim Start auf der
// GPU gerechnet (leafbake.frag, grassbake.frag) – die Shader im Bild lesen danach nur noch die Textur
// (Set 0, Binding 4 = Laub, 6 = Gras).
//
// Warum: Laubkarten und Grasbüschel liegen vielfach übereinander, im Bild und in den Shadow Maps. Das Muster dort für
// jedes Pixel jeder Karte auszurechnen (Laub: drei Blattlagen, Gras: eine Schleife über bis zu zwölf Halme) kostete
// auf einer Radeon 890M gut 6 von 15 ms je Frame, auf einer Adreno 750 allein das Gras ~9 ms.
//
// RGBA8 mit Mipmaps; die Kanten stehen als Rampe darin (wie ein Abstandsfeld) und bleiben so auch stark vergrößert
// scharf. Speicher: Laub 4 x 1024² ≈ 22 MB, Gras 32 x 256² ≈ 11 MB. Backen: wenige ms.
class PatternAtlas {
public:
    enum class Kind { Leaves, Grass };
    static constexpr uint32_t kLeafSize = 1024;  // Pixel je Kante (leafpattern.glsl kLeafTexelUv)
    static constexpr uint32_t kLeafLayers = 4;   // Laubarten
    static constexpr uint32_t kGrassSize = 256;  // Pixel je Kante (grasspattern.glsl kGrassTexel)
    static constexpr uint32_t kGrassLayers = 32; // 4 Büschelarten x 8 Spielarten (grasspattern.glsl)

    void create(const VulkanContext& ctx, Kind kind); // anlegen und backen (wartet auf die GPU)
    void destroy(VkDevice device);

    VkImageView view() const { return view_; }
    VkSampler   sampler() const { return sampler_; }

private:
    void bake(const VulkanContext& ctx, Kind kind);

    uint32_t       size_ = 0, layers_ = 0, mipLevels_ = 0;
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView    view_ = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
};
