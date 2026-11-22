#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

class VulkanContext;

// Zufallswerte des Wertrauschens als Textur: je Gitterzelle der Wert, den hash12() in common.glsl dort liefert.
// latticeNoise() (common.glsl) liest die vier Ecken einer Zelle mit einem Zugriff (textureGather) und mischt sie wie
// valueNoise() – dasselbe Muster, nur ohne die vier Integer-Hashes je Aufruf.
//
// Warum: der Gelände-Shader ruft das Rauschen je Pixel sechs- bis vierzigmal auf (Bodenfarben, Feuchte, Ränder).
// Auf einer Radeon 890M kostete das im Vollbild (2256 x 1504) etwa 5 von 9 ms des Geländes.
//
// Ein Bild kSize x kSize (R8, 4 MB), Zelle (x, y) steht am Texel (x mod kSize, y mod kSize): für Gitterkoordinaten
// in ±kSize/2 exakt das Muster von valueNoise, weiter außen wiederholt es sich nahtlos (jede Zelle ist ohnehin
// unabhängig zufällig) – bei den verwendeten Maßstäben erst jenseits von ~4 km.
class NoiseLattice {
public:
    static constexpr uint32_t kSize = 2048; // Zellen je Kante (common.glsl kNoiseLatticeSize)

    void create(const VulkanContext& ctx); // rechnen und hochladen (wartet auf die GPU)
    void destroy(VkDevice device);

    VkImageView view() const { return view_; }
    VkSampler   sampler() const { return sampler_; }

private:
    VkImage        image_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;
    VkImageView    view_ = VK_NULL_HANDLE;
    VkSampler      sampler_ = VK_NULL_HANDLE;
};
