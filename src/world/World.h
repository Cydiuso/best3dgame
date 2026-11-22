#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "world/OcclusionMap.h"
#include "world/Terrain.h"
#include "world/Trees.h"
#include "renderer/GrassData.h"

struct TerrainData;

// Orte, die eine Karte (Szene, scene/Scene.h) der Partie vorgibt – Verteidigung, rules/Defense.h. Leer = wie bisher
// aus Seed und Gelände. Server und Client lesen sie aus derselben Szene
struct MapPlaces {
    struct Spawn {
        float x = 0, z = 0; // m
        float yaw = 0;      // Bogenmaß, Blickrichtung beim Start
        float y = 0;        // m, Höhe des Objekts (Seitenansicht: man startet auf dem Block darunter)
    };
    std::optional<Vec3> nexus;    // hier steht der Nexus zu Beginn
    std::vector<Spawn>  spawns;   // Startpunkte der Spieler (solange sie kein Bett haben)
    std::vector<Vec3>   villages; // Gegnerdörfer: Runde 1 kommt aus dem ersten, danach reihum
};

// Die Spielwelt: Gelände, Teich, Bäume und Gras. Wird aus einem Seed deterministisch erzeugt.
class World {
public:
    static constexpr float kPlayerLimit = 1200.0f; // Spieler bleibt in -1200..1200 m (im feinen Gelände-Gitter)

    // testLayout: Bäume an festen Stellen statt aus dem Seed (Testwelt, nur im lokalen Spiel – ein Server
    // kennt sie nicht)
    explicit World(uint32_t seed, const WorldSettings& settings = {}, bool testLayout = false);
    // Eigene Karte (Szene): Gelände aus grid, Bäume wie gesetzt (Art, Lage x/z, Größe, Drehung, Variante – Höhe
    // und Maße rechnet World neu). seed wählt nur noch Baummodelle und Gras
    // settings: nur die Einstellungen der Partie (Spielmodus, Runden, Gebiet, ...) – die Landschaft kommt aus grid
    World(uint32_t seed, std::shared_ptr<const HeightGrid> grid, std::span<const Tree> trees,
          const WorldSettings& settings = {});
    const WorldSettings& settings() const { return settings_; }
    const MapPlaces&     places() const { return places_; }
    void                 setPlaces(MapPlaces places) { places_ = std::move(places); }
    uint32_t             seed() const { return seed_; }

    const Terrain&        terrain() const { return terrain_; }
    std::span<const Tree> trees() const { return trees_; }
    // Bäume dazu (Szene im Seed-Modus: von Hand gesetzte zum Wald aus dem Seed); Höhe wie gegeben, Stamm und
    // Abdunklung werden neu angepasst. Nur beim Aufbau – die Nummern der Bäume (Forest, Netz) hängen daran
    void addTrees(std::span<const Tree> trees);

    // Schiebt einen Kreis (Spieler) aus Hindernissen heraus
    // Aus Baumstämmen herausschieben. felled (je Baum 1 = gefällt, Forest::felledFlags; leer = alle stehen): vom
    // gefällten Baum bleibt nur der Stumpf – wer mit den Füßen höchstens stepUp darunter ist, steigt darauf
    void resolveCollision(Vec3& position, float radius, std::span<const uint8_t> felled = {}, float stepUp = 0) const;
    // Oberkante eines Stumpfs unter den Füßen (zum Draufstehen), sonst -1e9
    float stumpGround(const Vec3& feet, std::span<const uint8_t> felled, float stepUp) const;

    TerrainData buildTerrainData() const;      // Höhen für den Gelände-Renderer
    MeshData  buildTerrainShadowMesh() const;  // grobes Mesh des Tals (Raytracing-Schatten)
    MeshData  buildWaterMesh(std::vector<WaterSurface>& surfaces) const; // siehe Terrain::buildWaterMesh
    MeshData  buildWaterfallMesh() const { return terrain_.buildWaterfallMesh(); }
    const OcclusionMap& occlusion() const { return occlusion_; } // Abdunklung unter Kronen (Gras, Gelände)
    // Hauptstamm des stehenden Baums als Punktkette in der Welt (m), vom Boden aufwärts – gedreht und skaliert wie im
    // Shader tree.vert (krumme Stämme: Physik gefällter Stämme, world/LogPhysics)
    void trunkPath(const Tree& tree, std::vector<TrunkPoint>& out) const;

private:
    // Raster für die Kollision: je kGridCell-m-Zelle die Bäume darin (zehntausende Bäume – nicht alle prüfen)
    static constexpr float kGridCell = 16.0f;
    void        buildTreeGrid();
    void fitTrunks();
    template <typename Fn>
    void forTreesNear(const Vec3& position, Fn&& fn) const; // Bäume in den Rasterzellen um position (Index)
    static void pushOutOfTree(const Tree& t, Vec3& position, float radius);

    uint32_t              seed_;
    WorldSettings         settings_;
    MapPlaces             places_;
    Terrain               terrain_;
    std::vector<Tree>     trees_;
    OcclusionMap          occlusion_; // Abdunklung unter den Baumkronen
    int                   gridSide_ = 0;
    std::vector<uint32_t> gridStart_; // Zelle i: Bäume gridTrees_[gridStart_[i] .. gridStart_[i+1])
    std::vector<uint32_t> gridTrees_;
    std::vector<std::vector<TrunkPoint>> trunkPaths_; // je Baummodell (treeTrunkPaths)
};
