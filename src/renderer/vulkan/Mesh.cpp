#include "renderer/vulkan/Mesh.h"

#include <cstddef>
#include <span>

VertexInputDesc meshVertexInput() {
    static const VkVertexInputBindingDescription bindings[] = {
        {.binding = 0, .stride = (uint32_t)sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    };
    static const VkVertexInputAttributeDescription attributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, position)},
        {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, normal)},
        {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, color)},
    };
    return {bindings, attributes};
}

VertexInputDesc waterVertexInput() {
    static const VkVertexInputBindingDescription bindings[] = {
        {.binding = 0, .stride = (uint32_t)sizeof(Vertex), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
        {.binding = 1, .stride = 4 * sizeof(float), .inputRate = VK_VERTEX_INPUT_RATE_VERTEX},
    };
    static const VkVertexInputAttributeDescription attributes[] = {
        {.location = 0, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, position)},
        {.location = 1, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, normal)},
        {.location = 2, .binding = 0, .format = VK_FORMAT_R32G32B32_SFLOAT, .offset = (uint32_t)offsetof(Vertex, color)},
        {.location = 3, .binding = 1, .format = VK_FORMAT_R32G32B32A32_SFLOAT, .offset = 0},
    };
    return {bindings, attributes};
}

GpuMesh uploadMesh(const VulkanContext& ctx, const MeshData& data) {
    GpuMesh mesh;
    if (data.indices.empty()) return mesh;
    mesh.vertexBuffer = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(data.vertices)));
    mesh.indexBuffer = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_INDEX_BUFFER_BIT, std::as_bytes(std::span(data.indices)));
    if (!data.extra4.empty())
        mesh.extraBuffer = createDeviceLocalBuffer(ctx, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, std::as_bytes(std::span(data.extra4)));
    mesh.indexCount = (uint32_t)data.indices.size();
    return mesh;
}

void destroyMesh(VkDevice device, GpuMesh& mesh) {
    destroyBuffer(device, mesh.vertexBuffer);
    destroyBuffer(device, mesh.indexBuffer);
    destroyBuffer(device, mesh.extraBuffer);
    mesh.indexCount = 0;
}

void drawMesh(VkCommandBuffer cmd, const GpuMesh& mesh) {
    if (mesh.indexCount == 0) return;
    const VkDeviceSize offset = 0;
    vkCmdBindVertexBuffers(cmd, 0, 1, &mesh.vertexBuffer.buffer, &offset);
    if (mesh.extraBuffer.buffer) vkCmdBindVertexBuffers(cmd, 1, 1, &mesh.extraBuffer.buffer, &offset);
    vkCmdBindIndexBuffer(cmd, mesh.indexBuffer.buffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, mesh.indexCount, 1, 0, 0, 0);
}
