#pragma once

#include <cstdint>

#include "world/Heightmap.h"
#include "world/OcclusionMap.h"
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

    float heightAt(float x, float z) const;
    Vec3  normalAt(float x, float z, float eps = 0.5f) const;

    const Pond& pond() const { return pond_; }
    bool        isUnderWater(float x, float z) const { return heightAt(x, z) < pond_.waterLevel; }

    // Höhen und Bodeninfos für den Gelände-Renderer; occlusion muss auf dem feinen Gitter liegen
    // (kDetailHalfSize/kDetailSpacing)
    TerrainData buildRenderData(const OcclusionMap& occlusion) const;
    // Grobes Mesh des Tals für die Raytracing-Schattenszene (Hügel werfen Schatten)
    MeshData buildShadowMesh() const;
    MeshData buildWaterMesh() const;

private:
    float baseHeight(float x, float z) const; // Hügel ohne Teich und Berge

    uint32_t  seed_;
    Heightmap heightmap_;
    Pond      pond_;
    float     pondGround_ = 0; // Geländehöhe rund um den Teich (eingeebnet)
};
