#include "models/PropModels.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <utility>
#include <vector>

#include "core/Log.h"
#include "math/Noise.h"
#include "math/Random.h"
#include "models/ImportedModels.h"
#include "models/ModelKit.h"
#include "rules/Faction.h"
#include "rules/Resources.h"
#include "world/World.h"

namespace {

using namespace modelkit;

// Materials as in character.frag
constexpr int kPlant = 6; // leaves and stalks: light shines through
constexpr int kStone = 7; // stone, wood on the ground: rough, wet at the pond

// Fully encoded vertex color: color (sRGB hex, times shade) + 2 * material in the red, + 2 * wind level in the green
// channel.
// sway: deflection of this corner at full lean in the wind (m), in steps of 5 cm (props.vert)
Vec3 paint(uint32_t srgb, int material, float shade = 1.0f, float sway = 0.0f) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(shade, 0.0f, 1.0f);
    c.x += 2.0f * (float)material;
    c.y += 2.0f * std::clamp(std::round(sway / 0.05f), 0.0f, 15.0f);
    return c;
}

Vec3 mixColor(uint32_t a, uint32_t b, float t) {
    return linearColorFromHex(a) + (linearColorFromHex(b) - linearColorFromHex(a)) * t;
}

// Like paint, but from an already linear color
Vec3 encode(Vec3 c, int material, float sway) {
    c.x += 2.0f * (float)material;
    c.y += 2.0f * std::clamp(std::round(sway / 0.05f), 0.0f, 15.0f);
    return c;
}

// Flat ribbon along path, half width per point across in direction side. Visible from both sides (character.frag turns
// the normal towards the camera); normal facing up. For fern fronds and reed stalks – cheaper than a tube.
void addRibbon(MeshData& mesh, std::span<const Vec3> path, std::span<const float> halfWidth, const Vec3& side,
               std::span<const Vec3> colors) {
    const uint32_t base = (uint32_t)mesh.vertices.size();
    const size_t n = path.size();
    for (size_t i = 0; i < n; ++i) {
        const Vec3 tangent = normalize(path[std::min(i + 1, n - 1)] - path[i > 0 ? i - 1 : 0]);
        const Vec3 across = normalize(side - tangent * dot(side, tangent));
        Vec3 normal = normalize(cross(tangent, across));
        if (normal.y < 0.0f) normal = normal * -1.0f;
        mesh.vertices.push_back({path[i] - across * halfWidth[i], normal, colors[i]});
        mesh.vertices.push_back({path[i] + across * halfWidth[i], normal, colors[i]});
    }
    for (uint32_t i = 0; i + 1 < (uint32_t)n; ++i) {
        const uint32_t a = base + 2 * i;
        for (uint32_t k : {a, a + 1, a + 3, a, a + 3, a + 2}) mesh.indices.push_back(k);
    }
}

// Stone: angular (flat faces, as if hewn – fits the painted style), partly sunk into the ground. On top of some of them
// lies the third color of the detail (moss, snow). size = radius (m), squash = height relative to the width
void addStone(MeshData& mesh, const DetailDef& def, const Vec3& ground, float size, float squash, Random& rng) {
    constexpr int kAround = 7, kRings = 4;
    const float turn = rng.uniform() * 2.0f * kPi;
    const bool covered = rng.uniform() < def.topShare;
    const float tone = rng.range(0.8f, 1.15f);
    const Vec3 center = ground + Vec3{0.0f, size * squash * 0.35f, 0.0f};
    // Points: pole at the top, kRings - 1 rings, pole at the bottom; every point a bit farther or closer (irregular)
    std::vector<Vec3> points;
    for (int ring = 0; ring <= kRings; ++ring) {
        const float lat = kPi * 0.5f - kPi * (float)ring / kRings;
        const int count = (ring == 0 || ring == kRings) ? 1 : kAround;
        for (int k = 0; k < count; ++k) {
            const float lon = turn + 2.0f * kPi * ((float)k + 0.5f * (float)(ring & 1)) / kAround;
            const float r = size * rng.range(0.78f, 1.12f);
            points.push_back(center + Vec3{std::cos(lat) * std::cos(lon) * r, std::sin(lat) * r * squash,
                                           std::cos(lat) * std::sin(lon) * r});
        }
    }
    auto at = [&](int ring, int k) -> const Vec3& {
        if (ring == 0) return points[0];
        if (ring == kRings) return points.back();
        return points[1 + (ring - 1) * kAround + ((k % kAround) + kAround) % kAround];
    };
    // Every triangle with its own normal (flat shaded)
    auto triangle = [&](const Vec3& a, const Vec3& b, const Vec3& c) {
        Vec3 n = normalize(cross(b - a, c - a));
        if (dot(n, (a + b + c) * (1.0f / 3.0f) - center) < 0.0f) n = n * -1.0f;
        const float cover = covered ? smoothstep(0.45f, 0.8f, n.y) : 0.0f;
        const Vec3 rock = mixColor(def.color, def.secondColor, rng.uniform()) * tone;
        const Vec3 color = encode(rock + (linearColorFromHex(def.topColor) - rock) * cover, kStone, 0.0f);
        const uint32_t base = (uint32_t)mesh.vertices.size();
        mesh.vertices.push_back({a, n, color});
        mesh.vertices.push_back({b, n, color});
        mesh.vertices.push_back({c, n, color});
        for (uint32_t i = 0; i < 3; ++i) mesh.indices.push_back(base + i);
    };
    for (int k = 0; k < kAround; ++k) {
        triangle(at(0, 0), at(1, k), at(1, k + 1));
        triangle(at(kRings, 0), at(kRings - 1, k + 1), at(kRings - 1, k));
        for (int ring = 1; ring + 1 < kRings; ++ring) {
            // Offset rings: every point lies between two of the next
            const int shift = ring & 1;
            triangle(at(ring, k), at(ring + 1, k - 1 + shift), at(ring + 1, k + shift));
            triangle(at(ring, k), at(ring + 1, k + shift), at(ring, k + 1));
        }
    }
}

