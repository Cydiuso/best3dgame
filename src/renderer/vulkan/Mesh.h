#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "renderer/vulkan/Buffer.h"
#include "renderer/MeshData.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Mesh im GPU-Speicher
struct GpuMesh {
    GpuBuffer vertexBuffer;
    GpuBuffer indexBuffer;
    GpuBuffer extraBuffer; // MeshData::extra4 (nur Wasser), Binding 1
    uint32_t  indexCount = 0;
};

// Vertex-Input-Beschreibung für Pipelines, die Meshes zeichnen
VertexInputDesc meshVertexInput();
// Dazu ein zweiter Strom mit 4 Werten je Vertex (location 3) – Wasser: Flusskoordinaten
VertexInputDesc waterVertexInput();

GpuMesh uploadMesh(const VulkanContext& ctx, const MeshData& data);
void    destroyMesh(VkDevice device, GpuMesh& mesh);
void    drawMesh(VkCommandBuffer cmd, const GpuMesh& mesh);
