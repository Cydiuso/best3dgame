#pragma once

#include <algorithm>
#include <array>
#include <memory>
#include <optional>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "renderer/Camera.h"
#include "renderer/vulkan/AttachmentImage.h"
#include "renderer/passes/GrassRenderer.h"
#include "renderer/passes/ParticleRenderer.h"
#include "renderer/passes/TerrainRenderer.h"
#include "renderer/passes/CloudRenderer.h"
#include "renderer/passes/LightShaftRenderer.h"
#include "renderer/passes/HudRenderer.h"
#include "renderer/passes/AmbientOcclusion.h"
#include "renderer/passes/PostProcess.h"
#include "renderer/passes/ModelRenderer.h"
#include "renderer/vulkan/Mesh.h"
#include "renderer/overlay/Overlay.h"
#include "renderer/SceneConstants.h"
#include "renderer/vulkan/Pipeline.h"
#include "renderer/lighting/ReflectionProbe.h"
#include "renderer/lighting/PlanarReflection.h"
#include "renderer/vulkan/Buffer.h"
#include "renderer/lighting/ShadowMaps.h"
#include "renderer/lighting/LightClusters.h"
#include "renderer/LightData.h"
#include "renderer/lighting/SceneCopy.h"
#include "renderer/lighting/ShadowScene.h"
#include "renderer/lighting/GrassContact.h"
#include "renderer/passes/PatternAtlas.h"
#include "renderer/passes/NoiseLattice.h"
#include "renderer/lighting/TerrainShadow.h"
#include "renderer/passes/SkyRenderer.h"
#include "renderer/vulkan/Swapchain.h"
#include "renderer/passes/TreeRenderer.h"
#include "renderer/vulkan/VulkanContext.h"
#include "renderer/passes/WorldRenderer.h"

class Window;

// Licht und Himmel (alle Farben linear)
// Himmel und Licht eines Frames (bei Tag-Nacht-Wechsel jedes Frame anders, siehe game/SkyLight.h)
struct Environment {
    Vec3  horizonColor; // auch Nebelfarbe
    Vec3  zenithColor;
    // Hauptlichtquelle: tagsüber die Sonne, nachts der Mond. Richtung (normiert, zeigt zum Licht) gilt auch für die
    // Schatten; Farbe linear und mit Stärke (Mittagssonne ~ (1, 0,87, 0,68)).
    Vec3  sunDirection;
    Vec3  lightColor{1.0f, 0.87f, 0.68f};
    Vec3  ambientSky{0.32f, 0.37f, 0.46f};    // Himmelslicht von oben
    Vec3  ambientGround{0.13f, 0.12f, 0.08f}; // Bodenlicht von unten
    // Scheiben am Himmel (unabhängig davon, wer gerade leuchtet)
    Vec3  sunDisc{0, 1, 0};
    float sunVisible = 1;    // 0..1, unter dem Horizont 0
    Vec3  moonDirection{0, -1, 0};
    float moonPhase = 0.5f;  // 0 Neumond, 0,5 Vollmond
    float moonVisible = 0;
    float night = 0;         // 0..1, für Sterne
    // Wolken: Bedeckung 0 (klar) .. 1 (bedeckt) und wie weit der Wind sie schon getragen hat (m, waagrecht)
    float cloudCover = 0;
    float cloudOffsetX = 0, cloudOffsetZ = 0;
    float cirrus = 0;        // Schleierwolken 0 (keine) .. 1 (viele)
    // Wind für Bäume, Gras und Laub der Bäume (src/world/Wind.h): Richtung (wohin, normiert), Stärke 0..1 und
    // Verschiebung des Böenmusters (m)
    Vec3  windDirection{0.85f, 0.0f, 0.53f};
    float windStrength = 0.3f;
    float windGustX = 0, windGustZ = 0;
    float groundFog = 0.12f; // Bodennebel im Tal 0 (klar) .. 1 (dichter Morgennebel), common.glsl fogAmount
};

// Wasserspiegelung, nach Kosten gestaffelt
enum class Reflections : uint8_t {
    Off,    // nur Himmelsfarbe – kostet praktisch nichts
    Simple, // nur die Reflection Probe (Umgebung ohne Figuren), ein Zeichendurchgang
    High,   // zusätzlich Spiegelung im Bildraum (SSR): Figuren, genauer – zweiter Durchgang, wenn Wasser im Bild
};

