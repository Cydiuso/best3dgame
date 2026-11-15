#include "models/PropModels.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

#include "math/Noise.h"
#include "math/Random.h"
#include "models/ModelKit.h"
#include "rules/Faction.h"
#include "world/World.h"

namespace {

using namespace modelkit;

// Materialien wie in character.frag
constexpr int kPlant = 6; // Farn, Schilf: Licht scheint durch
constexpr int kStone = 7; // Stein, Holz am Boden: rau, am Teich nass

// Fertig kodierte Vertexfarbe: Farbe (sRGB-Hex, mal shade) + 2 * Material im Rot-, + 2 * Windstufe im Grünkanal.
// sway: Ausschlag dieser Ecke bei voller Neigung im Wind (m), in Stufen zu 5 cm (props.vert)
Vec3 paint(uint32_t srgb, int material, float shade = 1.0f, float sway = 0.0f) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(shade, 0.0f, 1.0f);
    c.x += 2.0f * (float)material;
    c.y += 2.0f * std::clamp(std::round(sway / 0.05f), 0.0f, 15.0f);
    return c;
}

Vec3 mixColor(uint32_t a, uint32_t b, float t) {
    return linearColorFromHex(a) + (linearColorFromHex(b) - linearColorFromHex(a)) * t;
}

// Wie paint, aber aus einer schon linearen Farbe
Vec3 encode(Vec3 c, int material, float sway) {
    c.x += 2.0f * (float)material;
    c.y += 2.0f * std::clamp(std::round(sway / 0.05f), 0.0f, 15.0f);
    return c;
}

// Flaches Band entlang path, halbe Breite je Punkt quer zur Richtung side. Beidseitig sichtbar (character.frag dreht
// die Normale zur Kamera); Normale nach oben gewandt. Für Farnwedel und Schilfhalme – billiger als eine Röhre.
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

// Stein: kantig (flache Flächen, wie behauen – passt zum gemalten Stil), zum Teil im Boden versunken. Oben
// manchmal Moos. size = Radius (m), squash = Höhe im Verhältnis zur Breite
void addStone(MeshData& mesh, const Vec3& ground, float size, float squash, Random& rng) {
    constexpr int kAround = 7, kRings = 4;
    const float turn = rng.uniform() * 2.0f * kPi;
    const bool mossy = rng.uniform() < 0.55f;
    const float tone = rng.range(0.8f, 1.15f);
    const Vec3 center = ground + Vec3{0.0f, size * squash * 0.35f, 0.0f};
    // Punkte: Pol oben, kRings - 1 Ringe, Pol unten; jeder Punkt etwas weiter oder näher (unregelmäßig)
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
    // Jedes Dreieck mit eigener Normale (flach schattiert)
    auto triangle = [&](const Vec3& a, const Vec3& b, const Vec3& c) {
        Vec3 n = normalize(cross(b - a, c - a));
        if (dot(n, (a + b + c) * (1.0f / 3.0f) - center) < 0.0f) n = n * -1.0f;
        const float moss = mossy ? smoothstep(0.45f, 0.8f, n.y) : 0.0f;
        const Vec3 rock = mixColor(0x77736A, 0x5E5A52, rng.uniform()) * tone;
        const Vec3 color = encode(rock + (linearColorFromHex(0x4C5A26) - rock) * moss, kStone, 0.0f);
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
            // Versetzte Ringe: jeder Punkt liegt zwischen zweien des nächsten
            const int shift = ring & 1;
            triangle(at(ring, k), at(ring + 1, k - 1 + shift), at(ring + 1, k + shift));
            triangle(at(ring, k), at(ring + 1, k + shift), at(ring, k + 1));
        }
    }
}

