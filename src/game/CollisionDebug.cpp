#include "game/CollisionDebug.h"

#include <cmath>

#include "world/Felling.h"
#include "world/World.h"

namespace {
constexpr float kRange = 35.0f;      // m around the camera
constexpr float kLine = 0.018f;      // m, half line width
constexpr float kGlowMaterial = 8.0f; // character.frag "glow": own color, independent of the light
constexpr int   kCircleSegments = 20;

Vec3 glow(uint32_t rgb) {
    const Vec3 c = linearColorFromHex(rgb);
    return {c.x + 2.0f * kGlowMaterial, c.y, c.z};
}

// Line from a to b as a thin, four-sided prism
void line(MeshData& mesh, const Vec3& a, const Vec3& b, const Vec3& color) {
    const Vec3 d = b - a;
    if (length(d) < 1e-4f) return;
    const Vec3 dir = normalize(d);
    const Vec3 u = normalize(cross(std::abs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, dir)) * kLine;
    const Vec3 v = cross(dir, u);
    const Vec3 offsets[4] = {u, v, u * -1.0f, v * -1.0f};
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (const Vec3& o : offsets) {
        const Vec3 n = normalize(o);
        mesh.vertices.push_back({a + o, n, color});
        mesh.vertices.push_back({b + o, n, color});
    }
    for (uint32_t k = 0; k < 4; ++k) {
        const uint32_t p0 = base + 2 * k, p1 = p0 + 1, q0 = base + 2 * ((k + 1) % 4), q1 = q0 + 1;
        mesh.indices.insert(mesh.indices.end(), {p0, q0, p1, p1, q0, q1});
    }
}

void circle(MeshData& mesh, const Vec3& center, float radius, const Vec3& color) {
    for (int i = 0; i < kCircleSegments; ++i) {
        const float a0 = 2.0f * kPi * (float)i / kCircleSegments, a1 = 2.0f * kPi * (float)(i + 1) / kCircleSegments;
        line(mesh, center + Vec3{std::cos(a0), 0, std::sin(a0)} * radius,
             center + Vec3{std::cos(a1), 0, std::sin(a1)} * radius, color);
    }
}

// Vertical cylinder: rings at the bottom and top, four edges
void cylinder(MeshData& mesh, const Vec3& foot, float radius, float height, const Vec3& color) {
    circle(mesh, foot, radius, color);
    circle(mesh, foot + Vec3{0, height, 0}, radius, color);
    for (int k = 0; k < 4; ++k) {
        const float a = kPi * 0.5f * (float)k;
        const Vec3 o{std::cos(a) * radius, 0, std::sin(a) * radius};
        line(mesh, foot + o, foot + o + Vec3{0, height, 0}, color);
    }
}

void box(MeshData& mesh, const BoxCollider& b, const Vec3& color) {
    const Vec3 c[8] = {{b.minX, b.bottom, b.minZ}, {b.maxX, b.bottom, b.minZ}, {b.maxX, b.bottom, b.maxZ},
                       {b.minX, b.bottom, b.maxZ}, {b.minX, b.top, b.minZ},    {b.maxX, b.top, b.minZ},
                       {b.maxX, b.top, b.maxZ},    {b.minX, b.top, b.maxZ}};
    for (int i = 0; i < 4; ++i) {
        line(mesh, c[i], c[(i + 1) % 4], color);
        line(mesh, c[4 + i], c[4 + (i + 1) % 4], color);
        line(mesh, c[i], c[4 + i], color);
    }
}

// Capsule (lying trunk): center line, plus rings across at about 1 m spacing and four lengthwise lines
void capsule(MeshData& mesh, const LogCollider& log, const Vec3& color) {
    const Vec3 d = log.b - log.a;
    const float len = length(d);
    if (len < 1e-3f) { // dome (rock): horizontal rings above the center up to the top
        for (const float h : {0.0f, 0.4f, 0.7f, 0.9f})
            circle(mesh, log.a + Vec3{0, h * log.radius, 0}, log.radius * std::sqrt(1.0f - h * h), color);
        return;
    }
    const Vec3 dir = d * (1.0f / len);
    const Vec3 u = normalize(cross(std::abs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, dir));
    const Vec3 v = cross(dir, u);
    const int rings = std::max(2, (int)std::ceil(len) + 1);
    for (int r = 0; r < rings; ++r) {
        const Vec3 c = log.a + d * ((float)r / (float)(rings - 1));
        for (int i = 0; i < 12; ++i) {
            const float a0 = 2.0f * kPi * (float)i / 12, a1 = 2.0f * kPi * (float)(i + 1) / 12;
            line(mesh, c + (u * std::cos(a0) + v * std::sin(a0)) * log.radius,
                 c + (u * std::cos(a1) + v * std::sin(a1)) * log.radius, color);
        }
    }
    for (int k = 0; k < 4; ++k) {
        const float a = kPi * 0.5f * (float)k;
        const Vec3 o = (u * std::cos(a) + v * std::sin(a)) * log.radius;
        line(mesh, log.a + o, log.b + o, color);
    }
}

bool near(const Vec3& p, const Vec3& around) {
    return (p.x - around.x) * (p.x - around.x) + (p.z - around.z) * (p.z - around.z) < kRange * kRange;
}
} // namespace