// Large boulder (waterfalls, rock springs): like addStone, but subdivided much more finely (16 x 9 instead of 7 x 4)
// and stretched per axis (stretch: width, height, depth relative to size), the surface jagged by noise and with
// horizontal edges like layered rock. Flat shaded like the stones. yaw: rotation about the vertical axis (radians), the
// width then lies along (cos yaw, sin yaw). ground: bottom center (a third sticks in the ground)
void addBoulder(MeshData& mesh, const DetailDef& def, const Vec3& ground, float size, const Vec3& stretch, float yaw,
                Random& rng) {
    constexpr int kAround = 16, kRings = 9;
    const float tone = rng.range(0.8f, 1.1f);
    const bool covered = rng.uniform() < def.topShare;
    const uint32_t noiseSeed = (uint32_t)(rng.next() & 0xFFFFu);
    const Vec3 axisX{std::cos(yaw), 0.0f, std::sin(yaw)}, axisZ{-std::sin(yaw), 0.0f, std::cos(yaw)};
    const Vec3 center = ground + Vec3{0.0f, size * stretch.y * 0.3f, 0.0f};
    const float ledge = rng.range(0.25f, 0.4f); // distance of the layer edges (relative)
    std::vector<Vec3> points;
    for (int ring = 0; ring <= kRings; ++ring) {
        const float lat = kPi * 0.5f - kPi * (float)ring / kRings;
        const int count = (ring == 0 || ring == kRings) ? 1 : kAround;
        for (int k = 0; k < count; ++k) {
            const float lon = 2.0f * kPi * ((float)k + 0.5f * (float)(ring & 1)) / kAround;
            Vec3 d{std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon)};
            // Jagged: coarse and fine noise on the sphere, flattened at the top, layer edges as steps
            float r = 0.78f + 0.32f * valueNoise(d.x * 1.7f + d.y * 0.6f + 5.0f, d.z * 1.7f - d.y * 0.9f, noiseSeed) +
                      0.12f * valueNoise(d.x * 4.3f + d.y * 2.1f, d.z * 4.3f + 9.0f, noiseSeed + 1);
            const float stepY = std::floor(d.y / ledge + 0.5f) * ledge;
            d.y = d.y + (stepY - d.y) * 0.45f; // pulled towards the layers: flat ledges, steep steps
            if (d.y > 0.55f) d.y = 0.55f + (d.y - 0.55f) * 0.4f; // top flatter
            d = d * r;
            points.push_back(center + axisX * (d.x * size * stretch.x) + Vec3{0.0f, d.y * size * stretch.y, 0.0f} +
                             axisZ * (d.z * size * stretch.z));
        }
    }
    auto at = [&](int ring, int k) -> const Vec3& {
        if (ring == 0) return points[0];
        if (ring == kRings) return points.back();
        return points[1 + (ring - 1) * kAround + ((k % kAround) + kAround) % kAround];
    };
    auto triangle = [&](const Vec3& a, const Vec3& b, const Vec3& c) {
        Vec3 n = normalize(cross(b - a, c - a));
        if (dot(n, (a + b + c) * (1.0f / 3.0f) - center) < 0.0f) n = n * -1.0f;
        const float cover = covered ? smoothstep(0.55f, 0.85f, n.y) : 0.0f;
        const Vec3 rock = mixColor(def.color, def.secondColor, rng.uniform() * 0.7f + 0.3f * smoothstep(0.3f, -0.3f, n.y)) * tone;
        const Vec3 color = encode(rock + (linearColorFromHex(def.topColor) - rock) * cover, kStone, 0.0f);
        const uint32_t base = (uint32_t)mesh.vertices.size();
        mesh.vertices.push_back({a, n, color});
        mesh.vertices.push_back({b, n, color});
        mesh.vertices.push_back({c, n, color});
        for (uint32_t i = 0; i < 3; ++i) mesh.indices.push_back(base + i);
    };
    for (int k = 0; k < kAround; ++k) {
        triangle(at(0, 0), at(1, k), at(1, k + 1));
        triangle(at(kRings, 0), at(kRings - 1, k + 1), at(kRings - 1, k));
        for (int ring = 1; ring + 1 < kRings; ++ring) {
            const int shift = ring & 1;
            triangle(at(ring, k), at(ring + 1, k - 1 + shift), at(ring + 1, k + shift));
            triangle(at(ring, k), at(ring + 1, k + shift), at(ring, k + 1));
        }
    }
}

// Fern: rosette of 7-10 fronds that rise and overhang outwards. A frond is a thin midrib with narrow leaflets left and
// right that point forwards and get shorter towards the tip – the feathered silhouette by which you recognize a fern.
// size = length of a frond (m)
void addFern(MeshData& mesh, const DetailDef& def, const Vec3& ground, float size, Random& rng) {
    constexpr int kPoints = 14;
    constexpr float kRib = 0.79f; // the midrib is that much darker than the leaflets
    const float bend = 0.2f * size * def.sway;
    const int fronds = 7 + (int)(rng.uniform() * 4.0f);
    const float turn = rng.uniform() * 2.0f * kPi;
    const float tone = rng.range(0.85f, 1.1f);
    const Vec3 up{0.0f, 1.0f, 0.0f};
    for (int f = 0; f < fronds; ++f) {
        const float angle = turn + 2.0f * kPi * (float)f / (float)fronds + rng.range(-0.25f, 0.25f);
        const float length = size * rng.range(0.75f, 1.1f);
        const float rise = rng.range(0.45f, 0.65f);
        const Vec3 dir{std::cos(angle), 0.0f, std::sin(angle)};
        const Vec3 across = cross(dir, up);
        const std::vector<Vec3> path = bezier(ground, ground + dir * (0.12f * length) + up * (rise * length),
                                              ground + dir * (0.7f * length) + up * (rise * length),
                                              ground + dir * length + up * (0.08f * length), kPoints);
        float halfWidth[kPoints];
        Vec3  colors[kPoints];
        for (int i = 0; i < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            halfWidth[i] = 0.006f * (1.0f - t) + 0.002f;
            colors[i] = encode(mixColor(def.color, def.secondColor, t) * (tone * kRib), kPlant, bend * t * t);
        }
        addRibbon(mesh, path, halfWidth, across, colors); // midrib
        // Leaflets: per point (without the bare stalk at the bottom) one narrow triangle per side
        for (int i = 3; i + 1 < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            const Vec3 tangent = normalize(path[i + 1] - path[i - 1]);
            const Vec3 side = normalize(across - tangent * dot(across, tangent));
            Vec3 normal = normalize(cross(tangent, side));
            if (normal.y < 0.0f) normal = normal * -1.0f;
            const float pinna = length * 0.2f * std::pow(std::max(std::sin(kPi * std::min(t * 1.1f, 1.0f)), 0.0f), 0.8f);
            const float halfBase = length * 0.028f;
            const Vec3 color = encode(mixColor(def.color, def.secondColor, t) * tone, kPlant, bend * t * t);
            for (float s : {-1.0f, 1.0f}) {
                // The leaflet points diagonally forwards and droops a little at the tip
                const Vec3 tip = path[i] + side * (s * pinna) + tangent * (pinna * 0.45f) - normal * (pinna * 0.15f);
                const uint32_t base = (uint32_t)mesh.vertices.size();
                mesh.vertices.push_back({path[i] - tangent * halfBase, normal, color});
                mesh.vertices.push_back({path[i] + tangent * halfBase, normal, color});
                mesh.vertices.push_back({tip, normal, color});
                for (uint32_t k = 0; k < 3; ++k) mesh.indices.push_back(base + k);
            }
        }
    }
}

