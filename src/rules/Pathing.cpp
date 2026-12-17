#include "rules/Pathing.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <queue>

#include "rules/Match.h"
#include "rules/PlayerMovement.h"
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

// ---------------------------------------------------------------------------------------------------------------------
// WalkGrid: places to stand on a map of shapes and blocks
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr int   kMaxWalkCells = 1600;     // cells per side at most (800 m)
constexpr int   kMaxPlacesPerCell = 8;    // floors above each other in one cell
constexpr int   kMaxOpened = 200000;      // places a search opens at most
constexpr float kWallCost = 2.0f;         // extra cost of a place beside a wall or an edge (the way keeps off it) ...
constexpr float kNearWallCost = 0.7f;     // ... and of one a cell farther in (a figure that cuts a corner does not fall)
constexpr float kFlat = 0.03f;            // m: tops this close are the same place
// The eight neighbors: four straight ones first (the diagonal ones need both of theirs)
constexpr int kDirs[8][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1}};
constexpr int kDiagonalOf[4][2] = {{0, 1}, {2, 1}, {2, 3}, {0, 3}}; // the straight directions a diagonal one needs

// A solid at one spot: from its bottom to its top (m)
struct Span {
    float bottom, top;
};

// What is solid above the spot (x, z): the ground below it and every shape and box that covers the spot
void columnAt(float x, float z, const Terrain& terrain, std::span<const ShapeCollider> shapes,
              std::span<const BoxCollider> boxes, std::span<const uint32_t> nearShapes,
              std::span<const uint32_t> nearBoxes, std::vector<Span>& out) {
    out.clear();
    out.push_back({-1e9f, terrain.heightAt(x, z)});
    for (const uint32_t i : nearShapes) {
        const ShapeCollider& s = shapes[i];
        if (s.radius > 0) {
            const float dx = x - s.x, dz = z - s.z, d2 = dx * dx + dz * dz;
            if (d2 >= s.radius * s.radius) continue;
            const float h = std::sqrt(s.radius * s.radius - d2), middle = s.bottom + s.radius;
            out.push_back({middle - h, middle + h});
            continue;
        }
        const float sn = std::sin(-s.yaw), cs = std::cos(-s.yaw), dx = x - s.x, dz = z - s.z;
        const float lx = dx * cs - dz * sn, lz = dx * sn + dz * cs;
        if (std::abs(lx) > s.halfWidth || std::abs(lz) > s.halfLength) continue;
        out.push_back({s.bottom, shapeTopAt(s, lx, lz)});
    }
    for (const uint32_t i : nearBoxes) {
        const BoxCollider& b = boxes[i];
        if (x > b.minX && x < b.maxX && z > b.minZ && z < b.maxZ && !b.door) out.push_back({b.bottom, b.top});
    }
}

// The tops of a column a figure can stand on (room above, nothing solid at its feet), low to high
void placesOf(const std::vector<Span>& column, std::vector<float>& out) {
    out.clear();
    for (const Span& s : column) {
        const float t = s.top;
        if (std::ranges::any_of(out, [&](float y) { return std::abs(y - t) < kFlat; })) continue;
        const bool free = std::ranges::all_of(column, [&](const Span& o) {
            return o.top <= t + kFlat || o.bottom >= t + WalkGrid::kHeadroom;
        });
        if (free) out.push_back(t);
    }
    std::ranges::sort(out);
    if (out.size() > (size_t)kMaxPlacesPerCell) out.erase(out.begin(), out.end() - kMaxPlacesPerCell);
}

// Indices of the things whose footprint touches each cell (+ a cell around), as one list per cell (CSR)
template <typename Bounds>
void binByCell(size_t count, Bounds bounds, float x0, float z0, int width, int height, std::vector<int>& start,
               std::vector<uint32_t>& items) {
    std::vector<std::array<int, 4>> range(count);
    start.assign((size_t)width * height + 1, 0);
    for (size_t i = 0; i < count; ++i) {
        float minX, minZ, maxX, maxZ;
        bounds(i, minX, minZ, maxX, maxZ);
        const float c = WalkGrid::kCell;
        range[i] = {std::clamp((int)std::floor((minX - x0) / c) - 1, 0, width - 1),
                    std::clamp((int)std::floor((minZ - z0) / c) - 1, 0, height - 1),
                    std::clamp((int)std::floor((maxX - x0) / c) + 1, 0, width - 1),
                    std::clamp((int)std::floor((maxZ - z0) / c) + 1, 0, height - 1)};
        for (int j = range[i][1]; j <= range[i][3]; ++j)
            for (int k = range[i][0]; k <= range[i][2]; ++k) ++start[(size_t)j * width + k + 1];
    }
    for (size_t k = 1; k < start.size(); ++k) start[k] += start[k - 1];
    items.resize((size_t)start.back());
    std::vector<int> fill(start.begin(), start.end() - 1);
    for (size_t i = 0; i < count; ++i)
        for (int j = range[i][1]; j <= range[i][3]; ++j)
            for (int k = range[i][0]; k <= range[i][2]; ++k) items[(size_t)fill[(size_t)j * width + k]++] = (uint32_t)i;
}
} // namespace

