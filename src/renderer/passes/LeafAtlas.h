#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

class VulkanContext;

// Laub-Atlas: das Blattmuster der Laubkarten (einzelne Blätter, Nadelzweige, Nadelbüschel) je Laubart als Textur.
// Das Muster ist prozedural (shaders/leafpattern.glsl), wird aber nur einmal beim Start auf der GPU gerechnet
// (leafbake.frag) – leaves.frag, treeshadow.frag und der Schattenstrahl lesen danach nur noch diese Textur
// (Set 0, Binding 4).
//
// Warum: die Laubkarten liegen vielfach übereinander, im Bild und in den Shadow Maps. Das Muster dort für jedes Pixel
// jeder Karte auszurechnen kostete auf einer Radeon 890M gut 6 von 15 ms je Frame – unabhängig von der Auflösung der
// Szene zur Hälfte in den Shadow Maps.
//
// Ein Textur-Array mit Mipmaps, je Laubart (Reihenfolge wie leafpattern.glsl: Eiche, Birke, Fichte, Kiefer) eine
// Ebene, RGBA8; die Kanten stehen als Rampe darin und bleiben so auch stark vergrößert scharf.
// Speicher: 4 Ebenen zu 1024² mit Mipmaps ≈ 22 MB. Backen: wenige ms.
class LeafAtlas {
public:
    static constexpr uint32_t kSize = 1024; // Pixel je Kante (leafpattern.glsl kLeafTexelUv)
    static constexpr uint32_t kLayers = 4;  // Laubarten

    void create(const VulkanContext& ctx); // anlegen und backen (wartet auf die GPU)
    void destroy(VkDevice device);

    VkImageView view() const { return view_; }
    VkSampler   sampler() const { return sampler_; }

private:
    void bake(const VulkanContext& ctx);

    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView    view_ = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
};
