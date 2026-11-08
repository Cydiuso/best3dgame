#include "game/Trees.h"

#include <array>
#include <cmath>
#include <map>
#include <utility>

#include "game/Terrain.h"
#include "math/Noise.h"
#include "math/Random.h"

namespace {

constexpr float kForestHalfSize = 190.0f; // Bäume von -190 bis +190 m
constexpr float kCellSize = 7.0f;         // pro Zelle höchstens ein Baum
constexpr float kSpawnClearRadius = 12.0f;

// Farben (linear)
const Vec3 kBark{0.13f, 0.075f, 0.035f};
const Vec3 kConiferGreen{0.025f, 0.090f, 0.035f};
const Vec3 kBroadleafGreen{0.060f, 0.170f, 0.030f};
const Vec3 kAutumnTint{0.140f, 0.160f, 0.030f};

// Hängt flach schattierte Dreiecke an ein Mesh an
class MeshBuilder {
public:
    explicit MeshBuilder(MeshData& mesh) : mesh_(mesh) {}

    // inside: Punkt im Inneren des Körpers, damit die Normale nach außen zeigt
    void triangle(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& color, const Vec3& inside) {
        Vec3 n = normalize(cross(b - a, c - a));
        if (dot(n, (a + b + c) * (1.0f / 3.0f) - inside) < 0) n = -n;
        uint32_t base = (uint32_t)mesh_.vertices.size();
        mesh_.vertices.push_back({a, n, color});
        mesh_.vertices.push_back({b, n, color});
        mesh_.vertices.push_back({c, n, color});
        mesh_.indices.insert(mesh_.indices.end(), {base, base + 1, base + 2});
    }

private:
    MeshData& mesh_;
};

Vec3 ringPoint(const Vec3& center, float radius, float angle) {
    return center + Vec3{std::cos(angle) * radius, 0.0f, std::sin(angle) * radius};
}

void addCylinder(MeshBuilder& mb, const Vec3& base, float radius, float height, int sides, float rotation,
                 const Vec3& color) {
    const Vec3 up{0, height, 0};
    const Vec3 inside = base + up * 0.5f;
    for (int i = 0; i < sides; ++i) {
        float a0 = rotation + 2.0f * kPi * (float)i / sides;
        float a1 = rotation + 2.0f * kPi * (float)(i + 1) / sides;
        Vec3 p0 = ringPoint(base, radius, a0), p1 = ringPoint(base, radius, a1);
        mb.triangle(p0, p1, p1 + up, color, inside);
        mb.triangle(p0, p1 + up, p0 + up, color, inside);
    }
}

void addCone(MeshBuilder& mb, const Vec3& base, float radius, float height, int sides, float rotation,
             const Vec3& color) {
    const Vec3 apex = base + Vec3{0, height, 0};
    const Vec3 inside = base + Vec3{0, height * 0.3f, 0};
    for (int i = 0; i < sides; ++i) {
        float a0 = rotation + 2.0f * kPi * (float)i / sides;
        float a1 = rotation + 2.0f * kPi * (float)(i + 1) / sides;
        Vec3 p0 = ringPoint(base, radius, a0), p1 = ringPoint(base, radius, a1);
        mb.triangle(p0, p1, apex, color, inside);
        mb.triangle(p0, p1, base, color * 0.7f, inside); // Unterseite
    }
}

// Einheits-Ikosaeder, einmal unterteilt (42 Punkte, 80 Dreiecke)
struct SphereMesh {
    std::vector<Vec3>                    vertices;
    std::vector<std::array<uint32_t, 3>> faces;
};

const SphereMesh& unitIcosphere() {
    static const SphereMesh sphere = [] {
        SphereMesh s;
        const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
        for (Vec3 v : {Vec3{-1, t, 0}, Vec3{1, t, 0}, Vec3{-1, -t, 0}, Vec3{1, -t, 0}, Vec3{0, -1, t}, Vec3{0, 1, t},
                       Vec3{0, -1, -t}, Vec3{0, 1, -t}, Vec3{t, 0, -1}, Vec3{t, 0, 1}, Vec3{-t, 0, -1}, Vec3{-t, 0, 1}})
            s.vertices.push_back(normalize(v));

        const std::array<uint32_t, 3> base[] = {
            {0, 11, 5}, {0, 5, 1},  {0, 1, 7},   {0, 7, 10}, {0, 10, 11}, {1, 5, 9}, {5, 11, 4},
            {11, 10, 2}, {10, 7, 6}, {7, 1, 8},  {3, 9, 4},  {3, 4, 2},   {3, 2, 6}, {3, 6, 8},
            {3, 8, 9},  {4, 9, 5},  {2, 4, 11}, {6, 2, 10}, {8, 6, 7},   {9, 8, 1}};

        std::map<std::pair<uint32_t, uint32_t>, uint32_t> midpoints;
        auto midpoint = [&](uint32_t a, uint32_t b) {
            auto key = std::make_pair(std::min(a, b), std::max(a, b));
            if (auto it = midpoints.find(key); it != midpoints.end()) return it->second;
            Vec3 m = normalize((s.vertices[a] + s.vertices[b]) * 0.5f);
            uint32_t index = (uint32_t)s.vertices.size();
            s.vertices.push_back(m);
            midpoints[key] = index;
            return index;
        };
        for (const auto& f : base) {
            uint32_t ab = midpoint(f[0], f[1]), bc = midpoint(f[1], f[2]), ca = midpoint(f[2], f[0]);
            s.faces.push_back({f[0], ab, ca});
            s.faces.push_back({f[1], bc, ab});
            s.faces.push_back({f[2], ca, bc});
            s.faces.push_back({ab, bc, ca});
        }
        return s;
    }();
    return sphere;
}

// Unregelmäßige Laubkrone
void addBlob(MeshBuilder& mb, Random& rng, const Vec3& center, float radius, float yScale, const Vec3& color) {
    const SphereMesh& sphere = unitIcosphere();
    std::vector<Vec3> points(sphere.vertices.size());
    for (size_t i = 0; i < points.size(); ++i) {
        const Vec3& v = sphere.vertices[i];
        float r = radius * rng.range(0.82f, 1.15f);
        points[i] = center + Vec3{v.x * r, v.y * r * yScale, v.z * r};
    }
    for (const auto& f : sphere.faces)
        mb.triangle(points[f[0]], points[f[1]], points[f[2]], color * rng.range(0.85f, 1.15f), center);
}

void addConifer(MeshBuilder& mb, Random& rng, const Tree& t) {
    const float s = t.scale;
    const Vec3 foot{t.x, t.y, t.z};
    addCylinder(mb, foot, 0.22f * s, 2.2f * s, 6, t.rotation, kBark);

    const Vec3 green = kConiferGreen * rng.range(0.8f, 1.2f);
    for (int i = 0; i < 3; ++i) {
        Vec3 base = foot + Vec3{0, (1.2f + 1.25f * i) * s, 0};
        addCone(mb, base, (2.1f - 0.55f * i) * s, (2.6f - 0.35f * i) * s, 9, t.rotation + 0.3f * i, green);
    }
}

void addBroadleaf(MeshBuilder& mb, Random& rng, const Tree& t) {
    const float s = t.scale;
    const Vec3 foot{t.x, t.y, t.z};
    addCylinder(mb, foot, 0.28f * s, 2.8f * s, 6, t.rotation, kBark);

    // Grün, manche Bäume etwas gelblicher
    Vec3 green = kBroadleafGreen * rng.range(0.8f, 1.2f);
    float tint = rng.range(0.0f, 0.4f);
    green = green * (1.0f - tint) + kAutumnTint * tint;

    addBlob(mb, rng, foot + Vec3{0, 3.9f * s, 0}, 2.4f * s, 0.85f, green);
    if (rng.uniform() < 0.5f) { // zweite, kleinere Krone daneben
        Vec3 offset{std::cos(t.rotation) * 1.3f * s, 4.4f * s, std::sin(t.rotation) * 1.3f * s};
        addBlob(mb, rng, foot + offset, 1.6f * s, 0.9f, green * 1.1f);
    }
}

} // namespace

