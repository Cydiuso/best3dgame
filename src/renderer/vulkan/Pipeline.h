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
    // Ausgeschnittenes (Laub) mit Tiefen-Vorabdurchgang zeichnen (GraphicsPipelineDesc::depthEqual, TreeRenderer).
    // Immer an, außer zum Messen (--prepass 0): Radeon 890M im Vollbild -2 ms, Adreno 750 Bäume 16 -> 7 ms
    bool                  depthPrepass = false;
    // Grobe Schattierung erlaubt (Renderer: Einstellung an und VulkanContext::shadingRateSupported): Pipelines mit
    // GraphicsPipelineDesc::coarseShading lassen den Fragment-Shader dann je 2x2 Pixel einmal laufen
    bool                  coarseShading = false;
    // Schlanker Ablauf für Handy-GPUs (Renderer::mobilePath): dort zählen Dreiecke doppelt, daher z. B. echte Bäume nur
    // bis 70 m (TreeRenderer). Der PC-Ablauf bleibt davon unberührt
    bool                  mobile = false;
};

struct GraphicsPipelineDesc {
    std::span<const uint32_t> vertexSpirv;   // per glslc -mfmt=num einkompiliert
    std::span<const uint32_t> fragmentSpirv; // leer = ohne Fragment-Shader (nur Tiefe)
    VkPipelineLayout          layout = VK_NULL_HANDLE;
    TargetFormat              target;
    VertexInputDesc           vertexInput;
    bool                      depthTest = false;
    bool                      depthWrite = false;
    // Tiefen-Vorabdurchgang für Ausgeschnittenes (Laub): erst nur die Tiefe schreiben (colorWrite = false, billiger
    // Shader mit discard), dann die Farbe nur dort, wo die Tiefe genau passt (depthEqual, Shader ohne discard).
    // So läuft der teure Shader je Pixel einmal statt für jede der übereinanderliegenden Karten – mit discard kann
    // die GPU verdeckte Pixel nicht vorab verwerfen (auf Handy-GPUs gar nicht)
    bool                      colorWrite = true;
    bool                      depthEqual = false;
    // Fragment-Shader je 2x2 Pixel einmal (nur wenn target.coarseShading): Dreieckskanten und Tiefentest bleiben in
    // voller Auflösung, nur Licht und Textur werden gröber gerechnet – auf dichten Handy-Displays kaum zu sehen. Für
    // Flächen ohne discard (Gelände, Kleinkram) und für das Laub nach dem Tiefen-Vorabdurchgang (der hat die Umrisse
    // schon in voller Auflösung festgelegt). Gras nur im schlanken Handy-Ablauf (ein Vorabdurchgang lohnte dort nicht)
    bool                      coarseShading = false;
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
    // Spezialisierungskonstante 2 von Vertex- und Fragment-Shader (int): Variante desselben Shaders, bei der ganze Zweige beim
    // Anlegen der Pipeline wegfallen (Gelände: kTerrainZone). Nötig, weil Handy-GPUs Verzweigungen je Pixel oft
    // "flach" rechnen – beide Seiten immer, auch die teure, die fast nie gilt
    int32_t                   shaderVariant = 0;
};

// Dreiecksliste (Culling nach desc.cullMode, sonst keins), Viewport/Scissor dynamisch, Dynamic Rendering
VkPipeline createGraphicsPipeline(VkDevice device, const GraphicsPipelineDesc& desc);