// Wie detailreich die Wolken gerechnet werden (Auflösung der Strahlen, Proben je Strahl, Länge des Lichtwegs)
enum class CloudQuality : uint8_t {
    Low,    // weniger und gröbere Strahlen, kurzer Lichtweg
    Medium,
    High,   // mehr Strahlen (schärfer), feinere Schritte
};

// Lichtstrahlen durch Bäume und Wolken (LightShaftRenderer)
enum class LightShafts : uint8_t {
    Off,
    Simple, // nur im Bildraum (Strahlen, wenn die Sonne im Bild steht) – billig
    High,   // zusätzlich volumetrisch (Schächte aus jeder Richtung, Schattenabfrage je Schritt) – teurer
};

// Einstellungen beim Start
struct RendererSettings {
    int  msaaSamples = 1;    // 1 (aus), 2 oder 4; wird auf das begrenzt, was die GPU kann
    ShadowMode shadows = ShadowMode::Map; // Raytracing nur, falls die GPU es kann (sonst Shadow Maps)
    bool lowShadowDetail = false; // Shadow Maps "niedrig": kleinere Kaskaden, ferne seltener neu (ShadowMaps)
    Reflections reflections = Reflections::High;
    CloudQuality clouds = CloudQuality::Medium;
    LightShafts  shafts = LightShafts::Simple;
    bool bloom = true;            // Helles leuchtet weich über (PostProcess)
    bool ambientOcclusion = true; // Umgebungsverdeckung im Bildraum (AmbientOcclusion)
    bool colorGrading = true;     // Farbabstimmung aus der 3D-Tabelle (ColorGrading.h)
    int  renderScale = 100;       // Renderauflösung: Prozent der Fenstergröße (kMinRenderScale..100, 0 = automatisch)
    bool simpleShading = false;   // Shaderdetail "einfach" (TargetFormat::simpleShading): schwache GPUs, Handy
    int  mobilePath = -1;         // schlanker Ablauf für Handy-GPUs (TargetFormat::mobile): -1 = nach GPU, 0, 1 (Test am PC)
    int  compactHdr = -1;         // Szene in 32 statt 64 Bit (kCompactHdrFormat): -1 = nach GPU (Handy-GPU: an), 0, 1
    int  coarseShading = -1;      // Schattierung je 2x2 Pixel (TargetFormat::coarseShading): -1 = nach GPU (Handy-GPU: an),
                                  // 0 aus, 1 an – nur wenn die GPU es kann
    int  depthPrepass = -1;       // Tiefen-Vorabdurchgang fürs Laub (TargetFormat::depthPrepass): 0 = aus (Messen), sonst an
    bool vsync = true;      // false: Bildrate nicht an den Monitor binden (Messen)
};

// Alles, was das Spiel pro Frame an den Renderer übergibt
struct FrameData {
    Camera           camera;
    Environment      environment;
    float            time = 0;                   // Sekunden seit Start (Animationen)
    const MeshData*  dynamicObjects = nullptr;   // z. B. andere Spieler, in Weltkoordinaten
    size_t           dynamicShadowIndices = SIZE_MAX; // nur so viele Indizes davon werfen Schatten (dahinter z. B.
                                                      // die Axt vor der eigenen Kamera)
    const MeshData*  toonObjects = nullptr;      // Figuren im Anime-Stil (toon.frag), Weltkoordinaten, werfen Schatten
    std::span<const ModelInstance> models;       // aufgestellte Modelle aus Dateien (uploadModels), z. B. Betten
    // Studio (Modellbetrachter): nur die Figuren vor dieser Farbe (linear) – ohne Himmel, Gelände, Bäume, Gras,
    // Wasser, Wolken und Teilchen. Licht und Schatten der Figuren bleiben
    std::optional<Vec3> studioBackground;
    std::span<const TreeMotion> treeMotions;     // Bäume, die gerade gefällt werden, gefällt sind oder nachwachsen
    std::span<const ParticleInstance> particles; // Atmosphäre (Nebel, Laub, Vögel, ...), hinten zuerst
    std::span<const PointLight> lights;          // Punktlichter (Fackeln ...), Clustered Forward (LightClusters)
    std::span<const GrassBender> grassBenders;   // hier weicht das Gras aus (Figuren, effects/GrassTrail)
    const Overlay*   overlay = nullptr;          // 2D-Oberfläche (Menüs, HUD)
};

