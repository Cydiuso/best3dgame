#pragma once

#include <vulkan/vulkan.h>

#include <span>
#include <vector>

#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/Frustum.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/vulkan/Pipeline.h"

class VulkanContext;

// Wasser in Weltkoordinaten und die Spielerfiguren (Gelände: TerrainRenderer, Bäume: TreeRenderer).
class WorldRenderer {
public:
    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt.
    // waterLayout: wie sceneLayout, dazu Set 1 = SceneCopy (Spiegelungen im Bildraum)
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, VkPipelineLayout waterLayout,
                         const TargetFormat& target);
    // Figuren ins Tiefenbild der Sonne (nur Tiefe, ohne MSAA); layout ohne Descriptor-Sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // alles, auch die Meshes

    // Ersetzt das Wasser-Mesh (wartet vorher auf die GPU)
    // surfaces: je Gewässer Kugel und Spiegel (Terrain::buildWaterMesh), der Teich zuerst
    void upload(const VulkanContext& ctx, const MeshData& water, std::span<const WaterSurface> surfaces);

    // Erwartet gesetzte SceneConstants. Wasser ist durchsichtig und kommt nach allem Undurchsichtigen.
    void recordWater(VkCommandBuffer cmd) const;    // Set 1 (SceneCopy) muss gebunden sein; danach die Wasserfälle

    // Vorhänge der Wasserfälle (Terrain::buildWaterfallMesh): ein festes Mesh, beim Laden einmal hochgeladen (wartet auf
    // die GPU); recordWater zeichnet sie nach dem Wasser (durchsichtig, waterfall.frag)
    void uploadWaterfalls(const VulkanContext& ctx, const MeshData& mesh);

    // Liegt ein Gewässer im Sichtkegel? Sonst kann der Renderer sich die Szenenkopie für die Spiegelung sparen.
    bool waterVisible(const Frustum& frustum) const;
    // Ebenes Gewässer für die planare Spiegelung: das sichtbare, das im Bild am größten erscheint (Radius durch
    // Abstand); nullptr = keins im Bild
    const WaterSurface* mirrorSurface(const Frustum& frustum, const Vec3& camera) const;
    // Der Teich am Start (Reflection Probe, nasser Uferstreifen); Radius 0 = keiner
    WaterSurface pond() const { return surfaces_.empty() ? WaterSurface{} : surfaces_.front(); }

    // Jedes Frame neu erzeugte Spielerfiguren in Weltkoordinaten (Material im Rotkanal, siehe character.frag):
    // einmal pro Frame hochladen, dann beliebig oft zeichnen – fürs Bild bzw. (shadow) ins Tiefenbild der Sonne,
    // dort nur die ersten indexCount Indizes (dahinter z. B. die Axt vor der eigenen Kamera)
    void uploadDynamicObjects(const VulkanContext& ctx, int frameSlot, const MeshData& mesh);
    void recordDynamicObjects(VkCommandBuffer cmd, bool shadow = false, size_t indexCount = SIZE_MAX) const;

    // Figuren im Anime-Stil (Cel-Shading, Umrisslinien; Material im Rotkanal, siehe toon.frag): wie oben, aber mit
    // Rückseiten-Culling – die Umrisslinie ist eine nach außen geschobene, umgedreht gewickelte Kopie (toon.vert).
    // Im Tiefenbild der Sonne ohne Culling (dieselbe Schattenpipeline wie die übrigen Figuren).
    void uploadToonObjects(const VulkanContext& ctx, int frameSlot, const MeshData& mesh);
    void recordToonObjects(VkCommandBuffer cmd, bool shadow = false) const;

    // Kleinkram der Landschaft (Steine, Farne, Äste, Schilf; PropModels.cpp): ein festes Mesh, beim Laden einmal
    // hochgeladen (wartet auf die GPU); Pflanzen schwingen im Wind (props.vert). Die Dreiecke werden beim Hochladen
    // nach Zellen (kPropCell) sortiert, gezeichnet werden nur die Zellen im Sichtkegel frustum (nullptr = alle) –
    // sonst ginge das ganze Mesh durch jeden Durchgang, auch hinter der Kamera und in jede Schattenkaskade
    // (Handy-GPUs verarbeiten jedes Dreieck zweimal: dort der größte unnötige Posten)
    static constexpr float kPropCell = 32.0f; // m
    void uploadProps(const VulkanContext& ctx, const MeshData& mesh);
    int  propTriangles() const { return propTriangles_; } // zuletzt im Hauptbild gezeichnet
    void recordProps(VkCommandBuffer cmd, const Frustum* frustum, bool shadow = false); // Kleinkram und Bauteile
    // Bauteile der Verteidigung (models/BuildingModels.h): wie der Kleinkram, aber bei jeder Änderung neu (wartet auf
    // die GPU – Bauen ist selten genug)
    void uploadBuildings(const VulkanContext& ctx, const MeshData& mesh);

private:
    void destroyMeshes(VkDevice device);

    VkPipeline waterPipeline_ = VK_NULL_HANDLE;
    VkPipeline waterfallPipeline_ = VK_NULL_HANDLE;
    VkPipeline characterPipeline_ = VK_NULL_HANDLE;
    VkPipeline characterShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline toonPipeline_ = VK_NULL_HANDLE;
    VkPipeline propsPipeline_ = VK_NULL_HANDLE;
    VkPipeline propsShadowPipeline_ = VK_NULL_HANDLE;

    GpuMesh water_;
    GpuMesh waterfalls_;
    GpuMesh props_;
    struct PropCell { // Indexbereich der Dreiecke einer Zelle und ihr Quader (m, mit Rand für den Wind)
        uint32_t firstIndex = 0, indexCount = 0;
        Vec3     lo, hi;
    };
    std::vector<PropCell> propCells_;
    int                   propTriangles_ = 0;
    GpuMesh buildings_;
    std::vector<WaterSurface> surfaces_; // je Gewässer Kugel und Spiegel

    DynamicBuffer dynamicVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer dynamicIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VkBuffer      dynamicVertexBuffer_ = VK_NULL_HANDLE; // dieses Frames (uploadDynamicObjects)
    VkBuffer      dynamicIndexBuffer_ = VK_NULL_HANDLE;
    uint32_t      dynamicIndexCount_ = 0;

    DynamicBuffer toonVertices_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    DynamicBuffer toonIndices_{VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
    VkBuffer      toonVertexBuffer_ = VK_NULL_HANDLE;
    VkBuffer      toonIndexBuffer_ = VK_NULL_HANDLE;
    uint32_t      toonIndexCount_ = 0;
};