void WalkGrid::build(const Terrain& terrain, std::span<const ShapeCollider> shapes, std::span<const BoxCollider> boxes) {
    places_.clear();
    cellStart_.clear();
    cellOfPlace_.clear();
    width_ = height_ = 0;
    if (shapes.empty() && boxes.empty()) return;
    auto shapeBounds = [&](size_t i, float& minX, float& minZ, float& maxX, float& maxZ) {
        const ShapeCollider& s = shapes[i];
        const float reach = s.radius > 0 ? s.radius : std::hypot(s.halfWidth, s.halfLength);
        minX = s.x - reach, maxX = s.x + reach, minZ = s.z - reach, maxZ = s.z + reach;
    };
    auto boxBounds = [&](size_t i, float& minX, float& minZ, float& maxX, float& maxZ) {
        minX = boxes[i].minX, maxX = boxes[i].maxX, minZ = boxes[i].minZ, maxZ = boxes[i].maxZ;
    };
    // The area: what the shapes and boxes cover and a few meters around it (at most kMaxWalkCells per side)
    float minX = 1e9f, minZ = 1e9f, maxX = -1e9f, maxZ = -1e9f;
    for (size_t i = 0; i < shapes.size() + boxes.size(); ++i) {
        float a, b, c, d;
        if (i < shapes.size()) shapeBounds(i, a, b, c, d);
        else boxBounds(i - shapes.size(), a, b, c, d);
        minX = std::min(minX, a), minZ = std::min(minZ, b), maxX = std::max(maxX, c), maxZ = std::max(maxZ, d);
    }
    constexpr float kMargin = 3.0f;
    x0_ = std::floor((minX - kMargin) / kCell) * kCell;
    z0_ = std::floor((minZ - kMargin) / kCell) * kCell;
    width_ = std::min((int)std::ceil((maxX + kMargin - x0_) / kCell), kMaxWalkCells);
    height_ = std::min((int)std::ceil((maxZ + kMargin - z0_) / kCell), kMaxWalkCells);
    std::vector<int> shapeStart, boxStart;
    std::vector<uint32_t> shapeItems, boxItems;
    binByCell(shapes.size(), shapeBounds, x0_, z0_, width_, height_, shapeStart, shapeItems);
    binByCell(boxes.size(), boxBounds, x0_, z0_, width_, height_, boxStart, boxItems);
    auto inCell = [&](const std::vector<int>& start, const std::vector<uint32_t>& items, int k) {
        return std::span<const uint32_t>(items.data() + start[(size_t)k], (size_t)(start[(size_t)k + 1] - start[(size_t)k]));
    };
    std::vector<Span>  column;
    std::vector<float> tops;
    // The places a spot offers (the cell k is the one whose lists name the things near it)
    auto placesAt = [&](float x, float z, int k, std::vector<float>& out) {
        columnAt(x, z, terrain, shapes, boxes, inCell(shapeStart, shapeItems, k), inCell(boxStart, boxItems, k), column);
        placesOf(column, out);
    };

    // 1. The places of every cell, at its middle
    const int n = width_ * height_;
    cellStart_.assign((size_t)n + 1, 0);
    for (int k = 0; k < n; ++k) {
        placesAt(x0_ + ((float)(k % width_) + 0.5f) * kCell, z0_ + ((float)(k / width_) + 0.5f) * kCell, k, tops);
        cellStart_[(size_t)k] = (int)places_.size();
        for (const float y : tops) {
            Place p;
            p.y = y;
            std::fill(std::begin(p.link), std::end(p.link), (int8_t)-1);
            places_.push_back(p);
            cellOfPlace_.push_back(k);
        }
    }
    cellStart_[(size_t)n] = (int)places_.size();

    // 2. Links to the straight neighbors: up a step, down a drop, and halfway between them no wall (a thin wall
    //    between two cells: the middle of the edge stands on its top, not on the floors). Stairs with steps shallower
    //    than a cell rise two steps from one cell to the next: that is a way too when the middle of the edge stands on
    //    the step between them
    std::vector<float> between;
    for (int k = 0; k < n; ++k) {
        const int ci = k % width_, cj = k / width_;
        for (int d = 0; d < 4; ++d) {
            const int ni = ci + kDirs[d][0], nj = cj + kDirs[d][1];
            if (ni < 0 || nj < 0 || ni >= width_ || nj >= height_) continue;
            const int nk = nj * width_ + ni;
            if (cellStart_[(size_t)nk] == cellStart_[(size_t)nk + 1]) continue;
            bool midDone = false;
            for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a) {
                int best = -1;
                float bestRise = 1e9f;
                for (int b = cellStart_[(size_t)nk]; b < cellStart_[(size_t)nk + 1]; ++b) {
                    const float rise = places_[(size_t)b].y - places_[(size_t)a].y;
                    if (rise > 2.0f * kStepUp + kFlat || rise < -kMaxDrop) continue;
                    if (std::abs(rise) < bestRise) bestRise = std::abs(rise), best = b;
                }
                if (best < 0) continue;
                if (!midDone) { // (the places in the middle of the edge, once per pair of cells)
                    placesAt(x0_ + ((float)ci + 0.5f + 0.5f * (float)kDirs[d][0]) * kCell,
                             z0_ + ((float)cj + 0.5f + 0.5f * (float)kDirs[d][1]) * kCell, k, between);
                    midDone = true;
                }
                const float from = places_[(size_t)a].y, to = places_[(size_t)best].y;
                const float lo = std::min(from, to) - kFlat, hi = std::max(from, to) + kFlat;
                // (up more than a step: only over a step in the middle, each half no higher than a step)
                const bool steps = std::abs(to - from) <= kStepUp + kFlat || to < from;
                if (std::ranges::any_of(between, [&](float y) {
                        return y >= lo && y <= hi && (steps || (y - from <= kStepUp + kFlat && to - y <= kStepUp + kFlat));
                    }))
                    places_[(size_t)a].link[d] = (int8_t)(best - cellStart_[(size_t)nk]);
            }
        }
    }
    // 3. Diagonal links: only where both straight ways around the corner lead there too (no cutting past a wall
    //    corner), and the places beside walls
    for (int k = 0; k < n; ++k) {
        const int ci = k % width_, cj = k / width_;
        for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a) {
            Place& p = places_[(size_t)a];
            p.nearWall = (p.link[0] < 0 || p.link[1] < 0 || p.link[2] < 0 || p.link[3] < 0) ? 2 : 0;
            for (int d = 4; d < 8; ++d) {
                const int s1 = kDiagonalOf[d - 4][0], s2 = kDiagonalOf[d - 4][1];
                if (p.link[s1] < 0 || p.link[s2] < 0) continue;
                const int ni = ci + kDirs[d][0], nj = cj + kDirs[d][1];
                const int nk = nj * width_ + ni;
                // Over the first straight neighbor on and from there along the second
                const int k1 = (cj + kDirs[s1][1]) * width_ + (ci + kDirs[s1][0]);
                const Place& over = places_[(size_t)(cellStart_[(size_t)k1] + p.link[s1])];
                if (over.link[s2] < 0) continue;
                const int target = cellStart_[(size_t)nk] + over.link[s2];
                const float rise = places_[(size_t)target].y - p.y;
                if (rise <= 2.0f * kStepUp + kFlat && rise >= -kMaxDrop) p.link[d] = over.link[s2]; // (both halves are ways)
            }
        }
    }
    // 4. One cell farther in from a wall or an edge counts a little too
    for (int k = 0; k < n; ++k)
        for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a) {
            Place& p = places_[(size_t)a];
            if (p.nearWall) continue;
            for (int d = 0; d < 4 && !p.nearWall; ++d) {
                const int nk = (k / width_ + kDirs[d][1]) * width_ + (k % width_ + kDirs[d][0]);
                if (places_[(size_t)(cellStart_[(size_t)nk] + p.link[d])].nearWall == 2) p.nearWall = 1;
            }
        }
    cost_.assign(places_.size(), 0.0f);
    from_.assign(places_.size(), -1);
    visited_.assign(places_.size(), 0);
    search_ = 0;
}

