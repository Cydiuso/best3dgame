#include "rules/PlayerMovement.h"

#include <algorithm>
#include <cmath>

#include "rules/Match.h"
#include "rules/PlayStyle.h"
#include "rules/SideScroller.h"
#include "world/PixelGround.h"
#include "world/World.h"

namespace {
constexpr float kRadius      = kPlayerRadius;
constexpr float kWalkSpeed   = 5.0f;   // m/s
constexpr float kSprintSpeed = 9.0f;   // m/s
constexpr float kAccel       = 12.0f;  // how fast the target velocity is reached
constexpr float kGravity     = 20.0f;  // m/s² (a bit more than real, feels snappier)
constexpr float kJumpSpeed   = 7.0f;   // m/s -> jump height v²/2g ≈ 1.2 m
constexpr float kGroundSnap  = 0.4f;   // stay on the ground downhill as long as the distance is smaller
constexpr float kBodyHeight  = kFigureHeight; // m, for overlap with other figures and trunks
constexpr float kSteepNormalY = 0.74f; // normal flatter than this (slope steeper than ~42°): not walkable
constexpr float kSlideSpeed  = 4.0f;   // m/s, this fast you slide down a very steep slope
// Swimming: from chest depth (share of the eye height) on the figure floats at the surface, feet this deep below it
constexpr float kSwimDepthOfEye = 0.75f;
constexpr float kSwimSpeed      = 2.2f;  // m/s; fast swimming (Shift) costs stamina like sprinting
constexpr float kSwimFastSpeed  = 3.6f;  // m/s
constexpr float kFloatRate      = 6.0f;  // 1/s: this fast the height adapts to the water level
constexpr float kFlySpeed       = 6.0f;  // m/s, flying (debug); with Shift kFlyFastSpeed
constexpr float kFlyFastSpeed   = 24.0f; // m/s
constexpr float kFlyMinY = -500.0f, kFlyMaxY = 3000.0f; // m, you may fly this far down/up

const WalkRules& walkOf(const MoveObstacles& obstacles) { return obstacles.walk ? *obstacles.walk : kPlainWalk; }

// You cannot walk up steep slopes: the uphill share of the step (mx, mz in m) is dropped – along the slope and downhill
// it continues. Whoever stands on such a slope slowly slides down (the steeper, the faster).
// The mountains around the valley can thus only be climbed at flatter spots.
void limitSlope(const Terrain& terrain, const Vec3& feet, float& mx, float& mz, float dt) {
    const Vec3 n = terrain.normalAt(feet.x + mx, feet.z + mz, 0.5f);
    if (n.y >= kSteepNormalY) return;
    const float horizontal = std::sqrt(n.x * n.x + n.z * n.z);
    if (horizontal < 1e-5f) return;
    const float downX = n.x / horizontal, downZ = n.z / horizontal; // horizontal part of the normal points downhill
    const float uphill = -(mx * downX + mz * downZ);
    if (uphill > 0.0f) {
        mx += downX * uphill;
        mz += downZ * uphill;
    }
    const float slide = kSlideSpeed * dt * smoothstep(kSteepNormalY, kSteepNormalY - 0.15f, n.y);
    mx += downX * slide;
    mz += downZ * slide;
}

// Nearest point of the trunk center line to (x, z), measured horizontally; returns the point and the distance
Vec3 closestOnLog(const LogCollider& log, float x, float z, float& distance) {
    const float dx = log.b.x - log.a.x, dz = log.b.z - log.a.z;
    const float lenSq = dx * dx + dz * dz;
    const float t = lenSq > 1e-6f ? std::clamp(((x - log.a.x) * dx + (z - log.a.z) * dz) / lenSq, 0.0f, 1.0f) : 0.0f;
    const Vec3 p = log.a + (log.b - log.a) * t;
    distance = std::sqrt((x - p.x) * (x - p.x) + (z - p.z) * (z - p.z));
    return p;
}

// Point (x, z) into the frame of a rotated box (local x across, z along) and back; rotation like model.vert and rotY in
// models/ModelKit.h: world = center + (c x - s z, s x + c z)
void toBox(const TurnedBox& box, float x, float z, float& lx, float& lz) {
    const float c = std::cos(box.yaw), s = std::sin(box.yaw), dx = x - box.x, dz = z - box.z;
    lx = c * dx + s * dz;
    lz = -s * dx + c * dz;
}
void fromBox(const TurnedBox& box, float lx, float lz, float& x, float& z) {
    const float c = std::cos(box.yaw), s = std::sin(box.yaw);
    x = box.x + c * lx - s * lz;
    z = box.z + s * lx + c * lz;
}
bool overBox(const TurnedBox& box, const Vec3& feet) {
    float lx, lz;
    toBox(box, feet.x, feet.z, lx, lz);
    return std::abs(lx) <= box.halfWidth && std::abs(lz) <= box.halfLength;
}

// Shapes of the map: the point (x, z) in the frame of the shape (as toBox) and a quick test whether it is near at all
void toShape(const ShapeCollider& s, float x, float z, float& lx, float& lz) {
    const float c = std::cos(s.yaw), sn = std::sin(s.yaw), dx = x - s.x, dz = z - s.z;
    lx = c * dx + sn * dz;
    lz = -sn * dx + c * dz;
}
void fromShape(const ShapeCollider& s, float lx, float lz, float& x, float& z) {
    const float c = std::cos(s.yaw), sn = std::sin(s.yaw);
    x = s.x + c * lx - sn * lz;
    z = s.z + sn * lx + c * lz;
}
bool nearShape(const ShapeCollider& s, const Vec3& feet, float radius = kRadius) {
    const float reach = (s.radius > 0 ? s.radius : std::sqrt(s.halfWidth * s.halfWidth + s.halfLength * s.halfLength)) + radius;
    return std::abs(feet.x - s.x) < reach && std::abs(feet.z - s.z) < reach;
}
// Surface of a sphere above the horizontal distance d from its axis (the equator beyond the radius)
float sphereTop(const ShapeCollider& s, float d) {
    const float center = s.bottom + s.radius;
    return d < s.radius ? center + std::sqrt(s.radius * s.radius - d * d) : center;
}

static bool raisedSpot(const RoadSpot& s) { return std::max(s.piece->raisedA, s.piece->raisedB) > 0.05f; }

// Out of raised roads: rails keep whoever is on the deck on it, the dam below keeps others out – except in the opening
// above a lower road (the bridge), into which it pushes back if that is the shorter way
static void resolveRaisedRoads(Vec3& feet, const MoveObstacles& obstacles, float radius) {
    const float stepUp = walkOf(obstacles).stepUp;
    constexpr float kAround = 10.0f; // m beyond a road's width: so the way back into an opening is known
    RoadSpot spots[kMaxRoadSpots];
    int      count = roadSpots(obstacles.roads, feet, radius + kAround, spots);
    const RoadSpot* deck = nullptr; // the nearest raised pass whose surface carries the figure
    for (int i = 0; i < count; ++i) {
        const RoadSpot& s = spots[i];
        if (!raisedSpot(s) || feet.y < s.surface - stepUp - 0.01f || feet.y >= s.surface + 3.0f) continue;
        if (!deck || s.dist < deck->dist) deck = &s;
    }
    if (deck && deck->raised >= kRoadRailFrom && deck->dist > deck->piece->halfWidth - radius &&
        deck->dist < deck->piece->halfWidth + radius && deck->dist > 1e-4f) { // at the rail: back onto the deck
        const float back = deck->dist - (deck->piece->halfWidth - radius);
        feet.x -= deck->ex / deck->dist * back;
        feet.z -= deck->ez / deck->dist * back;
        count = roadSpots(obstacles.roads, feet, radius + kAround, spots);
    }
    for (int i = 0; i < count; ++i) {
        const RoadSpot& s = spots[i];
        const float half = s.piece->halfWidth;
        if (!raisedSpot(s) || feet.y >= s.surface - stepUp - 0.01f || s.dist >= half + radius || s.dist < 1e-4f) continue;
        // Below the deck: is a lower road here (the opening of a bridge)?
        float intoOpening = 1e9f, ox = 0, oz = 0; // the way back into the opening
        for (int j = 0; j < count; ++j) {
            const RoadSpot& l = spots[j];
            if (l.surface > s.surface - kRoadUnderpassDepth) continue;
            const float reach = l.piece->halfWidth + kRoadUnderpassMargin;
            if (l.dist <= reach) {
                intoOpening = 0;
                break;
            }
            if (l.dist - reach < intoOpening) {
                intoOpening = l.dist - reach;
                ox = -l.ex / l.dist;
                oz = -l.ez / l.dist;
            }
        }
        if (intoOpening == 0) continue;
        const float out = half + radius - s.dist; // sideways out of the dam
        if (intoOpening < out) {
            feet.x += ox * intoOpening;
            feet.z += oz * intoOpening;
        } else {
            feet.x += s.ex / s.dist * out;
            feet.z += s.ez / s.dist * out;
        }
        break; // (one push per step: the spots are from before it)
    }
}

// Push out of other figures and trunks (horizontally only). Trunks whose top edge lies at most a step above the feet
// do not block: you step onto them (see groundHeight). radius: of the body pushed out (a vehicle is wider than a figure)
void resolveObstacles(Vec3& feet, const MoveObstacles& obstacles, float radius = kRadius) {
    const float stepUp = walkOf(obstacles).stepUp;
    if (!obstacles.roads.empty()) resolveRaisedRoads(feet, obstacles, radius);
    for (size_t i = 0; i < obstacles.players.size() + obstacles.crowd.size(); ++i) {
        const bool crowd = i >= obstacles.players.size();
        const Vec3& other = crowd ? obstacles.crowd[i - obstacles.players.size()] : obstacles.players[i];
        if (std::abs(other.y - feet.y) > kBodyHeight) continue; // above or below each other
        const float dx = feet.x - other.x, dz = feet.z - other.z;
        const float minDist = crowd ? obstacles.crowdDistance : radius + kRadius;
        const float distSq = dx * dx + dz * dz;
        if (distSq >= minDist * minDist) continue;
        const float dist = std::sqrt(distSq);
        if (dist < 1e-4f) { // exactly on top of each other (e.g. revived at the same time): firmly to the side
            feet.x += minDist;
            continue;
        }
        feet.x += dx / dist * (minDist - dist);
        feet.z += dz / dist * (minDist - dist);
    }
    // Vehicles: nobody passes through them (a vehicle itself has already been shoved out of them in driveStep)
    for (const VehicleBody& other : obstacles.vehicles) {
        if (std::abs(other.feet.y - feet.y) > kBodyHeight) continue;
        float       nx = 0, nz = 0;
        const float free = outlineDistance(other.outline(), feet.x, feet.z, &nx, &nz);
        if (free >= radius) continue;
        feet.x += nx * (radius - free);
        feet.z += nz * (radius - free);
    }
    // Building pieces: out of the box (enlarged by the body radius) on the shortest way
    for (const BoxCollider& box : obstacles.boxes) {
        if ((box.door && obstacles.throughDoors) || feet.y + kBodyHeight <= box.bottom || feet.y >= box.top) continue;
        const float cx = std::clamp(feet.x, box.minX, box.maxX), cz = std::clamp(feet.z, box.minZ, box.maxZ);
        const float dx = feet.x - cx, dz = feet.z - cz, distSq = dx * dx + dz * dz;
        if (distSq >= radius * radius) continue;
        if (distSq > 1e-8f) { // outside, but too close: push away from the nearest spot
            const float dist = std::sqrt(distSq);
            feet.x = cx + dx / dist * radius;
            feet.z = cz + dz / dist * radius;
            continue;
        }
        // Right in the middle: out to the nearest side
        const float left = feet.x - box.minX, right = box.maxX - feet.x, front = feet.z - box.minZ, back = box.maxZ - feet.z;
        const float least = std::min({left, right, front, back});
        if (least == left) feet.x = box.minX - radius;
        else if (least == right) feet.x = box.maxX + radius;
        else if (least == front) feet.z = box.minZ - radius;
        else feet.z = box.maxZ + radius;
    }
    // Furniture: like the building pieces, only in the rotated frame of the box. Whoever stands on top is not pushed
    for (const TurnedBox& box : obstacles.furniture) {
        if (feet.y + kBodyHeight <= box.bottom || feet.y >= box.top - 0.01f) continue;
        float lx, lz;
        toBox(box, feet.x, feet.z, lx, lz);
        const float cx = std::clamp(lx, -box.halfWidth, box.halfWidth), cz = std::clamp(lz, -box.halfLength, box.halfLength);
        const float dx = lx - cx, dz = lz - cz, distSq = dx * dx + dz * dz;
        if (distSq >= radius * radius) continue;
        if (distSq > 1e-8f) {
            const float dist = std::sqrt(distSq);
            lx = cx + dx / dist * radius;
            lz = cz + dz / dist * radius;
        } else { // right in the middle: out to the nearest side
            const float side = box.halfWidth - std::abs(lx), end = box.halfLength - std::abs(lz);
            if (side <= end) lx = (lx < 0 ? -1.0f : 1.0f) * (box.halfWidth + radius);
            else lz = (lz < 0 ? -1.0f : 1.0f) * (box.halfLength + radius);
        }
        fromBox(box, lx, lz, feet.x, feet.z);
    }
    // Shapes of the map: like the furniture, but whoever is at most a step below the top face at the nearest spot
    // walks onto it (steps of stairs, ramps); spheres like an upright cylinder up to their surface
    for (const ShapeCollider& shape : obstacles.shapes) {
        if (!nearShape(shape, feet, radius) || feet.y + kBodyHeight <= shape.bottom) continue;
        if (shape.radius > 0) {
            const float dx = feet.x - shape.x, dz = feet.z - shape.z, dist = std::sqrt(dx * dx + dz * dz);
            const float minDist = shape.radius + radius;
            if (dist >= minDist || feet.y >= sphereTop(shape, dist) - stepUp) continue;
            if (dist < 1e-4f) feet.x = shape.x + minDist;
            else {
                feet.x = shape.x + dx / dist * minDist;
                feet.z = shape.z + dz / dist * minDist;
            }
            continue;
        }
        float lx, lz;
        toShape(shape, feet.x, feet.z, lx, lz);
        const float cx = std::clamp(lx, -shape.halfWidth, shape.halfWidth);
        const float cz = std::clamp(lz, -shape.halfLength, shape.halfLength);
        const float dx = lx - cx, dz = lz - cz, distSq = dx * dx + dz * dz;
        if (distSq >= radius * radius || feet.y >= shapeTopAt(shape, cx, cz) - stepUp) continue;
        if (distSq > 1e-8f) {
            const float dist = std::sqrt(distSq);
            lx = cx + dx / dist * radius;
            lz = cz + dz / dist * radius;
        } else { // inside (e.g. a slope too steep to walk up): out to the nearest side
            const float side = shape.halfWidth - std::abs(lx), end = shape.halfLength - std::abs(lz);
            if (side <= end) lx = (lx < 0 ? -1.0f : 1.0f) * (shape.halfWidth + radius);
            else lz = (lz < 0 ? -1.0f : 1.0f) * (shape.halfLength + radius);
        }
        fromShape(shape, lx, lz, feet.x, feet.z);
    }
    for (const LogCollider& log : obstacles.logs) {
        float dist = 0;
        const Vec3 p = closestOnLog(log, feet.x, feet.z, dist);
        const float minDist = log.radius + radius;
        if (dist >= minDist) continue;
        const float top = p.y + log.radius, bottom = p.y - log.radius;
        if ((log.walkable && feet.y >= top - stepUp) || feet.y + kBodyHeight <= bottom) continue; // on top/below
        Vec3 away{feet.x - p.x, 0, feet.z - p.z};
        if (dist < 1e-4f) away = Vec3{-(log.b.z - log.a.z), 0, log.b.x - log.a.x}; // across the trunk
        away = normalize(away);
        feet.x = p.x + away.x * minDist;
        feet.z = p.z + away.z * minDist;
    }
}

// Height the feet can stand on: terrain or a trunk below (if you are not too far below it). fallen: m the feet have come
// down in this step already - what they went through on the way caught them, however low a step the figure takes
float groundHeight(const World& world, const Vec3& feet, const MoveObstacles& obstacles, float fallen = 0) {
    const float stepUp = std::max(walkOf(obstacles).stepUp, fallen + 0.001f);
    float ground = std::max(world.terrain().heightAt(feet.x, feet.z), world.stumpGround(feet, obstacles.felled, stepUp));
    for (const LogCollider& log : obstacles.logs) {
        if (!log.walkable) continue;
        float dist = 0;
        const Vec3 p = closestOnLog(log, feet.x, feet.z, dist);
        if (dist >= log.radius) continue;
        // Surface of the round trunk at this spot
        const float top = p.y + std::sqrt(std::max(0.0f, log.radius * log.radius - dist * dist));
        if (feet.y >= top - stepUp) ground = std::max(ground, top);
    }
    // Standing on raised roads (ramps, bridges): their surface carries whoever is no more than a step below it
    if (!obstacles.roads.empty()) {
        RoadSpot    spots[kMaxRoadSpots];
        const int   count = roadSpots(obstacles.roads, feet, 0.0f, spots);
        for (int i = 0; i < count; ++i)
            if (raisedSpot(spots[i]) && feet.y >= spots[i].surface - stepUp) ground = std::max(ground, spots[i].surface);
    }
    // Standing on furniture (jumped up); from the side resolveObstacles pushes out
    for (const TurnedBox& box : obstacles.furniture)
        if (feet.y >= box.top - stepUp && overBox(box, feet)) ground = std::max(ground, box.top);
    // Standing on shapes: the top face below the feet (slanted on ramps), the surface of a sphere. A box carries the
    // feet a little beyond its edge too (kStandReach): stairs whose steps are shallower than the figure is wide would
    // otherwise stop it - its circle touches the step after the next one (too high, pushed back) before its middle is
    // over the next one (the one it could walk onto)
    constexpr float kStandReach = 0.2f; // m beyond the edge of a box
    for (const ShapeCollider& shape : obstacles.shapes) {
        if (!nearShape(shape, feet)) continue;
        float top = -1e9f;
        if (shape.radius > 0) {
            const float dist = std::hypot(feet.x - shape.x, feet.z - shape.z);
            if (dist < shape.radius) top = sphereTop(shape, dist);
        } else {
            float lx, lz;
            toShape(shape, feet.x, feet.z, lx, lz);
            const float cx = std::clamp(lx, -shape.halfWidth, shape.halfWidth);
            const float cz = std::clamp(lz, -shape.halfLength, shape.halfLength);
            if ((lx - cx) * (lx - cx) + (lz - cz) * (lz - cz) <= kStandReach * kStandReach) top = shapeTopAt(shape, cx, cz);
        }
        if (feet.y >= top - stepUp) ground = std::max(ground, top);
    }
    return ground;
}

// Standing on something the logic moves (a lift, a platform): it carries the figure along – before the step, so the
// usual collision then finds the feet on it again. Free movement stands on shapes, the side view on boxes
void rideAlong(PlayerState& s, const MoveObstacles& obstacles, float dt) {
    if (!s.onGround) return;
    constexpr float kOnTop = 0.25f; // m between the feet and the top face that still counts as standing on it
    if (obstacles.side) {
        for (const BoxCollider& box : obstacles.boxes) {
            if (box.velocity.x == 0 && box.velocity.y == 0) continue;
            if (s.feet.x + kRadius <= box.minX || s.feet.x - kRadius >= box.maxX || std::abs(s.feet.y - box.top) > kOnTop) continue;
            if (obstacles.side->laneZ < box.minZ || obstacles.side->laneZ > box.maxZ) continue;
            s.feet.x += box.velocity.x * dt;
            s.feet.y += box.velocity.y * dt;
            return;
        }
        return;
    }
    for (const ShapeCollider& shape : obstacles.shapes) {
        if (shape.velocity.x == 0 && shape.velocity.y == 0 && shape.velocity.z == 0) continue;
        if (!nearShape(shape, s.feet)) continue;
        float top = -1e9f;
        if (shape.radius > 0) {
            const float dist = std::hypot(s.feet.x - shape.x, s.feet.z - shape.z);
            if (dist < shape.radius) top = sphereTop(shape, dist);
        } else {
            float lx, lz;
            toShape(shape, s.feet.x, s.feet.z, lx, lz);
            if (std::abs(lx) <= shape.halfWidth && std::abs(lz) <= shape.halfLength) top = shapeTopAt(shape, lx, lz);
        }
        if (std::abs(s.feet.y - top) > kOnTop) continue;
        s.feet = s.feet + shape.velocity * dt;
        return;
    }
}

float axis(uint8_t buttons, uint8_t positive, uint8_t negative) {
    return ((buttons & positive) ? 1.0f : 0.0f) - ((buttons & negative) ? 1.0f : 0.0f);
}
} // namespace

