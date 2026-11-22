#pragma once

#include <vulkan/vulkan.h>

#include <vector>

#include "renderer/vulkan/DynamicBuffer.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/TreeData.h"

class VulkanContext;

// Wofür die Bäume gezeichnet werden. Jeder Durchgang hat einen eigenen Instanz-Buffer, damit spätere Durchgänge
// desselben Frames ihn nicht überschreiben (je Durchgang höchstens ein Aufruf pro Frame).
// Die Weitsicht-Kaskade der Shadow Maps zeichnet keine echten Bäume (recordFarShadow), daher nur drei Shadow-Durchgänge.
// Mirror: planare Spiegelung (wie Main, aus der gespiegelten Kamera)
enum class TreePass : uint8_t { Main, Probe, Mirror, Shadow0, Shadow1, Shadow2, Count };

// Zeichnet die Bäume instanziert: pro Frame werden die sichtbaren Bäume bestimmt (Sichtkegel, Entfernung),
// einer Detailstufe zugeordnet (im Übergangsbereich beiden, mit Überblendung) und je Modell, Stufe und Teil
// (ganzer Baum, gekippter Baum über dem Stumpf, Stumpf allein) mit einem Aufruf gezeichnet – erst das Laub,
// dann die Rinde. Gesucht wird nur in den Rasterzellen (kCell) um die Kamera: das Tal hat zehntausende Bäume.
//
// Ferne Bäume (ab kFarStart, bis über das Tal hinaus) sind nur noch ein Bild: ein aufrechtes Viereck mit Umriss
// (treefar.vert/.frag). Alle Bäume liegen dafür fest im GPU-Speicher, ein Draw für alle; der Shader verwirft nahe,
// und je Frame kommt nur ein Byte je Baum dazu (gefällt/fällt/wächst: nicht als Bild zeichnen). Zwischen
// kFarStart und kMaxDistance blenden echter Baum und Bild mit einem Rastermuster ineinander über.
class TreeRenderer {
public:
    static constexpr float kLodDistance = 45.0f;  // m, Mitte des Übergangs nah -> fern
    static constexpr float kLodBand = 8.0f;       // m, Breite des Übergangs
    // Shaderdetail "einfach": die volle Stufe nur bis 28 m. Ein naher Baum hat 5 000-12 000 Dreiecke, ein ferner
    // 1 300-2 500 – die ~37 nahen Bäume im Wald waren 300 000 der 500 000 Baumdreiecke
    static constexpr float kSimpleLodDistance = 28.0f;
    static constexpr float kMaxDistance = 340.0f; // m, so weit echte Bäume (davor ab kFarStart ausgeblendet)
    static constexpr float kFarStart = 300.0f;    // m, ab hier ferne Bäume als Bild (treefar.vert)
    // Shaderdetail "einfach" (TargetFormat::simpleShading): Bild schon ab 120 m. Echte Bäume kosten auf Handy-GPUs vor
    // allem Geometrie (Adreno 750: ~18 ms bis 300 m im Wald, fast unabhängig von der Auflösung); treefar.vert ebenso
    static constexpr float kSimpleFarStart = 120.0f;
    static constexpr float kSimpleMaxDistance = 160.0f;
    // Schlanker Ablauf für Handy-GPUs (TargetFormat::mobile): Bild schon ab 70 m (treefar.vert kTreeVariant 1) – halbiert
    // dort die Baumdreiecke noch einmal
    static constexpr float kMobileFarStart = 70.0f;
    static constexpr float kMobileMaxDistance = 100.0f;
    static constexpr float kCell = 64.0f;         // m, Rasterzelle für die Suche

    // Pipelines hängen vom Ziel ab (z. B. MSAA-Stufe) und werden bei dessen Wechsel neu erzeugt.
    // Mit MSAA bekommt das Laub per Alpha-to-Coverage weiche Kanten.
    void createPipelines(VkDevice device, VkPipelineLayout sceneLayout, const TargetFormat& target);
    // Einmal je Frame vor recordFar/recordFarShadow: welche Bäume gerade bewegt werden (die nicht als Bild/Form)
    void prepareFar(const VulkanContext& ctx, int frameSlot, const TreeMotionTable& motions);
    // Ferne Bäume als Bild (ein Draw für alle). Erwartet gesetzte SceneConstants und Sets 0/1.
    void recordFar(VkCommandBuffer cmd) const;
    // Alle Bäume als einfache Formen ins Tiefenbild der Weitsicht-Kaskade (treefarshadow.*, ein Draw)
    void recordFarShadow(VkCommandBuffer cmd) const;
    // Nur Tiefe für die Shadow Maps (ohne Farbziel, ohne MSAA, mit Tiefenversatz); layout ohne Descriptor-Sets
    void createShadowPipelines(VkDevice device, VkPipelineLayout layout, VkFormat depthFormat);
    void destroyPipelines(VkDevice device);
    void destroy(VkDevice device); // alles, auch die Modelle