// Height of the ground (m); without a terrain (a detail alone, as a preview) it is level
float heightOn(const Terrain* terrain, float x, float z) { return terrain ? terrain->heightAt(x, z) : 0.0f; }

// Broken branch on the ground: lies following the terrain, with one or two twigs
void addBranch(MeshData& mesh, const DetailDef& def, const Terrain* terrain, float x, float z, Random& rng) {
    const float length = rng.range(def.sizeMin, def.sizeMax);
    const float radius = rng.range(0.025f, 0.055f) * (def.sizeMax / 2.2f); // (as thick as fits 2.2 m)
    const float angle = rng.uniform() * 2.0f * kPi, curve = rng.range(-0.25f, 0.25f) * length;
    const Vec3 dir{std::cos(angle), 0.0f, std::sin(angle)}, perp{-dir.z, 0.0f, dir.x};
    const Vec3 bark = mixColor(def.color, def.secondColor, rng.uniform());
    auto onGround = [&](const Vec3& p, float r) { return Vec3{p.x, heightOn(terrain, p.x, p.z) + r * 0.7f, p.z}; };
    constexpr int kPoints = 6;
    std::vector<Vec3> path, side, colors;
    std::vector<float> width;
    for (int i = 0; i < kPoints; ++i) {
        const float t = (float)i / (kPoints - 1);
        const float r = radius * (1.0f - 0.55f * t);
        path.push_back(onGround(Vec3{x, 0, z} + dir * (length * t) + perp * (curve * std::sin(kPi * t)), r));
        width.push_back(i == kPoints - 1 ? 0.004f : r);
        side.push_back({0, 1, 0});
        colors.push_back(encode(bark, kStone, 0.0f));
    }
    addTube(mesh, path, width, width, side, colors, 5);
    const int twigs = 1 + (int)(rng.uniform() * 2.0f);
    for (int k = 0; k < twigs; ++k) {
        const Vec3 start = path[2 + k];
        const float a = angle + (k % 2 ? 0.7f : -0.7f) + rng.range(-0.2f, 0.2f);
        const Vec3 d{std::cos(a), 0.0f, std::sin(a)};
        const float l = rng.range(0.25f, 0.55f), r = radius * 0.4f;
        const Vec3 twig[4] = {start, start + d * (l * 0.35f) + Vec3{0, 0.04f, 0}, start + d * (l * 0.7f) + Vec3{0, 0.09f, 0},
                              start + d * l + Vec3{0, 0.12f, 0}};
        const float tw[4] = {r, r * 0.8f, r * 0.5f, 0.003f};
        const Vec3 ts[4] = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};
        const Vec3 tc[4] = {colors[0], colors[0], colors[0], colors[0]};
        addTube(mesh, twig, tw, tw, ts, tc, 4);
    }
}

// Reed: tuft of 10-18 narrow stalks, plus a few with a spike at the end (cattails), in the third color of the detail
void addReeds(MeshData& mesh, const DetailDef& def, const Terrain* terrain, float x, float z, Random& rng) {
    constexpr int kPoints = 6;
    const float wide = def.sizeMax / 1.7f;                // (the tuft and its stalks as wide as fits 1.7 m)
    const float bend = 0.25f * def.sway;
    const int blades = 10 + (int)(rng.uniform() * 9.0f);
    for (int b = 0; b < blades; ++b) {
        const float a = rng.uniform() * 2.0f * kPi, d = std::sqrt(rng.uniform()) * 0.45f * wide;
        const float bx = x + std::cos(a) * d, bz = z + std::sin(a) * d;
        const Vec3 base{bx, heightOn(terrain, bx, bz) - 0.05f, bz};
        const float height = rng.range(def.sizeMin, def.sizeMax);
        const float leanAngle = a + rng.range(-0.6f, 0.6f);
        const Vec3 lean = Vec3{std::cos(leanAngle), 0.0f, std::sin(leanAngle)} * rng.range(0.1f, 0.35f);
        const float sideAngle = rng.uniform() * 2.0f * kPi;
        float halfWidth[kPoints];
        Vec3  path[kPoints], colors[kPoints];
        for (int i = 0; i < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            path[i] = base + Vec3{0.0f, height * t, 0.0f} + lean * (height * t * t);
            halfWidth[i] = (0.016f * (1.0f - t) + 0.001f) * wide;
            colors[i] = encode(mixColor(def.color, def.secondColor, t * t), kPlant, bend * height * t * t);
        }
        addRibbon(mesh, path, halfWidth, {std::cos(sideAngle), 0.0f, std::sin(sideAngle)}, colors);
    }
    const int spikes = (int)(rng.uniform() * 3.5f * def.topShare);
    for (int c = 0; c < spikes; ++c) {
        const float a = rng.uniform() * 2.0f * kPi, d = rng.uniform() * 0.3f * wide;
        const float cx = x + std::cos(a) * d, cz = z + std::sin(a) * d;
        const Vec3 base{cx, heightOn(terrain, cx, cz) - 0.05f, cz};
        const float height = rng.range(0.5f * (def.sizeMin + def.sizeMax), 1.118f * def.sizeMax); // (above the others)
        const Vec3 tilt = Vec3{std::cos(a), 0.0f, std::sin(a)} * rng.range(0.03f, 0.12f);
        std::vector<Vec3> path, side, colors;
        std::vector<float> width;
        for (int i = 0; i < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            path.push_back(base + Vec3{0.0f, height * t, 0.0f} + tilt * (height * t * t));
            width.push_back(0.007f * wide);
            side.push_back({1, 0, 0});
            colors.push_back(encode(mixColor(def.color, def.secondColor, 0.6f * t), kPlant, bend * height * t * t));
        }
        addTube(mesh, path, width, width, side, colors, 4);
        // Spike just below the tip, swings with the stalk
        const Vec3 head = base + Vec3{0.0f, height * 0.86f, 0.0f} + tilt * (height * 0.74f);
        addEllipsoid(mesh, Xform{}, head, Vec3{0.028f, 0.12f, 0.028f} * wide,
                     paint(def.topColor, kPlant, 1.0f, bend * height * 0.74f), 6, 4);
    }
}

