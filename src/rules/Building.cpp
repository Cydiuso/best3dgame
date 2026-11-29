#include "rules/Building.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "rules/Defense.h"
#include "world/World.h"

namespace {
constexpr PieceDef kPieces[kPieceKinds] = {
    {.name = trKey("Wooden floor"), .edge = false, .maxHealth = 0, .cost = {{{kItemWood, 2}}}},
    {.name = trKey("Wooden wall"), .edge = true, .maxHealth = 150, .cost = {{{kItemWood, 4}}}},
    {.name = trKey("Stone wall"), .edge = true, .maxHealth = 400, .cost = {{{kItemStone, 6}}}},
    {.name = trKey("Door"), .edge = true, .maxHealth = 120, .cost = {{{kItemWood, 4}}}},
    {.name = trKey("Palisade"), .edge = false, .maxHealth = 100, .cost = {{{kItemWood, 3}}}},
    {.name = trKey("Workbench"), .edge = false, .maxHealth = 200, .cost = {{{kItemWood, 6}, {kItemStone, 3}}}},
};
constexpr float kWallHalf = 0.15f;   // half the thickness of a wall (m)
constexpr float kWallHeight = 2.6f;  // above the highest point below (m)

bool layerOf(PieceKind kind) { return kind != PieceKind::Floor; } // floors at the bottom, everything else above
} // namespace

const PieceDef& pieceDef(PieceKind kind) { return kPieces[std::min((size_t)kind, (size_t)kPieceKinds - 1)]; }

void pieceBase(const Piece& p, const Terrain& terrain, float& low, float& high) {
    const float x0 = p.i * kGridSize, z0 = p.j * kGridSize;
    low = 1e9f;
    high = -1e9f;
    auto sample = [&](float x, float z) {
        const float h = terrain.heightAt(x, z);
        low = std::min(low, h);
        high = std::max(high, h);
    };
    if (pieceDef(p.kind).edge) {
        for (float t : {0.0f, 0.5f, 1.0f})
            p.dir == 0 ? sample(x0 + t * kGridSize, z0) : sample(x0, z0 + t * kGridSize);
    } else {
        for (float u : {0.0f, 0.5f, 1.0f})
            for (float v : {0.0f, 0.5f, 1.0f}) sample(x0 + u * kGridSize, z0 + v * kGridSize);
    }
}

Vec3 pieceCenter(const Piece& p, const Terrain& terrain) {
    float x = p.i * kGridSize, z = p.j * kGridSize;
    if (!pieceDef(p.kind).edge) {
        x += kGridSize * 0.5f;
        z += kGridSize * 0.5f;
    } else if (p.dir == 0) {
        x += kGridSize * 0.5f;
    } else {
        z += kGridSize * 0.5f;
    }
    return {x, terrain.heightAt(x, z), z};
}

bool pieceBox(const Piece& p, const Terrain& terrain, BoxCollider& box) {
    if (p.kind == PieceKind::Floor) return false;
    float low = 0, high = 0;
    pieceBase(p, terrain, low, high);
    const float x0 = p.i * kGridSize, z0 = p.j * kGridSize;
    box.piece = p.id;
    box.door = p.kind == PieceKind::Door;
    box.bottom = low - 0.5f;
    if (pieceDef(p.kind).edge) {
        box.top = high + kWallHeight;
        if (p.dir == 0) box = {x0, z0 - kWallHalf, x0 + kGridSize, z0 + kWallHalf, box.bottom, box.top, box.door, p.id};
        else box = {x0 - kWallHalf, z0, x0 + kWallHalf, z0 + kGridSize, box.bottom, box.top, box.door, p.id};
        return true;
    }
    if (p.kind == PieceKind::Palisade) {
        box = {x0 + 0.2f, z0 + 0.2f, x0 + kGridSize - 0.2f, z0 + kGridSize - 0.2f, box.bottom, high + 1.7f, false, p.id};
        return true;
    }
    // Workbench: 1.6 x 0.8 m, crosswise depending on rotation
    const float cx = x0 + kGridSize * 0.5f, cz = z0 + kGridSize * 0.5f;
    const float hx = p.dir % 2 == 0 ? 0.8f : 0.4f, hz = p.dir % 2 == 0 ? 0.4f : 0.8f;
    box = {cx - hx, cz - hz, cx + hx, cz + hz, box.bottom, high + 1.0f, false, p.id};
    return true;
}