void appendCollisionDebug(MeshData& mesh, const World& world, const Vec3& around, const MoveObstacles& obstacles,
                          std::span<const CollisionFigure> figures) {
    const Vec3 trunkColor = glow(0x40E0F0), logColor = glow(0xF0D040), crownColor = glow(0xF07030);
    const Vec3 boxColor = glow(0xF0A040), doorColor = glow(0x70F070), figureColor = glow(0xF060E0);
    // Trunks: cylinder from the ground to above head height (the collision applies at every height)
    // Felled ones only up to the cut face (above it you can step onto the stump)
    const std::span<const Tree> trees = world.trees();
    for (size_t i = 0; i < trees.size(); ++i) {
        const Tree& t = trees[i];
        const Vec3 foot{t.trunkX, t.y + 0.1f, t.trunkZ};
        if (!t.blocks || !near(foot, around)) continue;
        const bool felled = i < obstacles.felled.size() && obstacles.felled[i];
        cylinder(mesh, foot, t.trunkRadius, felled ? kStumpHeight * t.scale - 0.1f : 2.0f, trunkColor);
    }
    for (const LogCollider& log : obstacles.logs)
        if (near(log.a, around) || near(log.b, around)) capsule(mesh, log, log.walkable ? logColor : crownColor);
    for (const BoxCollider& b : obstacles.boxes)
        if (near(Vec3{(b.minX + b.maxX) * 0.5f, 0, (b.minZ + b.maxZ) * 0.5f}, around))
            box(mesh, b, b.door ? doorColor : boxColor);
    for (const CollisionFigure& f : figures)
        if (near(f.feet, around)) cylinder(mesh, f.feet + Vec3{0, 0.02f, 0}, f.radius, 1.8f, figureColor);
    for (const VehicleBody& v : obstacles.vehicles)
        if (near(v.feet, around)) appendOutlineDebug(mesh, v.outline(), v.feet.y);
}

void appendOutlineDebug(MeshData& mesh, const VehicleOutline& o, float y) {
    const Vec3 color{1.0f, 0.55f, 0.15f};
    // Around the inner box: a quarter circle at each corner, straight between them
    constexpr int kPerCorner = 5;
    const Vec3 right{-o.fz, 0, o.fx}, forward{o.fx, 0, o.fz};
    constexpr float kLow = 0.05f, kHigh = 0.85f; // m above the feet: the ground and the top edge of the body
    for (float height : {kLow, kHigh}) {
        Vec3 first{}, last{};
        for (int corner = 0; corner < 4; ++corner) {
            // Corners in turn: front right, rear right, rear left, front left
            const float sx = corner < 2 ? 1.0f : -1.0f, sz = (corner == 0 || corner == 3) ? 1.0f : -1.0f;
            const Vec3  center = Vec3{o.x, y + height, o.z} + right * (sx * o.halfWidth) + forward * (sz * o.halfLength);
            const float from = corner * kPi * 0.5f; // 0 = forward, turning to the right
            for (int k = 0; k <= kPerCorner; ++k) {
                const float a = from + kPi * 0.5f * (float)k / kPerCorner;
                const Vec3  p = center + (forward * std::cos(a) + right * std::sin(a)) * o.corner;
                if (corner == 0 && k == 0) first = p;
                else line(mesh, last, p, color);
                if (height == kHigh && k == 0) line(mesh, p - Vec3{0, kHigh - kLow, 0}, p, color); // an edge of the box
                last = p;
            }
        }
        line(mesh, last, first, color);
    }
}