// Rocks at the source of a river (RiverSource): spring pool with a semicircle of mossy stones on the uphill side, rock
// spring with a gate of large blocks in the slope behind it (dark opening the water comes out of), mountain lake with a
// few blocks at the shore. Without them the beginning of a river would look as if it started in the middle of the
// meadow
// stones, blocks: the details they are made of (their colors)
void addSourceRocks(MeshData& mesh, const DetailDef& stones, const DetailDef& blocks, const Terrain& terrain,
                    const River& river, Random& rng) {
    const Vec3 forward{river.sourceDirX, 0.0f, river.sourceDirZ}; // flow direction out of the pool
    const Vec3 side{-forward.z, 0.0f, forward.x};
    const Vec3 center{river.sourceX, 0.0f, river.sourceZ};
    const float radius = std::max(river.sourceRadius, 1.5f);
    auto onGround = [&](Vec3 p, float sink = 0.0f) { return Vec3{p.x, terrain.heightAt(p.x, p.z) - sink, p.z}; };
    switch (river.source) {
    case RiverSource::Spring: {
        // Semicircle on the uphill side, partly in the water: it wells up there
        const int count = 6 + (int)(rng.uniform() * 4.0f);
        for (int i = 0; i < count; ++i) {
            const float a = kPi + rng.range(-1.7f, 1.7f); // around "against the flow direction"
            const float r = radius * rng.range(1.0f, 1.35f) + 0.3f; // at the shore, not sunk into the pool
            const Vec3 dir = forward * std::cos(a) + side * std::sin(a);
            addStone(mesh, stones, onGround(center + dir * r, 0.1f), rng.range(0.45f, 0.8f + radius * 0.1f),
                     rng.range(0.6f, 0.9f), rng);
        }
        break;
    }
    case RiverSource::Cave: {
        // Gate: two pillars, above them a lintel of two blocks, behind it a dark surface as a cave and blocks that
        // close off the slope behind. Opening about as wide as the river at the source
        const float opening = std::max(3.0f, river.nodes.front().width * 0.8f);
        const float pillar = 0.9f + opening * 0.12f;          // radius of a pillar (m)
        // Center of the opening: at the shore on the uphill side, where the ground comes out of the water
        const float level = terrain.water().levelAt(center.x, center.z);
        float back = radius * 0.5f;
        while (back < radius * 2.5f &&
               terrain.heightAt(center.x - forward.x * back, center.z - forward.z * back) < level + 0.15f)
            back += 0.25f;
        const Vec3 gate = center - forward * back;
        const float floorY = terrain.heightAt(gate.x, gate.z);
        const float gateYaw = std::atan2(side.z, side.x); // blocks stretched across the opening
        const float height = 1.9f + opening * 0.25f;          // clear height (m)
        for (float s : {-1.0f, 1.0f}) {
            const Vec3 p = gate + side * (s * (opening * 0.5f + pillar * 0.75f));
            addBoulder(mesh, blocks, {p.x, std::min(floorY, terrain.heightAt(p.x, p.z)) - 0.5f, p.z}, pillar,
                       {1.0f, height / pillar * 0.75f, 1.1f}, gateYaw + rng.range(-0.3f, 0.3f), rng);
        }
        for (float s : {-0.5f, 0.5f}) { // lintel
            const Vec3 p = gate + side * (s * opening * 0.6f) - forward * 0.3f;
            addBoulder(mesh, blocks, {p.x, floorY + height - 0.3f, p.z}, opening * 0.42f + 0.3f, {1.3f, 0.5f, 1.0f},
                       gateYaw + rng.range(-0.2f, 0.2f), rng);
        }
        // Cave: dark surface somewhat behind the gate, facing the opening (base 0 = almost black, stone material)
        {
            const Vec3 back = gate - forward * 0.9f;
            const float halfWidth = opening * 0.5f + 0.4f;
            const Vec3 dark = encode(linearColorFromHex(0x141210), kStone, 0.0f);
            const uint32_t base = (uint32_t)mesh.vertices.size();
            for (float v : {-0.6f, height + 0.3f})
                for (float u : {-halfWidth, halfWidth})
                    mesh.vertices.push_back({back + side * u + Vec3{0.0f, floorY + v, 0.0f}, forward, dark});
            for (uint32_t k : {0u, 2u, 1u, 1u, 2u, 3u}) mesh.indices.push_back(base + k);
        }
        // Rock wall around the gate: blocks in rows on top of each other, backwards into the slope (they cover the back
        // of the cave, so the gate sits in a wall instead of being a pile of stones in the meadow)
        for (int row = 0; row < 4; ++row)
            for (int col = -3; col <= 3; ++col) {
                if (row == 3 && std::abs(col) > 1) continue; // narrower at the top (dome instead of wall)
                if (row < 2 && std::abs(col) <= 1) continue; // the opening stays free (the lintel lies above it)
                const float block = rng.range(1.1f, 1.7f) + opening * 0.12f;
                const Vec3 p = gate - forward * (1.4f + 0.9f * (float)row + rng.range(0.0f, 0.6f)) +
                               side * ((float)col * (opening * 0.55f + 0.6f) + rng.range(-0.4f, 0.4f));
                const float y = std::max(terrain.heightAt(p.x, p.z) - 0.6f, floorY + (float)row * height * 0.55f);
                addBoulder(mesh, blocks, {p.x, y, p.z}, block * 1.2f,
                           {rng.range(1.0f, 1.4f), rng.range(0.6f, 0.95f), rng.range(0.8f, 1.1f)},
                           gateYaw + rng.range(-0.4f, 0.4f), rng);
            }
        break;
    }
    case RiverSource::Waterfall: {
        // Edge: blocks left and right of the curtain and behind it (the water emerges between them), a few chunks in
        // and at the pool at the foot of the wall
        const Waterfall* fall = nullptr;
        for (const Waterfall& f : terrain.water().waterfalls())
            if (!fall || std::hypot(f.x - center.x, f.z - center.z) < std::hypot(fall->x - center.x, fall->z - center.z))
                fall = &f;
        if (!fall) break;
        const Vec3 dir{fall->dirX, 0.0f, fall->dirZ}, across{-fall->dirZ, 0.0f, fall->dirX};
        const Vec3 lip{fall->x, fall->top, fall->z};
        for (float s : {-1.0f, 1.0f})
            for (int i = 0; i < 2; ++i) {
                // behind the edge on the slope (the wall drops off until 1 m in front of it)
                const Vec3 p = lip + across * (s * (fall->width * 0.5f + 0.5f + 1.1f * (float)i)) - dir * rng.range(1.0f, 1.8f);
                addStone(mesh, stones, {p.x, std::max(fall->top, terrain.heightAt(p.x, p.z)) - 0.5f, p.z},
                         rng.range(0.7f, 1.2f), rng.range(0.6f, 0.9f), rng);
            }
        for (int i = 0; i < 3; ++i) { // behind it, a bit higher: it wells up there
            const Vec3 p = lip - dir * rng.range(1.8f, 2.8f) + across * rng.range(-fall->width, fall->width);
            addStone(mesh, stones, {p.x, std::max(fall->top, terrain.heightAt(p.x, p.z)) - 0.3f, p.z}, rng.range(0.9f, 1.4f),
                     rng.range(0.7f, 1.0f), rng);
        }
        // The wall itself: large blocks on top of each other left and right of the curtain, from the pool to the edge.
        // The terrain grid (2.5 m) only draws the wall as a steep ramp – only the blocks make it a rock wall
        // Few large, finely structured blocks (addBoulder), stretched across the wall; lower towards the side, layers
        // offset per column – like broken, layered rock
        const float height = fall->top - fall->bottom;
        const float wallYaw = std::atan2(across.z, across.x);
        const float inner = fall->width * 0.5f + 1.8f, outer = fall->halfWidth + 2.5f;
        for (float s : {-1.0f, 1.0f})
            for (float t = inner; t < outer; t += rng.range(2.2f, 3.0f)) {
                const float columnTop = height * (1.0f - 0.5f * (t - inner) / (outer - inner)) + rng.range(-1.0f, 0.5f);
                for (float y = rng.range(-1.2f, 0.0f); y < columnTop; y += rng.range(1.9f, 2.6f)) {
                    const Vec3 p = lip + across * (s * (t + rng.range(-0.4f, 0.4f))) + dir * rng.range(-2.0f, -0.8f);
                    addBoulder(mesh, blocks, {p.x, fall->bottom + y, p.z}, rng.range(2.0f, 2.8f),
                               {rng.range(1.0f, 1.4f), rng.range(0.6f, 0.95f), rng.range(0.8f, 1.1f)},
                               wallYaw + rng.range(-0.3f, 0.3f), rng);
                }
            }
        // A dark block behind the curtain: there you see rock instead of earth through the water
        {
            const Vec3 p = lip - dir * 1.2f;
            addBoulder(mesh, blocks, {p.x, fall->bottom - 0.5f, p.z}, fall->width * 0.5f + 1.0f,
                       {1.0f, height / (fall->width * 0.5f + 1.0f) * 0.75f, 0.7f}, wallYaw, rng);
        }
        for (int i = 0; i < 4; ++i) { // foot of the wall, beside the impact
            const float s = rng.uniform() < 0.5f ? -1.0f : 1.0f;
            const Vec3 p = lip + dir * rng.range(0.8f, 2.5f) + across * (s * rng.range(fall->width * 0.6f + 0.6f, fall->halfWidth));
            addStone(mesh, stones, onGround(p, 0.3f), rng.range(0.4f, 0.9f), rng.range(0.6f, 0.9f), rng);
        }
        break;
    }
    case RiverSource::Tarn: {
        const int count = 5 + (int)(rng.uniform() * 5.0f);
        for (int i = 0; i < count; ++i) {
            const float a = rng.range(0.0f, 2.0f * kPi);
            if (std::cos(a) > 0.7f) continue; // not into the outflow
            const Vec3 dir = forward * std::cos(a) + side * std::sin(a);
            addStone(mesh, stones, onGround(center + dir * (radius * rng.range(1.0f, 1.2f)), 0.2f), rng.range(0.4f, 1.4f),
                     rng.range(0.5f, 0.8f), rng);
        }
        break;
    }
    }
}

} // namespace

