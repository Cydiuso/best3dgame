#pragma once

#include <cstdint>
#include <vector>

class Terrain;

enum class TreeType { Conifer, Broadleaf };

struct Tree {
    TreeType type = TreeType::Conifer;
    float    x = 0, y = 0, z = 0; // Fußpunkt des Stamms
    float    scale = 1;
    float    rotation = 0;        // Bogenmaß um die Hochachse
    float    trunkRadius = 0.2f;  // für Kollision
    float    crownRadius = 2.0f;  // für die Abdunklung am Boden
    float    variant = 0;         // 0..1, wählt das Baummodell (Art und Wuchs, siehe TreeModels.cpp)
};

// Ungefähre Höhe in m (Art und Größe). Gemeinsam für Server und Spiel: die Fallphysik und die Kollision
// gefällter Stämme rechnen damit (das genaue Modell kennt nur das Spiel, siehe TreeModels.cpp).
float treeHeight(const Tree& tree);

// Verteilt Bäume in Gruppen; Startpunkt und Teich bleiben frei.
std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, int density = 1); // density: WorldSettings::trees
// Testwelt (--testwelt): wenige Bäume an festen, bekannten Stellen rund um den Teich (Tabelle in Trees.cpp)
std::vector<Tree> placeTestTrees(const Terrain& terrain);