// Getting up from bed: next to the bed, on the side you are looking towards, at about hip height of the one lying
// there.
// If something is in the way there, the next step pushes out as usual
void standUpFromBed(PlayerState& s, float viewYaw, const World& world, const MoveObstacles& obstacles) {
    const Terrain& terrain = world.terrain();
    s.lying = false;
    s.velForward = s.velRight = s.velY = 0;
    for (const TurnedBox& box : obstacles.furniture) {
        if (!overBox(box, s.feet)) continue;
        // View direction in the frame of the bed: get out towards local +x or -x
        float lx, lz;
        toBox(box, box.x + std::sin(viewYaw), box.z - std::cos(viewYaw), lx, lz);
        const float side = lx < 0 ? -1.0f : 1.0f;
        fromBox(box, side * (box.halfWidth + kRadius + 0.05f), 0.25f * box.halfLength, s.feet.x, s.feet.z);
        s.feet.y = terrain.heightAt(s.feet.x, s.feet.z);
        s.onGround = true;
        return;
    }
    // Bed no longer there: simply get up where you are (then falls to the ground)
}

float shapeTopAt(const ShapeCollider& s, float lx, float lz) {
    // u, v: 0..1 across the footprint; the diagonal from corner 0 to corner 2 (u = v) splits the two triangles
    const float u = s.halfWidth > 0 ? std::clamp((lx + s.halfWidth) / (2.0f * s.halfWidth), 0.0f, 1.0f) : 0.5f;
    const float v = s.halfLength > 0 ? std::clamp((lz + s.halfLength) / (2.0f * s.halfLength), 0.0f, 1.0f) : 0.5f;
    const float* h = s.top;
    if (u >= v) return h[0] + (h[1] - h[0]) * u + (h[2] - h[1]) * v; // triangle 0-1-2
    return h[0] + (h[3] - h[0]) * v + (h[2] - h[3]) * u;             // triangle 0-2-3
}