void appendResourceNode(MeshData& mesh, const ResourceNode& node, int index, int hits) {
    // (their own colors: they must be told apart from the ground of any landscape)
    static const DetailDef kGatherStone{.topShare = 0.55f};
    static const DetailDef kGatherRock{.look = DetailLook::Boulder, .color = 0x7A756B, .secondColor = 0x5A564E, .topShare = 0.6f};
    Random rng(0x51A7ull + (uint64_t)index * 2654435761ull); // same shape in every frame
    switch (node.look) {
    case GatherLook::Branches: {
        // Broken branch, flat on the ground, with a side twig
        const Vec3 dir{std::cos(node.yaw), 0, std::sin(node.yaw)};
        const Vec3 side{-dir.z, 0, dir.x};
        const float len = 0.9f + 0.6f * node.size; // clearly visible above the grass
        const Vec3 a = node.pos + Vec3{0, 0.04f, 0} - dir * (len * 0.5f), b = node.pos + Vec3{0, 0.05f, 0} + dir * (len * 0.5f);
        const Vec3 path[] = {a, a + (b - a) * 0.5f + side * 0.04f + Vec3{0, 0.03f, 0}, b};
        const float width[] = {0.05f, 0.042f, 0.025f};
        const Vec3 sides[] = {Vec3{0, 1, 0}, Vec3{0, 1, 0}, Vec3{0, 1, 0}};
        const Vec3 color = encode(linearColorFromHex(0x7A5634), kStone, 0.0f);
        const Vec3 colors[] = {color, color, color};
        addTube(mesh, path, width, width, sides, colors, 6);
        const Vec3 twig[] = {path[1], path[1] + side * 0.18f + dir * 0.12f + Vec3{0, 0.04f, 0}};
        const float twigW[] = {0.015f, 0.006f};
        const Vec3 twigSides[] = {Vec3{0, 1, 0}, Vec3{0, 1, 0}};
        const Vec3 twigColors[] = {color, color};
        addTube(mesh, twig, twigW, twigW, twigSides, twigColors, 5);
        break;
    }
    case GatherLook::Stones: { // light and large enough to stick out of the grass
        const size_t first = mesh.vertices.size();
        addStone(mesh, kGatherStone, node.pos + Vec3{0, 0.05f, 0}, 0.2f + 0.12f * node.size, rng.range(0.6f, 0.85f), rng);
        for (size_t v = first; v < mesh.vertices.size(); ++v) mesh.vertices[v].color.y += 0.05f, mesh.vertices[v].color.z += 0.05f;
        break;
    }
    case GatherLook::Rock:
    case GatherLook::OreVein: {
        // Smaller the more has been mined (down to a good half)
        const float left = 1.0f - 0.45f * (float)hits / (float)std::max<int>(node.hits, 1);
        const float size = node.size * left;
        addBoulder(mesh, kGatherRock, node.pos + Vec3{0, -0.15f, 0}, size, {1.1f, 0.75f, 1.0f}, node.yaw, rng);
        if (node.look == GatherLook::OreVein) // rust-red veins as nodules on the surface
            for (int k = 0; k < 6; ++k) {
                const float a = node.yaw + (float)k * 1.05f;
                const Vec3 p = node.pos + Vec3{std::cos(a) * size * 0.8f, size * rng.range(0.2f, 0.7f),
                                               std::sin(a) * size * 0.75f};
                const size_t first = mesh.vertices.size();
                addStone(mesh, kGatherStone, p, size * 0.16f, 0.6f, rng); // color overwritten right away
                const Vec3 rust = encode(linearColorFromHex(k % 2 ? 0xB0582E : 0x8E4426), kStone, 0.0f);
                for (size_t v = first; v < mesh.vertices.size(); ++v) mesh.vertices[v].color = rust;
            }
        break;
    }
    }
}