int WalkGrid::cellOf(float x, float z) const {
    const int ci = (int)std::floor((x - x0_) / kCell), cj = (int)std::floor((z - z0_) / kCell);
    return ci < 0 || cj < 0 || ci >= width_ || cj >= height_ ? -1 : cj * width_ + ci;
}

int WalkGrid::placeAt(const Vec3& feet) const {
    const int k = cellOf(feet.x, feet.z);
    if (k < 0) return -1;
    int best = -1;
    for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a)
        if (places_[(size_t)a].y <= feet.y + 0.6f) best = a; // (low to high: the last one below the feet)
    return best;
}

int WalkGrid::placeNear(const Vec3& feet) const {
    constexpr float kBelow = 1.5f; // m: a place this far below the feet still counts (a jump, a step down)
    constexpr int   kReach = 4;    // cells around that are searched (2 m)
    const int own = placeAt(feet);
    if (own >= 0 && places_[(size_t)own].y >= feet.y - kBelow) return own;
    const int ci = (int)std::floor((feet.x - x0_) / kCell), cj = (int)std::floor((feet.z - z0_) / kCell);
    int best = own;
    int bestDistance = kReach * kReach + 1; // (cells, squared)
    for (int dj = -kReach; dj <= kReach; ++dj)
        for (int di = -kReach; di <= kReach; ++di) {
            const int i = ci + di, j = cj + dj, d2 = di * di + dj * dj;
            if (i < 0 || j < 0 || i >= width_ || j >= height_ || d2 >= bestDistance) continue;
            const int k = j * width_ + i;
            for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a)
                if (const float y = places_[(size_t)a].y; y <= feet.y + 0.6f && y >= feet.y - kBelow) {
                    best = a, bestDistance = d2;
                    break;
                }
        }
    return best;
}

