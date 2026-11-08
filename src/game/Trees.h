#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "renderer/MeshData.h"

class Terrain;

enum class TreeType { Conifer, Broadleaf };

struct Tree {
    TreeType type = TreeType::Conifer;
    float    x = 0, y = 0, z = 0; // Fußpunkt des Stamms
    float    scale = 1;
    float    rotation = 0;        // Bogenmaß um die Hochachse
    float    trunkRadius = 0.2f;  // für Kollision
    float    crownRadius = 2.0f;  // für die Abdunklung am Boden
};

// Verteilt Bäume in Gruppen; Startpunkt und Teich bleiben frei.
std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed);

// Alle Bäume als ein Low-Poly-Mesh (flach schattiert, Farbe pro Vertex)
MeshData buildTreeMesh(std::span<const Tree> trees, uint32_t seed);