int staminaCapacity(const VitalRules& vitals) { return std::clamp((int)std::lround(vitals.stamina * 10.0f), 0, 60000); }

int staminaTenths(uint16_t stamina, const VitalRules& vitals) {
    return std::min((int)stamina, staminaCapacity(vitals));
}

namespace {
// Tenths of this simulation step at a rate in tenths per step. Rates need not be whole: the running number of the step
// spreads them evenly, the same on server and client
int tenthsOfStep(double perStep, uint32_t sequence) {
    return (int)(std::floor(perStep * ((double)sequence + 1.0)) - std::floor(perStep * (double)sequence));
}

void refillStamina(PlayerState& s, Race race, const VitalRules& vitals, uint32_t sequence) {
    // (12 points per second are what the standard race staminaRegen = 2 gives)
    const double perStep = (double)raceDef(race).staminaRegen * vitals.staminaRefill / 12.0;
    s.stamina = (uint16_t)std::min(staminaCapacity(vitals), (int)s.stamina + tenthsOfStep(perStep, sequence));
}
const VitalRules& vitalsOf(const MoveObstacles& obstacles) {
    return obstacles.vitals ? *obstacles.vitals : kPlainVitals;
}
} // namespace

float PlayerState::horizontalSpeed() const { return std::sqrt(velForward * velForward + velRight * velRight); }

