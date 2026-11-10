#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

// Gemeinsames Vertex-Format aller Welt-Meshes (siehe world.vert).
// Die Bedeutung von color hängt vom Shader ab (Gelände: Verdeckung/Ufer, Wasser: Tiefe, Bäume: siehe TreeData.h).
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

    size_t triangleCount() const { return indices.size() / 3; }
    void   clear() {
        vertices.clear();
        indices.clear();
    }
};