namespace {

class TreeGrid {
public:
    TreeGrid(std::span<const Tree> trees, float halfSize) : half_(halfSize), size_((int)(2.0f * halfSize / kCell) + 1) {
        cells_.resize((size_t)size_ * size_);
        for (const Tree& t : trees) {
            const int i = index(t.x, t.z);
            if (i >= 0) cells_[i].push_back(&t);
        }
    }
    bool nearTrunk(float x, float z, float margin) const {
        for (int dz = -1; dz <= 1; ++dz)
            for (int dx = -1; dx <= 1; ++dx) {
                const int i = index(x + dx * kCell, z + dz * kCell);
                if (i < 0) continue;
                for (const Tree* t : cells_[i])
                    if (std::hypot(t->x - x, t->z - z) < t->trunkRadius * t->scale + margin) return true;
            }
        return false;
    }

private:
    static constexpr float kCell = 4.0f;
    int index(float x, float z) const {
        const int ix = (int)std::floor((x + half_) / kCell), iz = (int)std::floor((z + half_) / kCell);
        if (ix < 0 || iz < 0 || ix >= size_ || iz >= size_) return -1;
        return iz * size_ + ix;
    }
    float                                  half_;
    int                                    size_;
    std::vector<std::vector<const Tree*>> cells_;
};

// What a model file looks like without its textures: every corner painted with the color its texture has there
std::vector<Vec3> paintedCorners(const ModelData& model) {
    std::vector<Vec3> colors(model.vertices.size());
    for (size_t i = 0; i < colors.size(); ++i) colors[i] = model.vertices[i].color; // (with the material, as encode)
    std::vector<uint8_t> done(colors.size(), 0);
    for (const ModelPart& part : model.parts) {
        if (!part.baseColor || part.baseColor->empty()) continue;
        const ModelTexture& image = *part.baseColor;
        for (uint32_t k = part.firstIndex; k < part.firstIndex + part.indexCount; ++k) {
            const uint32_t i = model.indices[k];
            if (std::exchange(done[i], (uint8_t)1)) continue;
            const ModelVertex& v = model.vertices[i];
            const int px = std::min((int)((v.u - std::floor(v.u)) * (float)image.width), image.width - 1);
            const int py = std::min((int)((v.v - std::floor(v.v)) * (float)image.height), image.height - 1);
            const uint8_t* rgb = &image.pixels[((size_t)py * image.width + px) * 4];
            const Vec3 texel = linearColorFromHex((uint32_t)rgb[0] << 16 | (uint32_t)rgb[1] << 8 | rgb[2]);
            const float material = 2.0f * std::floor(colors[i].x * 0.5f);
            colors[i] = {material + (colors[i].x - material) * texel.x, colors[i].y * texel.y, colors[i].z * texel.z};
        }
    }
    return colors;
}

// A model file as a detail: its longest side size m long, turned by yaw. One that bends in the wind stands upright, the
// others follow the slope
void addModel(MeshData& mesh, const DetailModel& model, const DetailDef& def, const Vec3& ground, const Vec3& normal,
              float size, Random& rng) {
    const float yaw = rng.uniform() * 2.0f * kPi, scale = size / model.longest;
    const Vec3 up = def.sway > 0 ? Vec3{0, 1, 0} : normal;
    const Vec3 right = normalize(cross(up, Vec3{std::cos(yaw), 0.0f, std::sin(yaw)})), back = cross(right, up);
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (size_t i = 0; i < model.positions.size(); ++i) {
        const Vec3 p = model.positions[i] * scale, n = model.normals[i];
        const float height = std::max(p.y, 0.0f) / std::max(size, 1e-3f); // share of its size
        Vec3 color = model.colors[i];
        color.y += 2.0f * std::clamp(std::round(0.2f * size * def.sway * height * height / 0.05f), 0.0f, 15.0f);
        mesh.vertices.push_back({ground + right * p.x + up * p.y + back * p.z, right * n.x + up * n.y + back * n.z, color});
    }
    for (uint32_t index : model.indices) mesh.indices.push_back(base + index);
}

// One piece of a detail on the ground. flat: height of a stone relative to its width
void addPiece(MeshData& mesh, const DetailDef& def, const DetailModel* model, const Terrain* terrain, const Vec3& ground,
              float size, float flat, Random& rng) {
    if (model) {
        const Vec3 up{0, 1, 0};
        return addModel(mesh, *model, def, ground, terrain && !(def.sway > 0) ? terrain->normalAt(ground.x, ground.z, 1.0f) : up, size, rng);
    }
    switch (def.look) {
    case DetailLook::Stone: return addStone(mesh, def, ground, size, flat, rng);
    case DetailLook::Boulder: {
        const float width = rng.range(1.0f, 1.3f), depth = rng.range(0.8f, 1.1f), yaw = rng.uniform() * 2.0f * kPi;
        return addBoulder(mesh, def, ground, size, {width, flat + 0.15f, depth}, yaw, rng);
    }
    case DetailLook::Fern: return addFern(mesh, def, ground, size, rng);
    case DetailLook::Branch: return addBranch(mesh, def, terrain, ground.x, ground.z, rng);
    case DetailLook::Reed: return addReeds(mesh, def, terrain, ground.x, ground.z, rng);
    }
}

bool isRock(const DetailDef& def) { return def.model.empty() && (def.look == DetailLook::Stone || def.look == DetailLook::Boulder); }

// Everything that lies in the landscape; thin: factor on how many (see buildProps)
void addDetails(MeshData& mesh, const World& world, uint32_t seed, const DetailSet& set, std::span<const GatherDef> gathered, float thin) {
    const Terrain& terrain = world.terrain();
    const Pond& pond = terrain.pond();
    const OcclusionMap& occlusion = world.occlusion();
    Random rng(((uint64_t)seed << 20) ^ 0x9A0B5ull);
    const TreeGrid trees(world.trees(), kPropRadius + 40.0f);
    const Vec3 start = campSpot(world, 0, 70); // (the start of the landscape: defaultStart)
    auto nearStart = [&](float x, float z) { return std::hypot(start.x - x, start.z - z) < 14.0f; };

    // Gathering spots of the project that are picked up by hand look like stones and branches too (rules/Resources,
    // appendResourceNode). A detail that could be taken for one of them is left out: only clearly larger stones and no
    // branches lie around where the project has such spots
    constexpr float kMinStone = 0.45f; // m; those to pick up are at most ~0.32 m
    auto pickedUp = [&](GatherLook look) {
        return std::ranges::any_of(gathered, [&](const GatherDef& g) { return g.gather && !g.mined && g.model.empty() && g.look == look; });
    };
    const bool stonesPicked = pickedUp(GatherLook::Stones), branchesPicked = pickedUp(GatherLook::Branches);
    auto place = [&](size_t i, const Vec3& ground, float size, float flat) {
        const DetailDef& def = set.details[i];
        if (stonesPicked && isRock(def) && size < kMinStone) return;
        if (branchesPicked && def.model.empty() && def.look == DetailLook::Branch) return;
        addPiece(mesh, def, set.models[i].indices.empty() ? nullptr : &set.models[i], &terrain, ground, size, flat, rng);
    };
    // Those in groups: every detail has its own patches
    std::vector<uint32_t> patch(set.details.size()), belt(set.details.size());
    uint32_t patches = 0, belts = 0;
    for (size_t i = 0; i < set.details.size(); ++i) {
        const DetailDef& def = set.details[i];
        if (!def.groups) continue;
        if (def.scattered + def.underPlants + def.slopes > 0) patch[i] = seed + 700 + 20 * patches++;
        if (def.shore > 0) belt[i] = seed + 710 + 20 * belts++;
    }

    // The ground: at most one piece per 3 m cell, which one and whether depends on the place
    constexpr float kCell = 3.0f;
    constexpr float kPerCell = kCell * kCell / 100.0f; // pieces per 100 m2 -> chance per cell
    for (float cz = -kPropRadius; cz < kPropRadius; cz += kCell)
        for (float cx = -kPropRadius; cx < kPropRadius; cx += kCell) {
            const float x = cx + rng.uniform() * kCell, z = cz + rng.uniform() * kCell;
            const float roll = rng.uniform(), sizeRoll = rng.uniform();
            if (std::hypot(x, z) > kPropRadius || nearStart(x, z)) continue;
            const float h = terrain.heightAt(x, z);
            if (pond.distanceTo(x, z) < pond.maxRadius() + 3.0f && h < pond.waterLevel + 0.3f) continue; // shore: below
            if (!terrain.water().empty() && h < terrain.water().levelAt(x, z) + 0.3f) continue;    // lakes, rivers
            if (trees.nearTrunk(x, z, 0.35f)) continue;
            const float steep = 1.0f - smoothstep(0.75f, 0.92f, terrain.normalAt(x, z, 1.0f).y);
            const float shade = 1.0f - smoothstep(0.8f, 0.98f, occlusion.sample(x, z)); // under crowns (groups: more)
            float chance = 0;
            for (size_t i = 0; i < set.details.size(); ++i) {
                const DetailDef& def = set.details[i];
                float amount = def.scattered + def.underPlants * shade + def.slopes * steep;
                if (!(amount > 0)) continue;
                if (def.groups) amount *= smoothstep(0.4f, 0.7f, valueNoise(x * 0.07f, z * 0.07f, patch[i]));
                chance += amount * kPerCell * thin;
                if (roll >= chance) continue;
                // (stones: many small ones, few large)
                const float share = isRock(def) ? sizeRoll * sizeRoll : sizeRoll;
                const float flat = isRock(def) ? rng.range(0.5f, 0.8f) : 1.0f;
                place(i, {x, h, z}, def.sizeMin + (def.sizeMax - def.sizeMin) * share, flat);
                break;
            }
        }

    // The shore of the pond: at most one piece per 0.7 m, from the shallow water up to a strip on land
    if (pond.radius > 0.0f && std::ranges::any_of(set.details, [](const DetailDef& d) { return d.shore > 0; })) {
        constexpr float kStep = 0.7f; // m
        const float circumference = 2.0f * kPi * pond.radius;
        const int steps = (int)(circumference / kStep);
        for (int step = 0; step < steps; ++step) {
            const float angle = 2.0f * kPi * ((float)step + rng.uniform() * 0.6f) / (float)steps;
            const float ca = std::cos(angle), sa = std::sin(angle);
            // Water line in this direction: from the inside out until the ground comes above the water level
            float shore = pond.radiusAt(angle) * 0.6f;
            while (shore < pond.maxRadius() + 4.0f &&
                   terrain.heightAt(pond.centerX + ca * shore, pond.centerZ + sa * shore) < pond.waterLevel)
                shore += 0.15f;
            const float roll = rng.uniform();
            float chance = 0;
            for (size_t i = 0; i < set.details.size(); ++i) {
                const DetailDef& def = set.details[i];
                if (!(def.shore > 0)) continue;
                const float inBelt = def.groups ? smoothstep(0.5f, 0.65f, valueNoise(angle * 2.2f, 3.7f, belt[i])) : 1.0f;
                chance += def.shore * kStep / 10.0f * inBelt * thin;
                if (roll >= chance) continue;
                // Reed in the shallow water up to the line, stones around it, the rest on land
                const bool reed = def.model.empty() && def.look == DetailLook::Reed;
                const float r = shore + (reed ? rng.range(-1.1f, 0.1f) : isRock(def) ? rng.range(-0.4f, 1.6f) : rng.range(0.0f, 1.5f));
                const float x = pond.centerX + ca * r, z = pond.centerZ + sa * r;
                if (reed && nearStart(x, z)) break;
                const bool own = def.model.empty() && (reed || def.look == DetailLook::Branch); // (they choose their size)
                const float size = own ? def.sizeMax : rng.range(def.sizeMin, def.sizeMax);
                const float flat = isRock(def) ? rng.range(0.45f, 0.7f) : 1.0f;
                place(i, {x, terrain.heightAt(x, z), z}, size, flat);
                break;
            }
        }
    }

    // The sources of the rivers (far out in the landscape, hence not in the loop above): stones and larger blocks. If
    // only one kind has them, all rocks are of it
    const DetailDef *stones = nullptr, *blocks = nullptr;
    for (const DetailDef& def : set.details)
        if (def.sources && isRock(def)) {
            const DetailDef*& of = def.look == DetailLook::Stone ? stones : blocks;
            if (!of) of = &def;
        }
    if (!stones && !blocks) return;
    for (size_t r = 0; r < terrain.water().rivers().size(); ++r) {
        Random sourceRng(((uint64_t)seed << 24) ^ (0x51E7ull + r * 7919ull));
        addSourceRocks(mesh, stones ? *stones : *blocks, blocks ? *blocks : *stones, terrain, terrain.water().rivers()[r], sourceRng);
    }
}

} // namespace

