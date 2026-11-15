#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

// Gemeinsames Vertex-Format aller Welt-Meshes (siehe world.vert).
// Die Bedeutung von color hängt vom Shader ab (Gelände: Verdeckung/Ufer, Wasser: Tiefe in m und Ort zur Teichmitte, Bäume: siehe TreeData.h).
// Reine CPU-Daten ohne Vulkan, damit auch der Server die Welt-Erzeugung nutzen kann.
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Vec3 color;
};
static_assert(sizeof(Vertex) == 36, "Vertex muss dicht gepackt sein");

// Mesh im CPU-Speicher, wird vom Spiel erzeugt
struct MeshData {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    // Optional, nur das Wassernetz: 4 Werte je Vertex (Flusskoordinaten, siehe Terrain::buildWaterMesh) – zweiter
    // Vertex-Strom (waterVertexInput, location 3)
    std::vector<float>    extra4;

    size_t triangleCount() const { return indices.size() / 3; }
    void   clear() {
        vertices.clear();
        indices.clear();
        extra4.clear();
    }
};

// Hängt src an dst an (die Indizes von src werden dabei verschoben)
inline void appendMesh(MeshData& dst, const MeshData& src) {
    const uint32_t base = (uint32_t)dst.vertices.size();
    dst.vertices.insert(dst.vertices.end(), src.vertices.begin(), src.vertices.end());
    dst.indices.reserve(dst.indices.size() + src.indices.size());
    for (uint32_t i : src.indices) dst.indices.push_back(base + i);
}

// Ein Gewässer im Wasser-Mesh (Terrain::buildWaterMesh): umschließende Kugel und Wasserspiegel. Der Renderer zeichnet
// Spiegelung und Lichtbrechung nur, wenn eins davon im Bild ist, und legt die planare Spiegelung auf den wichtigsten
// ebenen (flat) – Flüsse fallen ab und spiegeln sich über SSR und Probe. Das erste ist immer der Teich am Start.
struct WaterSurface {
    Vec3  center;
    float radius = 0; // m, 0 = keins
    float level = 0;  // Wasserspiegel (m); bei Flüssen der höchste
    bool  flat = true;
};

