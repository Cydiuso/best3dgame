#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "world/Trees.h"
#include "renderer/TreeData.h"

// Erzeugt wenige detaillierte Baummodelle (Eichen, Birken, Fichten, Kiefern; je zwei Detailstufen) und ordnet
// jedem Baum der Welt eines davon zu. Die Modelle wachsen prozedural: Stamm mit Wurzelansatz, sich mehrfach
// verzweigende Äste und Blatt- bzw. Nadelbüschel aus Karten, auf die der Shader einzelne Blätter zeichnet.
TreeData buildTreeData(std::span<const Tree> trees, uint32_t seed);
// Nur die Aufstellungen neu (Modelle bleiben): Editor, wenn Bäume gesetzt oder verschoben werden
void setTreePlacements(TreeData& data, std::span<const Tree> trees, uint32_t seed);

// Stamm eines Baummodells für die Kollision (nur der Hauptstamm, Äste nicht): ein senkrechter Zylinder, der den
// echten Stamm zwischen Boden und Kopfhöhe umschließt – Mitte (x, z) und Radius in m im Modellraum (Größe 1, ungedreht).
// Server und Spiel wachsen dafür dieselben Skelette wie buildTreeData (gleicher Seed), ohne Meshes zu erzeugen.
struct TrunkShape {
    float x = 0, z = 0, radius = 0.2f;
};
std::vector<TrunkShape> treeTrunkShapes(uint32_t seed); // je Modell, Index wie treeModelIndex
// Hauptstamm je Modell als Punktkette (Modellraum, Größe 1, Fuß im Ursprung), vom Boden aufwärts in Stücken von etwa
// kTrunkPathStep, bis er dünner als kTrunkPathMinRadius wird – für die Physik gefällter Stämme (krumme Stämme)
constexpr float kTrunkPathStep = 1.2f;       // m
constexpr float kTrunkPathMinRadius = 0.045f; // m
std::vector<std::vector<TrunkPoint>> treeTrunkPaths(uint32_t seed);
uint32_t                treeModelIndex(const Tree& tree);

// Name der Baumart, wie buildTreeData sie wählt (z. B. "Eiche")
const char* treeSpeciesName(const Tree& tree);
