#pragma once

#include <vulkan/vulkan.h>

#include "renderer/DynamicBuffer.h"
#include "renderer/Frustum.h"
#include "renderer/Mesh.h"
#include "renderer/Pipeline.h"

class VulkanContext;

// Statische Welt: Gelände und Wasser in Weltkoordinaten, dazu die Spielerfiguren (Bäume: TreeRenderer).
class WorldRenderer {
public:
    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt.
    // waterLayout: wie sceneLayout, dazu Set 1 = SceneCopy (Spiegelungen im Bildraum)
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, VkPipelineLayout waterLayout,
                         const TargetFormat& target);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // alles, auch die Meshes

    // Ersetzt die Meshes der Welt (wartet vorher auf die GPU)
    void upload(const VulkanContext& ctx, const MeshData& terrain, const MeshData& water);

    // Erwarten gesetzte SceneConstants. Wasser ist durchsichtig und kommt nach allem Undurchsichtigen.
    void recordOpaque(VkCommandBuffer cmd) const; // Gelände
    void recordWater(VkCommandBuffer cmd) const;    // Set 1 (SceneCopy) muss gebunden sein

    // Liegt das Wasser im Sichtkegel? Sonst kann der Renderer sich die Szenenkopie für die Spiegelung sparen.
    bool waterVisible(const Frustum& frustum) const;
    // Umschließende Kugel des Wassers (Radius 0 = kein Wasser), z. B. für die Reflection Probe
    Vec3  waterCenter() const { return waterCenter_; }
    float waterRadius() const { return waterRadius_; }

    // Jedes Frame neu erzeugte Spielerfiguren in Weltkoordinaten (Material im Rotkanal, siehe character.frag)
    void recordDynamicObjects(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const MeshData& mesh);

private:
    void destroyMeshes(VkDevice device);

    VkPipeline terrainPipeline_ = VK_NULL_HANDLE;
    VkPipeline waterPipeline_ = VK_NULL_HANDLE;
    VkPipeline characterPipeline_ = VK_NULL_HANDLE;

    GpuMesh terrain_;
    GpuMesh water_;
    Vec3    waterCenter_;     // umschließende Kugel des Wasser-Meshes (m)
    float   waterRadius_ = 0; // 0 = kein Wasser

    DynamicBuffer dynamicVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer dynamicIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
};
