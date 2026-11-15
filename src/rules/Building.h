#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/Crafting.h"
#include "rules/PlayerMovement.h" // BoxCollider

class Terrain;
class World;

// Bausystem der Verteidigung (docs/KONZEPT.md): vorgefertigte Teile auf einem 2-m-Raster, die einrasten. Böden,
// Palisaden und Werkbänke belegen ein Feld, Wände und Türen eine Feldkante (Drehen in 90°-Schritten). Gebäude lenken
// die Gegner um; Wände, Türen und Palisaden halten sie auf (Türen nur sie – Spieler gehen hindurch). Der Server
// entscheidet und verteilt (BuildingsMsg); Bewegung (simulatePlayer) und Platzprüfung rechnen Server und Client gleich.
constexpr float kGridSize = 2.0f;      // m je Feld
constexpr int   kMaxPieces = 600;      // je Partie (Leistung, Netz)
constexpr int   kMaxWorkbenches = 4;
constexpr float kBuildReach = 6.0f;    // m: so weit vor der Figur wird gebaut bzw. abgerissen

enum class PieceKind : uint8_t { Floor = 0, WoodWall = 1, StoneWall = 2, Door = 3, Palisade = 4, Workbench = 5 };
constexpr int kPieceKinds = 6;

struct PieceDef {
    const char*               name;
    bool                      edge;      // auf einer Feldkante (Wand, Tür) statt auf einem Feld
    int                       maxHealth; // 0 = unzerstörbar (Boden)
    std::array<Ingredient, 2> cost;
};
const PieceDef& pieceDef(PieceKind kind);

struct Piece {
    uint16_t  id = 0;
    PieceKind kind = PieceKind::Floor;
    int16_t   i = 0, j = 0; // Feld (x = i * kGridSize .. +kGridSize, z ebenso) bzw. Kante an seinem Rand
    uint8_t   dir = 0;      // Kante: 0 = entlang x (bei z = j * kGridSize), 1 = entlang z (bei x = i * kGridSize)
    uint16_t  health = 0;
};


// Mitte des Teils auf dem Gelände; Kasten (false für Böden: die halten nicht auf)
Vec3 pieceCenter(const Piece& piece, const Terrain& terrain);
bool pieceBox(const Piece& piece, const Terrain& terrain, BoxCollider& box);
// Höhe des Teils über dem tiefsten Punkt darunter (Wände reichen auf schrägem Boden bis hinunter)
void pieceBase(const Piece& piece, const Terrain& terrain, float& low, float& high);

// Teil an der Stelle, auf die man schaut (kBuildReach vor den Füßen, eingerastet); rotation 0..3 (R)
Piece pieceAt(PieceKind kind, const Vec3& feet, float yaw, int rotation);
// Darf es dort stehen? Leer = ja, sonst der Grund (für die Oberfläche). people: Füße aller Figuren (nicht einmauern)
std::string placementProblem(const World& world, std::span<const Piece> pieces, const Piece& piece, float nexusX,
                             float nexusZ, std::span<const Vec3> people);
// Gleicher Platz (Feld bzw. Kante und Ebene: Boden und Aufbau dürfen übereinander)
bool sameSlot(const Piece& a, const Piece& b);
// Liegt ein Bauteil zwischen from und to (waagrecht)? Dann trifft kein Hieb hindurch – weder Gegner noch Spieler
bool attackBlocked(std::span<const BoxCollider> boxes, const Vec3& from, const Vec3& to);
// Teil in Reichweite, auf das man schaut; -1 wenn keins
int findPiece(std::span<const Piece> pieces, const Terrain& terrain, const Vec3& feet, float yaw);
