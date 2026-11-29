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