    // Ersetzt Modelle und Bäume (wartet vorher auf die GPU)
    void upload(const VulkanContext& ctx, const TreeData& data);
    // Nur die Aufstellungen neu (gleiche Modelle wie beim letzten upload): Raster und ferne Bäume, ohne den Mesh
    void setPlacements(const VulkanContext& ctx, std::span<const TreePlacement> trees);

    size_t treeCount() const { return trees_.size(); }

    // Erwartet gesetzte SceneConstants. motions: Bäume, die gerade gefällt werden, gefällt sind oder nachwachsen.
    // cameraPosition wählt die Detailstufe (für Schatten die der Spielkamera, damit sie zum Bild passen).
    // Shadow-Durchgänge zeichnen mit den Tiefen-Pipelines.
    void record(const VulkanContext& ctx, VkCommandBuffer cmd, int frameSlot, const Mat4& viewProj,
                const Vec3& cameraPosition, const TreeMotionTable& motions, TreePass pass = TreePass::Main,
                float maxDistance = kMaxDistance);
    // Fußpunkt eines Baums (m), z. B. um zu prüfen, ob ein bewegter Baum am Teich steht
    Vec3 treePosition(size_t tree) const { return {trees_[tree].x, trees_[tree].y, trees_[tree].z}; }

    // Zuletzt gezeichnete Bäume je Stufe (für Statistiken)
    int lastDrawn(int lod) const { return drawn_[lod]; }
    // Dreiecke aller echten Bäume im Hauptbild des letzten Frames (Laub und Rinde)
    int lastTriangles() const { return triangles_; }

private:
    struct FarTree { // muss zu den Eingängen von treefar.vert passen
        float x, y, z, height;
        float halfWidth, species, tint, unused;
    };
    struct Cell {
        uint32_t first = 0, count = 0; // Bäume cellTrees_[first .. first+count)
        float    lo = 0, hi = 0;       // Höhe min/max (Fuß bis Wipfel), für den Sichtkegel-Test
    };

    float      farStart_ = kFarStart;  // je nach Shaderdetail (createPipelines)
    float      lodDistance_ = kLodDistance;
    float      farEnd_ = kMaxDistance;
    VkPipeline farPipeline_ = VK_NULL_HANDLE;
    VkPipeline farShadowPipeline_ = VK_NULL_HANDLE;
    GpuBuffer  farTrees_;
    DynamicBuffer farHidden_{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT};
    VkBuffer   farHiddenFrame_ = VK_NULL_HANDLE; // von prepareFar für diesen Frame
    std::vector<uint8_t> hiddenScratch_;
    int                   gridSide_ = 0;
    float                 gridHalf_ = 0;
    std::vector<Cell>     cells_;
    std::vector<uint32_t> cellTrees_;

    VkPipeline barkPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafPipeline_ = VK_NULL_HANDLE;
    // Mit TargetFormat::depthPrepass, ohne MSAA: Tiefen-Vorabdurchgang (treedepth.frag), danach Laub und Rinde nur noch dort, wo die Tiefe passt
    // (GraphicsPipelineDesc::depthEqual, Shader ohne discard). Sonst bleibt es beim Ausschneiden per
    // Alpha-to-Coverage in einem Durchgang (die Pipelines hier sind dann leer)
    VkPipeline depthPipeline_ = VK_NULL_HANDLE;
    VkPipeline barkAfterPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafAfterPipeline_ = VK_NULL_HANDLE;
    VkPipeline barkShadowPipeline_ = VK_NULL_HANDLE;
    VkPipeline leafShadowPipeline_ = VK_NULL_HANDLE;
    GpuMesh    mesh_;

    std::vector<TreeModelRanges>           models_;
    std::vector<TreePlacement>             trees_;
    std::vector<std::vector<TreeInstance>> buckets_;   // je Modell, Stufe und Teil, wiederverwendet
    std::vector<TreeInstance>              instances_; // alle Eimer hintereinander
    std::vector<uint32_t>                  firstInstance_; // je Eimer: erste Instanz in instances_
    DynamicBuffer instanceBuffers_[(size_t)TreePass::Count] = {
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT},
        DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}, DynamicBuffer{VK_BUFFER_USAGE_VERTEX_BUFFER_BIT}};
    int                                    drawn_[kTreeLodCount] = {};
    int                                    triangles_ = 0;
};
