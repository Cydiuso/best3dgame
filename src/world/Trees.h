#pragma once

#include <cstdint>
#include <vector>

#include "math/Math.h"

class Terrain;

enum class TreeType { Conifer, Broadleaf };

struct Tree {
    TreeType type = TreeType::Conifer;
    float    x = 0, y = 0, z = 0; // Fußpunkt des Stamms
    float    scale = 1;
    float    rotation = 0;        // Bogenmaß um die Hochachse
    float    trunkRadius = 0.2f;  // m, Stamm für die Kollision (World passt ihn an das Modell an, treeTrunkShapes)
    float    trunkX = 0, trunkZ = 0; // Mitte des Stamms für die Kollision (schiefe Stämme stehen nicht genau auf x, z)
    float    crownRadius = 2.0f;  // für die Abdunklung am Boden
    float    variant = 0;         // 0..1, wählt das Baummodell (Art und Wuchs, siehe TreeModels.cpp)
};

// Punkt auf der Mittellinie des Hauptstamms (World::trunkPath): Lage (m) und Radius (m)
struct TrunkPoint {
    Vec3  pos;
    float radius;
};

// Ungefähre Höhe in m (Art und Größe). Gemeinsam für Server und Spiel: die Fallphysik und die Kollision
// gefällter Stämme rechnen damit (das genaue Modell kennt nur das Spiel, siehe TreeModels.cpp).
float treeHeight(const Tree& tree);

// Ein Baum an (x, z) auf dem Gelände (Fußpunkt, grobe Maße; World passt den Stamm an das Modell an)
Tree makeTree(const Terrain& terrain, TreeType type, float x, float z, float scale, float rotation, float variant);
// Verteilt Bäume in Gruppen; Startpunkt und Teich bleiben frei.
std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed, int density = 1); // density: WorldSettings::trees
// Testwelt (--testwelt): wenige Bäume an festen, bekannten Stellen rund um den Teich (Tabelle in Trees.cpp)
std::vector<Tree> placeTestTrees(const Terrain& terrain);