DetailSet loadDetails(std::vector<DetailDef> details, const std::filesystem::path& modelDir, const MaterialSet* materials,
                      const Project* project) {
    DetailSet set{.details = std::move(details)};
    set.models.resize(set.details.size());
    std::vector<std::string> files;
    std::vector<size_t> owners;
    for (size_t i = 0; i < set.details.size(); ++i)
        if (!set.details[i].model.empty()) files.push_back(set.details[i].model), owners.push_back(i);
    if (files.empty()) return set;
    const std::vector<ModelData> models = loadProjectModels(modelDir, files, project, materials);
    for (size_t k = 0; k < models.size(); ++k) {
        const ModelData& model = models[k];
        if (model.empty()) continue; // (missing or broken: the output has said so - the built-in shape stands in)
        if (model.indices.size() / 3 > (size_t)kMaxDetailModelTriangles) {
            logInfo("Detail {}: {} has {} triangles - too many for a small thing that lies there hundreds of times (at most {}), "
                    "the built-in shape stands in", set.details[owners[k]].name, files[k], model.indices.size() / 3, kMaxDetailModelTriangles);
            continue;
        }
        DetailModel& shape = set.models[owners[k]];
        Vec3 low{1e9f, 1e9f, 1e9f}, high{-1e9f, -1e9f, -1e9f};
        for (const ModelVertex& v : model.vertices) {
            shape.positions.push_back(v.position);
            shape.normals.push_back(v.normal);
            low = {std::min(low.x, v.position.x), std::min(low.y, v.position.y), std::min(low.z, v.position.z)};
            high = {std::max(high.x, v.position.x), std::max(high.y, v.position.y), std::max(high.z, v.position.z)};
        }
        shape.colors = paintedCorners(model);
        shape.indices = model.indices;
        shape.longest = std::max({high.x - low.x, high.y - low.y, high.z - low.z, 1e-3f});
    }
    return set;
}