// Farn: Rosette aus 7-10 Wedeln, die aufsteigen und nach außen überhängen. Ein Wedel ist eine dünne Mittelrippe
// mit schmalen Fiederblättchen links und rechts, die nach vorn zeigen und zur Spitze hin kürzer werden – die
// gefiederte Silhouette, an der man einen Farn erkennt. size = Länge eines Wedels (m)
void addFern(MeshData& mesh, const Vec3& ground, float size, Random& rng) {
    constexpr int kPoints = 14;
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
            colors[i] = encode(mixColor(0x2E4F19, 0x5C8A2C, t) * tone, kPlant, 0.2f * size * t * t);
        }
        addRibbon(mesh, path, halfWidth, across, colors); // Mittelrippe
        // Fiederblättchen: je Punkt (ohne den nackten Stiel unten) ein schmales Dreieck je Seite
        for (int i = 3; i + 1 < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            const Vec3 tangent = normalize(path[i + 1] - path[i - 1]);
            const Vec3 side = normalize(across - tangent * dot(across, tangent));
            Vec3 normal = normalize(cross(tangent, side));
            if (normal.y < 0.0f) normal = normal * -1.0f;
            const float pinna = length * 0.2f * std::pow(std::max(std::sin(kPi * std::min(t * 1.1f, 1.0f)), 0.0f), 0.8f);
            const float halfBase = length * 0.028f;
            const Vec3 color = encode(mixColor(0x345A1C, 0x6A9632, t) * tone, kPlant, 0.2f * size * t * t);
            for (float s : {-1.0f, 1.0f}) {
                // Blättchen zeigt schräg nach vorn und hängt an der Spitze etwas herab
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

// Abgebrochener Ast am Boden: liegt dem Gelände folgend, mit ein, zwei Zweigen
void addBranch(MeshData& mesh, const Terrain& terrain, float x, float z, Random& rng) {
    const float length = rng.range(0.8f, 2.2f), radius = rng.range(0.025f, 0.055f);
    const float angle = rng.uniform() * 2.0f * kPi, curve = rng.range(-0.25f, 0.25f) * length;
    const Vec3 dir{std::cos(angle), 0.0f, std::sin(angle)}, perp{-dir.z, 0.0f, dir.x};
    const Vec3 bark = mixColor(0x5B4B3B, 0x6E665A, rng.uniform());
    auto onGround = [&](const Vec3& p, float r) { return Vec3{p.x, terrain.heightAt(p.x, p.z) + r * 0.7f, p.z}; };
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

// Schilf: Büschel aus 10-18 schmalen Halmen (bis ~1,7 m), dazu ein paar Rohrkolben (Stängel mit brauner Ähre)
void addReeds(MeshData& mesh, const Terrain& terrain, float x, float z, Random& rng) {
    constexpr int kPoints = 6;
    const int blades = 10 + (int)(rng.uniform() * 9.0f);
    for (int b = 0; b < blades; ++b) {
        const float a = rng.uniform() * 2.0f * kPi, d = std::sqrt(rng.uniform()) * 0.45f;
        const float bx = x + std::cos(a) * d, bz = z + std::sin(a) * d;
        const Vec3 base{bx, terrain.heightAt(bx, bz) - 0.05f, bz};
        const float height = rng.range(0.9f, 1.7f);
        const float leanAngle = a + rng.range(-0.6f, 0.6f);
        const Vec3 lean = Vec3{std::cos(leanAngle), 0.0f, std::sin(leanAngle)} * rng.range(0.1f, 0.35f);
        const float sideAngle = rng.uniform() * 2.0f * kPi;
        float halfWidth[kPoints];
        Vec3  path[kPoints], colors[kPoints];
        for (int i = 0; i < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            path[i] = base + Vec3{0.0f, height * t, 0.0f} + lean * (height * t * t);
            halfWidth[i] = 0.016f * (1.0f - t) + 0.001f;
            colors[i] = encode(mixColor(0x4A6A2C, 0x9A9455, t * t), kPlant, 0.25f * height * t * t);
        }
        addRibbon(mesh, path, halfWidth, {std::cos(sideAngle), 0.0f, std::sin(sideAngle)}, colors);
    }
    const int cattails = (int)(rng.uniform() * 3.5f);
    for (int c = 0; c < cattails; ++c) {
        const float a = rng.uniform() * 2.0f * kPi, d = rng.uniform() * 0.3f;
        const float cx = x + std::cos(a) * d, cz = z + std::sin(a) * d;
        const Vec3 base{cx, terrain.heightAt(cx, cz) - 0.05f, cz};
        const float height = rng.range(1.3f, 1.9f);
        const Vec3 tilt = Vec3{std::cos(a), 0.0f, std::sin(a)} * rng.range(0.03f, 0.12f);
        std::vector<Vec3> path, side, colors;
        std::vector<float> width;
        for (int i = 0; i < kPoints; ++i) {
            const float t = (float)i / (kPoints - 1);
            path.push_back(base + Vec3{0.0f, height * t, 0.0f} + tilt * (height * t * t));
            width.push_back(0.007f);
            side.push_back({1, 0, 0});
            colors.push_back(encode(mixColor(0x4E6A30, 0x7C8048, t), kPlant, 0.25f * height * t * t));
        }
        addTube(mesh, path, width, width, side, colors, 4);
        // Ähre (Kolben) knapp unter der Spitze, schwingt mit dem Stängel
        const Vec3 head = base + Vec3{0.0f, height * 0.86f, 0.0f} + tilt * (height * 0.74f);
        addEllipsoid(mesh, Xform{}, head, {0.028f, 0.12f, 0.028f}, paint(0x4A2E1C, kPlant, 1.0f, 0.25f * height * 0.74f),
                     6, 4);
    }
}

// Bäume in einem Raster (4 m), um schnell zu prüfen, ob ein Punkt in einem Stamm läge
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

} // namespace

MeshData buildProps(const World& world, uint32_t seed) {
    MeshData mesh;
    const Terrain& terrain = world.terrain();
    const Pond& pond = terrain.pond();
    const OcclusionMap& occlusion = world.occlusion();
    Random rng(((uint64_t)seed << 20) ^ 0x9A0B5ull);
    const TreeGrid trees(world.trees(), kPropRadius + 40.0f);
    std::vector<Vec3> camps;
    for (int f = 0; f < kFactionCount; ++f) camps.push_back(factionCamp(world, (Faction)f));
    auto nearCamp = [&](float x, float z) {
        for (const Vec3& c : camps)
            if (std::hypot(c.x - x, c.z - z) < 14.0f) return true;
        return false;
    };

    // Waldboden und Wiese: in Zellen zu 3 m höchstens ein Stück, je nach Ort
    constexpr float kCell = 3.0f;
    for (float cz = -kPropRadius; cz < kPropRadius; cz += kCell)
        for (float cx = -kPropRadius; cx < kPropRadius; cx += kCell) {
            const float x = cx + rng.uniform() * kCell, z = cz + rng.uniform() * kCell;
            const float roll = rng.uniform(), size = rng.uniform();
            if (std::hypot(x, z) > kPropRadius || nearCamp(x, z)) continue;
            const float h = terrain.heightAt(x, z);
            if (pond.distanceTo(x, z) < pond.maxRadius() + 3.0f && h < pond.waterLevel + 0.3f) continue; // Ufer: unten
            if (!terrain.water().empty() && h < terrain.water().levelAt(x, z) + 0.3f) continue;    // Seen, Flüsse
            if (trees.nearTrunk(x, z, 0.35f)) continue;
            const float steep = 1.0f - smoothstep(0.75f, 0.92f, terrain.normalAt(x, z, 1.0f).y);
            const float forest = 1.0f - smoothstep(0.8f, 0.98f, occlusion.sample(x, z)); // unter Kronen (Gruppen: mehr)
            // Farne wachsen in Gruppen (feuchte, schattige Stellen), nicht gleichmäßig verstreut
            const float fernPatch = smoothstep(0.4f, 0.7f, valueNoise(x * 0.07f, z * 0.07f, seed + 700));
            const float fern = forest * fernPatch * 0.55f;
            const float branch = forest * 0.07f;
            const float stone = 0.008f + 0.12f * steep + 0.02f * forest;
            const Vec3 ground{x, h, z};
            if (roll < fern)
                addFern(mesh, ground, 0.45f + 0.5f * size, rng);
            else if (roll < fern + branch)
                addBranch(mesh, terrain, x, z, rng);
            else if (roll < fern + branch + stone)
                addStone(mesh, ground, 0.12f + 0.4f * size * size, rng.range(0.5f, 0.8f), rng);
        }

    // Teichufer: Schilfgürtel in Abschnitten, nasse Steine und Treibholz an der Wasserlinie
    if (pond.radius > 0.0f) {
        const float circumference = 2.0f * kPi * pond.radius;
        const int steps = (int)(circumference / 0.7f);
        for (int i = 0; i < steps; ++i) {
            const float angle = 2.0f * kPi * ((float)i + rng.uniform() * 0.6f) / (float)steps;
            const float ca = std::cos(angle), sa = std::sin(angle);
            // Wasserlinie in dieser Richtung: von innen nach außen, bis der Boden über den Spiegel kommt
            float shore = pond.radiusAt(angle) * 0.6f;
            while (shore < pond.maxRadius() + 4.0f &&
                   terrain.heightAt(pond.centerX + ca * shore, pond.centerZ + sa * shore) < pond.waterLevel)
                shore += 0.15f;
            auto at = [&](float r) { return Vec3{pond.centerX + ca * r, 0.0f, pond.centerZ + sa * r}; };
            const float reedBelt = smoothstep(0.5f, 0.65f, valueNoise(angle * 2.2f, 3.7f, seed + 710));
            const float roll = rng.uniform();
            if (roll < reedBelt * 0.8f) {
                const Vec3 p = at(shore + rng.range(-1.1f, 0.1f)); // im flachen Wasser bis an die Linie
                if (!nearCamp(p.x, p.z)) addReeds(mesh, terrain, p.x, p.z, rng);
            } else if (roll < reedBelt * 0.8f + 0.12f) {
                const Vec3 p = at(shore + rng.range(-0.4f, 1.6f));
                addStone(mesh, {p.x, terrain.heightAt(p.x, p.z), p.z}, rng.range(0.12f, 0.45f), rng.range(0.45f, 0.7f),
                         rng);
            } else if (roll < reedBelt * 0.8f + 0.15f) {
                const Vec3 p = at(shore + rng.range(0.0f, 1.5f));
                addBranch(mesh, terrain, p.x, p.z, rng);
            }
        }
    }
    return mesh;
}
