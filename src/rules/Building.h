#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/Crafting.h"
#include "rules/PlayerMovement.h" // BoxCollider
#include "rules/Structure.h"      // KeepClear

class Terrain;
class World;

// Building system of the defense (docs/CONCEPT.md): prefabricated pieces on a 2 m grid that snap in. Floors, palisades
// and workbenches occupy a cell, walls and doors a cell edge (rotation in 90° steps). Buildings divert the enemies;
// walls, doors and palisades stop them (doors only them – players walk through). The server decides and distributes
// (BuildingsMsg); movement (simulatePlayer) and placement checks are computed the same by server and client.
constexpr float kGridSize = 2.0f;      // m per cell
constexpr int   kMaxPieces = 600;      // per match (performance, network)
constexpr int   kMaxWorkbenches = 4;
constexpr float kBuildReach = 6.0f;    // m: building and tearing down happens this far in front of the figure

enum class PieceKind : uint8_t { Floor = 0, WoodWall = 1, StoneWall = 2, Door = 3, Palisade = 4, Workbench = 5 };
constexpr int kPieceKinds = 6;

struct PieceDef {
    const char*               name;
    bool                      edge;      // on a cell edge (wall, door) instead of on a cell
    int                       maxHealth; // 0 = indestructible (floor)
    std::array<Ingredient, 2> cost;
};
const PieceDef& pieceDef(PieceKind kind);

struct Piece {
    uint16_t  id = 0;
    PieceKind kind = PieceKind::Floor;
    int16_t   i = 0, j = 0; // cell (x = i * kGridSize .. +kGridSize, z likewise) or an edge on its border
    uint8_t   dir = 0;      // edge: 0 = along x (at z = j * kGridSize), 1 = along z (at x = i * kGridSize)
    uint16_t  health = 0;
};


// Center of the piece on the terrain; box (false for floors: they do not block)
Vec3 pieceCenter(const Piece& piece, const Terrain& terrain);
bool pieceBox(const Piece& piece, const Terrain& terrain, BoxCollider& box);
// Height of the piece above the lowest point below it (walls reach down on sloped ground)
void pieceBase(const Piece& piece, const Terrain& terrain, float& low, float& high);

// Piece at the spot you look at (kBuildReach in front of the feet, snapped); rotation 0..3 (R)
Piece pieceAt(PieceKind kind, const Vec3& feet, float yaw, int rotation);
// May it stand there? Empty = yes, otherwise the reason (for the UI). people: feet of all figures (do not wall anyone
// in)
std::string placementProblem(const World& world, std::span<const Piece> pieces, const Piece& piece,
                             std::span<const KeepClear> taken, std::span<const Vec3> people);
// Same spot (cell or edge and layer: floor and structure may be on top of each other)
bool sameSlot(const Piece& a, const Piece& b);
// Is a building piece between from and to (horizontally)? Then no blow passes through – neither enemy nor player
bool attackBlocked(std::span<const BoxCollider> boxes, const Vec3& from, const Vec3& to);
// Piece within reach that you look at; -1 if none
int findPiece(std::span<const Piece> pieces, const Terrain& terrain, const Vec3& feet, float yaw);