MeshData buildProps(const World& world, uint32_t seed, const DetailSet& details, std::span<const GatherDef> gathered) {
    MeshData mesh;
    if (details.empty()) return mesh;
    // More triangles than a frame should draw (finely built models, everywhere): fewer pieces, evenly thinned out
    float thin = 1;
    for (int tries = 0; tries < 3; ++tries) {
        mesh = {};
        addDetails(mesh, world, seed, details, gathered, thin);
        if (mesh.triangleCount() <= kMaxDetailTriangles) break;
        const float over = (float)mesh.triangleCount() / (float)kMaxDetailTriangles;
        logInfo("Details: {} triangles are too many (at most {}) - only every {:.1f}th piece", mesh.triangleCount(), kMaxDetailTriangles, over / thin * 1.05f);
        thin /= over * 1.05f;
    }
    return mesh;
}

void appendDetailPreview(MeshData& mesh, const DetailDef& def, const DetailModel* model) {
    DetailDef still = def;
    still.sway = 0; // (the figures' shader draws it, which knows no wind)
    Random rng(0xDE7A11ull);
    const float apart = 1.3f * def.sizeMax * (isRock(def) ? 2.0f : def.model.empty() && def.look == DetailLook::Fern ? 1.6f : 1.0f);
    for (int i = 0; i < kDetailPreviewPieces; ++i) {
        const float share = (float)i / (kDetailPreviewPieces - 1); // from the smallest to the largest
        const float x = ((float)i - 0.5f * (kDetailPreviewPieces - 1)) * apart;
        addPiece(mesh, still, model && !model->indices.empty() ? model : nullptr, nullptr, {x, 0, 0},
                 def.sizeMin + (def.sizeMax - def.sizeMin) * share, 0.65f, rng);
    }
}
