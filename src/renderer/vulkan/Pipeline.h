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

// Wie die Sonne Schatten wirft: Shader-Variante (*.inc ohne, *.sm.inc Shadow Maps, *.rt.inc Raytracing)
enum class ShadowMode : uint8_t { Off, Map, Ray };

// Wählt die Shader-Variante passend zum Schattenmodus
inline std::span<const uint32_t> shaderFor(ShadowMode mode, std::span<const uint32_t> off,
                                           std::span<const uint32_t> map, std::span<const uint32_t> ray) {
    return mode == ShadowMode::Ray ? ray : mode == ShadowMode::Map ? map : off;
}

// Formate und Abtastrate des Ziels, in das gezeichnet wird (müssen zum Dynamic Rendering passen)
struct TargetFormat {
    VkFormat              color = VK_FORMAT_UNDEFINED; // UNDEFINED = kein Farbziel (nur Tiefe, z. B. Shadow Maps)
    VkFormat              depth = VK_FORMAT_UNDEFINED; // auch ohne Tiefentest anzugeben
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT;
    ShadowMode            shadows = ShadowMode::Off;
    // Shaderdetail "einfach" (schwache GPUs, Handy): Spezialisierungskonstante 1 (kSimpleShading in common.glsl) in
    // Vertex- und Fragment-Shader – teure Feinheiten fallen beim Anlegen der Pipeline weg, ohne eigene Shader-Varianten
    bool                  simpleShading = false;
};

struct GraphicsPipelineDesc {
    std::span<const uint32_t> vertexSpirv;   // per glslc -mfmt=num einkompiliert
    std::span<const uint32_t> fragmentSpirv; // leer = ohne Fragment-Shader (nur Tiefe)
    VkPipelineLayout          layout = VK_NULL_HANDLE;
    TargetFormat              target;
    VertexInputDesc           vertexInput;
    bool                      depthTest = false;
    bool                      depthWrite = false;
    bool                      alphaBlend = false;
    // Mit alphaBlend: Farbe ist schon mit Alpha multipliziert (Ziel = Farbe + Ziel * (1 - Alpha)). Erlaubt in einem
    // Draw abdeckende und leuchtende Teile: Alpha 0 addiert die Farbe nur noch (Glühen)
    bool                      premultipliedAlpha = false;
    // Mit alphaBlend: Alpha ist die Durchlässigkeit (Ziel = Farbe + Ziel * Alpha) – für vorab gerechnete Schichten
    // wie die Wolken, die das Dahinterliegende abschwächen und eigenes Licht hinzufügen
    bool                      transmittanceBlend = false;
    // Bei MSAA: Alpha bestimmt, wie viele Abtastpunkte ein Fragment abdeckt (weiche Kanten bei ausgeschnittener
    // Geometrie wie Grashalmen). Der Fragment-Shader erfährt über die Spezialisierungskonstante 0, ob das aktiv ist.
    bool                      alphaToCoverage = false;
    // Tiefenversatz beim Zeichnen (Shadow Maps: Schattenwerfer etwas von der Sonne weg, gegen Streifen)
    float                     depthBiasConstant = 0.0f;
    float                     depthBiasSlope = 0.0f;
    // Rückseiten weglassen (Gegen den Uhrzeigersinn = Vorderseite). Standard aus: die meisten Meshes sind von beiden
    // Seiten zu sehen und drehen die Normale im Shader um. Mit Culling: Umrisslinien als "Inverted Hull" (toon.vert)
    VkCullModeFlags           cullMode = VK_CULL_MODE_NONE;
};

// Dreiecksliste (Culling nach desc.cullMode, sonst keins), Viewport/Scissor dynamisch, Dynamic Rendering
VkPipeline createGraphicsPipeline(VkDevice device, const GraphicsPipelineDesc& desc);
