#include "rules/Pathing.h"

#include <algorithm>
#include <cmath>
#include <queue>

#include "rules/Defense.h"
#include "world/World.h"

namespace {
constexpr float kUnreachable = 1e9f;
constexpr int   kMaxCells = 400;       // cells per side at most (800 m)
constexpr float kSteepNormalY = 0.72f; // steeper: impassable (like PlayerMovement, a good 40°)

// Cost of breaking through a structure (in cells of detour): the more health, the more it prefers to go around
float breakCost(uint16_t health) { return 3.0f + (float)health / 15.0f; }
} // namespace

void FlowField::build(const World& world, std::span<const StructureView> structures, std::span<const StructureDef> defs,
                      const Vec3& goal, float radius, uint16_t goalId, float margin) {
    goal_ = goal;
    // What stands in the way: the structures in the grid that have a box (floors do not)
    struct Piece {
        uint16_t id, health;
        int      i, j, dir;
        bool     edge;
    };
    std::vector<Piece> pieces;
    for (const StructureView& s : structures) {
        const StructureDef& def = structureDef(defs, s.kind);
        if (def.inGrid() && def.hasBox() && s.id != goalId)
            pieces.push_back({s.id, s.health, s.i, s.j, s.dir, def.grid == StructureGrid::Edge});
    }
    const int m = (int)std::ceil(margin / kGridSize);
    int lo_i = (int)std::floor(goal.x / kGridSize) - m, hi_i = (int)std::floor(goal.x / kGridSize) + m;
    int lo_j = (int)std::floor(goal.z / kGridSize) - m, hi_j = (int)std::floor(goal.z / kGridSize) + m;
    for (const Piece& p : pieces) {
        lo_i = std::min(lo_i, p.i - m);
        hi_i = std::max(hi_i, p.i + m);
        lo_j = std::min(lo_j, p.j - m);
        hi_j = std::max(hi_j, p.j + m);
    }
    // At most kMaxCells per side, around the goal (widely scattered buildings then lie partly outside)
    const int ni = (int)std::floor(goal.x / kGridSize), nj = (int)std::floor(goal.z / kGridSize);
    lo_i = std::max(lo_i, ni - kMaxCells / 2);
    hi_i = std::min(hi_i, ni + kMaxCells / 2);
    lo_j = std::max(lo_j, nj - kMaxCells / 2);
    hi_j = std::min(hi_j, nj + kMaxCells / 2);
    i0_ = lo_i;
    j0_ = lo_j;
    width_ = hi_i - lo_i + 1;
    height_ = hi_j - lo_j + 1;
    const size_t n = (size_t)width_ * (size_t)height_;

    const Terrain& terrain = world.terrain();
    steep_.assign(n, 0);
    for (int cj = j0_; cj < j0_ + height_; ++cj)
        for (int ci = i0_; ci < i0_ + width_; ++ci) {
            const float x = ((float)ci + 0.5f) * kGridSize, z = ((float)cj + 0.5f) * kGridSize;
            if (terrain.normalAt(x, z, 1.0f).y < kSteepNormalY) steep_[(size_t)index(ci, cj)] = 1;
        }
    cellPiece_.assign(n, 0);
    edgeX_.assign(n, 0);
    edgeZ_.assign(n, 0);
    uint16_t maxId = 0;
    for (const Piece& p : pieces) maxId = std::max(maxId, p.id);
    pieceHealth_.assign((size_t)maxId + 1, 0);
    for (const Piece& p : pieces) {
        pieceHealth_[p.id] = p.health;
        if (!inGrid(p.i, p.j)) continue;
        const size_t k = (size_t)index(p.i, p.j);
        if (!p.edge) cellPiece_[k] = p.id;
        else if (p.dir == 0) edgeX_[k] = p.id;
        else edgeZ_[k] = p.id;
    }

    // Dijkstra from the goal: cells whose center lies close to it cost 0
    dist_.assign(n, kUnreachable);
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    for (int cj = j0_; cj < j0_ + height_; ++cj)
        for (int ci = i0_; ci < i0_ + width_; ++ci) {
            const float x = ((float)ci + 0.5f) * kGridSize, z = ((float)cj + 0.5f) * kGridSize;
            if (std::hypot(x - goal.x, z - goal.z) < radius + 2.0f) {
                dist_[(size_t)index(ci, cj)] = 0;
                open.push({0.0f, index(ci, cj)});
            }
        }
    while (!open.empty()) {
        const auto [d, k] = open.top();
        open.pop();
        if (d > dist_[(size_t)k]) continue;
        const int bi = i0_ + k % width_, bj = j0_ + k / width_;
        for (int dj = -1; dj <= 1; ++dj)
            for (int di = -1; di <= 1; ++di) {
                if (di == 0 && dj == 0) continue;
                const int ai = bi + di, aj = bj + dj;
                if (!inGrid(ai, aj)) continue;
                // The enemy goes from a to b (towards the goal)
                const float step = stepCost(ai, aj, bi, bj, nullptr);
                if (step >= kUnreachable) continue;
                const size_t ka = (size_t)index(ai, aj);
                if (d + step < dist_[ka]) {
                    dist_[ka] = d + step;
                    open.push({d + step, (int)ka});
                }
            }
    }
}

