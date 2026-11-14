#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "renderer/MeshData.h"

// Bäume werden instanziert gezeichnet: wenige vorab erzeugte Baummodelle (je Modell zwei Detailstufen aus
// Rinde und Laub), jeder Baum der Welt ist eine Instanz davon mit eigener Position, Drehung und Größe.
//
// Der Stamm ist auf Höhe der Schnittfläche (cutHeight) geteilt: unten der Stumpf (mit Schnittfläche oben), darüber
// der Rest (mit Schnittfläche unten). Ein stehender Baum zeichnet beides, ein gefällter nur den Stumpf, ein
// fallender den Stumpf und – um die Schnittfläche gekippt – den Rest mit dem Laub.
//
// Vertex-Farbe der Modelle (siehe tree.vert, bark.frag, leaves.frag):
//   Rinde: r = Umfangsperioden K + Anteil am Umfang (0..1), g = Länge entlang des Asts in m,
//          b = 2 * Rindenart + Verdeckung (0..1)
//   Schnittfläche: r = Abstand von der Mitte (0..1), g = Radius in m, b = 2 * BarkKind::Cut + 1
//   Laub:  r, g = Position auf der Karte (-1..1), b = 2 * (kLeafKindBase + Laubart) + Verdeckung
constexpr int kTreeLodCount = 2;      // 0 = nah (volles Detail), 1 = fern (vereinfacht)
constexpr int kLeafKindBase = 8;      // Laubarten im Farbkanal ab hier, damit tree.vert sie erkennt

enum class BarkKind : uint8_t { Oak, Birch, Pine, Spruce, Cut };
enum class LeafKind : uint8_t { Oak, Birch, Spruce, Pine };

// Indexbereich eines Teils (Rinde oder Laub) im gemeinsamen Mesh
struct TreeMeshRange {
    uint32_t firstIndex = 0;
    uint32_t indexCount = 0;
    int32_t  vertexOffset = 0;
};

struct TreeModelRanges {
    TreeMeshRange bark[kTreeLodCount];  // ganze Rinde = stump + upper (liegen direkt hintereinander)
    TreeMeshRange stump[kTreeLodCount]; // Stumpf bis zur Schnittfläche
    TreeMeshRange upper[kTreeLodCount]; // Rinde darüber
    TreeMeshRange leaves[kTreeLodCount];
    float         height = 10;      // m bei Größe 1
    float         boundRadius = 6;  // Kugel um (0, height/2, 0), für das Culling
    float         cutHeight = 0.45f; // m bei Größe 1
    float         crownRadius = 3;   // m bei Größe 1: größter waagrechter Abstand des Laubs (ferne Bäume als Bild)
    int           species = 0;       // 0 Eiche, 1 Birke, 2 Fichte, 3 Kiefer (wie leafpattern.glsl)
};

// Ein Baum der Welt
struct TreePlacement {
    float    x, y, z;
    float    rotation;
    float    scale;
    float    tint;     // 0..1, Farbvariation des Laubs
    uint32_t model;
};

// Muss zu den Instanz-Eingängen von tree.vert passen
struct TreeInstance {
    float position[3];
    float rotation;
    float scale;
    float tint;
    // Gezeichnet wird der Anteil keepFrom..keepTo der Pixel (festes Rastermuster): so blenden die Detailstufen
    // ineinander über (nah 0..a, fern a..1) und gefällte Bäume aus
    float keepFrom, keepTo;
    float tilt;      // Neigung um die Schnittfläche (Bogenmaß), 0 = steht
    float tiltYaw;   // Richtung der Neigung (wie ein Blickwinkel: 0 = -z, positiv nach rechts)
    float cutHeight; // m bei Größe 1
    float pad = 0;
};
static_assert(sizeof(TreeInstance) == 48, "TreeInstance muss dicht gepackt sein");

// Ein Baum, der gerade anders aussieht als "steht einfach da" (Axthieb, Fällen, Stumpf, Nachwachsen)
struct TreeMotion {
    uint32_t tree = 0;      // Index in TreeData::trees
    bool     crown = true;  // Baum über der Schnittfläche zeichnen (false: nur noch der Stumpf)
    bool     stump = false; // Stumpf eigenständig zeichnen (gefällt, fallend, wackelnd)
    float    tilt = 0;      // Neigung um die Schnittfläche (Bogenmaß)
    float    tiltYaw = 0;   // wohin er sich neigt
    float    fade = 1;      // 1 = sichtbar ... 0 = ausgeblendet (liegender Baum verschwindet)
    float    grow = 1;      // Größe beim Nachwachsen (Anteil der vollen Größe)
};

// Zuordnung Baum -> TreeMotion für einen Frame
class TreeMotionTable {
public:
    void set(size_t treeCount, std::span<const TreeMotion> motions) {
        index_.assign(treeCount, -1);
        motions_.assign(motions.begin(), motions.end());
        for (size_t i = 0; i < motions_.size(); ++i)
            if (motions_[i].tree < treeCount) index_[motions_[i].tree] = (int32_t)i;
    }
    const TreeMotion* find(size_t tree) const {
        return tree < index_.size() && index_[tree] >= 0 ? &motions_[(size_t)index_[tree]] : nullptr;
    }

private:
    std::vector<int32_t>    index_;
    std::vector<TreeMotion> motions_;
};

struct TreeData {
    MeshData                     mesh;   // alle Modelle hintereinander
    std::vector<TreeModelRanges> models;
    std::vector<TreePlacement>   trees;
};
