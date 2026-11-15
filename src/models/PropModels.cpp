#include "models/PropModels.h"

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

#include "math/Noise.h"
#include "math/Random.h"
#include "models/ModelKit.h"
#include "rules/Faction.h"
#include "rules/Resources.h"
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

// Großer Felsblock (Wasserfälle, Felsquellen): wie addStone, aber viel feiner unterteilt (16 x 9 statt 7 x 4) und
// je Achse gestreckt (stretch: Breite, Höhe, Tiefe im Verhältnis zu size), die Oberfläche von Rauschen zerklüftet und
// mit waagrechten Kanten wie geschichteter Fels. Flach schattiert wie die Steine. yaw: Drehung um die Hochachse
// (Bogenmaß), Breite liegt dann entlang (cos yaw, sin yaw). ground: Mitte unten (ein Drittel steckt im Boden)
void addBoulder(MeshData& mesh, const Vec3& ground, float size, const Vec3& stretch, float yaw, Random& rng) {
    constexpr int kAround = 16, kRings = 9;
    const float tone = rng.range(0.8f, 1.1f);
    const bool mossy = rng.uniform() < 0.6f;
    const uint32_t noiseSeed = (uint32_t)(rng.next() & 0xFFFFu);
    const Vec3 axisX{std::cos(yaw), 0.0f, std::sin(yaw)}, axisZ{-std::sin(yaw), 0.0f, std::cos(yaw)};
    const Vec3 center = ground + Vec3{0.0f, size * stretch.y * 0.3f, 0.0f};
    const float ledge = rng.range(0.25f, 0.4f); // Abstand der Schichtkanten (relativ)
    std::vector<Vec3> points;
    for (int ring = 0; ring <= kRings; ++ring) {
        const float lat = kPi * 0.5f - kPi * (float)ring / kRings;
        const int count = (ring == 0 || ring == kRings) ? 1 : kAround;
        for (int k = 0; k < count; ++k) {
            const float lon = 2.0f * kPi * ((float)k + 0.5f * (float)(ring & 1)) / kAround;
            Vec3 d{std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon)};
            // Zerklüftet: grobes und feines Rauschen auf der Kugel, oben abgeflacht, Schichtkanten als Stufen
            float r = 0.78f + 0.32f * valueNoise(d.x * 1.7f + d.y * 0.6f + 5.0f, d.z * 1.7f - d.y * 0.9f, noiseSeed) +
                      0.12f * valueNoise(d.x * 4.3f + d.y * 2.1f, d.z * 4.3f + 9.0f, noiseSeed + 1);
            const float stepY = std::floor(d.y / ledge + 0.5f) * ledge;
            d.y = d.y + (stepY - d.y) * 0.45f; // zu den Schichten hin gezogen: flache Absätze, steile Stufen
            if (d.y > 0.55f) d.y = 0.55f + (d.y - 0.55f) * 0.4f; // Kuppe flacher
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
        const float moss = mossy ? smoothstep(0.55f, 0.85f, n.y) : 0.0f;
        const Vec3 rock = mixColor(0x7A756B, 0x5A564E, rng.uniform() * 0.7f + 0.3f * smoothstep(0.3f, -0.3f, n.y)) * tone;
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
// Felsen an der Quelle eines Flusses (RiverSource): Quelltopf mit einem Halbkreis bemooster Steine auf der Bergseite,
// Felsquelle mit einem Tor aus großen Blöcken im Hang dahinter (dunkle Öffnung, aus der das Wasser kommt), Bergsee
// mit ein paar Blöcken am Ufer. Ohne sie sähe der Anfang eines Flusses aus, als begänne er mitten in der Wiese
void addSourceRocks(MeshData& mesh, const Terrain& terrain, const River& river, Random& rng) {
    const Vec3 forward{river.sourceDirX, 0.0f, river.sourceDirZ}; // Fließrichtung aus dem Topf heraus
    const Vec3 side{-forward.z, 0.0f, forward.x};
    const Vec3 center{river.sourceX, 0.0f, river.sourceZ};
    const float radius = std::max(river.sourceRadius, 1.5f);
    auto onGround = [&](Vec3 p, float sink = 0.0f) { return Vec3{p.x, terrain.heightAt(p.x, p.z) - sink, p.z}; };
    switch (river.source) {
    case RiverSource::Spring: {
        // Halbkreis auf der Bergseite, teils im Wasser: dort quillt es heraus
        const int count = 6 + (int)(rng.uniform() * 4.0f);
        for (int i = 0; i < count; ++i) {
            const float a = kPi + rng.range(-1.7f, 1.7f); // um "gegen die Fließrichtung" herum
            const float r = radius * rng.range(1.0f, 1.35f) + 0.3f; // am Ufer, nicht im Topf versunken
            const Vec3 dir = forward * std::cos(a) + side * std::sin(a);
            addStone(mesh, onGround(center + dir * r, 0.1f), rng.range(0.45f, 0.8f + radius * 0.1f),
                     rng.range(0.6f, 0.9f), rng);
        }
        break;
    }
    case RiverSource::Cave: {
        // Tor: zwei Pfeiler, darüber ein Sturz aus zwei Blöcken, dahinter eine dunkle Fläche als Höhle und Blöcke,
        // die den Hang dahinter abschließen. Öffnung etwa so breit wie der Fluss an der Quelle
        const float opening = std::max(3.0f, river.nodes.front().width * 0.8f);
        const float pillar = 0.9f + opening * 0.12f;          // Radius eines Pfeilers (m)
        // Mitte der Öffnung: am Ufer auf der Bergseite, wo der Boden aus dem Wasser kommt
        const float level = terrain.water().levelAt(center.x, center.z);
        float back = radius * 0.5f;
        while (back < radius * 2.5f &&
               terrain.heightAt(center.x - forward.x * back, center.z - forward.z * back) < level + 0.15f)
            back += 0.25f;
        const Vec3 gate = center - forward * back;
        const float floorY = terrain.heightAt(gate.x, gate.z);
        const float gateYaw = std::atan2(side.z, side.x); // Blöcke quer zur Öffnung gestreckt
        const float height = 1.9f + opening * 0.25f;          // lichte Höhe (m)
        for (float s : {-1.0f, 1.0f}) {
            const Vec3 p = gate + side * (s * (opening * 0.5f + pillar * 0.75f));
            addBoulder(mesh, {p.x, std::min(floorY, terrain.heightAt(p.x, p.z)) - 0.5f, p.z}, pillar,
                       {1.0f, height / pillar * 0.75f, 1.1f}, gateYaw + rng.range(-0.3f, 0.3f), rng);
        }
        for (float s : {-0.5f, 0.5f}) { // Sturz
            const Vec3 p = gate + side * (s * opening * 0.6f) - forward * 0.3f;
            addBoulder(mesh, {p.x, floorY + height - 0.3f, p.z}, opening * 0.42f + 0.3f, {1.3f, 0.5f, 1.0f},
                       gateYaw + rng.range(-0.2f, 0.2f), rng);
        }
        // Höhle: dunkle Fläche etwas hinter dem Tor, zur Öffnung gewandt (Grund 0 = nahezu schwarz, Stein-Material)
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
        // Felswand um das Tor: Blöcke in Reihen übereinander, nach hinten in den Hang (decken die Rückseite der Höhle,
        // das Tor sitzt so in einer Wand statt als Steinhaufen in der Wiese)
        for (int row = 0; row < 4; ++row)
            for (int col = -3; col <= 3; ++col) {
                if (row == 3 && std::abs(col) > 1) continue; // oben schmaler (Kuppe statt Mauer)
                if (row < 2 && std::abs(col) <= 1) continue; // die Öffnung bleibt frei (darüber liegt der Sturz)
                const float block = rng.range(1.1f, 1.7f) + opening * 0.12f;
                const Vec3 p = gate - forward * (1.4f + 0.9f * (float)row + rng.range(0.0f, 0.6f)) +
                               side * ((float)col * (opening * 0.55f + 0.6f) + rng.range(-0.4f, 0.4f));
                const float y = std::max(terrain.heightAt(p.x, p.z) - 0.6f, floorY + (float)row * height * 0.55f);
                addBoulder(mesh, {p.x, y, p.z}, block * 1.2f,
                           {rng.range(1.0f, 1.4f), rng.range(0.6f, 0.95f), rng.range(0.8f, 1.1f)},
                           gateYaw + rng.range(-0.4f, 0.4f), rng);
            }
        break;
    }
    case RiverSource::Waterfall: {
        // Kante: Blöcke links und rechts des Vorhangs und dahinter (zwischen ihnen tritt das Wasser aus), am Fuß der
        // Wand ein paar Brocken im und am Topf
        const Waterfall* fall = nullptr;
        for (const Waterfall& f : terrain.water().waterfalls())
            if (!fall || std::hypot(f.x - center.x, f.z - center.z) < std::hypot(fall->x - center.x, fall->z - center.z))
                fall = &f;
        if (!fall) break;
        const Vec3 dir{fall->dirX, 0.0f, fall->dirZ}, across{-fall->dirZ, 0.0f, fall->dirX};
        const Vec3 lip{fall->x, fall->top, fall->z};
        for (float s : {-1.0f, 1.0f})
            for (int i = 0; i < 2; ++i) {
                // hinter der Kante auf dem Hang (die Wand fällt bis 1 m davor ab)
                const Vec3 p = lip + across * (s * (fall->width * 0.5f + 0.5f + 1.1f * (float)i)) - dir * rng.range(1.0f, 1.8f);
                addStone(mesh, {p.x, std::max(fall->top, terrain.heightAt(p.x, p.z)) - 0.5f, p.z},
                         rng.range(0.7f, 1.2f), rng.range(0.6f, 0.9f), rng);
            }
        for (int i = 0; i < 3; ++i) { // dahinter, etwas höher: dort quillt es heraus
            const Vec3 p = lip - dir * rng.range(1.8f, 2.8f) + across * rng.range(-fall->width, fall->width);
            addStone(mesh, {p.x, std::max(fall->top, terrain.heightAt(p.x, p.z)) - 0.3f, p.z}, rng.range(0.9f, 1.4f),
                     rng.range(0.7f, 1.0f), rng);
        }
        // Die Wand selbst: große Blöcke übereinander links und rechts des Vorhangs, vom Topf bis zur Kante. Das
        // Gelände-Raster (2,5 m) zeichnet die Wand nur als steile Rampe – erst die Blöcke machen sie zur Felswand
        // Wenige große, fein gegliederte Blöcke (addBoulder), quer zur Wand gestreckt; zur Seite niedriger, Lagen je
        // Spalte versetzt – wie gebrochener, geschichteter Fels
        const float height = fall->top - fall->bottom;
        const float wallYaw = std::atan2(across.z, across.x);
        const float inner = fall->width * 0.5f + 1.8f, outer = fall->halfWidth + 2.5f;
        for (float s : {-1.0f, 1.0f})
            for (float t = inner; t < outer; t += rng.range(2.2f, 3.0f)) {
                const float columnTop = height * (1.0f - 0.5f * (t - inner) / (outer - inner)) + rng.range(-1.0f, 0.5f);
                for (float y = rng.range(-1.2f, 0.0f); y < columnTop; y += rng.range(1.9f, 2.6f)) {
                    const Vec3 p = lip + across * (s * (t + rng.range(-0.4f, 0.4f))) + dir * rng.range(-2.0f, -0.8f);
                    addBoulder(mesh, {p.x, fall->bottom + y, p.z}, rng.range(2.0f, 2.8f),
                               {rng.range(1.0f, 1.4f), rng.range(0.6f, 0.95f), rng.range(0.8f, 1.1f)},
                               wallYaw + rng.range(-0.3f, 0.3f), rng);
                }
            }
        // Hinter dem Vorhang ein dunkler Block: dort sieht man durch das Wasser Fels statt Erde
        {
            const Vec3 p = lip - dir * 1.2f;
            addBoulder(mesh, {p.x, fall->bottom - 0.5f, p.z}, fall->width * 0.5f + 1.0f,
                       {1.0f, height / (fall->width * 0.5f + 1.0f) * 0.75f, 0.7f}, wallYaw, rng);
        }
        for (int i = 0; i < 4; ++i) { // Fuß der Wand, seitlich des Aufpralls
            const float s = rng.uniform() < 0.5f ? -1.0f : 1.0f;
            const Vec3 p = lip + dir * rng.range(0.8f, 2.5f) + across * (s * rng.range(fall->width * 0.6f + 0.6f, fall->halfWidth));
            addStone(mesh, onGround(p, 0.3f), rng.range(0.4f, 0.9f), rng.range(0.6f, 0.9f), rng);
        }
        break;
    }
    case RiverSource::Tarn: {
        const int count = 5 + (int)(rng.uniform() * 5.0f);
        for (int i = 0; i < count; ++i) {
            const float a = rng.range(0.0f, 2.0f * kPi);
            if (std::cos(a) > 0.7f) continue; // nicht in den Abfluss
            const Vec3 dir = forward * std::cos(a) + side * std::sin(a);
            addStone(mesh, onGround(center + dir * (radius * rng.range(1.0f, 1.2f)), 0.2f), rng.range(0.4f, 1.4f),
                     rng.range(0.5f, 0.8f), rng);
        }
        break;
    }
    }
}

} // namespace

void appendResourceNode(MeshData& mesh, const ResourceNode& node, int index, int hits) {
    Random rng(0x51A7ull + (uint64_t)index * 2654435761ull); // gleiche Form in jedem Frame
    switch (node.kind) {
    case ResourceKind::Stick: {
        // Abgebrochener Ast, flach am Boden, mit einem Seitenzweig
        const Vec3 dir{std::cos(node.yaw), 0, std::sin(node.yaw)};
        const Vec3 side{-dir.z, 0, dir.x};
        const float len = 0.9f + 0.6f * node.size; // gut sichtbar über dem Gras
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
    case ResourceKind::Pebble: { // hell und groß genug, dass er aus dem Gras schaut
        const size_t first = mesh.vertices.size();
        addStone(mesh, node.pos + Vec3{0, 0.05f, 0}, 0.2f + 0.12f * node.size, rng.range(0.6f, 0.85f), rng);
        for (size_t v = first; v < mesh.vertices.size(); ++v) mesh.vertices[v].color.y += 0.05f, mesh.vertices[v].color.z += 0.05f;
        break;
    }
    case ResourceKind::Rock:
    case ResourceKind::IronVein: {
        // Kleiner, je mehr abgebaut ist (bis auf gut die Hälfte)
        const float left = 1.0f - 0.45f * (float)hits / (float)resourceHits(node.kind);
        const float size = node.size * left;
        addBoulder(mesh, node.pos + Vec3{0, -0.15f, 0}, size, {1.1f, 0.75f, 1.0f}, node.yaw, rng);
        if (node.kind == ResourceKind::IronVein) // rostrote Adern als Knollen an der Oberfläche
            for (int k = 0; k < 6; ++k) {
                const float a = node.yaw + (float)k * 1.05f;
                const Vec3 p = node.pos + Vec3{std::cos(a) * size * 0.8f, size * rng.range(0.2f, 0.7f),
                                               std::sin(a) * size * 0.75f};
                const size_t first = mesh.vertices.size();
                addStone(mesh, p, size * 0.16f, 0.6f, rng); // Farbe gleich überschrieben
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

    // Verteidigung: kleine Steine und Äste gibt es dort zum Aufheben (rules/Resources, appendResourceNode). Deko in
    // derselben Größe ließe sich davon nicht unterscheiden – daher nur deutlich größere Steine und keine Äste
    const bool defense = world.settings().defense();
    constexpr float kMinDefenseStone = 0.45f; // m; sammelbare Steine sind höchstens ~0,32 m
    auto decoStone = [&](const Vec3& ground, float size, float squash) {
        if (!defense || size >= kMinDefenseStone) addStone(mesh, ground, size, squash, rng);
    };
    auto decoBranch = [&](float x, float z) {
        if (!defense) addBranch(mesh, terrain, x, z, rng);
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
                decoBranch(x, z);
            else if (roll < fern + branch + stone)
                decoStone(ground, 0.12f + 0.4f * size * size, rng.range(0.5f, 0.8f));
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
                const float stoneSize = rng.range(0.12f, 0.45f);
                decoStone({p.x, terrain.heightAt(p.x, p.z), p.z}, stoneSize, rng.range(0.45f, 0.7f));
            } else if (roll < reedBelt * 0.8f + 0.15f) {
                const Vec3 p = at(shore + rng.range(0.0f, 1.5f));
                decoBranch(p.x, p.z);
            }
        }
    }
    // Quellen der Flüsse (weit draußen im Tal, daher nicht in der Schleife oben)
    for (size_t r = 0; r < terrain.water().rivers().size(); ++r) {
        Random sourceRng(((uint64_t)seed << 24) ^ (0x51E7ull + r * 7919ull));
        addSourceRocks(mesh, terrain, terrain.water().rivers()[r], sourceRng);
    }
    return mesh;
}
