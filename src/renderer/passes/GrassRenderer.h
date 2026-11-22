#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/GrassData.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Camera;

// Zeichnet die Gras-Sprites im Umkreis der Kamera (Chunk-Culling auf der CPU, instanziertes Zeichnen).
class GrassRenderer {
public:
    static constexpr float kDrawDistance = kGrassDrawDistance;

    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt.
    // Mit MSAA bekommen die Halme per Alpha-to-Coverage weiche Kanten.
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // alles, auch die Instanzen

    // Neue Büschel (game/GrassField lädt sie um die Kamera nach). Kein Warten auf die GPU: jeder Frame-Slot lädt
    // die Daten beim nächsten Zeichnen in seinen eigenen Puffer.
    void setData(const GrassData& data);

    // Erwartet gesetzte SceneConstants
    // maxDistance: kleiner für die Reflection Probe (dort zählt nur das Gras am Ufer)
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Camera& camera,
                float maxDistance = kDrawDistance);

    // Alle Büschel der Stücke im Rechteck (m) mit verticesPerTuft Ecken je Büschel, ohne Ausdünnen; Pipeline und
    // Push-Constants setzt der Aufrufer (GrassContact: ein Fleck je Büschel). Instanzen wie in grass.vert
    // Zuletzt von record gezeichnete Büschel (je kVerticesPerTuft Ecken)
    int  lastTufts() const { return lastTufts_; }
    void drawTufts(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, float minX, float minZ, float maxX,
                   float maxZ, uint32_t verticesPerTuft);

private:
    int  lastTufts_ = 0; // zuletzt im Bild gezeichnete Büschel (Statistik)
    void uploadSlot(const VulkanContext& ctx, int frameSlot); // neuer Stand: in den Puffer dieses Slots laden

    VkPipeline              pipeline_ = VK_NULL_HANDLE;
    GrassData     data_;
    uint64_t      version_ = 0;                        // zählt setData hoch
    DynamicBuffer instances_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer      slotBuffer_[DynamicBuffer::kMaxSlots] = {};
    uint64_t      slotVersion_[DynamicBuffer::kMaxSlots] = {}; // welcher Stand im Puffer des Slots liegt
};