// Besitzt den Vulkan-Kontext, Swapchain, Tiefenpuffer und alle Zeichen-Passes; kümmert sich um Frames in Flight.
// Die Szene wird in ein HDR-Zwischenbild gezeichnet (hdr_, RGBA16F, linear, Werte über 1 bleiben erhalten); die
// Nachbearbeitung (PostProcess: Bloom, Tonemapping, Farbabstimmung, Vignette) schreibt es ins Swapchain-Bild, darauf
// kommt das HUD. Kantenglättung per MSAA: Mit 2 oder 4 Abtastpunkten pro Pixel wird in ein eigenes Multisample-Farbziel
// gezeichnet und am Ende in das HDR-Bild aufgelöst (gemittelt).
// Brauchen Wasser, Wolken, Lichtstrahlen, Nebel oder die Umgebungsverdeckung die Tiefe, wird die Szene in zwei
// Durchgängen gezeichnet: erst alles Undurchsichtige, dann (nach einer Kopie in SceneCopy) Verdeckung, Wasser, Wolken
// und Teilchen. Sonst reicht ein Durchgang. Aufgeteilt auf Renderer*.cpp: Frame (Ablauf), Light (FrameLight),
// Views (Shadow Maps, Probe, Spiegel), Screenshot.
class Renderer {
public:
    Renderer() = default;
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    void init(const Window& window, const RendererSettings& settings);
    void destroy();

    // Statische Welt-Meshes hochladen (beim Laden)
    // terrainShadowMesh: grobes Mesh fürs Raytracing (Hügel werfen Schatten), gezeichnet wird aus terrain
    void uploadWorld(const TerrainData& terrain, const MeshData& terrainShadowMesh, const MeshData& water,
                     std::span<const WaterSurface> waterSurfaces);
    void uploadTrees(const TreeData& trees);
    // Nur die Aufstellungen der Bäume neu (Modelle wie beim letzten uploadTrees; Editor: Baum verschoben) – ohne Mesh
    // und Raytracing-Modelle, daher viel schneller
    void updateTreePlacements(const TreeData& trees);
    void uploadGrass(const GrassData& grass); // ohne Warten (Gras wird laufend um die Kamera nachgeladen)
    void uploadProps(const MeshData& props);           // Kleinkram der Landschaft (PropModels.cpp), wartet auf die GPU
    void uploadWaterfalls(const MeshData& waterfalls); // Vorhänge der Wasserfälle, wartet auf die GPU
    void uploadBuildings(const MeshData& buildings);   // Bauteile der Verteidigung, wartet auf die GPU
    // Modelle aus Dateien (Index = ModelId, models/ImportedModels.h), wartet auf die GPU. Gezeichnet wird jedes Frame,
    // was FrameData::models aufstellt; hasModel: geladen (sonst nimmt das Spiel ein Ersatzmodell)
    // first > 0: nur die Modelle ab diesem Index ersetzen (die eines Projekts hinter den festen, ModelId::Count)
    void uploadModels(std::span<const ModelData> models, size_t first = 0);
    bool hasModel(ModelId id) const { return models_.has(id); }

    void onWindowResized() { swapchainDirty_ = true; }
    // Szene nur in ein Rechteck des Fensters zeichnen (Editor: zwischen den Leisten). Pixel, Ursprung oben links;
    // Breite 0 = ganzes Fenster. Alle Ziele der Szene (HDR, Tiefe, Kopie, Wolken, Verdeckung, Bloom ...) haben die
    // Größe des Rechtecks – kleiner heißt weniger Arbeit. Ändert sich die Größe, werden sie erst neu angelegt, wenn
    // sie kSceneSettleFrames gleich bleibt (Ziehen an einer Leiste: bis dahin wird das letzte Bild gestreckt, statt
    // in jedem Frame auf die GPU zu warten). Außerhalb bleibt das Fenster dunkel, die Oberfläche liegt darüber.
    void setSceneRect(int x, int y, int width, int height) {
        sceneRect_ = {{x, y}, {(uint32_t)std::max(0, width), (uint32_t)std::max(0, height)}};
    }
    void drawFrame(const FrameData& frame);

