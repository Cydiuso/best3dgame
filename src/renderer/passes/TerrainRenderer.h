#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <vector>

#include "math/Math.h"
#include "renderer/TerrainData.h"
#include "renderer/passes/TerrainTextures.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;
struct Frustum;

// Wofür ausgewählt wird (je Durchgang ein eigener Instanzpuffer, da beide im selben Frame aufgezeichnet werden)
// Mirror: planare Spiegelung (PlanarReflection), Kamera unter der Wasserfläche
enum class TerrainPass : uint8_t { Main, Probe, Mirror, Count };

// Zeichnet das Gelände bis zum Horizont nach dem CDLOD-Verfahren ("Continuous Distance-Dependent Level of Detail"):
//
// - Die Welt ist ein Quadtree; jeder gezeichnete Knoten ist dasselbe kleine Gitterstück (kPatch × kPatch Quadrate),
//   nur unterschiedlich groß. Nahe der Kamera kleine Knoten (64 m, alle 2 m ein Punkt), weit weg große (bis 16 km).
//   Die CPU wählt pro Frame die Knoten (einige hundert, mit Sichtkegel-Test über die Höhe min/max je Knoten).
// - Die Höhe liest der Vertex-Shader selbst aus zwei Gittern im GPU-Speicher (terrain.vert): fein im Tal, grob
//   für die Berge. Die Normale liest der Fragment-Shader je Pixel aus zwei Normalen-Gittern (terrain.frag): so zeigt
//   die Beleuchtung Rippen und Rinnen auch dort, wo die Eckpunkte in der Ferne weit auseinanderliegen.
// - Gegen Risse und Springen: Gegen Ende seines Bereichs zieht jeder Knoten seine Zwischenpunkte stufenlos auf das
//   Raster der nächsten, groberen Stufe ("Morphen"). An der Grenze passen beide Stufen dann genau aufeinander.
//
// Leistung: ein Draw pro Durchgang (instanziert), insgesamt einige 100 000 Dreiecke bis zum Horizont.
class TerrainRenderer {
public:
    static constexpr int   kPatch = 32;        // Quadrate je Kante eines Knotens
    static constexpr float kLeafSize = 64.0f;  // m, kleinster Knoten (alle 2 m ein Punkt)
    static constexpr int   kLevels = 9;        // 64 m .. 16384 m
    static constexpr float kLodRange = 384.0f; // m, so weit reicht Stufe 0; jede Stufe doppelt so weit

    void init(const VulkanContext& ctx); // Bodentexturen backen, Descriptor-Set-Layout (Set 2: Gitter, Texturen)
    void destroy(VkDevice device);
    VkDescriptorSetLayout setLayout() const { return setLayout_; }
    // Set 2 mit den Gittern (auch für die Gelände-Schattenkarte); VK_NULL_HANDLE, solange kein Gelände geladen ist
    VkDescriptorSet descriptorSet() const { return data_[0].buffer ? set_ : VK_NULL_HANDLE; }
    float           maxHeight() const; // höchster Punkt des Geländes (m)

    void createPipelines(VkDevice device, VkPipelineLayout layout, const TargetFormat& target);
    void destroyPipelines(VkDevice device);

    void upload(const VulkanContext& ctx, const TerrainData& data);

    // Knoten für eine Kamera auswählen und zeichnen. frustum = nullptr: alle Richtungen (Probe);
    // maxDistance begrenzt, wie weit gezeichnet wird. Erwartet gesetzte SceneConstants und Sets 0/1.
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, VkPipelineLayout layout, int frameSlot,
                TerrainPass pass, const Vec3& camera, const Frustum* frustum, float maxDistance);

    int lastNodeCount() const { return lastNodes_; }

private:
    // Muss zu den Instanz-Eingängen von terrain.vert passen
    struct Node {
        float x, z;  // Ecke mit kleinstem x/z (m)
        float size;  // Kantenlänge (m)
        float level; // Stufe 0..kLevels-1 (bestimmt den Morph-Bereich)
    };

    void  select(int level, int ix, int iz, const Vec3& camera, const Frustum* frustum, float maxDistance);
    float rangeOf(int level) const { return kLodRange * (float)(1 << level); }
    // Höhe min/max eines Knotens (aus der Pyramide)
    struct Range {
        float lo, hi;
    };
    Range minMax(int level, int ix, int iz) const;

    VkDescriptorSetLayout setLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      pool_ = VK_NULL_HANDLE;
    VkDescriptorSet       set_ = VK_NULL_HANDLE;
    VkPipeline            pipeline_ = VK_NULL_HANDLE;

    static constexpr uint32_t kBuffers = 7; // Set 2: Höhen, Infos, Normalen, Stammfüße (TerrainData, shaders/terrain.glsl)
    GpuBuffer data_[kBuffers];
    TerrainTextures textures_; // Bindings kBuffers, kBuffers + 1
    GpuBuffer patchVertices_, patchIndices_;
    uint32_t  patchIndexCount_ = 0;
    std::array<DynamicBuffer, (size_t)TerrainPass::Count> instances_{
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}};

    // Höhe min/max je Knoten, Stufe 0 (64 m) bis kLevels-1; Stufe l hat (256 >> l)² Knoten
    std::array<std::vector<Range>, kLevels> minMax_;
    std::vector<Node> nodes_;
    int               lastNodes_ = 0;
};
