#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "math/Math.h"
#include "rules/Structure.h"

class World;

// Pathfinding of the enemies to a goal (a structure they have the order to attack, rules/Structure.h): a flow field
// (Dijkstra from the goal) on the 2 m grid of the structures. Every cell knows the cost to the goal; an enemy goes to
// the cheapest neighbor. Structures in the grid with a box (walls, doors, palisades) are not impassable but expensive
// (by their health): if there is a way around, the enemies take it; if the goal is walled in, the cheapest way leads
// through the weakest spot – if a structure is in the way there, they attack it (docs/CONCEPT.md, point B). Steep
// slopes are impassable. Outside the field (far from goal and buildings) they walk straight towards the goal.
class FlowField {
public:
    // Recompute (after every change of the structures or the goal). The field covers the goal and all structures in
    // the grid, plus margin m of border. radius: the foot of the goal (m) – cells this close and 2 m more cost
    // nothing. goalId: the structure that is the goal (it does not stand in its own way)
    void build(const World& world, std::span<const StructureView> structures, std::span<const StructureDef> defs,
               const Vec3& goal, float radius, uint16_t goalId = 0, float margin = 50.0f);

    // Next target from p towards the goal (center of the next cell or the goal itself) and the structure that blocks
    // this step (0 = none)
    void steer(const Vec3& p, Vec3& target, uint16_t& blocking) const;
    bool covers(float x, float z) const;
    // Cost from p to the goal (cells; large = no way without destruction)
    float cost(const Vec3& p) const;
    int  cellCount() const { return width_ * height_; }

private:
    int  index(int ci, int cj) const { return (cj - j0_) * width_ + (ci - i0_); }
    bool inGrid(int ci, int cj) const { return ci >= i0_ && cj >= j0_ && ci < i0_ + width_ && cj < j0_ + height_; }
    // Cost to get from cell a into the neighbor b (structures on the edge or in the cell), and which one is there
    float stepCost(int ai, int aj, int bi, int bj, uint16_t* piece) const;

    int                   i0_ = 0, j0_ = 0, width_ = 0, height_ = 0; // cell indices like StructureView::i/j
    Vec3                  goal_;
    std::vector<float>    dist_;     // cost to the goal (cells), 1e9 = unreachable
    std::vector<uint8_t>  steep_;    // 1 = too steep
    std::vector<uint16_t> cellPiece_;  // palisade/workbench in the cell (structure ID, 0 = free)
    std::vector<uint16_t> edgeX_;      // wall/door on the edge along x at the lower border of the cell (between j-1 and j)
    std::vector<uint16_t> edgeZ_;      // wall/door on the edge along z at the left border of the cell (between i-1 and i)
    std::vector<uint16_t> pieceHealth_; // health per structure ID (for the cost)
};

struct ShapeCollider;
struct BoxCollider;
class Terrain;

// Ways of the computer players on a map built of shapes and blocks: halls, doors, stairs, galleries above floors. A
// grid of kCell cells over the map; in every cell the places a figure can stand – the top of the ground, of a shape or
// of a block with room for the figure above it (several above each other: the floor of a room and the gallery over
// it). A place is linked to a place of a neighboring cell if a figure walks there: up at most a step (stairs, ramps),
// down a drop of at most kMaxDrop (it jumps off a gallery), and halfway between them is no wall. Built once with the
// map from its fixed shapes and blocks (what the logic moves is not in it); a way is an A* search over the places.
class WalkGrid {
public:
    static constexpr float kCell = 0.5f;      // m: width of a cell (thinner walls than this may slip through)
    static constexpr float kHeadroom = 1.8f;  // m of room above a place (a figure: kBodyHeight)
    static constexpr float kMaxDrop = 4.5f;   // m: deeper drops are no way (a pit, an abyss)

    // Over everything the shapes and boxes cover, with a margin; empty if there are none
    void build(const Terrain& terrain, std::span<const ShapeCollider> shapes, std::span<const BoxCollider> boxes);
    bool   empty() const { return places_.empty(); }
    size_t placeCount() const { return places_.size(); }
    int    cellCount() const { return width_ * height_; }
    // The way from the feet `from` to `to`: corner points (feet heights), the last one is the place of `to`. False if
    // there is none: one of them stands on no place of the grid (in the air, outside) or no link leads there
    bool findWay(const Vec3& from, const Vec3& to, std::vector<Vec3>& way) const;
    // Whether a figure can stand at this spot at about this height (a step to the side: not over an edge). Without a
    // grid (or outside it): true
    bool canStand(const Vec3& feet) const;
    // Whether a step onto this spot keeps a figure on the grid: a place there no higher than a step and no deeper than
    // kMaxDrop below the feet (an edge it may jump down; not into an abyss). Without a grid (or outside it): true
    bool canWalkOnto(const Vec3& feet) const;

private:
    struct Place {
        float   y = 0;             // m: height of the surface
        int8_t  link[8];           // per direction (kDirs in Pathing.cpp): index among the places of that cell, -1 none
        uint8_t nearWall = 0;      // 2 = a straight neighbor is no way (a wall, an edge), 1 = one of those is next to
                                   // it: the way keeps off walls and edges
    };
    int  cellOf(float x, float z) const; // -1 = outside
    int  placeAt(const Vec3& feet) const; // index into places_ (-1 = none): the highest place not above the feet
    // placeAt, or where that lies far below the feet (a spot inside a block, over an edge, in the air) the nearest place
    // a few cells around at about the height of the feet
    int  placeNear(const Vec3& feet) const;
    Vec3 pointOf(int place) const;

    float              x0_ = 0, z0_ = 0;  // m: corner of the first cell
    int                width_ = 0, height_ = 0;
    std::vector<int>   cellStart_;        // places of cell k: places_[cellStart_[k] .. cellStart_[k + 1]), low to high
    std::vector<int>   cellOfPlace_;
    std::vector<Place> places_;
    // Search state, kept between the searches (no allocation per search)
    mutable std::vector<float>    cost_;
    mutable std::vector<int>      from_;
    mutable std::vector<uint32_t> visited_;
    mutable uint32_t              search_ = 0;
};
