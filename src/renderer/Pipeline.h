#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>

// Layout mit einem Push-Constant-Bereich für Vertex- und Fragment-Shader und optional einem Descriptor-Set (Set 0)
VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes,
                                      VkDescriptorSetLayout setLayout = VK_NULL_HANDLE);
// Wie oben, mit mehreren Descriptor-Sets (Set i = setLayouts[i]; keines darf VK_NULL_HANDLE sein)
VkPipelineLayout createPipelineLayout(VkDevice device, uint32_t pushConstantBytes,
                                      std::span<const VkDescriptorSetLayout> setLayouts);

// Aufbau der Vertex-Buffer (leer = kein Vertex-Buffer, Geometrie entsteht im Shader)
struct VertexInputDesc {
    std::span<const VkVertexInputBindingDescription>   bindings;
    std::span<const VkVertexInputAttributeDescription> attributes;
};

// Formate und Abtastrate des Ziels, in das gezeichnet wird (müssen zum Dynamic Rendering passen)
struct TargetFormat {
    VkFormat              color = VK_FORMAT_UNDEFINED;
    VkFormat              depth = VK_FORMAT_UNDEFINED; // auch ohne Tiefentest anzugeben
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    bool                  rayShadows = false; // Fragment-Shader-Variante mit Raytracing-Schatten (*.rt.inc) wählen
};

struct GraphicsPipelineDesc {
    std::span<const uint32_t> vertexSpirv;   // per glslc -mfmt=num einkompiliert
    std::span<const uint32_t> fragmentSpirv;
    VkPipelineLayout          layout = VK_NULL_HANDLE;
    TargetFormat              target;
    VertexInputDesc           vertexInput;
    bool                      depthTest = false;
    bool                      depthWrite = false;
    bool                      alphaBlend = false;
    // Bei MSAA: Alpha bestimmt, wie viele Abtastpunkte ein Fragment abdeckt (weiche Kanten bei ausgeschnittener
    // Geometrie wie Grashalmen). Der Fragment-Shader erfährt über die Spezialisierungskonstante 0, ob das aktiv ist.
    bool                      alphaToCoverage = false;
};

// Dreiecksliste ohne Culling, Viewport/Scissor dynamisch, Dynamic Rendering
VkPipeline createGraphicsPipeline(VkDevice device, const GraphicsPipelineDesc& desc);
