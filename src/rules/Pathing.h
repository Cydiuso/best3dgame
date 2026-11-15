#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "math/Math.h"
#include "rules/Building.h"

class World;

// Wegfindung der Gegner im Verteidigungsmodus: ein Flussfeld (Dijkstra vom Nexus aus) auf dem 2-m-Raster der Bauteile.
// Jedes Feld kennt die Kosten bis zum Nexus; ein Gegner geht zum günstigsten Nachbarn. Bauteile sind nicht
// unpassierbar, sondern teuer (nach Haltbarkeit): gibt es einen Weg außen herum, nehmen die Gegner ihn; ist der Nexus
// eingemauert, führt der günstigste Weg durch die schwächste Stelle – liegt dort ein Teil im Weg, greifen sie es an
// (docs/KONZEPT.md, Punkt B). Steile Hänge sind unpassierbar. Außerhalb des Felds (weit weg von Nexus und Bauten)
// gehen sie geradeaus auf den Nexus zu.
class FlowField {
public:
    // Neu berechnen (nach jeder Änderung der Bauteile bzw. des Nexus). Das Feld deckt Nexus und alle Bauteile ab,
    // dazu margin m Rand
    void build(const World& world, std::span<const Piece> pieces, const Vec3& nexus, float margin = 50.0f);

    // Nächstes Ziel von p aus Richtung Nexus (Mitte des nächsten Felds bzw. der Nexus selbst) und das Bauteil, das
    // diesen Schritt versperrt (0 = keins)
    void steer(const Vec3& p, Vec3& target, uint16_t& blockingPiece) const;
    bool covers(float x, float z) const;
    // Kosten von p bis zum Nexus (Felder; groß = kein Weg ohne Zerstörung)
    float cost(const Vec3& p) const;
    int  cellCount() const { return width_ * height_; }

private:
    int  index(int ci, int cj) const { return (cj - j0_) * width_ + (ci - i0_); }
    bool inGrid(int ci, int cj) const { return ci >= i0_ && cj >= j0_ && ci < i0_ + width_ && cj < j0_ + height_; }
    // Kosten, um von Feld a in den Nachbarn b zu kommen (Bauteile auf der Kante bzw. im Feld), und welches Teil dort
    float stepCost(int ai, int aj, int bi, int bj, uint16_t* piece) const;

    int                   i0_ = 0, j0_ = 0, width_ = 0, height_ = 0; // Feldindizes wie Piece::i/j
    Vec3                  nexus_;
    std::vector<float>    dist_;     // Kosten bis zum Nexus (Felder), 1e9 = unerreichbar
    std::vector<uint8_t>  steep_;    // 1 = zu steil
    std::vector<uint16_t> cellPiece_;  // Palisade/Werkbank im Feld (Teil-ID, 0 = frei)
    std::vector<uint16_t> edgeX_;      // Wand/Tür auf der Kante entlang x am unteren Rand des Felds (zwischen j-1 und j)
    std::vector<uint16_t> edgeZ_;      // Wand/Tür auf der Kante entlang z am linken Rand des Felds (zwischen i-1 und i)
    std::vector<uint16_t> pieceHealth_; // Haltbarkeit je Teil-ID (für die Kosten)
};
