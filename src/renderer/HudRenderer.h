#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <vector>

#include "renderer/DynamicBuffer.h"
#include "renderer/Pipeline.h"

class Overlay;
class VulkanContext;

// Zeichnet die 2D-Oberfläche (Overlay): Rechtecke und Text.
// Die Schrift wird beim Start per GDI aus einer Systemschrift in 8x16-Bitmasken gerastert. Jedes Zeichen
// ist eine Instanz, die ihre Bitmaske direkt als Vertex-Attribut mitbringt – keine Textur nötig.
class HudRenderer {
public:
    void init(VkDevice device); // Schrift und Pipeline-Layout; danach createPipelines
    void destroy(VkDevice device);

    // Pipeline hängt vom Ziel ab (z. B. MSAA-Stufe) und wird bei dessen Wechsel neu erzeugt
    void createPipelines(VkDevice device, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, VkExtent2D screen,
                const Overlay& overlay);

    // muss zu den Eingängen von hud.vert passen
    struct Instance {
        float    rect[4]; // x, y, w, h in Pixeln
        uint32_t color;   // RGBA8 (sRGB)
        uint32_t bits[4]; // 8x16 Pixel, Bit (zeile * 8 + spalte)
    };
    static_assert(sizeof(Instance) == 36, "Instance muss dicht gepackt sein");

private:
    using Glyph = std::array<uint32_t, 4>;

    VkPipelineLayout      layout_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;
    bool                  srgbTarget_ = false;
    std::array<Glyph, 256> glyphs_{};
    std::vector<Instance> instances_; // wiederverwendet
    DynamicBuffer         buffer_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
};
