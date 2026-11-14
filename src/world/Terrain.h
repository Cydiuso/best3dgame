#pragma once

#include <cstdint>

#include "world/OcclusionMap.h"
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

// Hügelige Graslandschaft mit Teich. Die Höhe ist eine Funktion, damit Spieler und Mesh dieselbe nutzen.
class Terrain {
public:
    static constexpr float kHalfSize = 400.0f; // Gelände reicht von -400 bis +400 m
    static constexpr float kSpacing = 2.0f;    // Gitterabstand des Meshes in m

    explicit Terrain(uint32_t seed);

    float heightAt(float x, float z) const;
    Vec3  normalAt(float x, float z, float eps = 0.5f) const;

    const Pond& pond() const { return pond_; }
    bool        isUnderWater(float x, float z) const { return heightAt(x, z) < pond_.waterLevel; }

    // occlusion muss mit kHalfSize/kSpacing erzeugt sein (gleiches Gitter)
    MeshData buildMesh(const OcclusionMap& occlusion) const;
    MeshData buildWaterMesh() const;

private:
    float baseHeight(float x, float z) const; // Hügel ohne Teich

    uint32_t seed_;
    Pond     pond_;
    float    pondGround_ = 0; // Geländehöhe rund um den Teich (eingeebnet)
};