    // Speichert das nächste gezeichnete Bild als BMP (Entwicklerwerkzeug)
    void requestScreenshot(std::string path) { screenshotPath_ = std::move(path); }
    // Das nächste Bild in den Speicher holen statt in eine Datei (Editor: Vorschaubilder der Assets) – ohne die
    // Oberfläche (abgegriffen vor dem HUD; auf dem Bildschirm liegt sie trotzdem darüber, z. B. ein Ladebild).
    // takeCapture liefert es, sobald es da ist: RGBA-Bytes (sRGB-kodiert wie auf dem Bildschirm), Zeilen von oben
    void requestCapture() { captureRequested_ = true; }
    bool takeCapture(std::vector<uint32_t>& rgba, uint32_t& width, uint32_t& height);
    // Farbbilder für die Oberfläche (Overlay::image): RGBA-Bytes, HudRenderer::kImageAtlasSize² groß; wartet auf die GPU
    void uploadUiImages(std::span<const uint32_t> rgba) { hud_.uploadImages(ctx_, rgba); }

    // Wechselt die MSAA-Stufe (wartet auf die GPU, erzeugt Ziele und Pipelines neu). Liefert die tatsächlich
    // gesetzte Stufe.
    int setMsaaSamples(int samples);
    int msaaSamples() const { return (int)samples_; }
    int maxMsaaSamples() const { return maxSamples_; }

    // Sonnenschatten: Raytracing (Ray Queries gegen ShadowScene), Shadow Maps oder aus. Wechsel wartet auf die GPU
    // und erzeugt Layouts und Pipelines neu; liefert den tatsächlichen Modus (Raytracing ohne GPU -> Shadow Maps).
    bool       rayShadowsAvailable() const { return ctx_.rayQuerySupported(); }
    ShadowMode shadowMode() const { return shadowMode_; }
    ShadowMode setShadowMode(ShadowMode mode);
    // Detailstufe der Shadow Maps (wirkt ab dem nächsten Frame, alle Kaskaden werden dann neu gezeichnet)
    bool lowShadowDetail() const { return shadowMaps_.lowDetail(); }
    void setLowShadowDetail(bool low) {
        if (low == shadowMaps_.lowDetail()) return;
        shadowMaps_.setLowDetail(low);
        shadowMapsFresh_ = true;
    }

    // Stufe der Wasserspiegelung (wartet auf die GPU)
    Reflections reflections() const { return reflections_; }
    void        setReflections(Reflections level);

    // Detailstufe der Wolken (wartet auf die GPU, legt das Wolkenbild neu an)
    CloudQuality cloudQuality() const { return cloudQuality_; }
    void         setCloudQuality(CloudQuality level);

    LightShafts lightShafts() const { return shafts_; }
    void        setLightShafts(LightShafts level) { shafts_ = level; } // wirkt ab dem nächsten Frame
    // Debug: was das Wasser zeigt – 0 normal, 1 nur Fresnel (grau), 2 Normalen (Farbe), 3 nur Spiegelung,
    // 4 SSR-Sicherheit (grün = SSR, rot = Probe/Himmel)
    void        setWaterView(int view) { waterView_ = view; }

    // Nachbearbeitung (wirken ab dem nächsten Frame)
    bool bloom() const { return bloom_; }
    void setBloom(bool on) { bloom_ = on; }
    bool ambientOcclusion() const { return ambientOcclusion_; }
    void setAmbientOcclusion(bool on) { ambientOcclusion_ = on; }
    bool colorGrading() const { return colorGrading_; }
    void setColorGrading(bool on) { colorGrading_ = on; }
    // Debug: 0 normal, 1 nur Umgebungsverdeckung, 2 nur Bloom
    void setPostView(int view) { postView_ = view; }