bool WalkGrid::canWalkOnto(const Vec3& feet) const {
    const int k = cellOf(feet.x, feet.z);
    if (k < 0) return true;
    for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a)
        if (const float rise = places_[(size_t)a].y - feet.y; rise <= kStepUp + 0.1f && rise >= -kMaxDrop) return true;
    return false;
}

bool WalkGrid::canStand(const Vec3& feet) const {
    const int k = cellOf(feet.x, feet.z);
    if (k < 0) return true;
    for (int a = cellStart_[(size_t)k]; a < cellStart_[(size_t)k + 1]; ++a)
        if (std::abs(places_[(size_t)a].y - feet.y) <= kStepUp + 0.1f) return true;
    return false;
}

Vec3 WalkGrid::pointOf(int place) const {
    const int k = cellOfPlace_[(size_t)place];
    return {x0_ + ((float)(k % width_) + 0.5f) * kCell, places_[(size_t)place].y, z0_ + ((float)(k / width_) + 0.5f) * kCell};
}

bool WalkGrid::findWay(const Vec3& from, const Vec3& to, std::vector<Vec3>& way) const {
    way.clear();
    const int start = placeNear(from), goal = placeNear(to);
    if (start < 0 || goal < 0) return false;
    if (++search_ == 0) { // (after four billion searches: the marks start over)
        std::ranges::fill(visited_, 0u);
        search_ = 1;
    }
    const Vec3 end = pointOf(goal);
    auto guess = [&](int place) { // A*: the straight distance in cells (never more than the way)
        const Vec3 p = pointOf(place);
        return std::hypot(p.x - end.x, p.z - end.z) / kCell;
    };
    using Entry = std::pair<float, int>;
    std::priority_queue<Entry, std::vector<Entry>, std::greater<>> open;
    visited_[(size_t)start] = search_;
    cost_[(size_t)start] = 0;
    from_[(size_t)start] = -1;
    open.push({guess(start), start});
    int opened = 0;
    bool found = false;
    while (!open.empty() && opened < kMaxOpened) {
        const auto [f, a] = open.top();
        open.pop();
        if (a == goal) {
            found = true;
            break;
        }
        if (f - guess(a) > cost_[(size_t)a] + 1e-3f) continue; // (an older, longer entry)
        ++opened;
        const int k = cellOfPlace_[(size_t)a];
        const Place& p = places_[(size_t)a];
        for (int d = 0; d < 8; ++d) {
            if (p.link[d] < 0) continue;
            const int nk = (k / width_ + kDirs[d][1]) * width_ + (k % width_ + kDirs[d][0]);
            const int b = cellStart_[(size_t)nk] + p.link[d];
            const float g = cost_[(size_t)a] + (d < 4 ? 1.0f : 1.414f) + (places_[(size_t)b].nearWall == 2 ? kWallCost : places_[(size_t)b].nearWall ? kNearWallCost : 0.0f);
            if (visited_[(size_t)b] == search_ && g >= cost_[(size_t)b]) continue;
            visited_[(size_t)b] = search_;
            cost_[(size_t)b] = g;
            from_[(size_t)b] = a;
            open.push({g + guess(b), b});
        }
    }
    if (!found) return false;
    // Back from the goal; only the corners stay (where the direction or the height changes)
    std::vector<int> chain;
    for (int a = goal; a >= 0; a = from_[(size_t)a]) chain.push_back(a);
    std::ranges::reverse(chain);
    for (size_t i = 1; i < chain.size(); ++i) {
        const bool last = i + 1 == chain.size();
        if (!last) {
            const Vec3 a = pointOf(chain[i - 1]), b = pointOf(chain[i]), c = pointOf(chain[i + 1]);
            const bool straight = std::abs((b.x - a.x) - (c.x - b.x)) < 1e-3f && std::abs((b.z - a.z) - (c.z - b.z)) < 1e-3f &&
                                  std::abs((b.y - a.y) - (c.y - b.y)) < 0.05f;
            if (straight) continue;
        }
        way.push_back(pointOf(chain[i]));
    }
    if (way.empty()) way.push_back(end);
    return true;
}
