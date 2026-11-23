#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>

#include "renderer/vulkan/Buffer.h"
#include "renderer/MeshData.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Mesh in GPU memory
struct GpuMesh {
    GpuBuffer vertexBuffer;
    GpuBuffer indexBuffer;
    GpuBuffer extraBuffer; // MeshData::extra4 (water only), binding 1
    uint32_t  indexCount = 0;
};

// Vertex input description for pipelines that draw meshes
VertexInputDesc meshVertexInput();
// Plus a second stream with 4 values per vertex (location 3) – water: river coordinates
VertexInputDesc waterVertexInput();

GpuMesh uploadMesh(const VulkanContext& ctx, const MeshData& data);
void    destroyMesh(VkDevice device, GpuMesh& mesh);
void    drawMesh(VkCommandBuffer cmd, const GpuMesh& mesh);