    // Renderauflösung in Prozent: die Szene wird kleiner gerechnet (Pixelarbeit sinkt mit dem Quadrat) und beim
    // Abschluss aufs Fenster hochgerechnet und nachgeschärft; die Oberfläche bleibt in voller Auflösung.
    // kAutoRenderScale (0) = automatisch: so viel, dass die Szene etwa kAutoScenePixels hat (großes Fenster -> weniger
    // Prozent, gleiche GPU-Last), zwischen kMinRenderScale und 100 %. Wechsel legt die Szenen-Ziele neu an
    static constexpr int   kAutoRenderScale = 0;
    // Untergrenze: Handys haben sehr dichte Displays (~500 ppi), dort ist auch ein Drittel der Auflösung noch scharf genug
    static constexpr int   kMinRenderScale = 35;
    static constexpr float kAutoScenePixels = 750'000.0f; // ~1150 x 650; Radeon 890M: ~15 ms je Frame (sparsam)
    int  renderScale() const { return renderScale_; }
    int  effectiveRenderScale() const; // Prozent, die gerade gelten (auch bei "automatisch")
    void setRenderScale(int percent);
    bool integratedGpu() const { return ctx_.integratedGpu(); }
    // Schlanker Ablauf für Handy-GPUs aktiv (RendererSettings::mobilePath, sonst nach der GPU): eigene Voreinstellung
    // der Grafikstufen (Game::chooseMobileGpuPreset), Szene in 32 Bit, grobe Schattierung, weniger Geometrie
    bool mobilePath() const { return mobilePath_; }

    // Shaderdetail: "einfach" lässt in den Pixel-Shadern teure Feinheiten weg (Gelände: feine Rauschschichten, Blumen,
    // Felsstruktur, höchstens zwei Bodenmaterialien; weichere Schattenkanten mit weniger Abfragen). Großräumige Farben,
    // Texturen und Licht bleiben. Wechsel legt die Pipelines neu an (wartet auf die GPU)
    bool simpleShading() const { return simpleShading_; }
    void setSimpleShading(bool simple);

    int validationErrorCount() const { return ctx_.validationErrorCount(); }
    // Leistungsanzeige: GPU-Zeit des zuletzt fertigen Frames (ms, aus Timestamps; < 0 = nicht messbar) und wie lange
    // drawFrame zuletzt auf die GPU bzw. die Anzeige gewartet hat (s) – der Rest der Frame-Zeit ist CPU-Arbeit
    float gpuMilliseconds() const { return gpuMs_; }
    // GPU-Zeit je Abschnitt des Frames (Shadow Maps, Szene, Wolken, ...), gemittelt seit resetGpuSections:
    // "Name ms · Name ms ..." – Testläufe geben sie am Ende aus (Leistung auf schwachen GPUs untersuchen)
    std::string gpuSectionReport() const;
    // Geometrie im Hauptbild des letzten Frames: echte Bäume "N nah, M fern, D Dreiecke", dazu Gelände, Gras und
    // Kleinkram (Testläufe: Geometrielast abschätzen)
    std::string treeReport() const;
    void        resetGpuSections();
    // Testwerkzeug (--skip): diese Objektarten im Hauptbild nicht zeichnen, um ihren Anteil an der GPU-Zeit zu messen.
    // Namen durch Komma getrennt: sky, trees (nah), far (Baumbilder), props, figures, grass, terrain, water, particles
    void setDrawSkip(std::string_view names);
    void  setVsync(bool vsync); // Swapchain wird vor dem nächsten Frame neu erzeugt
    float lastWaitSeconds() const { return waitSeconds_; }

private:
    static constexpr int kFramesInFlight = 2;

    struct FrameResources {
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkSemaphore     imageAcquired = VK_NULL_HANDLE;
        VkFence         inFlight = VK_NULL_HANDLE;
    };

