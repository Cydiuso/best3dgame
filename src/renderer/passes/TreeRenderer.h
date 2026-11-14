#pragma once

#include <vulkan/vulkan.h>

#include <vector>

#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/TreeData.h"

class VulkanContext;

// Wofür die Bäume gezeichnet werden. Jeder Durchgang hat einen eigenen Instanz-Buffer, damit spätere Durchgänge
// desselben Frames ihn nicht überschreiben (je Durchgang höchstens ein Aufruf pro Frame).
enum class TreePass : uint8_t { Main, Probe, Shadow0, Shadow1, Shadow2, Count };

// Zeichnet die Bäume instanziert: pro Frame werden die sichtbaren Bäume bestimmt (Sichtkegel, Entfernung),
// einer Detailstufe zugeordnet (im Übergangsbereich beiden, mit Überblendung) und je Modell, Stufe und Teil
// (ganzer Baum, gekippter Baum über dem Stumpf, Stumpf allein) mit einem Aufruf gezeichnet – erst das Laub,
// dann die Rinde.
class TreeRenderer {
public:
    static constexpr float kLodDistance = 45.0f;  // m, Mitte des Übergangs nah -> fern
    static constexpr float kLodBand = 8.0f;       // m, Breite des Übergangs
    static constexpr float kMaxDistance = 340.0f; // m, dahinter liegt alles im Nebel

    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt.
    // Mit MSAA bekommt das Laub per Alpha-to-Coverage weiche Kanten.
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    // Nur Tiefe für die Shadow Maps (ohne Farbziel, ohne MSAA, mit Tiefenversatz); layout ohne Descriptor-Sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // alles, auch die Modelle

    // Ersetzt Modelle und Bäume (wartet vorher auf die GPU)
    void upload(const VulkanContext& ctx, const TreeData& data);

    size_t treeCount() const { return trees_.size(); }

    // Erwartet gesetzte SceneConstants. motions: Bäume, die gerade gefällt werden, gefällt sind oder nachwachsen.
    // cameraPosition wählt die Detailstufe (für Schatten die der Spielkamera, damit sie zum Bild passen).
    // Shadow-Durchgänge zeichnen mit den Tiefen-Pipelines.
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Mat4& viewProj,
                const Vec3& cameraPosition, const TreeMotionTable& motions, TreePass pass = TreePass::Main,
                float maxDistance = kMaxDistance);
    // Fußpunkt eines Baums (m), z. B. um zu prüfen, ob ein bewegter Baum am Teich steht
    Vec3 treePosition(size_t tree) const { return {trees_[tree].x, trees_[tree].y, trees_[tree].z}; }

    // Zuletzt gezeichnete Bäume je Stufe (für Statistiken)
    int lastDrawn(int lod) const { return drawn_[lod]; }

private:
    VkPipeline barkPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafPipeline_ = VK_NULL_HANDLE;
    VkPipeline barkShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafShadowPipeline_ = VK_NULL_HANDLE;
    GpuMesh    mesh_;

    std::vector<TreeModelRanges>           models_;
    std::vector<TreePlacement>             trees_;
    std::vector<std::vector<TreeInstance>> buckets_;   // je Modell, Stufe und Teil, wiederverwendet
    std::vector<TreeInstance>              instances_; // alle Eimer hintereinander
    DynamicBuffer instanceBuffers_[(size_t)TreePass::Count] = {
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}};
    int                                    drawn_[kTreeLodCount] = {};
};