Piece pieceAt(PieceKind kind, const Vec3& feet, float yaw, int rotation) {
    const float sx = std::sin(yaw), cz = -std::cos(yaw);
    const float tx = feet.x + sx * 3.0f, tz = feet.z + cz * 3.0f; // 3 m in front of the figure
    Piece p;
    p.kind = kind;
    if (pieceDef(kind).edge) {
        // By itself across the view (the wall stands in front of you), R rotates by 90°
        const bool alongX = (std::abs(cz) >= std::abs(sx)) != (rotation % 2 == 1);
        p.dir = alongX ? 0 : 1;
        p.i = (int16_t)(alongX ? std::floor(tx / kGridSize) : std::lround(tx / kGridSize));
        p.j = (int16_t)(alongX ? std::lround(tz / kGridSize) : std::floor(tz / kGridSize));
    } else {
        p.dir = (uint8_t)(((std::abs(cz) >= std::abs(sx) ? 0 : 1) + rotation) % 4);
        p.i = (int16_t)std::floor(tx / kGridSize);
        p.j = (int16_t)std::floor(tz / kGridSize);
    }
    p.health = (uint16_t)pieceDef(kind).maxHealth;
    return p;
}

bool sameSlot(const Piece& a, const Piece& b) {
    const bool edge = pieceDef(a.kind).edge;
    if (edge != pieceDef(b.kind).edge || a.i != b.i || a.j != b.j) return false;
    return edge ? a.dir == b.dir : layerOf(a.kind) == layerOf(b.kind);
}

std::string placementProblem(const World& world, std::span<const Piece> pieces, const Piece& piece,
                             std::span<const KeepClear> taken, std::span<const Vec3> people) {
    const Terrain& terrain = world.terrain();
    const Vec3 c = pieceCenter(piece, terrain);
    if (!insideArea(world.settings(), c.x, c.z)) return trKey("outside the area");
    if (terrain.isUnderWater(c.x, c.z) || terrain.shoreDistance(c.x, c.z) < 0.5f) return trKey("in the water");
    float low = 0, high = 0;
    pieceBase(piece, terrain, low, high);
    if (high - low > 1.6f) return trKey("too steep");
    for (const KeepClear& k : taken) // a structure (rules/Structure.h): its foot and room to walk around it
        if (std::hypot(c.x - k.x, c.z - k.z) < k.radius + 1.5f) return trKey("something else stands there");
    // Trees: no trunk along the wall or in the middle of the cell
    const bool edge = pieceDef(piece.kind).edge;
    for (float t : {-0.8f, 0.0f, 0.8f}) {
        if (!edge && t != 0.0f) continue; // cell: only the middle (with a larger radius)
        Vec3 sample = c;
        if (edge) (piece.dir == 0 ? sample.x : sample.z) += t;
        Vec3 pushed = sample;
        world.resolveCollision(pushed, edge ? 0.3f : 0.7f); // pushes out of a trunk
        if (std::hypot(pushed.x - sample.x, pushed.z - sample.z) > 0.01f) return trKey("a tree is in the way");
    }
    int count = 0, benches = 0;
    for (const Piece& other : pieces) {
        if (sameSlot(other, piece)) return trKey("something already stands here");
        ++count;
        benches += other.kind == PieceKind::Workbench ? 1 : 0;
    }
    if (count >= kMaxPieces) return trKey("too many building pieces");
    if (piece.kind == PieceKind::Workbench && benches >= kMaxWorkbenches) return trKey("at most four workbenches");
    BoxCollider box{};
    if (pieceBox(piece, terrain, box))
        for (const Vec3& f : people)
            if (f.x > box.minX - 0.45f && f.x < box.maxX + 0.45f && f.z > box.minZ - 0.45f && f.z < box.maxZ + 0.45f)
                return trKey("someone is in the way");
    return {};
}

bool attackBlocked(std::span<const BoxCollider> boxes, const Vec3& from, const Vec3& to) {
    const float dx = to.x - from.x, dz = to.z - from.z;
    for (const BoxCollider& box : boxes) {
        // Segment against rectangle (slab method in x and z)
        float t0 = 0.0f, t1 = 1.0f;
        auto slab = [&](float start, float d, float lo, float hi) {
            if (std::abs(d) < 1e-6f) return start >= lo && start <= hi;
            float a = (lo - start) / d, b = (hi - start) / d;
            if (a > b) std::swap(a, b);
            t0 = std::max(t0, a);
            t1 = std::min(t1, b);
            return t0 <= t1;
        };
        if (slab(from.x, dx, box.minX, box.maxX) && slab(from.z, dz, box.minZ, box.maxZ)) return true;
    }
    return false;
}

int findPiece(std::span<const Piece> pieces, const Terrain& terrain, const Vec3& feet, float yaw) {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestScore = 1e9f;
    for (size_t i = 0; i < pieces.size(); ++i) {
        const Vec3 c = pieceCenter(pieces[i], terrain);
        const Vec3 d{c.x - feet.x, 0, c.z - feet.z};
        const float dist = length(d);
        if (dist > kBuildReach) continue;
        const float facing = dist > 0.5f ? dot(d, forward) / dist : 1.0f;
        if (facing < 0.6f) continue;
        const float score = dist * (1.5f - facing);
        if (score < bestScore) {
            bestScore = score;
            best = (int)i;
        }
    }
    return best;
}
