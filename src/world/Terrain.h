#pragma once

#include <cstdint>
#include <memory>

#include "world/HeightGrid.h"
#include "world/Heightmap.h"
#include "world/OcclusionMap.h"
#include "world/Water.h"
#include "world/WorldSettings.h"
#include "math/Math.h"
#include "renderer/MeshData.h"

// Teich: Mulde im Gelände, Ufer leicht unregelmäßig
struct Pond {
    float centerX = 0, centerZ = 0;
    float radius = 0;     // mittlerer Radius der Mulde
    float waterLevel = 0; // Höhe der Wasseroberfläche

    // Radius in Richtung angle (Bogenmaß), sorgt für eine natürliche Uferform
    float radiusAt(float angle) const;
    float maxRadius() const { return radius * 1.22f; }
    float distanceTo(float x, float z) const;
};

struct TerrainData;

// Hügelige Graslandschaft mit Teich in einem Tal, ringsum Berge (Heightmap). Die Höhe ist eine Funktion, damit Spieler,
// Server und Darstellung dieselbe nutzen.
class Terrain {
public:
    static constexpr float kHalfSize = Heightmap::kHalfExtent; // Gelände reicht von -8192 bis +8192 m
    // Feines Gitter um das Tal (Darstellung aus der Nähe, Abdunklung unter Bäumen, Schattenszene): bis ±1280 m,
    // alle 2,5 m ein Punkt. Weiter draußen genügt das grobe Gitter der Heightmap.
    static constexpr float kDetailHalfSize = 1280.0f;
    static constexpr float kDetailSpacing = 2.5f;

    explicit Terrain(uint32_t seed, const WorldSettings& settings = {});
    // Eigene Karte (Szene, Editor): Höhen aus grid statt aus dem Seed – ohne Berge ringsum, Teich, Seen und Flüsse.
    // grid bleibt geteilt: formt der Editor es um, gilt die neue Höhe sofort (danach neu hochladen)
    Terrain(uint32_t seed, std::shared_ptr<const HeightGrid> grid);
    bool custom() const { return custom_ != nullptr; }

    float heightAt(float x, float z) const;
    Vec3  normalAt(float x, float z, float eps = 0.5f) const;

    const Pond& pond() const { return pond_; }
    const WaterSystem& water() const { return water_; } // Seen und Flüsse (ohne den Teich)
    // Wasserspiegel an (x, z), wenn dort ein Gewässer ist (Teich, See, Fluss; das Wasser steht, wo das Gelände tiefer
    // liegt), sonst WaterSystem::kNoWater
    float waterLevelAt(float x, float z) const;
    bool  isUnderWater(float x, float z) const { return heightAt(x, z) < waterLevelAt(x, z); }
    // Abstand zum nächsten Ufer (m, im Wasser negativ; weit weg von allem ein großer Wert)
    float shoreDistance(float x, float z) const;

    // Höhen und Bodeninfos für den Gelände-Renderer; occlusion muss auf dem feinen Gitter liegen
    // (kDetailHalfSize/kDetailSpacing)
    TerrainData buildRenderData(const OcclusionMap& occlusion) const;
    // Grobes Mesh des Tals für die Raytracing-Schattenszene (Hügel werfen Schatten)
    MeshData buildShadowMesh() const;
    // Wasser aller Gewässer in einem Mesh (Teich, Seen, Flüsse); surfaces bekommt je Gewässer Kugel und Spiegel,
    // der Teich zuerst
    MeshData buildWaterMesh(std::vector<WaterSurface>& surfaces) const;
    // Vorhänge der Wasserfälle (WaterSystem::waterfalls): je Fall zwei leicht versetzte Schichten entlang der
    // Wurfparabel von der Kante bis knapp unter den Spiegel des Topfs. Farbe: r = gefallene Strecke (m), g = quer zur
    // Mitte (-1..1), b = Fallhöhe (m; zweite Schicht negativ) – waterfall.vert/.frag
    MeshData buildWaterfallMesh() const;

private:
    float baseHeight(float x, float z) const; // Hügel ohne Teich und Berge

    uint32_t  seed_;
    std::shared_ptr<const HeightGrid> custom_; // eigene Karte, sonst leer
    Heightmap   heightmap_;
    Pond        pond_;
    WaterSystem water_;
    float     pondGround_ = 0; // Geländehöhe rund um den Teich (eingeebnet)
};