float FlowField::stepCost(int ai, int aj, int bi, int bj, uint16_t* piece) const {
    if (steep_[(size_t)index(bi, bj)] || steep_[(size_t)index(ai, aj)]) return kUnreachable;
    if (ai != bi && aj != bj) {
        // Diagonally only if both straight ways are free (not past a wall corner)
        uint16_t p1 = 0, p2 = 0;
        if (stepCost(ai, aj, bi, aj, &p1) >= kUnreachable || stepCost(ai, aj, ai, bj, &p2) >= kUnreachable || p1 || p2)
            return kUnreachable;
        const uint16_t cell = cellPiece_[(size_t)index(bi, bj)];
        if (cell) {
            if (piece) *piece = cell;
            return 1.414f + breakCost(pieceHealth_[cell]);
        }
        return 1.414f;
    }
    uint16_t blocker = 0;
    if (ai != bi) blocker = edgeZ_[(size_t)index(std::max(ai, bi), aj)]; // edge between the columns
    else blocker = edgeX_[(size_t)index(ai, std::max(aj, bj))];         // edge between the rows
    if (!blocker) blocker = cellPiece_[(size_t)index(bi, bj)];
    if (piece) *piece = blocker;
    return 1.0f + (blocker ? breakCost(pieceHealth_[blocker]) : 0.0f);
}

bool FlowField::covers(float x, float z) const {
    return inGrid((int)std::floor(x / kGridSize), (int)std::floor(z / kGridSize));
}

float FlowField::cost(const Vec3& p) const {
    const int ci = (int)std::floor(p.x / kGridSize), cj = (int)std::floor(p.z / kGridSize);
    return inGrid(ci, cj) ? dist_[(size_t)index(ci, cj)] : kUnreachable;
}

void FlowField::steer(const Vec3& p, Vec3& target, uint16_t& blocking) const {
    blocking = 0;
    target = goal_;
    const int ci = (int)std::floor(p.x / kGridSize), cj = (int)std::floor(p.z / kGridSize);
    if (!inGrid(ci, cj)) return; // outside: straight to the goal (or to the field)
    const float here = dist_[(size_t)index(ci, cj)];
    if (here <= 0.0f || here >= kUnreachable) return;
    float best = kUnreachable;
    for (int dj = -1; dj <= 1; ++dj)
        for (int di = -1; di <= 1; ++di) {
            if (di == 0 && dj == 0) continue;
            const int bi = ci + di, bj = cj + dj;
            if (!inGrid(bi, bj)) continue;
            uint16_t piece = 0;
            const float step = stepCost(ci, cj, bi, bj, &piece);
            if (step >= kUnreachable) continue;
            const float total = dist_[(size_t)index(bi, bj)] + step;
            if (total < best) {
                best = total;
                blocking = piece;
                target = {((float)bi + 0.5f) * kGridSize, p.y, ((float)bj + 0.5f) * kGridSize};
            }
        }
}