PlayerState spawnPlayerState(const World& world, float x, float z, float yaw, float pitch) {
    PlayerState s;
    x = std::clamp(x, -World::kPlayerLimit, World::kPlayerLimit);
    z = std::clamp(z, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet = {x, world.terrain().heightAt(x, z), z};
    s.yaw = yaw;
    s.pitch = std::clamp(pitch, -kPlayerMaxPitch, kPlayerMaxPitch);
    return s;
}

static float swimFeetHeight(const World& world, Race race, float x, float z) { // feet when swimming (m)
    const float level = world.terrain().waterLevelAt(x, z);
    return level == WaterSystem::kNoWater ? WaterSystem::kNoWater : level - kSwimDepthOfEye * raceDef(race).eyeHeight;
}

bool isSwimming(const PlayerState& s, const World& world, Race race) {
    const float floatAt = swimFeetHeight(world, race, s.feet.x, s.feet.z);
    return floatAt != WaterSystem::kNoWater && s.feet.y <= floatAt + 0.1f &&
           floatAt > world.terrain().heightAt(s.feet.x, s.feet.z) + 0.05f;
}

// Flying (debug, F4): flies where you look (W/S), sideways (A/D), Space rises, Q sinks – through terrain and trees.
// Runs through simulatePlayer like normal walking, so with prediction and on the server: everyone sees the figure fly.
// Afterwards it keeps falling with the velocity from just before (velY) to the ground (if it lies inside the terrain,
// it stands on top of it in the next step).
static void flyStep(PlayerState& s, const PlayerCommand& cmd, Race race, const VitalRules& vitals, float dt) {
    const float sy = std::sin(s.yaw), cy = std::cos(s.yaw), sp = std::sin(s.pitch), cp = std::cos(s.pitch);
    const float fwd = axis(cmd.buttons, kButtonForward, kButtonBack);
    const float right = axis(cmd.buttons, kButtonRight, kButtonLeft);
    const float up = axis(cmd.buttons, kButtonJump, kButtonDown);
    // Direction in world coordinates (forward as forwardFromYawPitch, right horizontal)
    Vec3 dir{fwd * sy * cp + right * cy, fwd * sp + up, -fwd * cy * cp + right * sy};
    const float len = length(dir);
    const float speed = ((cmd.buttons & kButtonSprint) ? kFlyFastSpeed : kFlySpeed) * raceDef(race).moveSpeed;
    if (len > 0) dir = dir * (speed / len);
    // Target velocity in figure coordinates (forward/right horizontal, as when walking – the animation fits)
    const float targetForward = dir.x * sy - dir.z * cy, targetRight = dir.x * cy + dir.z * sy;
    const float k = 1.0f - std::exp(-kAccel * dt);
    s.velForward += (targetForward - s.velForward) * k;
    s.velRight += (targetRight - s.velRight) * k;
    s.velY += (dir.y - s.velY) * k;
    s.feet.x += (sy * s.velForward + cy * s.velRight) * dt;
    s.feet.z += (-cy * s.velForward + sy * s.velRight) * dt;
    s.feet.y += s.velY * dt;
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.z = std::clamp(s.feet.z, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.y = std::clamp(s.feet.y, kFlyMinY, kFlyMaxY);
    s.onGround = false;
    refillStamina(s, race, vitals, cmd.sequence);
}

// Play style side view (rules/SideScroller.h): running and jumping in the plane z = laneZ. Keys: left/right, jump. The
// figure is a rectangle (2 x kRadius wide, kBodyHeight high), the world consists of axis-aligned boxes (blocks) above
// the terrain. First move horizontally and push out, then vertically – so you do not get stuck at any seam between two
// blocks. View direction (yaw) is +x or -x, velForward the speed in the view direction
// Side view, the ground of pixels sideways (after the step of x): a slope up to `step` m high is walked up - the feet
// are lifted onto it if the body has room there -, anything steeper stops the figure like a wall: it goes back towards
// where it came from until the body fits
static void groundSideways(PlayerState& s, const PixelGround& g, float beforeX, float& velX, float height, float step) {
    constexpr float kSkin = 0.01f;
    auto blocked = [&](float x, float y) { return g.overlaps(x - kRadius, y + kSkin, x + kRadius, y + height); };
    if (!blocked(s.feet.x, s.feet.y)) return;
    const float up = g.surfaceBelow(s.feet.x - kRadius, s.feet.x + kRadius, s.feet.y + step, step);
    if (up != PixelGround::kNone && up > s.feet.y - kSkin && !blocked(s.feet.x, up)) {
        s.feet.y = up;
        s.velY = std::max(s.velY, 0.0f);
        return;
    }
    const float back = s.feet.x > beforeX ? -1.0f : 1.0f, half = g.pixelSize() * 0.5f;
    float x = s.feet.x;
    for (int i = 0; i < 64 && blocked(x, s.feet.y); ++i) {
        x += back * half;
        if ((x - beforeX) * back >= 0) { // (back where it was: the body was in it before - leave it there)
            x = beforeX;
            break;
        }
    }
    s.feet.x = x;
    velX = 0;
}

static void sideStep(PlayerState& s, const PlayerCommand& cmd, const World& world, Race race,
                     const MoveObstacles& obstacles, const StepTuning& tune, float dt) {
    constexpr float kSkin = 0.01f;        // m of slack, so "exactly on top" does not count as "inside"
    constexpr float kLedgeLift = 0.35f;   // m: this little below an edge you are lifted up
    constexpr float kCornerNudge = 0.3f;  // m: this little overlap at the head is corrected sideways
    constexpr float kApexSpeed = 2.5f;    // m/s: below this, half gravity applies at the apex (key held)
    const SideRules& r = *obstacles.side;
    const Terrain& terrain = world.terrain();
    refillStamina(s, race, vitalsOf(obstacles), cmd.sequence); // costs nothing here
    s.pitch = 0;
    s.velRight = 0;
    s.feet.z = r.laneZ;
    if (s.sideFlags & kSideBurst) { // (fell apart: what is left lies where it burst - the same place for every client)
        s.velForward = s.velY = 0;
        return;
    }
    auto inLane = [&](const BoxCollider& box) {
        return !(box.door && obstacles.throughDoors) && r.laneZ >= box.minZ && r.laneZ <= box.maxZ;
    };
    // The ground of pixels of a map in 2D (nullptr: none)
    const PixelGround* pixels = obstacles.ground && !obstacles.ground->empty() ? obstacles.ground : nullptr;

    // --- Crouching: the key down on the ground. It gets up again only where the whole body has room: under a low
    // ceiling it stays down (and crawls on) until it is out ---
    const float crouchHeight = std::clamp(r.crouchHeight, 0.3f, kBodyHeight);
    auto roomToStand = [&] { // nothing in the play plane between the crouching head and a standing one
        for (const BoxCollider& box : obstacles.boxes)
            if (inLane(box) && s.feet.x + kRadius > box.minX + kSkin && s.feet.x - kRadius < box.maxX - kSkin &&
                box.bottom < s.feet.y + kBodyHeight - kSkin && box.top > s.feet.y + crouchHeight + kSkin)
                return false;
        return !(pixels && pixels->overlaps(s.feet.x - kRadius, s.feet.y + crouchHeight + kSkin, s.feet.x + kRadius,
                                            s.feet.y + kBodyHeight - kSkin));
    };
    const bool wasCrouched = (s.sideFlags & kSideCrouched) != 0;
    bool crouched = r.crouchHeight > 0 &&
                    ((s.onGround && (cmd.buttons & kButtonDown)) || (wasCrouched && !roomToStand()));
    float height = crouched ? crouchHeight : kBodyHeight;

    // --- Horizontal: target speed from the keys, accelerating and braking at fixed rates (not exponential: the speed
    // is reached after a fixed time, as known from 2D games) ---
    const float dir = axis(cmd.buttons, kButtonRight, kButtonLeft);
    float facing = s.yaw >= 0 ? 1.0f : -1.0f;
    float velX = facing * s.velForward;
    if (dir != 0) facing = dir;
    const float target = dir * (crouched ? r.crawlSpeed : r.runSpeed) * obstacles.speedFactor * tune.speed;
    float rate = (dir == 0 || velX * dir < 0 ? r.groundBrake : r.groundAccel) * (s.onGround ? 1.0f : r.airControl);
    velX += std::clamp(target - velX, -rate * dt, rate * dt);
    const float beforeX = s.feet.x;
    s.feet.x += velX * dt;
    for (const BoxCollider& box : obstacles.boxes) {
        if (!inLane(box) || s.feet.y >= box.top - kSkin || s.feet.y + height <= box.bottom + kSkin) continue;
        if (s.feet.x + kRadius <= box.minX || s.feet.x - kRadius >= box.maxX) continue;
        if (box.top - s.feet.y <= kLedgeLift) { // edge just missed: up instead of bouncing off ...
            bool free = true;                    // ... if there is room up there (no block above: wall of blocks)
            for (const BoxCollider& above : obstacles.boxes)
                free &= !(inLane(above) && above.top > box.top + kSkin && above.bottom < box.top + height &&
                          s.feet.x + kRadius > above.minX && s.feet.x - kRadius < above.maxX);
            if (free) {
                s.feet.y = box.top;
                s.velY = std::max(s.velY, 0.0f);
                continue;
            }
        }
        s.feet.x = beforeX < (box.minX + box.maxX) * 0.5f ? box.minX - kRadius : box.maxX + kRadius;
        velX = 0;
    }
    if (pixels) groundSideways(s, *pixels, beforeX, velX, height, kLedgeLift);
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    if (!obstacles.roamFree) {
        float z = r.laneZ;
        clampToArea(world.settings(), s.feet.x, z);
    }

    // --- Jumping: a new key press fills the buffer; the jump happens while buffer and coyote time are open ---
    const bool held = (cmd.buttons & kButtonJump) != 0, pressed = held && !(s.sideFlags & kSideJumpHeld);
    s.sideFlags = (uint8_t)(held ? s.sideFlags | kSideJumpHeld : s.sideFlags & ~kSideJumpHeld);
    if (pressed) s.jumpBuffer = 0;
    else if (s.jumpBuffer < 255) ++s.jumpBuffer;
    if (s.onGround) {
        s.airTicks = 0;
        s.sideFlags &= (uint8_t)~kSideAirJumped;
    } else if (s.airTicks < 255) {
        ++s.airTicks;
    }
    const int coyote = (int)std::lround(r.coyoteSeconds * (float)kTickRate);
    const int buffer = (int)std::lround(r.bufferSeconds * (float)kTickRate);
    // height times tune.jump at the same gravity: take-off faster by its square root
    const float jumpSpeed = r.jumpSpeed() * std::sqrt(std::max(tune.jump, 0.0f));
    const bool canRise = !crouched || roomToStand(); // (crouching under a ceiling: no jump)
    if (!canRise) {
        // (the key press waits in the buffer as usual)
    } else if (tune.jumpNow > 0) { // the graph of the character: take off now, also in the air
        s.velY = r.jumpSpeed() * std::sqrt(tune.jumpNow);
        s.onGround = false;
        s.sideFlags |= kSideRising;
        s.jumpBuffer = 255;
        s.airTicks = (uint8_t)std::min(255, coyote + 1);
    } else if (s.jumpBuffer <= buffer && s.airTicks <= coyote) {
        s.velY = jumpSpeed;
        s.onGround = false;
        s.sideFlags |= kSideRising;
        s.jumpBuffer = 255;
        s.airTicks = (uint8_t)std::min(255, coyote + 1); // no second jump out of the same coyote time
    } else if (pressed && !s.onGround && (s.powers & kPowerDoubleJump) && !(s.sideFlags & kSideAirJumped)) {
        s.velY = jumpSpeed * 0.9f; // second jump in the air
        s.sideFlags |= kSideRising | kSideAirJumped;
        s.jumpBuffer = 255;
    }
    if (crouched && !s.onGround && roomToStand()) { // a jump gets it up (off an edge too, where there is room)
        crouched = false;
        height = kBodyHeight;
    }
    // Variable height: key released while rising -> the rise is cut once
    if ((s.sideFlags & kSideRising) && !held && s.velY > 0) {
        s.velY *= r.jumpCut;
        s.sideFlags &= (uint8_t)~kSideRising;
    }
    if (s.velY <= 0) s.sideFlags &= (uint8_t)~kSideRising;
    // Gravity: half at the apex (key held), stronger when falling; fall limit
    float gravity = r.gravity() * std::max(tune.gravity, 0.0f);
    if (held && !s.onGround && std::abs(s.velY) < kApexSpeed) gravity *= 0.5f;
    else if (s.velY < 0) gravity *= std::max(1.0f, r.fallGravity);
    s.velY = std::max(s.velY - gravity * dt, -r.maxFall);
    const float beforeY = s.feet.y;
    s.feet.y += s.velY * dt;

    // --- Vertical: land on blocks and terrain, head bumps ---
    bool landed = false;
    float ground = terrain.heightAt(s.feet.x, r.laneZ);
    for (const BoxCollider& box : obstacles.boxes) {
        if (!inLane(box) || s.feet.x + kRadius <= box.minX + kSkin || s.feet.x - kRadius >= box.maxX - kSkin) continue;
        if (s.velY <= 0 && beforeY >= box.top - kSkin && s.feet.y <= box.top) {
            ground = std::max(ground, box.top);
        } else if (s.velY > 0 && beforeY + height <= box.bottom + kSkin && s.feet.y + height > box.bottom) {
            // Corner correction: if the head only grazes a corner, the figure moves aside and keeps rising
            const float overLeft = s.feet.x + kRadius - box.minX, overRight = box.maxX - (s.feet.x - kRadius);
            if (overLeft < kCornerNudge) {
                s.feet.x = box.minX - kRadius - kSkin;
            } else if (overRight < kCornerNudge) {
                s.feet.x = box.maxX + kRadius + kSkin;
            } else {
                s.feet.y = box.bottom - height;
                s.velY = 0;
                s.sideFlags &= (uint8_t)~kSideRising;
            }
        }
    }
    // Platforms (one way): land from above. They move a little (a crate settles, the client has its own pose of it a
    // moment before the server's), so a figure up to kPlatformSnap below the top still stands on it
    constexpr float kPlatformSnap = 0.12f; // m
    for (const BoxCollider& top : obstacles.platforms) {
        if (!inLane(top) || s.feet.x + kRadius <= top.minX + kSkin || s.feet.x - kRadius >= top.maxX - kSkin) continue;
        if (s.velY <= 0 && beforeY >= top.top - kPlatformSnap && s.feet.y <= top.top) ground = std::max(ground, top.top);
    }
    if (pixels) { // the ground of pixels: land on it (and follow it down a slope), bump the head
        const float x0 = s.feet.x - kRadius, x1 = s.feet.x + kRadius;
        if (s.velY <= 0) {
            // On the ground and not jumping: down a slope the feet stay on it (up to a step below), else the figure
            // would leave the ground at every pixel of the way down - and fall, and land, a frame each
            const float snap = s.onGround ? kLedgeLift : 0.0f;
            const float top = pixels->surfaceBelow(x0, x1, beforeY + kSkin, beforeY - s.feet.y + kSkin + snap);
            if (top != PixelGround::kNone && top >= ground) {
                ground = top;
                s.feet.y = std::min(s.feet.y, top); // (snapped down: there at once)
            }
        } else {
            const float ceiling = pixels->ceilingAbove(x0, x1, beforeY + height - kSkin, s.feet.y - beforeY + 2 * kSkin);
            if (ceiling < s.feet.y + height) {
                s.feet.y = std::max(ceiling - height, beforeY);
                s.velY = 0;
                s.sideFlags &= (uint8_t)~kSideRising;
            }
        }
    }
    if (s.velY <= 0 && s.feet.y <= ground) {
        s.feet.y = ground;
        s.velY = 0;
        landed = true;
    }
    s.onGround = landed;
    s.yaw = facing > 0 ? kPi * 0.5f : -kPi * 0.5f;
    s.velForward = velX * facing;
    s.sideFlags = (uint8_t)(crouched ? s.sideFlags | kSideCrouched : s.sideFlags & ~kSideCrouched);
}

float sideBodyHeight(const PlayerState& s, const SideRules& rules) {
    return (s.sideFlags & kSideCrouched) && rules.crouchHeight > 0 ? std::clamp(rules.crouchHeight, 0.3f, kFigureHeight)
                                                                    : kFigureHeight;
}

int roadSpots(std::span<const RoadSegment> roads, const Vec3& feet, float extra, RoadSpot* out, int max) {
    int             count = 0;
    const RoadSegment* before = nullptr; // the piece before this one, if it was within reach (the same pass goes on)
    for (const RoadSegment& r : roads) {
        const float dx = r.bx - r.ax, dz = r.bz - r.az, lenSq = dx * dx + dz * dz;
        const float t = lenSq > 1e-6f ? std::clamp(((feet.x - r.ax) * dx + (feet.z - r.az) * dz) / lenSq, 0.0f, 1.0f) : 0.0f;
        const float ex = feet.x - (r.ax + dx * t), ez = feet.z - (r.az + dz * t), reach = r.halfWidth + extra;
        const float distSq = ex * ex + ez * ez;
        if (distSq > reach * reach) {
            before = nullptr;
            continue;
        }
        const bool sameRun = before && before->road == r.road;
        before = &r;
        const float dist = std::sqrt(distSq);
        if (sameRun) {
            if (dist >= out[count - 1].dist) continue;
        } else if (count == max) {
            before = nullptr; // (more passes than fit: the later ones are left out)
            continue;
        } else {
            ++count;
        }
        out[count - 1] = {.piece = &r, .t = t, .ex = ex, .ez = ez, .dist = dist, .surface = r.ay + (r.by - r.ay) * t,
                          .raised = r.raisedA + (r.raisedB - r.raisedA) * t};
    }
    return count;
}

float standingHeight(const World& world, const Vec3& feet, const MoveObstacles& obstacles) {
    return groundHeight(world, feet, obstacles);
}

// On a road of the map (or the map has none)
static bool onRoad(const Vec3& feet, std::span<const RoadSegment> roads) {
    if (roads.empty()) return true;
    RoadSpot spot;
    return roadSpots(roads, feet, 0.0f, &spot, 1) > 0;
}

VehicleOutline vehicleOutline(const Vec3& feet, float yaw, float radius, float length) {
    const float corner = std::min(radius, kVehicleCorner);
    return {.x = feet.x, .z = feet.z, .fx = std::sin(yaw), .fz = -std::cos(yaw), .halfWidth = radius - corner,
            .halfLength = std::max(length * 0.5f, radius) - corner, .corner = corner};
}

// The spot (x, z) against the inner box of an outline: how far outside it is (0: in the box – `inside` then says how
// far from its nearest side) and the direction from the box to the spot (in the box: out through that side)
static float innerDistance(const VehicleOutline& o, float x, float z, float& nx, float& nz, float& inside) {
    const float rx = -o.fz, rz = o.fx; // to the right of the heading
    const float dx = x - o.x, dz = z - o.z;
    const float lx = dx * rx + dz * rz, lz = dx * o.fx + dz * o.fz; // across and along the body
    const float ox = lx - std::clamp(lx, -o.halfWidth, o.halfWidth), oz = lz - std::clamp(lz, -o.halfLength, o.halfLength);
    const float dist = std::sqrt(ox * ox + oz * oz);
    inside = 0;
    if (dist > 1e-5f) {
        nx = (ox * rx + oz * o.fx) / dist;
        nz = (ox * rz + oz * o.fz) / dist;
        return dist;
    }
    const float side = o.halfWidth - std::abs(lx), end = o.halfLength - std::abs(lz);
    if (side <= end) {
        const float sign = lx < 0 ? -1.0f : 1.0f;
        nx = rx * sign;
        nz = rz * sign;
        inside = side;
    } else {
        const float sign = lz < 0 ? -1.0f : 1.0f;
        nx = o.fx * sign;
        nz = o.fz * sign;
        inside = end;
    }
    return 0;
}

float outlineDistance(const VehicleOutline& outline, float x, float z, float* nx, float* nz) {
    float       ax = 0, az = 0, inside = 0;
    const float dist = innerDistance(outline, x, z, ax, az, inside);
    if (nx) *nx = ax;
    if (nz) *nz = az;
    return dist - inside - outline.corner;
}

bool outlinesOverlap(const VehicleOutline& a, const VehicleOutline& b, float& nx, float& nz, float& depth) {
    const float dx = a.x - b.x, dz = a.z - b.z, sum = a.corner + b.corner;
    const float far = std::hypot(a.halfWidth, a.halfLength) + std::hypot(b.halfWidth, b.halfLength) + sum;
    if (dx * dx + dz * dz >= far * far) return false;
    // The inner boxes: is there an axis of one of them along which they lie apart (separating axis)?
    const float axes[4][2] = {{a.fx, a.fz}, {-a.fz, a.fx}, {b.fx, b.fz}, {-b.fz, b.fx}};
    float       gap = -1e9f, gx = 1, gz = 0; // the largest distance along an axis (negative: overlap) and that axis
    for (const auto& axis : axes) {
        const float ux = axis[0], uz = axis[1], between = dx * ux + dz * uz;
        const float reachA = std::abs(a.fx * ux + a.fz * uz) * a.halfLength + std::abs(-a.fz * ux + a.fx * uz) * a.halfWidth;
        const float reachB = std::abs(b.fx * ux + b.fz * uz) * b.halfLength + std::abs(-b.fz * ux + b.fx * uz) * b.halfWidth;
        const float apart = std::abs(between) - reachA - reachB;
        if (apart > gap) {
            gap = apart;
            gx = between < 0 ? -ux : ux;
            gz = between < 0 ? -uz : uz;
        }
    }
    if (gap <= 0) { // the boxes themselves overlap: out along the axis with the least overlap
        nx = gx;
        nz = gz;
        depth = sum - gap;
        return true;
    }
    // Apart: the nearest pair of points is a corner of one box and the side (or a corner) of the other
    float best = 1e9f;
    for (int k = 0; k < 8; ++k) {
        const VehicleOutline& from = k < 4 ? a : b, &to = k < 4 ? b : a;
        const float across = (k & 1) ? from.halfWidth : -from.halfWidth, along = (k & 2) ? from.halfLength : -from.halfLength;
        const float px = from.x - from.fz * across + from.fx * along, pz = from.z + from.fx * across + from.fz * along;
        float       cx = 0, cz = 0, inside = 0;
        const float dist = innerDistance(to, px, pz, cx, cz, inside);
        if (dist >= best) continue;
        best = dist;
        nx = k < 4 ? cx : -cx; // (always from b to a)
        nz = k < 4 ? cz : -cz;
    }
    if (best >= sum) return false;
    depth = sum - best;
    return true;
}

Vec3 worldVelocity(const PlayerState& s) {
    const float sy = std::sin(s.yaw), cy = std::cos(s.yaw);
    return {sy * s.velForward + cy * s.velRight, s.velY, -cy * s.velForward + sy * s.velRight};
}

void addWorldVelocity(PlayerState& s, float dvx, float dvz) {
    const float sy = std::sin(s.yaw), cy = std::cos(s.yaw);
    s.velForward += dvx * sy - dvz * cy;
    s.velRight += dvx * cy + dvz * sy;
}

// A vehicle against the other vehicles: out of each one its outline overlaps (the shortest way: sideways when they
// drive side by side, back when it runs into the rear of one), and if it drives into it, both exchange motion along
// that way as two bodies would (the heavier one keeps more; DriveRules::bump = how much bounces back). The vehicle
// changes its own share right away, the other one's share goes to the server (obstacles.hits)
static void bumpVehicles(PlayerState& s, const DriveRules& r, const MoveObstacles& obstacles) {
    for (const VehicleBody& other : obstacles.vehicles) {
        if (std::abs(other.feet.y - s.feet.y) > kBodyHeight) continue;
        float nx = 0, nz = 0, depth = 0; // from the other one to this one
        if (!outlinesOverlap(vehicleOutline(s.feet, s.yaw, r.bodyRadius, r.bodyLength), other.outline(), nx, nz, depth)) continue;
        s.feet.x += nx * depth;
        s.feet.z += nz * depth;
        const Vec3  w = worldVelocity(s);
        const float closing = (w.x - other.vx) * nx + (w.z - other.vz) * nz; // < 0: towards each other
        if (closing >= 0) continue;
        const float mine = std::max(r.mass, 0.05f), theirs = std::max(other.mass, 0.05f);
        const float impulse = -(1.0f + std::clamp(r.bump, 0.0f, 1.0f)) * closing / (1.0f / mine + 1.0f / theirs);
        addWorldVelocity(s, nx * impulse / mine, nz * impulse / mine);
        if (obstacles.hits) obstacles.hits->push_back({other.id, -nx * impulse / theirs, -nz * impulse / theirs});
    }
}

// A vehicle out of everything fixed – trees, walls, shapes, rails and dams of raised roads: tested at circles of its
// half width along its body (front, middle, rear; a round body: the middle alone), each of which pushes the whole
// vehicle. So its sides are as wide as it looks and its nose stops where it ends, at the cost of three tests per step
static void resolveVehicle(PlayerState& s, const DriveRules& r, const World& world, const MoveObstacles& obstacles) {
    const float reach = std::max(r.bodyLength * 0.5f - r.bodyRadius, 0.0f); // m from the middle to the outer circles
    // (so many that a post cannot slip in between them: at most 1.5 radii apart)
    const int   circles = reach < 0.05f ? 1 : std::clamp((int)std::ceil(2.0f * reach / (1.5f * r.bodyRadius)) + 1, 2, 7);
    const float fx = std::sin(s.yaw), fz = -std::cos(s.yaw);
    // On a ramp the body is tilted: its nose is as high as the deck there, not as its middle – otherwise the deck
    // ahead would count as a dam it is below. The pass that carries the middle tells the height at the other circles
    RoadSpot        spots[kMaxRoadSpots];
    const RoadSpot* deck = nullptr;
    const int       count = obstacles.roads.empty() ? 0 : roadSpots(obstacles.roads, s.feet, 0.0f, spots);
    for (int i = 0; i < count; ++i)
        if (raisedSpot(spots[i]) && s.feet.y >= spots[i].surface - kStepUp && (!deck || spots[i].surface > deck->surface))
            deck = &spots[i];
    for (int i = 0; i < circles; ++i) {
        const float offset = circles == 1 ? 0.0f : reach - 2.0f * reach * (float)i / (float)(circles - 1);
        Vec3 at{s.feet.x + fx * offset, s.feet.y, s.feet.z + fz * offset};
        if (deck && offset != 0) {
            RoadSpot  there[kMaxRoadSpots];
            const int found = roadSpots(obstacles.roads, at, 0.0f, there);
            for (int j = 0; j < found; ++j) {
                const RoadSegment& piece = *there[j].piece;
                if (piece.road != deck->piece->road) continue;
                float apart = std::abs(there[j].along() - deck->along());
                if (piece.closed) apart = std::min(apart, piece.roadLength - apart);
                if (apart < std::abs(offset) + 2.0f) at.y = std::max(at.y, there[j].surface); // the same pass
            }
        }
        const Vec3 before = at;
        world.resolveCollision(at, r.bodyRadius, obstacles.felled, kStepUp);
        resolveObstacles(at, obstacles, r.bodyRadius);
        s.feet.x += at.x - before.x;
        s.feet.z += at.z - before.z;
    }
}

// The steering of a vehicle one step on, towards target (both in units of kFullSteer): away from the middle in
// DriveRules::steerIn, back to it – also on the way to the other side – in steerOut (0 = at once)
static int steerTowards(int steer, int target, const DriveRules& r, float dt) {
    auto stepOf = [&](float seconds) {
        return seconds <= 0 ? 2 * kFullSteer : std::max(1, (int)std::lround((float)kFullSteer * dt / seconds));
    };
    if (steer == target) return steer;
    const bool outward = steer == 0 ? true : (target > steer) == (steer > 0); // away from the middle
    if (outward) {
        const int step = stepOf(r.steerIn);
        return target > steer ? std::min(target, steer + step) : std::max(target, steer - step);
    }
    // Towards the middle (and through it, if the other key is held): never beyond 0 in the same step
    const int step = stepOf(r.steerOut);
    const int stop = (target > 0) == (steer > 0) ? target : 0;
    return steer > stop ? std::max(stop, steer - step) : std::min(stop, steer + step);
}

// Movement "Drive" (rules/PlayStyle.h DriveRules): a vehicle. The heading is part of the state (s.yaw) and turns by
// the steering keys – the view direction of the command does not steer. velForward/velRight are the motion along and
// across the body: turning the body keeps the motion as it was (rotated into the new frame), the grip then takes the
// sideways share away – slowly with the handbrake, so the vehicle drifts
static void driveStep(PlayerState& s, const PlayerCommand& cmd, const World& world, Race race,
                      const MoveObstacles& obstacles, const StepTuning& tune, float dt) {
    const DriveRules r = vehicleRules(*obstacles.drive, s.figure); // (a kart: a smaller body)
    s.pitch = 0;
    refillStamina(s, race, vitalsOf(obstacles), cmd.sequence); // costs nothing here
    // Powers the rules gave it (rules/SideScroller.h): spinning out or held at the start it does not obey its keys
    const bool  spinning = (s.powers & kPowerSpin) != 0, held = (s.powers & kPowerHold) != 0;
    const bool  boosted = (s.powers & kPowerBoost) != 0 && !spinning && !held;
    const bool  obeys = !spinning && !held;
    const float throttle = obeys ? axis(cmd.buttons, kButtonForward, kButtonBack) : 0.0f;
    const float steerKeys = obeys ? axis(cmd.buttons, kButtonRight, kButtonLeft) : 0.0f; // where the keys point
    const int   steerWanted = !obeys                                    ? 0
                              : cmd.steer != PlayerCommand::kKeySteer ? std::clamp((int)cmd.steer, -kFullSteer, kFullSteer)
                                                                      : (int)steerKeys * kFullSteer;
    s.steer = (int8_t)steerTowards(s.steer, steerWanted, r, dt);
    const float steer = (float)s.steer / (float)kFullSteer;
    const bool  handbrake = (cmd.buttons & kButtonJump) != 0 || !obeys;
    float&      v = s.velForward;
    auto slowBy = [&](float amount) { v = v > 0 ? std::max(0.0f, v - amount) : std::min(0.0f, v + amount); };
    // Drifting charges a kick forward (the counter is PlayerState::jumpBuffer, which a vehicle does not use otherwise:
    // part of the state, so the prediction earns it in the same step as the server)
    uint8_t& drift = s.jumpBuffer;
    if (drift == 255) drift = 0; // (a new state starts with "no jump buffered")
    if (obeys && handbrake && steerWanted != 0 && s.onGround && std::abs(v) > r.steerSpeed) {
        if (drift < 250) ++drift;
    } else {
        if (obeys && !handbrake && drift >= kDriftChargeTicks && v > 0) v += r.driftBoost;
        if (!handbrake || !s.onGround || !obeys) drift = 0;
    }
    if (s.onGround) {
        // Steering: the more, the faster it rolls (standing it does not turn); backwards the other way round
        const float rolling = std::clamp(std::abs(v) / std::max(r.steerSpeed, 0.1f), 0.0f, 1.0f);
        const float turn = steer * r.steering * rolling * (v >= 0 ? 1.0f : -1.0f) * dt;
        const float c = std::cos(turn), sn = std::sin(turn);
        const float along = v * c + s.velRight * sn, across = -v * sn + s.velRight * c;
        v = along;
        s.velRight = across;
        s.yaw = std::remainder(s.yaw + turn, 2.0f * kPi);
        // Gas and brake: the key against the direction of travel brakes, standing it drives that way
        if (throttle > 0) v += (v < -0.1f ? r.braking : r.acceleration) * dt;
        else if (throttle < 0) v -= (v > 0.1f ? r.braking : r.acceleration) * dt;
        else slowBy(r.coasting * dt);
        if (handbrake) slowBy(r.coasting * dt); // (the handbrake also slows a little)
        if (held) slowBy(r.braking * dt);       // held at the start: it stands
        if (spinning) slowBy(r.braking * 0.35f * dt);
        // Top speed – lower off the road: what is above it is braked away, not cut off (driving onto the grass)
        const float ground = boosted || onRoad(s.feet, obstacles.roads) ? 1.0f : std::clamp(r.offroad, 0.0f, 1.0f);
        const float top = r.topSpeed * ground * obstacles.speedFactor * std::clamp(tune.speed, 0.0f, 10.0f) *
                          (boosted ? std::max(r.boostSpeed, 1.0f) : 1.0f);
        if (boosted && v < top) v = std::min(top, v + r.boostPush * dt); // (the push never carries beyond the top speed)
        const float back = r.reverseSpeed * ground;
        if (v > top) v = std::max(top, v - r.braking * 0.5f * dt);
        if (v < -back) v = std::min(-back, v + r.braking * 0.5f * dt);
        s.velRight *= std::exp(-(handbrake ? r.driftGrip : r.grip) * dt);
    }

    // Move, then push out of what is in the way (with the radius of the body)
    const float sy = std::sin(s.yaw), cy = std::cos(s.yaw);
    const float mx = (sy * v + cy * s.velRight) * dt, mz = (-cy * v + sy * s.velRight) * dt;
    float       stepX = mx, stepZ = mz;
    if (s.onGround) limitSlope(world.terrain(), s.feet, stepX, stepZ, dt);
    s.feet.x += stepX;
    s.feet.z += stepZ;
    bumpVehicles(s, r, obstacles); // (changes the motion itself: what pushes back below are walls and the like)
    const Vec3 placed = s.feet;
    resolveVehicle(s, r, world, obstacles);
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.z = std::clamp(s.feet.z, -World::kPlayerLimit, World::kPlayerLimit);
    if (!obstacles.roamFree) clampToArea(world.settings(), s.feet.x, s.feet.z);
    // Something pushed back: the motion into it is gone, a share of it bounces back (the rest slides along)
    // (also what the slope took away; the shove of other vehicles is not in it)
    const float pushX = (s.feet.x - placed.x) + (stepX - mx), pushZ = (s.feet.z - placed.z) + (stepZ - mz);
    const float pushed = std::sqrt(pushX * pushX + pushZ * pushZ);
    if (pushed > 1e-4f) {
        const float nx = pushX / pushed, nz = pushZ / pushed;
        float wx = sy * v + cy * s.velRight, wz = -cy * v + sy * s.velRight; // motion in the world (m/s)
        const float into = wx * nx + wz * nz;
        if (into < 0) {
            wx -= nx * into * (1.0f + r.wallBounce);
            wz -= nz * into * (1.0f + r.wallBounce);
            v = wx * sy - wz * cy;
            s.velRight = wx * cy + wz * sy;
        }
    }

    // Falling and the ground as in free movement (no jumping: the key is the handbrake; the graph may lift it off)
    if (tune.jumpNow > 0) {
        s.velY = kJumpSpeed * std::sqrt(tune.jumpNow);
        s.onGround = false;
    }
    s.velY -= kGravity * std::clamp(tune.gravity, 0.0f, 10.0f) * dt;
    s.feet.y += s.velY * dt;
    const float ground = groundHeight(world, s.feet, obstacles, -s.velY * dt);
    if (s.feet.y <= ground || (s.onGround && s.velY <= 0 && s.feet.y - ground < kGroundSnap)) {
        s.feet.y = ground;
        s.velY = 0;
        s.onGround = true;
    } else {
        s.onGround = false;
    }
    if (s.onGround) s.airTicks = 0;
    else if (s.airTicks < 255) ++s.airTicks;
}

void simulatePlayer(PlayerState& s, const PlayerCommand& command, const World& world, Race race,
                    const MoveObstacles& obstacles, float dt) {
    // Held by the rules (kPowerHold, e.g. the countdown before a start): the keys that move do nothing; looking
    // around and the actions of the character stay
    PlayerCommand cmd = command;
    if (s.powers & kPowerHold) cmd.buttons &= kButtonFly;
    // The graph of the character first: it may push, jump and tune this step. Its "pressed" compares with the actions
    // held in the step before, so those are part of the state
    StepTuning tune;
    const VitalRules& vitals = vitalsOf(obstacles);
    s.stamina = (uint16_t)staminaTenths(s.stamina, vitals); // (a fresh figure, or another character: what it has)
    if (!s.lying && !(cmd.buttons & kButtonFly)) rideAlong(s, obstacles, dt);
    if (obstacles.script && !s.lying && !(cmd.buttons & kButtonFly)) obstacles.script->step(s, cmd, tune, dt);
    s.actionsHeld = cmd.actions;
    if (obstacles.side && !s.lying && !(cmd.buttons & kButtonFly)) {
        sideStep(s, cmd, world, race, obstacles, tune, dt);
        return;
    }
    if (obstacles.drive && !s.lying && !(cmd.buttons & kButtonFly)) {
        driveStep(s, cmd, world, race, obstacles, tune, dt);
        return;
    }
    const Terrain& terrain = world.terrain();
    const RaceDef& traits = raceDef(race);
    const WalkRules& walk = walkOf(obstacles);

    // In bed: lie still (view and position stay, stamina comes back) until you walk or jump
    if (s.lying) {
        constexpr uint8_t kGetUp = kButtonForward | kButtonBack | kButtonLeft | kButtonRight | kButtonJump | kButtonFly;
        if (!(cmd.buttons & kGetUp)) {
            s.velForward = s.velRight = s.velY = 0;
            s.onGround = true;
            refillStamina(s, race, vitals, cmd.sequence);
            return;
        }
        standUpFromBed(s, std::isfinite(cmd.yaw) ? cmd.yaw : s.yaw, world, obstacles); // and right on as usual
    }

    // In deep water: swim (slow, no sprint, no jump, costs some stamina)
    const bool swimming = isSwimming(s, world, race);

    // The view direction comes finished from the client (the mouse is evaluated there per frame)
    s.yaw = std::isfinite(cmd.yaw) ? std::remainder(cmd.yaw, 2.0f * kPi) : s.yaw;
    s.pitch = std::isfinite(cmd.pitch) ? std::clamp(cmd.pitch, -kPlayerMaxPitch, kPlayerMaxPitch) : s.pitch;

    if (cmd.buttons & kButtonFly) {
        flyStep(s, cmd, race, vitalsOf(obstacles), dt);
        return;
    }

    // Target velocity from WASD, not faster diagonally
    float fwd = axis(cmd.buttons, kButtonForward, kButtonBack);
    float right = axis(cmd.buttons, kButtonRight, kButtonLeft);

    // Sprinting costs stamina; whoever is already sprinting may keep running down to 0, starting anew only with some
    // reserve
    const bool moving = fwd != 0 || right != 0;
    // Swimming: no stamina comes back while moving, fast swimming (Shift) uses it like sprinting
    const bool wantsSprint = (cmd.buttons & kButtonSprint) && moving;
    const float speedFactor = obstacles.speedFactor * std::clamp(tune.speed, 0.0f, 10.0f);
    const float normalSpeed = (swimming ? kSwimSpeed * walk.swim : kWalkSpeed) * traits.moveSpeed * speedFactor;
    const bool alreadyFast = s.horizontalSpeed() > normalSpeed * 1.05f;
    // (someone whose stamina never reaches that much starts fully rested)
    const int  sprintFrom = std::min((int)std::lround(vitals.sprintFrom * 10.0f), staminaCapacity(vitals));
    const bool sprinting = wantsSprint && s.stamina > 0 && (alreadyFast || s.stamina >= sprintFrom);
    // What sprinting and jumping cost: the character of the player may make it cheaper or free (staminaFactor)
    const float staminaFactor = std::max(obstacles.staminaFactor, 0.0f);
    const int   sprintCost = tenthsOfStep((double)vitals.sprintCost * staminaFactor * 10.0 / kTickRate, cmd.sequence);
    const int   jumpCost = (int)std::lround(vitals.jumpCost * 10.0f * staminaFactor);
    if (sprinting) s.stamina = (uint16_t)std::max(0, (int)s.stamina - sprintCost);
    else if (!(swimming && moving)) refillStamina(s, race, vitals, cmd.sequence);

    float speed = (sprinting ? kSprintSpeed * walk.sprint : kWalkSpeed) * traits.moveSpeed * speedFactor;
    if (swimming) speed = (sprinting ? kSwimFastSpeed : kSwimSpeed) * walk.swim * traits.moveSpeed * speedFactor;
    else if (s.onGround && terrain.isUnderWater(s.feet.x, s.feet.z)) speed *= walk.wading;
    float len = std::sqrt(fwd * fwd + right * right);
    if (len > 0) {
        fwd = fwd / len * speed;
        right = right / len * speed;
    }

    // smooth acceleration/braking
    float k = 1.0f - std::exp(-kAccel * walk.acceleration * dt);
    s.velForward += (fwd - s.velForward) * k;
    s.velRight += (right - s.velRight) * k;

    // Move horizontally, then push out of tree trunks
    float sy = std::sin(s.yaw), cy = std::cos(s.yaw);
    float mx = (sy * s.velForward + cy * s.velRight) * dt;
    float mz = (-cy * s.velForward + sy * s.velRight) * dt;
    if (s.onGround || swimming) limitSlope(terrain, s.feet, mx, mz, dt); // nor up a wall out of the water
    s.feet.x += mx;
    s.feet.z += mz;
    world.resolveCollision(s.feet, kRadius, obstacles.felled, walk.stepUp);
    resolveObstacles(s.feet, obstacles);
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.z = std::clamp(s.feet.z, -World::kPlayerLimit, World::kPlayerLimit);
    // A match: players stay in the player area (invisible border); enemies come from outside
    if (!obstacles.roamFree) clampToArea(world.settings(), s.feet.x, s.feet.z);

    // Swimming: float at the surface (water level at the new spot – rivers fall off); if it gets shallower, you stand
    // again (the bottom lifts the feet). onGround stays true: animation and sound as when walking, no falling
    if (swimming) {
        const float floatAt = swimFeetHeight(world, race, s.feet.x, s.feet.z);
        if (floatAt != WaterSystem::kNoWater) s.feet.y += (floatAt - s.feet.y) * (1.0f - std::exp(-kFloatRate * dt));
        s.velY = 0;
        s.onGround = true;
        s.airTicks = 0;
        s.feet.y = std::max(s.feet.y, groundHeight(world, s.feet, obstacles));
        return;
    }

    // Jumping and gravity
    // (more gravity: a faster take-off, so the height stays that of the factor on the jump height)
    const float jumpFactor = std::max(obstacles.jumpFactor, 0.0f) * walk.gravity;
    if (tune.jumpNow > 0) { // the graph of the character: take off now, also in the air (it pays for it itself)
        s.velY = kJumpSpeed * traits.jumpSpeed * std::sqrt(jumpFactor * tune.jumpNow);
        s.onGround = false;
    } else if (s.onGround && (cmd.buttons & kButtonJump) && s.stamina >= jumpCost) {
        s.velY = kJumpSpeed * traits.jumpSpeed * std::sqrt(jumpFactor * std::max(tune.jump, 0.0f)); // height ~ v²
        s.onGround = false;
        s.stamina = (uint16_t)(s.stamina - jumpCost);
    }
    s.velY -= kGravity * walk.gravity * std::clamp(tune.gravity, 0.0f, 10.0f) * dt;
    s.feet.y += s.velY * dt;

    float ground = groundHeight(world, s.feet, obstacles, -s.velY * dt);
    if (s.feet.y <= ground) {                                    // landed or uphill
        s.feet.y = ground;
        s.velY = 0;
        s.onGround = true;
    } else if (s.onGround && s.feet.y - ground < kGroundSnap) { // downhill: stick to the ground
        s.feet.y = ground;
        s.velY = 0;
    } else {
        s.onGround = false;
    }
    // Ticks off the ground (the graph of a character asks for them; the side view counts them itself)
    if (s.onGround) s.airTicks = 0;
    else if (s.airTicks < 255) ++s.airTicks;
}

// ---------------------------------------------------------------------------------------------------------------------
// Rays against the map
namespace {
// Where the segment o + d t (t 0..1) enters the box lo..hi (slab method); 1 = it misses or starts inside it (a camera
// whose figure stands in a box must not snap to it)
float enterBox(const Vec3& o, const Vec3& d, const Vec3& lo, const Vec3& hi) {
    float enter = 0.0f, leave = 1.0f;
    const float os[3] = {o.x, o.y, o.z}, ds[3] = {d.x, d.y, d.z}, los[3] = {lo.x, lo.y, lo.z}, his[3] = {hi.x, hi.y, hi.z};
    for (int k = 0; k < 3; ++k) {
        if (std::abs(ds[k]) < 1e-7f) {
            if (os[k] < los[k] || os[k] > his[k]) return 1.0f;
            continue;
        }
        float t0 = (los[k] - os[k]) / ds[k], t1 = (his[k] - os[k]) / ds[k];
        if (t0 > t1) std::swap(t0, t1);
        enter = std::max(enter, t0);
        leave = std::min(leave, t1);
        if (enter > leave) return 1.0f;
    }
    return enter > 0.0f ? enter : 1.0f;
}
// ... a box turned about the vertical axis: the segment into its axes (as toBox)
float enterTurned(const Vec3& a, const Vec3& b, float x, float z, float yaw, float halfWidth, float halfLength,
                  float bottom, float top) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    auto local = [&](const Vec3& p) {
        const float dx = p.x - x, dz = p.z - z;
        return Vec3{c * dx + s * dz, p.y, -s * dx + c * dz};
    };
    const Vec3 la = local(a), lb = local(b);
    return enterBox(la, lb - la, {-halfWidth, bottom, -halfLength}, {halfWidth, top, halfLength});
}
} // namespace

float firstObstacleAlong(const MoveObstacles& obstacles, const Vec3& a, const Vec3& b) {
    const Vec3 d = b - a;
    // (a quick test first: only what lies near the segment at all)
    const float minX = std::min(a.x, b.x), maxX = std::max(a.x, b.x), minZ = std::min(a.z, b.z), maxZ = std::max(a.z, b.z);
    float hit = 1.0f;
    for (const BoxCollider& box : obstacles.boxes) {
        if (box.door || box.maxX < minX || box.minX > maxX || box.maxZ < minZ || box.minZ > maxZ) continue;
        hit = std::min(hit, enterBox(a, d, {box.minX, box.bottom, box.minZ}, {box.maxX, box.top, box.maxZ}));
    }
    for (const TurnedBox& box : obstacles.furniture) {
        const float reach = box.halfWidth + box.halfLength;
        if (box.x + reach < minX || box.x - reach > maxX || box.z + reach < minZ || box.z - reach > maxZ) continue;
        hit = std::min(hit, enterTurned(a, b, box.x, box.z, box.yaw, box.halfWidth, box.halfLength, box.bottom, box.top));
    }
    for (const ShapeCollider& shape : obstacles.shapes) {
        const float reach = shape.radius > 0 ? shape.radius : shape.halfWidth + shape.halfLength;
        if (shape.x + reach < minX || shape.x - reach > maxX || shape.z + reach < minZ || shape.z - reach > maxZ) continue;
        if (shape.radius > 0) { // a sphere: as the box around it (a camera only needs to stop before it)
            const Vec3 c{shape.x, shape.bottom + shape.radius, shape.z}, r{shape.radius, shape.radius, shape.radius};
            hit = std::min(hit, enterBox(a, d, c - r, c + r));
            continue;
        }
        const float top = std::max({shape.top[0], shape.top[1], shape.top[2], shape.top[3]});
        hit = std::min(hit, enterTurned(a, b, shape.x, shape.z, shape.yaw, shape.halfWidth, shape.halfLength, shape.bottom, top));
    }
    return hit;
}
