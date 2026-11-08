#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

// Layout mit einem Push-Constant-Bereich für Vertex- und Fragment-Shader
VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes);

// Aufbau der Vertex-Buffer (leer = kein Vertex-Buffer, Geometrie entsteht im Shader)
struct VertexInputDesc {
    std::span<const VkVertexInputBindingDescription>   bindings;
    std::span<const VkVertexInputAttributeDescription> attributes;
};

struct GraphicsPipelineDesc {
    std::span<const uint32_t> vertexSpirv;   // per glslc -mfmt=num einkompiliert
    std::span<const uint32_t> fragmentSpirv;
    VkPipelineLayout          layout = VK_NULL_HANDLE;
    VkFormat                  colorFormat = VK_FORMAT_UNDEFINED;
    VkFormat                  depthFormat = VK_FORMAT_UNDEFINED; // muss zum Rendering passen, auch ohne Tiefentest
    VertexInputDesc           vertexInput;
    bool                      depthTest = false;
    bool                      depthWrite = false;
    bool                      alphaBlend = false;
};

// Dreiecksliste ohne Culling, Viewport/Scissor dynamisch, Dynamic Rendering
VkPipeline createGraphicsPipeline(VkDevice device, const GraphicsPipelineDesc& desc);
