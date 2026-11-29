// Structures (rules/Structure.h): what server and client compute the same way about them – where one stands in the
// grid, its collision, whether a spot is free, lying in one.
#include "rules/Structure.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "rules/Defense.h"
#include "world/World.h"

namespace {
// Two structures in the same cell do not exclude each other if one is a floor (no box) and the other stands on it
bool layerOf(const StructureDef& def) { return def.hasBox(); }

bool sameSlot(const StructureDef& a, const StructureView& sa, const StructureDef& b, const StructureView& sb) {
    if (a.grid != b.grid || sa.i != sb.i || sa.j != sb.j) return false;
    return a.grid == StructureGrid::Edge ? sa.dir == sb.dir : layerOf(a) == layerOf(b);
}

// Half extents of the box of one in the grid along x and z (quarter turns swap them)
void gridHalf(const StructureDef& def, int dir, float& hx, float& hz) {
    const bool turned = dir % 2 == 1;
    hx = (turned ? def.boxDepth : def.boxWidth) * 0.5f;
    hz = (turned ? def.boxWidth : def.boxDepth) * 0.5f;
}

// Distance of the point from the rectangle around (cx, cz) with these half extents, turned by yaw (0 = inside)
float boxDistance(float cx, float cz, float hx, float hz, float yaw, float x, float z) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float dx = x - cx, dz = z - cz;
    const float lx = c * dx + s * dz, lz = -s * dx + c * dz; // into the frame of the box
    return std::hypot(std::max(std::abs(lx) - hx, 0.0f), std::max(std::abs(lz) - hz, 0.0f));
}

// The footprint of the collision of a structure as such a rectangle; false without a box
bool footprint(const StructureDef& def, const StructureView& s, float& hx, float& hz, float& yaw) {
    if (!def.hasBox()) return false;
    if (def.inGrid()) {
        gridHalf(def, s.dir, hx, hz);
        yaw = 0;
    } else {
        hx = def.boxWidth * 0.5f;
        hz = def.boxDepth * 0.5f;
        yaw = s.yaw;
    }
    return true;
}
} // namespace

const char* structureLookKey(StructureLook look) {
    static const char* const keys[kStructureLooks] = {"crystal", "floor",    "wood_wall", "stone_wall",
                                                      "door",    "palisade", "workbench", "bed"};
    return keys[std::min((size_t)look, (size_t)kStructureLooks - 1)];
}

const StructureDef& structureDef(std::span<const StructureDef> defs, int kind) {
    static const StructureDef plain;
    return defs.empty() ? plain : defs[(size_t)std::clamp(kind, 0, (int)defs.size() - 1)];
}

float structureYawStep(float yaw) {
    // as in the network (Protocol.cpp StructuresMsg): whole 1/256 turns, -128..127
    const int step = (int)std::lround(std::remainder(yaw, 2.0f * kPi) / (2.0f * kPi) * 256.0f) & 0xFF;
    return (float)(int8_t)step / 256.0f * 2.0f * kPi;
}

void gridBase(const StructureDef& def, int i, int j, int dir, const Terrain& terrain, float& low, float& high) {
    const float x0 = (float)i * kGridSize, z0 = (float)j * kGridSize;
    low = 1e9f;
    high = -1e9f;
    auto sample = [&](float x, float z) {
        const float h = terrain.heightAt(x, z);
        low = std::min(low, h);
        high = std::max(high, h);
    };
    if (def.grid == StructureGrid::Edge) {
        for (float t : {0.0f, 0.5f, 1.0f}) dir == 0 ? sample(x0 + t * kGridSize, z0) : sample(x0, z0 + t * kGridSize);
    } else {
        for (float u : {0.0f, 0.5f, 1.0f})
            for (float v : {0.0f, 0.5f, 1.0f}) sample(x0 + u * kGridSize, z0 + v * kGridSize);
    }
}

Vec3 gridCenter(const StructureDef& def, int i, int j, int dir, const Terrain& terrain) {
    float x = (float)i * kGridSize, z = (float)j * kGridSize;
    if (def.grid != StructureGrid::Edge) {
        x += kGridSize * 0.5f;
        z += kGridSize * 0.5f;
    } else if (dir == 0) {
        x += kGridSize * 0.5f;
    } else {
        z += kGridSize * 0.5f;
    }
    return {x, terrain.heightAt(x, z), z};
}

void gridSpot(const StructureDef& def, float x, float z, float yaw, int& i, int& j, int& dir) {
    const int quarter = ((int)std::lround(yaw / (kPi * 0.5f)) % 4 + 4) % 4;
    if (def.grid == StructureGrid::Edge) {
        dir = quarter % 2; // 0: along x, 1: along z
        i = dir == 0 ? (int)std::floor(x / kGridSize) : (int)std::lround(x / kGridSize);
        j = dir == 0 ? (int)std::lround(z / kGridSize) : (int)std::floor(z / kGridSize);
    } else {
        dir = quarter;
        i = (int)std::floor(x / kGridSize);
        j = (int)std::floor(z / kGridSize);
    }
}