std::vector<Tree> placeTrees(const Terrain& terrain, uint32_t seed) {
    Random rng(seed);
    const Pond& pond = terrain.pond();
    const int cellsPerSide = (int)(2.0f * kForestHalfSize / kCellSize);

    std::vector<Tree> trees;
    for (int cz = 0; cz < cellsPerSide; ++cz) {
        for (int cx = 0; cx < cellsPerSide; ++cx) {
            float x = -kForestHalfSize + (cx + rng.uniform()) * kCellSize;
            float z = -kForestHalfSize + (cz + rng.uniform()) * kCellSize;
            float roll = rng.uniform();

            // Waldstücke und Lichtungen über großflächiges Rauschen
            float density = fbm(x * 0.01f, z * 0.01f, 3, seed + 100);
            float chance = smoothstep(0.42f, 0.62f, density) * 0.75f + 0.04f;
            if (roll > chance) continue;
            if (x * x + z * z < kSpawnClearRadius * kSpawnClearRadius) continue;
            if (pond.distanceTo(x, z) < pond.maxRadius() + 5.0f) continue;

            Tree t;
            t.type = valueNoise(x * 0.02f, z * 0.02f, seed + 200) > 0.5f ? TreeType::Conifer : TreeType::Broadleaf;
            t.x = x;
            t.z = z;
            t.y = terrain.heightAt(x, z) - 0.1f;
            t.scale = rng.range(0.8f, 1.35f);
            t.rotation = rng.range(0.0f, 2.0f * kPi);
            bool conifer = t.type == TreeType::Conifer;
            t.trunkRadius = (conifer ? 0.22f : 0.28f) * t.scale;
            t.crownRadius = (conifer ? 2.6f : 3.2f) * t.scale;
            trees.push_back(t);
        }
    }
    return trees;
}

MeshData buildTreeMesh(std::span<const Tree> trees, uint32_t seed) {
    Random rng(seed);
    MeshData mesh;
    MeshBuilder mb(mesh);
    for (const Tree& t : trees) {
        if (t.type == TreeType::Conifer) addConifer(mb, rng, t);
        else addBroadleaf(mb, rng, t);
    }
    return mesh;
}