    bool recreateSwapchain();
    void createTargets();  // Tiefenpuffer und MSAA-Farbziel in Swapchain-Größe
    void destroyTargets();
    void createPipelines();
    void destroyPipelines();
    VkSampleCountFlagBits supportedSamples(int wanted) const;
    void createFrameResources();
    void destroyFrameResources();
    void recordCommands(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame);
    // Beginnt einen Zeichendurchgang ins HDR-Bild. first: Ziele leeren (sonst Inhalt laden); reflections: es folgt ein
    // zweiter Durchgang, Inhalte also behalten und (mit MSAA) in SceneCopy statt ins HDR-Bild auflösen. studio: mit
    // Alpha 0 leeren (der Abschluss erkennt daran den Hintergrund des Modellbetrachters)
    void beginPass(VkCommandBuffer cmd, const Environment& env, bool first, bool reflections, bool studio);
    // Zwischen den Durchgängen: Szenenkopie lesbar machen bzw. (ohne MSAA) erst kopieren
    void prepareSceneCopy(VkCommandBuffer cmd);
    // Nach der Szene: Bloom, dann Abschluss und HUD ins Swapchain-Bild
    void recordPostAndHud(VkCommandBuffer cmd, uint32_t imageIndex, const FrameData& frame);
    // Pipeline-Layouts der Welt: Set 0 hängt vom Schattenmodus ab (Schattenszene, Shadow Maps oder leer)
    void createLayouts();
    void destroyLayouts();
    // Set 0 (Licht dieses Frames) und Set 1 (Schatten, falls der Modus welche hat) für sceneLayout_ binden
    void bindFrameSets(VkCommandBuffer cmd) const;
    void createLightResources();
    void destroyLightResources();
    // Uniform dieses Frames füllen; viewProj und clouds (Wolken werden gerechnet) für die zeitliche Glättung der Wolken,
    // shafts: Lichtstrahlen werden gerechnet
    void writeLight(const FrameData& frame, const Environment& env, const Mat4& viewProj, bool clouds, bool shafts);
    void createCloudTargets(); // Wolken- und Strahlenbilder passend zum Fenster (Strahlen lesen die Wolkenbilder)
    // Tiefenbilder der Sonne zeichnen (Shadow Maps; vor Probe und Hauptbild). scene: Konstanten des Hauptbilds
    void recordShadowMaps(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene);
    // Eine veraltete Seite der Reflection Probe zeichnen (vor dem Hauptbild). frame: Konstanten des Hauptbilds
    void recordProbeFace(VkCommandBuffer cmd, const SceneConstants& frame, const Environment& env);
    void recordMirror(VkCommandBuffer cmd, const FrameData& frame, const SceneConstants& scene);
    // Hat sich ein Baum am Teich seit dem letzten Frame bewegt? Dann ist die Probe veraltet (liefert true).
    bool checkProbeMotions(std::span<const TreeMotion> motions);
    // after: Layout danach (PRESENT_SRC am Ende des Frames, COLOR_ATTACHMENT, wenn danach noch die Oberfläche kommt)
    void recordScreenshotCopy(VkCommandBuffer cmd, VkImage image, VkImageLayout after = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
    void saveScreenshot();

    // Format des HDR-Zwischenbilds und aller Bilder, die die Szene zeichnen (Kopie, Spiegel, Probe): Half-Float mit
    // Alpha (Hintergrund im Modellbetrachter), linear. Doppelt so viel Speicher wie 8 Bit, dafür Helles über 1 für
    // Bloom und Tonemapping am Ende
    static constexpr VkFormat kHdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    // Sparsame Alternative für Handy-GPUs (RendererSettings::compactHdr): 32 Bit je Pixel, ohne Alpha (der
    // Modellbetrachter zeigt seinen Hintergrund dann wie die Szene abgestimmt), etwas gröbere Abstufung im Dunkeln
    static constexpr VkFormat kCompactHdrFormat = VK_FORMAT_B10G11R11_UFLOAT_PACK32;
    VkFormat hdrFormat_ = kHdrFormat; // das gewählte der beiden (init)

    VulkanContext    ctx_;
    Swapchain        swapchain_;
    AttachmentImage  depth_;
    AttachmentImage  hdr_;       // die Szene (aufgelöst), liest die Nachbearbeitung
    AttachmentImage  msaaColor_; // nur mit MSAA
    VkFormat         depthFormat_ = VK_FORMAT_UNDEFINED;
    VkSampleCountFlagBits samples_ = VK_SAMPLE_COUNT_1_BIT;
    int              maxSamples_ = 1; // höchste unterstützte Stufe bis 4
    VkPipelineLayout sceneLayout_ = VK_NULL_HANDLE; // gemeinsam für Himmel und Welt (Set 0: Schattenszene)
    VkPipelineLayout waterLayout_ = VK_NULL_HANDLE; // wie sceneLayout_, dazu Set 2: SceneCopy
    VkPipelineLayout terrainLayout_ = VK_NULL_HANDLE; // wie sceneLayout_, dazu Set 2: Höhengitter des Geländes
    VkPipelineLayout cloudLayout_ = VK_NULL_HANDLE;   // wie sceneLayout_, dazu Set 2: Wolken (CloudRenderer)
    VkPipelineLayout shaftLayout_ = VK_NULL_HANDLE;   // wie sceneLayout_, dazu Set 2: Lichtstrahlen (LightShaftRenderer)
    VkPipelineLayout modelLayout_ = VK_NULL_HANDLE;   // wie sceneLayout_, dazu Set 2: Textur eines Modells (ModelRenderer)
    VkPipelineLayout aoLayout_ = VK_NULL_HANDLE;      // wie sceneLayout_, dazu Set 2: Umgebungsverdeckung (Anwenden)
    VkPipelineLayout casterLayout_ = VK_NULL_HANDLE; // Schattenwerfer (Push-Constants + Set 0 für den Laub-Atlas)
    VkDescriptorSetLayout emptySetLayout_ = VK_NULL_HANDLE; // Platzhalter für Set 1 ohne Schatten
    // Set 0 aller Welt-Shader: Licht des Frames (FrameLight in shaders/common.glsl, Binding 0), die Punktlichter
    // nach Clustern (PointLights, Binding 1) und die Gelände-Schattenkarte (Binding 2), je Frame in Flight
    VkDescriptorSetLayout lightLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool      lightPool_ = VK_NULL_HANDLE;
    struct LightSlot {
        GpuBuffer       buffer;
        void*           mapped = nullptr;
        GpuBuffer       points; // GpuPointLights
        void*           pointsMapped = nullptr;
        VkDescriptorSet set = VK_NULL_HANDLE;
        VkImageView     terrainShadow = VK_NULL_HANDLE; // welche Gelände-Schattenkarte in Binding 2 steht
    };
    std::unique_ptr<LightClusters> clusters_ = std::make_unique<LightClusters>(); // ~120 KB Arbeitsspeicher
    LightSlot             lightSlots_[kFramesInFlight];
    void bindTerrainShadow(LightSlot& slot); // aktuelle Gelände-Schattenkarte in Set 0 des Slots (falls gewechselt)
    Environment           lastLight_;      // Licht des letzten Frames (wandert es, veraltet die Probe)
    uint32_t              lightFrame_ = 0; // bei wanderndem Licht: Probe-Seiten nach und nach nachzeichnen
    Mat4                  cloudPrevViewProj_;       // Kamera des letzten Frames (Wolken-Reprojektion)
    float                 cloudPrevOffset_[2] = {}; // Windverschiebung der Wolken im letzten Frame (m)
    uint32_t              cloudFrame_ = 0;          // zählt Frames: Versatz der Wolkenschritte wechselt
    bool                  cloudsLastFrame_ = false; // wurden im letzten Frame Wolken gerechnet?
    SceneCopy        sceneCopy_;
    Reflections      reflections_ = Reflections::High;
    CloudQuality     cloudQuality_ = CloudQuality::Medium;
    LightShafts      shafts_ = LightShafts::Simple;
    int              waterView_ = 0; // setWaterView
    bool             bloom_ = true;
    bool             ambientOcclusion_ = true;
    bool             colorGrading_ = true;
    int              postView_ = 0;  // setPostView
    ReflectionProbe  probe_;
    PlanarReflection planar_;
    bool             mirrorThisFrame_ = false; // planare Spiegelung in diesem Frame gezeichnet (FrameLight.mirror)
    float            mirrorLevel_ = 0;         // ihre Höhe (Wasserspiegel des gewählten Gewässers, m)
    float            probeMotionSignature_ = 0; // Summe der Bewegungen am Teich im letzten Frame
    uint32_t         probeFrame_ = 0;           // zählt Frames: bei Dauer-Aktualisierung nur jedes dritte
    ShadowScene      shadow_;                       // nur mit Raytracing-fähiger GPU
    ShadowMaps       shadowMaps_;                   // erst angelegt, wenn der Modus gebraucht wird
    TerrainShadow    terrainShadow_;                // Schatten der Berge (alle Schattenmodi außer "aus")
    GrassContact     grassContact_;                 // Kontaktschatten der Grasbüschel auf dem Boden
    NoiseLattice     noiseLattice_;                 // Zufallswerte des Wertrauschens als Textur (Set 0, Binding 5)
    PatternAtlas     leafAtlas_;                    // gebackenes Blattmuster der Laubkarten (Set 0, Binding 4)
    PatternAtlas     grassAtlas_;                   // gebackenes Halmmuster der Grasbüschel (Set 0, Binding 6)
    ShadowMode       shadowMode_ = ShadowMode::Off;
    uint32_t         shadowFrame_ = 0;              // ferne Kaskade nur jedes zweite Frame
    bool             shadowMapsFresh_ = true;       // alle Kaskaden neu zeichnen (neuer Modus, neue Welt)

    SkyRenderer      sky_;
    WorldRenderer    world_;
    ModelRenderer    models_;
    TreeRenderer     trees_;
    TreeMotionTable  treeMotions_;
    GrassRenderer    grass_;
    ParticleRenderer particles_;
    TerrainRenderer  terrain_;
    CloudRenderer    clouds_;
    LightShaftRenderer lightShafts_;
    HudRenderer      hud_;
    AmbientOcclusion ao_;
    PostProcess      post_;

    VkCommandPool    commandPool_ = VK_NULL_HANDLE;
    FrameResources   frames_[kFramesInFlight];
    // GPU-Zeitstempel je Frame-Slot: Anfang, dann nach jedem Abschnitt (gpuMark) – nur zwischen Renderdurchgängen
    // gesetzt, innerhalb eines Durchgangs sind sie auf Handy-GPUs (Kacheln) nicht aussagekräftig
    static constexpr uint32_t kMaxGpuMarks = 16;
    struct GpuSection {
        const char* name;
        double      totalMs;
        int         frames;
    };
    void gpuMark(VkCommandBuffer cmd, const char* name);
    void readGpuMarks(); // Zeitstempel des fertigen Frames dieses Slots -> gpuMs_, gpuSections_
    VkQueryPool      timestamps_ = VK_NULL_HANDLE;
    std::array<std::array<const char*, kMaxGpuMarks>, kFramesInFlight> gpuMarkNames_{};
    std::array<uint32_t, kFramesInFlight> gpuMarkCount_{}; // im Slot geschriebene Zeitstempel
    std::vector<GpuSection> gpuSections_;                  // Summe je Abschnitt seit resetGpuSections
    int              gpuSectionFrames_ = 0;
    enum DrawSkip : uint32_t {
        kSkipSky = 1, kSkipTrees = 2, kSkipFarTrees = 4, kSkipProps = 8, kSkipFigures = 16, kSkipGrass = 32,
        kSkipTerrain = 64, kSkipWater = 128, kSkipParticles = 256,
    };
    uint32_t         drawSkip_ = 0; // setDrawSkip
    bool             drawn(DrawSkip kind) const { return (drawSkip_ & kind) == 0; }
    float            timestampPeriodNs_ = 0;       // ns je Zählerschritt
    float            gpuMs_ = -1.0f;
    float            waitSeconds_ = 0;
    int              frameIndex_ = 0;
    bool             swapchainDirty_ = false;
    // Szenen-Rechteck (setSceneRect): gewünscht, Größe der angelegten Ziele, Frames mit gleicher neuer Größe
    static constexpr int kSceneSettleFrames = 8;
    VkRect2D         sceneRect_{};
    VkExtent2D       sceneExtent_{};
    int              sceneSettle_ = 0;
    int              renderScale_ = 100;     // Prozent oder kAutoRenderScale (setRenderScale)
    bool             simpleShading_ = false; // setSimpleShading
    bool             depthPrepass_ = false;  // TargetFormat::depthPrepass (RendererSettings)
    bool             mobilePath_ = false;    // TargetFormat::mobile
    bool             coarseShading_ = false; // TargetFormat::coarseShading (RendererSettings, falls die GPU es kann)
    float            renderScaleFactor() const; // gültiger Anteil 0,5..1 je Kante
    VkRect2D         sceneArea() const;      // sceneRect_ im Swapchain-Bild (ganz, wenn keins gesetzt)
    VkExtent2D       sceneTargetSize() const; // Größe der Szenen-Ziele: sceneArea mal Renderauflösung
    float            sceneAspect() const;    // Seitenverhältnis des Rechtecks (Projektion)

    std::string      screenshotPath_;
    bool                  captureRequested_ = false, captureReady_ = false;
    std::vector<uint32_t> capture_;
    uint32_t              captureW_ = 0, captureH_ = 0;
    GpuBuffer        screenshotBuffer_; // nur während einer Aufnahme belegt
};
