#pragma once

#include <vulkan/vulkan.h>

#include "renderer/DynamicBuffer.h"
#include "renderer/Mesh.h"

class VulkanContext;

// Statische Welt: Gelände, Objekte (Bäume) und Wasser, alle in Weltkoordinaten.
class WorldRenderer {
public:
    void init(VkDevice device, VkPipelineLayout sceneLayout, VkFormat colorFormat, VkFormat depthFormat);
    void destroy(VkDevice device);

    // Ersetzt die Meshes der Welt (wartet vorher auf die GPU)
    void upload(const VulkanContext& ctx, const MeshData& terrain, const MeshData& objects, const MeshData& water);

    // Erwarten gesetzte SceneConstants. Wasser ist durchsichtig und kommt nach allem Undurchsichtigen.
    void recordOpaque(VkCommandBuffer cmd) const; // Gelände und Bäume
    void recordWater(VkCommandBuffer cmd) const;

    // Jedes Frame neu erzeugte Objekte in Weltkoordinaten (z. B. andere Spieler), wie Bäume schattiert
    void recordDynamicObjects(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const MeshData& mesh);

private:
    void destroyMeshes(VkDevice device);

    VkPipeline terrainPipeline_ = VK_NULL_HANDLE;
    VkPipeline objectPipeline_ = VK_NULL_HANDLE;
    VkPipeline waterPipeline_ = VK_NULL_HANDLE;

    GpuMesh terrain_;
    GpuMesh objects_;
    GpuMesh water_;

    DynamicBuffer dynamicVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer dynamicIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
};