void setStructureSpot(StructureView& s, const StructureDef& def, float x, float z, float yaw, const Terrain& terrain) {
    if (def.inGrid()) {
        int i = 0, j = 0, dir = 0;
        gridSpot(def, x, z, yaw, i, j, dir);
        s.i = (int16_t)i;
        s.j = (int16_t)j;
        s.dir = (uint8_t)dir;
        s.position = gridCenter(def, i, j, dir, terrain);
        s.yaw = (float)dir * kPi * 0.5f;
    } else {
        s.i = s.j = 0;
        s.dir = 0;
        s.position = {x, terrain.heightAt(x, z), z};
        s.yaw = structureYawStep(yaw);
    }
}

float structureGround(const Terrain& terrain, const StructureDef& def, float x, float z, float yaw) {
    float lowest = terrain.heightAt(x, z);
    if (!def.hasBox()) return lowest;
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float hx = def.boxWidth * 0.5f - 0.08f, hz = def.boxDepth * 0.5f - 0.08f; // (its legs stand a little inside)
    for (float lx : {-hx, hx})
        for (float lz : {-hz, hz}) // rotated like model.vert
            lowest = std::min(lowest, terrain.heightAt(x + c * lx - s * lz, z + s * lx + c * lz));
    return lowest;
}

void appendStructureColliders(std::span<const StructureView> structures, std::span<const StructureDef> defs,
                              const World& world, std::vector<BoxCollider>& boxes, std::vector<TurnedBox>& furniture) {
    const Terrain& terrain = world.terrain();
    for (const StructureView& s : structures) {
        const StructureDef& def = structureDef(defs, s.kind);
        if (!def.hasBox()) continue;
        if (def.inGrid()) {
            float low = 0, high = 0, hx = 0, hz = 0;
            gridBase(def, s.i, s.j, s.dir, terrain, low, high);
            gridHalf(def, s.dir, hx, hz);
            const Vec3 c = gridCenter(def, s.i, s.j, s.dir, terrain);
            boxes.push_back({c.x - hx, c.z - hz, c.x + hx, c.z + hz, low - 0.5f, high + def.boxHeight, def.door, s.id});
        } else {
            // bottom edge below the ground: on a slope you stand higher on the uphill side than the lowest leg
            const float ground = structureGround(terrain, def, s.position.x, s.position.z, s.yaw);
            furniture.push_back({.x = s.position.x, .z = s.position.z, .halfWidth = def.boxWidth * 0.5f,
                                 .halfLength = def.boxDepth * 0.5f, .yaw = s.yaw, .bottom = ground - 1.0f,
                                 .top = ground + def.boxHeight});
        }
    }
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

StructureView structureInFront(const StructureDef& def, int kind, const Vec3& feet, float yaw, int rotation,
                               const Terrain& terrain) {
    const float sx = std::sin(yaw), cz = -std::cos(yaw);
    StructureView s;
    s.kind = (uint8_t)kind;
    s.health = s.maxHealth = (uint16_t)std::clamp(def.health, 0, 65535);
    if (!def.inGrid()) {
        const float ahead = std::max(kPlaceDistance, def.radius + 1.0f);
        setStructureSpot(s, def, feet.x + sx * ahead, feet.z + cz * ahead, yaw + (float)rotation * kPi * 0.5f, terrain);
        return s;
    }
    const float tx = feet.x + sx * kGridDistance, tz = feet.z + cz * kGridDistance;
    if (def.grid == StructureGrid::Edge) {
        // By itself across the view (the wall stands in front of you), "turn" rotates by 90°
        const bool alongX = (std::abs(cz) >= std::abs(sx)) != (rotation % 2 == 1);
        s.dir = alongX ? 0 : 1;
        s.i = (int16_t)(alongX ? std::floor(tx / kGridSize) : std::lround(tx / kGridSize));
        s.j = (int16_t)(alongX ? std::lround(tz / kGridSize) : std::floor(tz / kGridSize));
    } else {
        s.dir = (uint8_t)(((std::abs(cz) >= std::abs(sx) ? 0 : 1) + rotation) % 4);
        s.i = (int16_t)std::floor(tx / kGridSize);
        s.j = (int16_t)std::floor(tz / kGridSize);
    }
    s.position = gridCenter(def, s.i, s.j, s.dir, terrain);
    s.yaw = (float)s.dir * kPi * 0.5f;
    return s;
}

int replacedStructure(std::span<const StructureView> structures, const StructureDef& def, int kind, uint8_t owner) {
    if (def.perPlayer <= 0 || owner == 255) return -1;
    int count = 0, oldest = -1;
    for (size_t k = 0; k < structures.size(); ++k)
        if (structures[k].kind == kind && structures[k].owner == owner) {
            ++count;
            if (oldest < 0) oldest = (int)k; // (the list is in the order they were placed)
        }
    return count >= def.perPlayer ? oldest : -1;
}

std::string structureSpotProblem(const World& world, std::span<const StructureView> structures,
                                 std::span<const StructureDef> defs, const StructureView& candidate,
                                 std::span<const Vec3> people, uint16_t ignore) {
    const Terrain& terrain = world.terrain();
    const StructureDef& def = structureDef(defs, candidate.kind);
    const Vec3 c = candidate.position;
    // The ground
    if (def.inGrid()) {
        if (!insideArea(world.settings(), c.x, c.z)) return trKey("outside the area");
        if (terrain.isUnderWater(c.x, c.z) || terrain.shoreDistance(c.x, c.z) < 0.5f) return trKey("in the water");
        float low = 0, high = 0;
        gridBase(def, candidate.i, candidate.j, candidate.dir, terrain, low, high);
        if (high - low > 1.6f) return trKey("too steep");
        // Trees: no trunk along the wall or in the middle of the cell
        const bool edge = def.grid == StructureGrid::Edge;
        for (float t : {-0.8f, 0.0f, 0.8f}) {
            if (!edge && t != 0.0f) continue; // cell: only the middle (with a larger radius)
            Vec3 sample = c;
            if (edge) (candidate.dir == 0 ? sample.x : sample.z) += t;
            Vec3 pushed = sample;
            world.resolveCollision(pushed, edge ? 0.3f : 0.7f); // pushes out of a trunk
            if (std::hypot(pushed.x - sample.x, pushed.z - sample.z) > 0.01f) return trKey("a tree is in the way");
        }
    } else if (std::string ground = groundProblem(world, c.x, c.z); !ground.empty()) {
        return ground;
    }
    // The others: two in the grid never share a spot, two that stand free keep out of each other's foot, and no foot
    // reaches into a box
    float hx = 0, hz = 0, boxYaw = 0;
    const bool box = footprint(def, candidate, hx, hz, boxYaw);
    int count = 0, same = 0;
    for (const StructureView& other : structures) {
        if (other.id == ignore && ignore != 0) continue;
        ++count;
        same += other.kind == candidate.kind ? 1 : 0;
        const StructureDef& o = structureDef(defs, other.kind);
        if (def.inGrid() && o.inGrid()) {
            if (sameSlot(def, candidate, o, other)) return trKey("something already stands here");
            continue;
        }
        float ox = 0, oz = 0, oYaw = 0;
        if (!def.inGrid() && !o.inGrid()) {
            if (std::hypot(c.x - other.position.x, c.z - other.position.z) < def.radius + o.radius)
                return trKey("something else stands there");
        } else if (!def.inGrid() && footprint(o, other, ox, oz, oYaw)) { // the foot against a box in the grid
            if (boxDistance(other.position.x, other.position.z, ox, oz, oYaw, c.x, c.z) < def.radius)
                return trKey("something else stands there");
        } else if (def.inGrid() && box) { // the box against a foot
            if (boxDistance(c.x, c.z, hx, hz, boxYaw, other.position.x, other.position.z) < o.radius)
                return trKey("something else stands there");
        }
    }
    if (count >= kMaxStructures) return trKey("too many structures");
    if (def.limit > 0 && same >= def.limit) return trKey("no more of these can stand here");
    if (box)
        for (const Vec3& f : people)
            if (boxDistance(c.x, c.z, hx, hz, boxYaw, f.x, f.z) < 0.45f) return trKey("someone is in the way");
    return {};
}

int findStructure(std::span<const StructureView> structures, std::span<const StructureDef> defs, const Vec3& feet,
                  float yaw) {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestScore = 1e9f;
    for (size_t i = 0; i < structures.size(); ++i) {
        if (!structureDef(defs, structures[i].kind).placeable) continue;
        const Vec3 d{structures[i].position.x - feet.x, 0, structures[i].position.z - feet.z};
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

PlayerState restingState(const World& world, const StructureDef& def, const StructureView& s, const PlayerState& before) {
    PlayerState state = before;
    const float ground = structureGround(world.terrain(), def, s.position.x, s.position.z, s.yaw);
    // The feet lie towards its foot end (the head end is where it faces), a little inside the box
    const float foot = std::max(0.0f, def.boxDepth * 0.5f - 0.27f);
    state.feet = {s.position.x - std::sin(s.yaw) * foot, ground + def.boxHeight, s.position.z + std::cos(s.yaw) * foot};
    state.yaw = s.yaw;
    state.pitch = 0;
    state.velForward = state.velRight = state.velY = 0;
    state.onGround = true;
    state.lying = true;
    return state;
}

Vec3 spawnBeside(const StructureDef& def, const StructureView& s) {
    const float side = (def.hasBox() ? def.boxWidth * 0.5f : def.radius) + 0.5f;
    return {s.position.x + std::cos(s.yaw) * side, 0, s.position.z + std::sin(s.yaw) * side};
}

bool nearStation(std::span<const StructureView> structures, std::span<const StructureDef> defs, const Vec3& feet,
                 std::string_view station) {
    for (const StructureView& s : structures)
        if (structureDef(defs, s.kind).station == station &&
            std::hypot(s.position.x - feet.x, s.position.z - feet.z) <= kStationReach)
            return true;
    return false;
}
