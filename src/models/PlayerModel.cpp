#include "models/PlayerModel.h"

#include "world/Forest.h" // Zeitablauf des Axthiebs

#include <algorithm>
#include <array>
#include <cmath>
#include <span>
#include <vector>

// Aufbau einer Figur
// -----------------
// Ein kleines Skelett (Becken -> Brustkorb -> Kopf, Schultern -> Ober-/Unterarm -> Hand,
// Hüfte -> Ober-/Unterschenkel -> Fuß) wird jedes Frame aus der Animation gestellt. Jedes Körperteil
// ist ein "Loft": eine Folge elliptischer Querschnitte entlang des Knochens, mit weichen Normalen.
// Kleidung liegt als etwas größere Hülle darüber (Ärmel, Rock, Stiefelschaft), offene Enden sehen
// dabei wie echte Ärmel- oder Schaftöffnungen aus.
//
// Koordinaten im Körpersystem: x = rechts, y = oben, z = hinten (die Figur schaut nach -z), Meter.
// Die Augen liegen auf ~1,70 m (Mensch), passend zur Kamerahöhe RaceDef::eyeHeight.

namespace {

// ---------------------------------------------------------------------------
// Material (für character.frag im Rotkanal kodiert: rot = Grundfarbe + 2 * Material)
// ---------------------------------------------------------------------------
enum Material { kCloth = 0, kSkin = 1, kMetal = 2, kLeather = 3, kGlossy = 4, kHair = 5 };

Vec3 paint(uint32_t srgb, Material material, float shade = 1.0f) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(shade, 0.0f, 1.0f);
    c.x += 2.0f * (float)material;
    return c;
}

Material materialOf(const ItemDef& item) {
    switch (item.material) {
    case ItemMaterial::Metal: return kMetal;
    case ItemMaterial::Leather: return kLeather;
    default: return kCloth;
    }
}

// Haut-, Haar- und Augenfarben (sRGB) je Rasse, über PlayerPose::look gewählt
constexpr uint32_t kHumanSkin[] = {0xF2CBA8, 0xE3B08A, 0xC98F66, 0x9E6B47, 0x6F4A32};
constexpr uint32_t kHumanHair[] = {0x2B1E16, 0x5A3A22, 0x8A5A2B, 0xC9A060, 0x161616, 0x7A3A1E};
constexpr uint32_t kHumanIris[] = {0x4A3020, 0x3A6EA5, 0x4F7A4A};
// Elfen: helle, leicht kühle Haut; Platin, Gold, Silber, Kupfer, Schwarzblau; grüne, violette, blaue Augen
constexpr uint32_t kElfSkin[] = {0xF4DEC8, 0xEBCFB2, 0xDDBB98, 0xC9A27F};
constexpr uint32_t kElfHair[] = {0xE6DCC0, 0xD4AE58, 0xBCC0C6, 0x8A4426, 0x262838};
constexpr uint32_t kElfIris[] = {0x3E8A5C, 0x6A5A9E, 0x5A8EC4};
// Orcs: gedämpftes Oliv- bis Moosgrün (kein Giftgrün), dunkles Haar, Bernstein- bis rotbraune Augen
constexpr uint32_t kOrcSkin[] = {0x6F8A48, 0x5E7A3F, 0x7E8E52, 0x4F6838, 0x8A9858};
constexpr uint32_t kOrcHair[] = {0x161616, 0x2A1E16, 0x4A4640};
constexpr uint32_t kOrcIris[] = {0xC08A28, 0x9A3A22, 0xB2A040};
constexpr uint32_t kTusk = 0xE6DCC2;
constexpr uint32_t kOrcLips = 0x4E5232; // dunkler als die Haut, Rosa wirkt auf Grün fremd
// Mooslinge: Haut wie Rinde (warme, gedeckte Braun- und Graubrauntöne), "Haar" ist die Kapuze aus Moos (tiefes
// Wald- bis Olivgrün, kein helles Blattgrün), Augen bernstein bis goldgrün
constexpr uint32_t kMooslingSkin[] = {0xA27C54, 0x96704A, 0xAC8860, 0x8C6A4A, 0xB08A5E};
constexpr uint32_t kMooslingMoss[] = {0x4A6230, 0x3E5A2C, 0x58682F, 0x40552E};
constexpr uint32_t kMooslingIris[] = {0xC88A2A, 0xB8A23A, 0x9A6A24};
constexpr uint32_t kMooslingTwig = 0x4A3826; // Zweige auf der Kapuze: dunkler als die Haut
constexpr uint32_t kMooslingLips = 0x4A3426;

// Aussehen einer Rasse: Farbpaletten und Körperbau
struct RaceLook {
    std::span<const uint32_t> skin, hair, iris;
    Vec3  bodyScale; // ganze Figur: x = Breite, y = Höhe, z = Tiefe (Augenhöhe der Kamera: RaceDef::eyeHeight)
    Vec3  headScale; // nur der Kopf (Orcs: breiter Kiefer)
    float hunch;     // Oberkörper zusätzlich nach vorne geneigt (Bogenmaß), der Kopf schaut trotzdem geradeaus
    float legLength = 1; // Faktor auf die Länge von Ober- und Unterschenkel (kurze, stämmige Beine), Füße bleiben
    float armLength = 1; // dasselbe für Ober- und Unterarm, Hände bleiben
    float eyeSize = 1;   // Augen größer (kleine Völker: freundlicher, lesbarer Blick auch aus der Ferne)
};

const RaceLook& lookOf(Race race) {
    static const RaceLook kHuman{kHumanSkin, kHumanHair, kHumanIris, {1, 1, 1}, {1, 1, 1}, 0.0f};
    static const RaceLook kElf{kElfSkin, kElfHair, kElfIris, {0.92f, 1.04f, 0.92f}, {0.96f, 1.02f, 0.98f}, -0.02f};
    static const RaceLook kOrc{kOrcSkin, kOrcHair, kOrcIris, {1.14f, 1.02f, 1.12f}, {1.1f, 0.98f, 1.04f}, 0.09f};
    // Mooslinge: klein und gedrungen, kurze Beine und Arme, großer runder Kopf mit großen Augen.
    // Augen auf ~1,04 m (RaceDef::eyeHeight): Becken (0,11 + 0,82 * 0,62) + 0,635 bis zum Hals, mal 0,7,
    // dazu Augen 0,135 * 0,7 * 1,5
    static const RaceLook kMoosling{kMooslingSkin, kMooslingMoss, kMooslingIris, {0.8f, 0.7f, 0.8f},
                                    {1.55f, 1.5f, 1.45f}, 0.04f, 0.62f, 0.78f, 1.35f};
    switch (race) {
    case Race::Elf: return kElf;
    case Race::Orc: return kOrc;
    case Race::Moosling: return kMoosling;
    default: return kHuman;
    }
}

uint32_t pick(std::span<const uint32_t> palette, uint32_t index) { return palette[index % palette.size()]; }
uint32_t skinToneOf(const PlayerPose& pose) { return pick(lookOf(pose.race).skin, pose.look); }
constexpr uint32_t kUnderwear = 0x3A4152;
constexpr uint32_t kLips = 0xA85A55;
constexpr uint32_t kEyeWhite = 0xEEEAE4;
constexpr uint32_t kBuckle = 0xC9A13A;

// ---------------------------------------------------------------------------
// Transformationen
// ---------------------------------------------------------------------------
struct Mat3 {
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}; // Spalten

    Vec3 operator*(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
    Mat3 operator*(const Mat3& o) const { return {*this * o.x, *this * o.y, *this * o.z}; }
};

// Drehung um x: positiver Winkel schwingt das untere Ende eines hängenden Knochens nach vorne (-z)
Mat3 rotX(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{1, 0, 0}, {0, c, s}, {0, -s, c}};
}
// Drehung um y wie die Blickrichtung (yaw)
Mat3 rotY(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{c, 0, s}, {0, 1, 0}, {-s, 0, c}};
}
// Drehung um z: positiver Winkel schwingt das untere Ende nach rechts (+x)
Mat3 rotZ(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{c, s, 0}, {-s, c, 0}, {0, 0, 1}};
}
// Streckung je Achse (Körperbau der Rassen). Nur mild verwenden: Normalen werden einfach mitgestreckt und
// neu normiert, das ist bei Faktoren nahe 1 nicht vom exakten Ergebnis zu unterscheiden.
Mat3 scaled(const Vec3& s) { return {{s.x, 0, 0}, {0, s.y, 0}, {0, 0, s.z}}; }

struct Xform {
    Mat3 r;
    Vec3 o;

    Vec3  point(const Vec3& p) const { return o + r * p; }
    Vec3  dir(const Vec3& d) const { return r * d; }
    Xform child(const Vec3& offset, const Mat3& rotation = {}) const { return {r * rotation, point(offset)}; }
};

// ---------------------------------------------------------------------------
// Geometrie
// ---------------------------------------------------------------------------
// Elliptischer Querschnitt auf Höhe y (Halbachsen rx/rz, Mittelpunkt cx/cz)
struct Ring {
    float y, rx, rz, cx = 0, cz = 0;
};

// Querschnitt auf beliebiger Höhe, linear zwischen den Nachbarn
Ring ringAt(std::span<const Ring> rings, float y) {
    const Ring* lo = &rings.front();
    const Ring* hi = &rings.back();
    if (lo->y > hi->y) std::swap(lo, hi);
    if (y <= lo->y) return *lo;
    if (y >= hi->y) return *hi;
    for (size_t i = 0; i + 1 < rings.size(); ++i) {
        const Ring& a = rings[i];
        const Ring& b = rings[i + 1];
        if ((y - a.y) * (y - b.y) > 0) continue;
        float t = b.y == a.y ? 0 : (y - a.y) / (b.y - a.y);
        return {y, a.rx + (b.rx - a.rx) * t, a.rz + (b.rz - a.rz) * t, a.cx + (b.cx - a.cx) * t, a.cz + (b.cz - a.cz) * t};
    }
    return *lo;
}

// Röhre durch alle Querschnitte; Normalen aus den Nachbarpunkten, also weich über die ganze Fläche.
// Querschnitte mit Radius 0 schließen das Ende rund ab.
void addLoft(MeshData& mesh, const Xform& t, std::span<const Ring> rings, std::span<const Vec3> colors, int segments) {
    const int n = (int)rings.size();
    if (n < 2) return;
    std::vector<Vec3> p((size_t)(n * segments));
    for (int i = 0; i < n; ++i) {
        const Ring& r = rings[(size_t)i];
        for (int j = 0; j < segments; ++j) {
            float a = 2.0f * kPi * (float)j / (float)segments;
            p[(size_t)(i * segments + j)] = {r.cx + r.rx * std::cos(a), r.y, r.cz + r.rz * std::sin(a)};
        }
    }

    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (int i = 0; i < n; ++i) {
        const Ring& r = rings[(size_t)i];
        const int i0 = std::max(i - 1, 0), i1 = std::min(i + 1, n - 1);
        for (int j = 0; j < segments; ++j) {
            const Vec3& here = p[(size_t)(i * segments + j)];
            Vec3 around = p[(size_t)(i * segments + (j + 1) % segments)] - p[(size_t)(i * segments + (j + segments - 1) % segments)];
            Vec3 along = p[(size_t)(i1 * segments + j)] - p[(size_t)(i0 * segments + j)];
            Vec3 normal = cross(along, around);
            const Vec3 outward = here - Vec3{r.cx, r.y, r.cz};
            if (length(normal) < 1e-7f || length(outward) < 1e-6f) {
                // Spitze: entlang der Achse nach außen
                float dir = (i == 0 ? rings[0].y - rings[1].y : rings[(size_t)i].y - rings[(size_t)(i - 1)].y) >= 0 ? 1.0f : -1.0f;
                normal = {0, dir, 0};
            } else if (dot(normal, outward) < 0) {
                normal = -normal;
            }
            mesh.vertices.push_back({t.point(here), normalize(t.dir(normalize(normal))), colors[(size_t)i]});
        }
    }
    for (int i = 0; i + 1 < n; ++i) {
        for (int j = 0; j < segments; ++j) {
            uint32_t a = base + (uint32_t)(i * segments + j);
            uint32_t b = base + (uint32_t)(i * segments + (j + 1) % segments);
            uint32_t c = b + (uint32_t)segments, d = a + (uint32_t)segments;
            mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
        }
    }
}

void addLoft(MeshData& mesh, const Xform& t, std::span<const Ring> rings, const Vec3& color, int segments = 12) {
    std::vector<Vec3> colors(rings.size(), color);
    addLoft(mesh, t, rings, colors, segments);
}

// Körperteil mit zwei Farbzonen, getrennt bei ySplit (Querschnitte von oben nach unten):
// oben z. B. Ärmel (um lip dicker, mit sichtbarer Kante), unten Haut
void addSplitLoft(MeshData& mesh, const Xform& t, std::span<const Ring> rings, float ySplit, const Vec3& above,
                  const Vec3& below, float lip, int segments = 12) {
    auto thicker = [&](Ring r) {
        if (r.rx > 0) r.rx += lip;
        if (r.rz > 0) r.rz += lip;
        return r;
    };
    std::vector<Ring> out;
    std::vector<Vec3> colors;
    bool split = false;
    for (const Ring& r : rings) {
        if (!split && r.y < ySplit) {
            out.push_back(thicker(ringAt(rings, ySplit)));
            colors.push_back(above);
            out.push_back(ringAt(rings, ySplit));
            colors.push_back(below);
            split = true;
        }
        out.push_back(split ? r : thicker(r));
        colors.push_back(split ? below : above);
    }
    addLoft(mesh, t, out, colors, segments);
}

// Hülle über einem Körperteil zwischen yLow und yHigh, um inflate größer (Ärmel, Hosenbein, Stiefelschaft)
void addShell(MeshData& mesh, const Xform& t, std::span<const Ring> body, float yLow, float yHigh, float inflate,
              const Vec3& color, int segments = 12, int steps = 4) {
    std::vector<Ring> shell;
    for (int i = 0; i <= steps; ++i) {
        Ring r = ringAt(body, yHigh + (yLow - yHigh) * (float)i / (float)steps);
        r.rx += inflate;
        r.rz += inflate;
        shell.push_back(r);
    }
    addLoft(mesh, t, shell, color, segments);
}

// Ellipsoid (oder ein Teil davon zwischen den Breiten latLow..latHigh, Bogenmaß)
void addEllipsoid(MeshData& mesh, const Xform& t, const Vec3& center, const Vec3& radii, const Vec3& color,
                  int segments = 12, int stacks = 7, float latLow = -kPi * 0.5f, float latHigh = kPi * 0.5f) {
    std::vector<Ring> rings;
    for (int i = 0; i <= stacks; ++i) {
        float lat = latLow + (latHigh - latLow) * (float)i / (float)stacks;
        float c = std::max(std::cos(lat), 0.0f);
        if (std::abs(lat) > kPi * 0.5f - 1e-4f) c = 0;
        rings.push_back({center.y + radii.y * std::sin(lat), radii.x * c, radii.z * c, center.x, center.z});
    }
    addLoft(mesh, t, rings, color, segments);
}

// Quader mit flachen Seiten (Kleinteile: Augenbrauen, Schnalle, Nasenschutz)
void addBox(MeshData& mesh, const Xform& t, const Vec3& lo, const Vec3& hi, const Vec3& color) {
    struct Face {
        Vec3 normal;
        int  corners[4]; // Bits: x = 1, y = 2, z = 4
    };
    static const Face kFaces[6] = {
        {{1, 0, 0}, {1, 3, 7, 5}},  {{-1, 0, 0}, {0, 4, 6, 2}}, {{0, 1, 0}, {2, 6, 7, 3}},
        {{0, -1, 0}, {0, 1, 5, 4}}, {{0, 0, 1}, {4, 5, 7, 6}},  {{0, 0, -1}, {0, 2, 3, 1}},
    };
    for (const Face& f : kFaces) {
        uint32_t base = (uint32_t)mesh.vertices.size();
        Vec3 n = normalize(t.dir(f.normal)); // gestreckte Rahmen (Rassen) verändern die Länge
        for (int c : f.corners) {
            Vec3 p{(c & 1) ? hi.x : lo.x, (c & 2) ? hi.y : lo.y, (c & 4) ? hi.z : lo.z};
            mesh.vertices.push_back({t.point(p), n, color});
        }
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

// Körper mit sechs ebenen Seiten aus acht Ecken (Bits: x = 1, y = 2, z = 4 wie bei addBox), z. B. eine Axtklinge
void addHexa(MeshData& mesh, const Xform& t, const Vec3 (&c)[8], const Vec3& color) {
    static const int kFaces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    Vec3 mid{};
    for (const Vec3& p : c) mid = mid + p * 0.125f;
    for (const auto& f : kFaces) {
        const Vec3 a = c[f[0]], b = c[f[1]], d = c[f[2]], e = c[f[3]];
        Vec3 n = normalize(cross(d - a, e - b));
        if (dot(n, (a + b + d + e) * 0.25f - mid) < 0) n = -n;
        const uint32_t base = (uint32_t)mesh.vertices.size();
        const Vec3 worldNormal = normalize(t.dir(n));
        for (int k : f) mesh.vertices.push_back({t.point(c[k]), worldNormal, color});
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
}

// Rahmen, dessen y-Achse entlang dir zeigt (x möglichst nahe an side)
Xform frameAlong(const Vec3& origin, const Vec3& dir, const Vec3& side) {
    const Vec3 y = normalize(dir);
    Vec3 x = side - y * dot(side, y);
    x = length(x) < 1e-4f ? Vec3{1, 0, 0} : normalize(x);
    return {{x, y, cross(x, y)}, origin};
}

// Axt im eigenen System: Griff (rechte Hand) im Ursprung, Stiel entlang +y bis zum Kopf, Schneide nach -z
void addAxe(MeshData& mesh, const Xform& t, const ItemDef& axe) {
    const Vec3 wood = paint(axe.color, kLeather, 0.95f);
    constexpr Ring kHandle[] = {
        {-0.125f, 0.0f, 0.0f},      {-0.12f, 0.017f, 0.022f}, {-0.095f, 0.019f, 0.025f}, {-0.06f, 0.015f, 0.02f},
        {0.25f, 0.013f, 0.018f},    {0.52f, 0.014f, 0.019f},  {0.62f, 0.015f, 0.02f},    {0.63f, 0.0f, 0.0f},
    };
    addLoft(mesh, t, kHandle, wood, 10);
    // Lederwicklung am Griff
    constexpr Ring kWrap[] = {{-0.09f, 0.0205f, 0.026f}, {0.03f, 0.018f, 0.023f}};
    addLoft(mesh, t, kWrap, paint(0x4A3020, kLeather), 10);

    const Vec3 iron = paint(axe.accent, kMetal, 0.75f);
    const Vec3 edge = paint(0xE4E8EC, kMetal);
    addBox(mesh, t, {-0.021f, 0.53f, -0.032f}, {0.021f, 0.645f, 0.032f}, iron); // Öhr um den Stiel
    // Klinge: wird zur Schneide hin dünner und breiter. side = -1: Schneide nach -z, +1: nach +z
    // (die Streitaxt hat zwei, etwas größere Klingen statt Klinge und Nacken)
    const bool doubleAxe = axe.style == ItemStyle::kDoubleAxe;
    const float flare = doubleAxe ? 0.035f : 0.0f; // m, so viel höher reicht die Schneide
    auto addBlade = [&](float side) {
        const float z0 = 0.032f * side, z1 = 0.135f * side, z2 = 0.15f * side;
        const float lo = 0.48f - flare, hi = 0.69f + flare;
        const Vec3 blade[8] = {{-0.016f, 0.535f, z0}, {0.016f, 0.535f, z0}, {-0.016f, 0.64f, z0}, {0.016f, 0.64f, z0},
                               {-0.004f, lo, z1},     {0.004f, lo, z1},     {-0.004f, hi, z1},    {0.004f, hi, z1}};
        addHexa(mesh, t, blade, iron);
        const Vec3 bevel[8] = {{-0.004f, lo, z1},          {0.004f, lo, z1},          {-0.004f, hi, z1},
                               {0.004f, hi, z1},           {-0.0008f, lo - 0.008f, z2}, {0.0008f, lo - 0.008f, z2},
                               {-0.0008f, hi + 0.008f, z2}, {0.0008f, hi + 0.008f, z2}};
        addHexa(mesh, t, bevel, edge);
    };
    addBlade(-1.0f);
    if (doubleAxe) addBlade(1.0f);
    else addBox(mesh, t, {-0.017f, 0.545f, 0.032f}, {0.017f, 0.63f, 0.058f}, iron); // Nacken
}

// ---------------------------------------------------------------------------
// Körperformen (Querschnitte im jeweiligen Gelenksystem)
// ---------------------------------------------------------------------------
constexpr float kHipHeight = 0.93f;  // Beckenmitte über dem Boden
constexpr float kThighLength = 0.42f;
constexpr float kShinLength = 0.40f;
constexpr float kUpperArmLength = 0.28f;
constexpr float kForearmLength = 0.255f;

constexpr Ring kPelvis[] = {
    {-0.125f, 0.0f, 0.0f},          {-0.118f, 0.045f, 0.045f},      {-0.095f, 0.115f, 0.085f},
    {-0.04f, 0.16f, 0.102f, 0, 0.005f}, {0.04f, 0.162f, 0.102f}, {0.12f, 0.148f, 0.095f, 0, -0.005f},
    {0.17f, 0.14f, 0.09f, 0, -0.005f},
};
// Brustkorb, Ursprung 0,12 m über dem Becken
constexpr Ring kTorso[] = {
    {-0.03f, 0.142f, 0.092f, 0, -0.005f}, {0.05f, 0.148f, 0.097f, 0, -0.008f}, {0.15f, 0.163f, 0.106f, 0, -0.014f},
    {0.25f, 0.178f, 0.112f, 0, -0.018f},  {0.33f, 0.19f, 0.108f, 0, -0.014f},  {0.40f, 0.192f, 0.094f, 0, -0.004f},
    {0.445f, 0.15f, 0.072f},               {0.47f, 0.07f, 0.052f, 0, 0.005f},   {0.475f, 0.0f, 0.0f, 0, 0.005f},
};
constexpr Ring kNeck[] = {{0.42f, 0.06f, 0.058f, 0, 0.008f}, {0.48f, 0.054f, 0.055f, 0, 0.01f}, {0.54f, 0.05f, 0.052f, 0, 0.012f}};
// Kopf, Ursprung unter dem Kinn
constexpr Ring kHead[] = {
    {0.000f, 0.000f, 0.000f, 0, -0.030f}, {0.010f, 0.040f, 0.050f, 0, -0.030f}, {0.035f, 0.068f, 0.085f, 0, -0.010f},
    {0.075f, 0.084f, 0.100f, 0, 0.000f},  {0.125f, 0.091f, 0.106f, 0, 0.004f},  {0.175f, 0.093f, 0.108f, 0, 0.008f},
    {0.215f, 0.087f, 0.103f, 0, 0.010f},  {0.250f, 0.068f, 0.084f, 0, 0.012f},  {0.272f, 0.038f, 0.048f, 0, 0.012f},
    {0.282f, 0.000f, 0.000f, 0, 0.012f},
};
constexpr Ring kNose[] = {
    {0.150f, 0.010f, 0.010f, 0, -0.098f}, {0.120f, 0.013f, 0.014f, 0, -0.106f}, {0.098f, 0.018f, 0.016f, 0, -0.112f},
    {0.088f, 0.016f, 0.012f, 0, -0.108f}, {0.084f, 0.0f, 0.0f, 0, -0.104f},
};
// Orcs: breitere, flachere Nase
constexpr Ring kOrcNose[] = {
    {0.150f, 0.012f, 0.010f, 0, -0.097f}, {0.122f, 0.018f, 0.013f, 0, -0.103f}, {0.100f, 0.027f, 0.016f, 0, -0.108f},
    {0.088f, 0.024f, 0.012f, 0, -0.104f}, {0.083f, 0.0f, 0.0f, 0, -0.100f},
};
constexpr Ring kUpperArm[] = {
    {0.035f, 0.0f, 0.0f},      {0.03f, 0.04f, 0.044f},   {0.0f, 0.056f, 0.058f},  {-0.05f, 0.055f, 0.057f},
    {-0.14f, 0.047f, 0.05f},   {-0.24f, 0.041f, 0.043f}, {-0.29f, 0.04f, 0.042f}, {-0.30f, 0.0f, 0.0f},
};
constexpr Ring kForearm[] = {
    {0.03f, 0.0f, 0.0f},  {0.02f, 0.04f, 0.042f}, {-0.05f, 0.043f, 0.045f, 0, 0.004f}, {-0.13f, 0.037f, 0.038f},
    {-0.22f, 0.028f, 0.026f}, {-0.255f, 0.027f, 0.024f}, {-0.265f, 0.0f, 0.0f},
};
// Hand: Handfläche zum Körper (x = Dicke, z = Breite)
constexpr Ring kHand[] = {
    {0.01f, 0.022f, 0.03f},  {-0.02f, 0.024f, 0.042f, 0, -0.004f}, {-0.07f, 0.022f, 0.046f, 0, -0.006f},
    {-0.11f, 0.018f, 0.042f, 0, -0.006f}, {-0.15f, 0.013f, 0.03f, 0, -0.004f}, {-0.165f, 0.0f, 0.0f, 0, -0.002f},
};
constexpr Ring kThigh[] = {
    {0.08f, 0.0f, 0.0f}, {0.07f, 0.075f, 0.08f}, {0.0f, 0.09f, 0.092f}, {-0.10f, 0.082f, 0.086f, 0, -0.005f},
    {-0.24f, 0.068f, 0.072f, 0, -0.004f}, {-0.36f, 0.055f, 0.058f}, {-0.42f, 0.05f, 0.052f}, {-0.44f, 0.0f, 0.0f},
};
constexpr Ring kShin[] = {
    {0.04f, 0.0f, 0.0f}, {0.03f, 0.05f, 0.052f}, {-0.04f, 0.05f, 0.055f, 0, 0.006f}, {-0.12f, 0.052f, 0.058f, 0, 0.012f},
    {-0.24f, 0.04f, 0.044f, 0, 0.006f}, {-0.36f, 0.031f, 0.033f}, {-0.40f, 0.032f, 0.034f}, {-0.41f, 0.0f, 0.0f},
};
// Fuß: y zeigt nach vorne, z nach oben (Ursprung im Knöchel)
constexpr Ring kFoot[] = {
    {-0.075f, 0.0f, 0.0f, 0, -0.02f},   {-0.07f, 0.03f, 0.03f, 0, -0.025f}, {-0.045f, 0.04f, 0.042f, 0, -0.015f},
    {0.0f, 0.044f, 0.045f, 0, -0.01f},  {0.06f, 0.046f, 0.032f, 0, -0.022f}, {0.12f, 0.044f, 0.024f, 0, -0.03f},
    {0.165f, 0.032f, 0.018f, 0, -0.035f}, {0.18f, 0.0f, 0.0f, 0, -0.037f},
};

// Querschnitte um margin vergrößert und um dy/dz verschoben (Schuhe über dem Fuß usw.)
std::vector<Ring> grown(std::span<const Ring> rings, float margin, float lengthScale = 1.0f, float dz = 0.0f) {
    std::vector<Ring> out;
    for (Ring r : rings) {
        r.y *= lengthScale;
        if (r.rx > 0) r.rx += margin;
        if (r.rz > 0) r.rz += margin;
        r.cz += dz;
        out.push_back(r);
    }
    return out;
}

// Vorderfläche des Brustkorbs (für die Halskette)
Vec3 torsoSurfaceFront(float y, float x, float lift) {
    Ring r = ringAt(kTorso, y);
    float u = std::clamp(x / std::max(r.rx, 1e-3f), -0.98f, 0.98f);
    return {x, y, r.cz - (r.rz + lift) * std::sqrt(1.0f - u * u)};
}

// ---------------------------------------------------------------------------
// Gesicht und Haare je Rasse (im Kopfsystem: Ursprung unter dem Kinn, Augen auf 0,135 m)
// ---------------------------------------------------------------------------
// Augenbraue und Ohr einer Gesichtshälfte (sign: -1 links, +1 rechts)
void addFaceSides(MeshData& mesh, const Xform& head, Race race, float sign, const Vec3& skin, const Vec3& hair) {
    const float x = 0.036f * sign;
    switch (race) {
    case Race::Elf: {
        // Feine Brauen, nach außen ansteigend
        const Xform brow = head.child({x, 0.16f, -0.099f}, rotZ(0.2f * sign));
        addBox(mesh, brow, {-0.021f, -0.0025f, -0.004f}, {0.021f, 0.0025f, 0.004f}, hair);
        // Lange, flache Spitzohren: schräg nach außen, oben und hinten
        const Xform ear = head.child({0.088f * sign, 0.118f, 0.014f}, rotZ(-0.6f * sign) * rotX(0.5f));
        constexpr Ring kElfEar[] = {{-0.022f, 0.0f, 0.0f},    {-0.012f, 0.008f, 0.02f}, {0.02f, 0.009f, 0.024f},
                                    {0.06f, 0.006f, 0.014f},  {0.088f, 0.003f, 0.005f}, {0.096f, 0.0f, 0.0f}};
        addLoft(mesh, ear, kElfEar, skin, 8);
        break;
    }
    case Race::Orc: {
        // Schwerer Brauenwulst, innen tiefer (grimmiger Blick), darauf kurze, dichte Brauen
        const Xform brow = head.child({x, 0.155f, -0.097f}, rotZ(0.3f * sign));
        addEllipsoid(mesh, brow, {0, 0, 0}, {0.03f, 0.011f, 0.014f}, skin, 10, 5);
        addBox(mesh, brow, {-0.024f, 0.006f, -0.012f}, {0.024f, 0.012f, -0.002f}, hair);
        // Kleine Spitzohren, weit abstehend
        const Xform ear = head.child({0.09f * sign, 0.12f, 0.01f}, rotZ(-1.0f * sign) * rotX(0.35f));
        constexpr Ring kOrcEar[] = {{-0.018f, 0.0f, 0.0f}, {-0.008f, 0.01f, 0.022f}, {0.02f, 0.009f, 0.02f},
                                    {0.045f, 0.004f, 0.007f}, {0.052f, 0.0f, 0.0f}};
        addLoft(mesh, ear, kOrcEar, skin, 8);
        break;
    }
    case Race::Moosling: {
        // Kurzer, kräftiger Brauenwulst aus Rinde, außen etwas höher (wacher, offener Blick; keine Haare)
        const Xform brow = head.child({x, 0.158f, -0.095f}, rotZ(0.1f * sign));
        addEllipsoid(mesh, brow, {0, 0, 0}, {0.022f, 0.007f, 0.011f}, paint(kMooslingTwig, kSkin), 8, 4);
        // Runde Ohren, seitlich aus der Kapuze heraus, wie kleine Baumpilze
        const Xform ear = head.child({0.094f * sign, 0.12f, 0.012f}, rotZ(-1.25f * sign));
        addEllipsoid(mesh, ear, {0, 0.012f, 0}, {0.026f, 0.016f, 0.02f}, skin, 10, 5);
        break;
    }
    default: // Mensch
        addBox(mesh, head, {x - 0.022f, 0.156f, -0.104f}, {x + 0.022f, 0.164f, -0.094f}, hair);
        addEllipsoid(mesh, head, {0.091f * sign, 0.125f, 0.008f}, {0.012f, 0.028f, 0.02f}, skin, 8, 4);
    }
}

// Haare je Rasse; unter Kopfbedeckungen nur, was darunter hervorschauen würde
void addHair(MeshData& mesh, const Xform& head, Race race, const ItemDef* headItem, const Vec3& hair) {
    if (race == Race::Moosling) {
        if (headItem) return; // Mütze, Hut und Helm sitzen direkt auf dem Kopf
        // Kapuze aus Moos: umschließt Stirn, Scheitel, Seiten bis unter die Ohren und den Hinterkopf, das Gesicht bleibt
        // frei (stark nach hinten gekippt: vorne endet sie über den Brauen, hinten reicht sie in den Nacken); hinten
        // fällt sie als weicher Zipfel herab
        const Xform hood = head.child({0, 0.16f, 0.03f}, rotX(0.75f));
        addEllipsoid(mesh, hood, {0, 0, 0}, {0.118f, 0.168f, 0.148f}, hair, 20, 9, -0.55f);
        constexpr Ring kHoodTail[] = {{0.17f, 0.0f, 0.0f, 0, 0.085f},     {0.15f, 0.06f, 0.035f, 0, 0.098f},
                                      {0.07f, 0.055f, 0.03f, 0, 0.112f},   {-0.01f, 0.038f, 0.022f, 0, 0.122f},
                                      {-0.05f, 0.0f, 0.0f, 0, 0.126f}};
        addLoft(mesh, head, kHoodTail, hair, 12);
        // Zwei verzweigte Zweige, schräg nach hinten außen (Geweih aus Holz statt Blättern)
        const Vec3 twig = paint(kMooslingTwig, kLeather);
        constexpr Ring kBranch[] = {{-0.01f, 0.0f, 0.0f}, {0.0f, 0.011f, 0.011f}, {0.06f, 0.008f, 0.008f},
                                    {0.11f, 0.005f, 0.005f}, {0.125f, 0.0f, 0.0f}};
        constexpr Ring kSprig[] = {{-0.005f, 0.0f, 0.0f}, {0.0f, 0.005f, 0.005f}, {0.045f, 0.0035f, 0.0035f},
                                   {0.055f, 0.0f, 0.0f}};
        for (int side = -1; side <= 1; side += 2) {
            const float sign = (float)side;
            const Xform branch = head.child({0.05f * sign, 0.255f, 0.02f}, rotZ(-0.45f * sign) * rotX(0.35f));
            addLoft(mesh, branch, kBranch, twig, 6);
            addLoft(mesh, branch.child({0, 0.055f, 0}, rotZ(0.7f * sign) * rotX(-0.3f)), kSprig, twig, 6);
            addLoft(mesh, branch.child({0, 0.085f, 0}, rotZ(-0.6f * sign) * rotX(0.4f)), kSprig, twig, 6);
        }
        return;
    }
    if (race == Race::Orc) {
        if (headItem) return; // Kamm und Zopf würden durch Mütze, Hut und Helm stechen
        // Irokesenkamm von der Stirn bis in den Nacken, Seiten kahl
        const Xform crest = head.child({0, 0.15f, 0.012f}, rotX(0.15f));
        addEllipsoid(mesh, crest, {0, 0.112f, 0}, {0.02f, 0.05f, 0.118f}, hair, 10, 6);
        // kurzer Zopf am Hinterkopf
        constexpr Ring kTail[] = {{0.17f, 0.0f, 0.0f, 0, 0.1f},          {0.16f, 0.022f, 0.022f, 0, 0.108f},
                                  {0.1f, 0.018f, 0.016f, 0, 0.12f},       {0.03f, 0.012f, 0.01f, 0, 0.124f},
                                  {0.0f, 0.0f, 0.0f, 0, 0.122f}};
        addLoft(mesh, head, kTail, hair, 8);
        return;
    }
    if (!headItem || headItem->style != ItemStyle::kHelmet) {
        // Kappe über dem Hinterkopf, vorne bis zum Haaransatz (gekippt); Elfen mit tieferem Ansatz
        // (nach vorne gekippt muss die Kappe etwas größer sein, sonst schaut an der Stirn Haut durch)
        const bool elf = race == Race::Elf;
        const Xform cap = head.child({0, 0.15f, 0.01f}, rotX(elf ? 0.22f : 0.45f));
        const Vec3 radii = elf ? Vec3{0.104f, 0.146f, 0.122f} : Vec3{0.099f, 0.142f, 0.118f};
        addEllipsoid(mesh, cap, {0, 0, 0}, radii, hair, 18, 8, -0.08f);
    }
    if (race == Race::Elf) {
        // Langes Haar über den Rücken, schaut auch unter Helm und Hut hervor
        constexpr Ring kLongHair[] = {{0.21f, 0.0f, 0.0f, 0, 0.06f},       {0.2f, 0.07f, 0.04f, 0, 0.065f},
                                      {0.1f, 0.096f, 0.058f, 0, 0.072f},   {0.0f, 0.09f, 0.052f, 0, 0.082f},
                                      {-0.1f, 0.078f, 0.038f, 0, 0.092f},  {-0.17f, 0.058f, 0.022f, 0, 0.096f},
                                      {-0.19f, 0.0f, 0.0f, 0, 0.096f}};
        addLoft(mesh, head, kLongHair, hair, 14);
    }
}

// ---------------------------------------------------------------------------
// Pose aus der Animation
// ---------------------------------------------------------------------------
struct LegPose {
    float thigh, knee, foot, spread;
};
struct ArmPose {
    float swing, roll, elbow;
};
struct BodyPose {
    float   bob, pelvisTwist, pelvisRoll, lean, chestTwist, breath, neckPitch, headPitch;
    LegPose legs[2];  // 0 = links, 1 = rechts
    ArmPose arms[2];
    float   axeTurn, axeTilt; // Axt in der rechten Hand: Drehung um den Stiel, Neigung nach vorne
};

float mix(float a, float b, float t) { return a + (b - a) * t; }
ArmPose mix(const ArmPose& a, const ArmPose& b, float t) {
    return {mix(a.swing, b.swing, t), mix(a.roll, b.roll, t), mix(a.elbow, b.elbow, t)};
}

// Axthieb: ausholen (rechter Arm hoch über die Schulter, Oberkörper nach rechts gedreht), dann schräg nach
// vorne unten durchziehen. weight = wie stark die Hiebpose gilt, strike = 0 ausgeholt .. 1 durchgezogen.
struct ChopPhase {
    float weight, strike;
};
ChopPhase chopPhase(float t) {
    if (t < 0) return {0, 0};
    const float weight = smoothstep(0.0f, 0.12f, t) * (1.0f - smoothstep(kChopInterval - 0.24f, kChopInterval, t));
    const float strike = smoothstep(kChopImpact - 0.13f, kChopImpact + 0.04f, t);
    return {weight, strike};
}

BodyPose solvePose(const PlayerPose& pose) {
    const PlayerAnimation& a = pose.animation;
    const float m = a.move * (1.0f - a.air);
    const float r = a.run;
    const float p = a.phase;
    BodyPose b{};

    // Becken: im Gehen höchster Punkt beim Durchschwingen, beim Rennen tiefster
    b.bob = m * (0.012f + 0.03f * r) * std::cos(2.0f * p) * (1.0f - 2.0f * r) - 0.025f * m * r - 0.04f * a.air;
    b.pelvisTwist = 0.11f * std::sin(p) * m;
    b.pelvisRoll = 0.035f * std::cos(p) * m * (1.0f - r);
    b.lean = -(0.04f * m + 0.16f * r * m) + 0.06f * a.air;
    b.chestTwist = -0.2f * std::sin(p) * m;
    b.breath = std::sin(a.time * 1.7f) * (1.0f - m);
    b.neckPitch = pose.pitch * 0.3f - b.lean * 0.6f;
    b.headPitch = pose.pitch * 0.5f;

    for (int side = 0; side < 2; ++side) {
        const float legPhase = p + (side == 1 ? kPi : 0.0f);
        LegPose& leg = b.legs[side];
        leg.thigh = std::sin(legPhase) * (0.42f + 0.3f * r) * m;
        float lift = std::max(0.0f, std::cos(legPhase + 0.3f));
        leg.knee = m * (0.1f + (0.8f + 0.6f * r) * lift * lift);
        // in der Luft: ein Bein vorne angezogen, das andere hängt locker
        leg.thigh += (side == 0 ? 0.75f : 0.2f) * a.air - leg.thigh * a.air;
        leg.knee += (side == 0 ? 1.2f : 0.55f) * a.air - leg.knee * a.air;
        leg.foot = std::clamp(-(leg.thigh - leg.knee) * 0.8f - 0.25f * lift * m, -0.6f, 0.6f);
        leg.spread = 0.03f;

        // Arme gegengleich zu den Beinen
        const float armPhase = p + (side == 0 ? kPi : 0.0f);
        ArmPose& arm = b.arms[side];
        const float sign = side == 0 ? -1.0f : 1.0f;
        arm.swing = std::sin(armPhase) * (0.35f + 0.45f * r) * m + std::sin(a.time * 1.1f + (float)side) * 0.015f * (1 - m);
        arm.roll = sign * (0.07f + 0.05f * r + 0.004f * b.breath);
        arm.elbow = 0.15f + 0.12f * m + 1.0f * r * m + std::max(0.0f, arm.swing) * 0.6f;
        arm.swing += (0.45f - arm.swing) * a.air;
        arm.roll += (sign * 0.55f - arm.roll) * a.air;
        arm.elbow += (0.5f - arm.elbow) * a.air;
    }

    // Axt: hängt in der rechten Hand, Schneide nach vorne; beim Hieb dreht sie sich in die Schlagrichtung
    b.axeTurn = 0;
    b.axeTilt = 0.75f; // schräg nach vorne, sonst schleift der Kopf am Boden
    const ChopPhase c = chopPhase(a.chop);
    if (c.weight > 0) {
        const float w = c.weight, s = c.strike;
        b.arms[1] = mix(b.arms[1], mix(ArmPose{2.75f, 0.42f, 1.15f}, ArmPose{1.25f, -0.32f, 0.12f}, s), w);
        b.arms[0] = mix(b.arms[0], ArmPose{mix(0.5f, 0.75f, s), -0.22f, 1.0f}, w);
        b.chestTwist = mix(b.chestTwist, mix(-0.45f, 0.4f, s), w);
        b.pelvisTwist = mix(b.pelvisTwist, mix(-0.12f, 0.12f, s), w);
        b.lean = mix(b.lean, mix(0.06f, -0.32f, s), w);
        b.bob = mix(b.bob, -0.05f * s, w);
        b.neckPitch = mix(b.neckPitch, mix(-0.05f, 0.25f, s), w);
        b.axeTurn = mix(0.0f, mix(1.25f, 1.0f, s), w);
        b.axeTilt = mix(0.75f, mix(0.6f, 0.15f, s), w);
    }

    // Getroffen: Oberkörper und Kopf zucken kurz zurück und drehen leicht weg (Kurve 0 -> 1 -> 0)
    if (a.hurt >= 0) {
        const float k = std::sin(kPi * std::clamp(a.hurt / kHurtSeconds, 0.0f, 1.0f));
        b.lean += 0.2f * k;
        b.neckPitch -= 0.25f * k;
        b.chestTwist += 0.15f * k;
        b.arms[0].roll -= 0.25f * k;
    }
    return b;
}

const ItemDef* worn(const PlayerPose& pose, int slot) { return findItem(pose.equipment[(size_t)slot]); }

} // namespace

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------
void PlayerAnimation::update(const PlayerState& state, float frameTime) {
    const float dt = std::clamp(frameTime, 0.0f, 0.1f);
    const float speed = state.horizontalSpeed();
    const float k = 1.0f - std::exp(-10.0f * dt);

    move += (std::clamp(speed / 2.5f, 0.0f, 1.0f) - move) * k;
    run += (std::clamp((speed - 5.5f) / 3.0f, 0.0f, 1.0f) - run) * k;
    air += ((state.onGround ? 0.0f : 1.0f) - air) * (1.0f - std::exp(-12.0f * dt));
    time = std::fmod(time + dt, 1000.0f);
    if (chop >= 0 && (chop += dt * chopSpeed) >= kChopInterval) chop = -1;
    if (hurt >= 0 && (hurt += dt) >= kHurtSeconds) hurt = -1;

    // Schrittlänge wächst mit dem Tempo; rückwärts laufen spielt den Zyklus rückwärts
    if (state.onGround) {
        const float cycle = 2.3f + 1.0f * run; // Meter pro zwei Schritte
        const float direction = state.velForward < -0.3f && -state.velForward > std::abs(state.velRight) ? -1.0f : 1.0f;
        phase = std::remainder(phase + direction * speed * dt / cycle * 2.0f * kPi, 2.0f * kPi);
    }
}

// ---------------------------------------------------------------------------
// Figur
// ---------------------------------------------------------------------------
void appendPlayerModel(MeshData& mesh, const PlayerPose& pose) {
    const RaceLook& look = lookOf(pose.race);
    BodyPose b = solvePose(pose);
    b.lean -= look.hunch;               // Oberkörper vor (negativ = nach vorne) ...
    b.neckPitch += look.hunch * 0.8f;   // ... der Kopf hebt sich wieder, der Blick bleibt geradeaus
    const ItemDef* head = worn(pose, kSlotHead);
    const ItemDef* necklace = worn(pose, kSlotNecklace);
    const ItemDef* chest = worn(pose, kSlotChest);
    const ItemDef* hands = worn(pose, kSlotHands);
    const ItemDef* legs = worn(pose, kSlotLegs);
    const ItemDef* feet = worn(pose, kSlotFeet);

    const uint32_t skinTone = skinToneOf(pose);
    const uint32_t hairTone = pick(look.hair, pose.look * 3u + 1u);
    const Vec3 skin = paint(skinTone, kSkin);
    const Vec3 hair = paint(hairTone, kHair);
    auto itemColor = [](const ItemDef* item, float shade = 1.0f) { return paint(item->color, materialOf(*item), shade); };
    auto itemAccent = [](const ItemDef* item, Material m) { return paint(item->accent, m); };

    // --- Skelett ---
    const Xform body{rotY(pose.yaw) * scaled(look.bodyScale), pose.feet};
    // Kürzere Beine (Rasse): das Becken sinkt um das, was Ober- und Unterschenkel kürzer sind
    const float hipHeight = kHipHeight - (kThighLength + kShinLength) * (1.0f - look.legLength);
    const Xform pelvis = body.child({0, hipHeight + b.bob, 0}, rotY(b.pelvisTwist) * rotZ(b.pelvisRoll));
    const Xform chestFrame = pelvis.child({0, 0.12f, 0}, rotX(b.lean) * rotY(b.chestTwist - b.pelvisTwist * 0.5f));
    const Xform neckFrame = chestFrame.child({0, 0.42f, 0.008f}, rotX(b.neckPitch));
    const Xform headFrame = neckFrame.child({0, 0.095f, 0.004f}, rotX(b.headPitch) * scaled(look.headScale));

    // --- Rumpf ---
    // Hemd in Spielerfarbe, ohne Brustteil; sonst das Brustteil
    const Vec3 torsoColor = chest ? itemColor(chest) : paint(pose.shirtColor, kCloth);
    std::vector<Ring> torso(std::begin(kTorso), std::end(kTorso));
    for (Ring& r : torso) r.rz *= 1.0f + 0.015f * b.breath; // Atmen
    addLoft(mesh, chestFrame, torso, torsoColor, 16);

    const Vec3 pantsColor = legs ? itemColor(legs) : paint(kUnderwear, kCloth);
    addLoft(mesh, pelvis, kPelvis, pantsColor, 16);

    if (chest) {
        // Rock/Saum über dem Becken, darüber der Gürtel in Spielerfarbe mit Schnalle
        const bool armor = chest->style == ItemStyle::kArmor;
        // leicht ausgestellt, damit die Oberschenkel nicht seitlich durchstechen
        const Ring skirt[] = {{0.13f, 0.166f, 0.112f, 0, -0.005f}, {0.06f, 0.178f, 0.12f}, {0.0f, 0.192f, 0.126f},
                              {-0.06f, 0.206f, 0.132f}, {-0.105f, 0.214f, 0.136f}};
        addLoft(mesh, pelvis, skirt, itemColor(chest, armor ? 0.85f : 0.92f), 20);
        // Gürtel knapp über dem Rock (Rock auf dieser Höhe: rx 0,17-0,18, rz 0,116-0,12)
        const Ring belt[] = {{0.112f, 0.18f, 0.124f, 0, -0.003f}, {0.072f, 0.188f, 0.128f, 0, -0.002f}};
        addLoft(mesh, pelvis, belt, paint(pose.shirtColor, kLeather, 0.85f), 20);
        addBox(mesh, pelvis, {-0.026f, 0.07f, -0.14f}, {0.026f, 0.114f, -0.126f}, paint(kBuckle, kMetal));
    }

    // Halskette: Perlen entlang einer Kurve auf der Brust, Anhänger in der Zweitfarbe
    if (necklace) {
        const Vec3 chain = itemColor(necklace, 0.9f);
        constexpr int kBeads = 9;
        for (int i = 0; i <= kBeads * 2; ++i) {
            float t = (float)i / (float)(kBeads * 2) * 2.0f - 1.0f; // -1..1 von Schulter zu Schulter
            float x = t * 0.075f;
            float y = 0.445f - 0.1f * (1.0f - t * t);
            Vec3 at = torsoSurfaceFront(y, x, 0.004f);
            addEllipsoid(mesh, chestFrame, at, {0.006f, 0.006f, 0.006f}, chain, 6, 3);
        }
        Vec3 pendant = torsoSurfaceFront(0.315f, 0, 0.012f);
        addEllipsoid(mesh, chestFrame, pendant, {0.016f, 0.024f, 0.009f}, itemAccent(necklace, kGlossy), 10, 5);
    }

    // --- Hals und Kopf ---
    addLoft(mesh, chestFrame, kNeck, skin, 12);
    addLoft(mesh, headFrame, kHead, skin, 18);
    if (pose.race == Race::Moosling) // kleine runde Knubbelnase wie ein Astknoten
        addEllipsoid(mesh, headFrame, {0, 0.1f, -0.104f}, {0.017f, 0.014f, 0.014f}, paint(skinTone, kSkin, 0.82f), 10, 5);
    else
        addLoft(mesh, headFrame, pose.race == Race::Orc ? std::span<const Ring>(kOrcNose) : std::span<const Ring>(kNose),
                skin, 8);
    const Vec3 iris = paint(pick(look.iris, pose.look / 2u), kGlossy, 0.8f);
    for (int side = -1; side <= 1; side += 2) {
        const float sign = (float)side;
        const float x = 0.036f * sign;
        const float e = look.eyeSize;
        addEllipsoid(mesh, headFrame, {x * e, 0.135f, -0.088f}, Vec3{0.017f, 0.0115f, 0.012f} * e,
                     paint(kEyeWhite, kGlossy), 10, 5);
        addEllipsoid(mesh, headFrame, {x * e, 0.135f, -0.088f - 0.0105f * e}, Vec3{0.0085f, 0.0085f, 0.0035f} * e, iris, 8, 4);
        addFaceSides(mesh, headFrame, pose.race, sign, skin, hair);
    }
    if (pose.race == Race::Moosling) {
        // Breiter, leicht lächelnder Mund: zwei Hälften, die Mundwinkel nach oben
        for (int side = -1; side <= 1; side += 2) {
            const Xform half = headFrame.child({0.014f * (float)side, 0.064f, -0.095f}, rotZ(-0.3f * (float)side));
            addEllipsoid(mesh, half, {0, 0, 0}, {0.016f, 0.0045f, 0.006f}, paint(kMooslingLips, kSkin), 10, 3);
        }
    } else {
        addEllipsoid(mesh, headFrame, {0, 0.062f, -0.094f}, {0.022f, 0.005f, 0.006f},
                     paint(pose.race == Race::Orc ? kOrcLips : kLips, kSkin), 10, 3);
    }
    if (pose.race == Race::Orc) {
        // Hauer: aus dem Unterkiefer neben den Lippen nach oben, Spitzen leicht nach vorne und außen
        for (int side = -1; side <= 1; side += 2) {
            const Xform tusk = headFrame.child({0.031f * (float)side, 0.046f, -0.09f}, rotZ(-0.22f * (float)side) * rotX(-0.25f));
            constexpr Ring kTuskShape[] = {{-0.005f, 0.0f, 0.0f}, {0.0f, 0.0085f, 0.0085f}, {0.022f, 0.0065f, 0.0065f},
                                           {0.038f, 0.003f, 0.003f}, {0.044f, 0.0f, 0.0f}};
            addLoft(mesh, tusk, kTuskShape, paint(kTusk, kGlossy, 0.92f), 8);
        }
    }

    addHair(mesh, headFrame, pose.race, head, hair);

    // Kopfbedeckung
    if (head) {
        const Vec3 c = itemColor(head);
        const Material accentMaterial = head->material == ItemMaterial::Metal ? kMetal : kCloth;
        if (head->style == ItemStyle::kCap) {
            const Xform capFrame = headFrame.child({0, 0.16f, 0.008f}, rotX(0.25f));
            addEllipsoid(mesh, capFrame, {0, 0, 0}, {0.106f, 0.142f, 0.122f}, c, 18, 7, 0.05f);
            const Xform visor = headFrame.child({0, 0.2f, -0.12f}, rotX(-0.25f));
            addEllipsoid(mesh, visor, {0, 0, -0.03f}, {0.085f, 0.01f, 0.06f}, itemAccent(head, kLeather), 14, 4);
        } else if (head->style == ItemStyle::kHat) {
            addEllipsoid(mesh, headFrame, {0, 0.215f, 0.01f}, {0.27f, 0.012f, 0.28f}, c, 24, 4); // Krempe
            const Ring crown[] = {{0.21f, 0.108f, 0.118f, 0, 0.01f}, {0.30f, 0.102f, 0.11f, 0, 0.014f},
                                  {0.335f, 0.088f, 0.095f, 0, 0.016f}, {0.345f, 0.0f, 0.0f, 0, 0.016f}};
            addLoft(mesh, headFrame, crown, c, 18);
            const Ring band[] = {{0.222f, 0.111f, 0.121f, 0, 0.01f}, {0.252f, 0.109f, 0.118f, 0, 0.011f}};
            addLoft(mesh, headFrame, band, itemAccent(head, kCloth), 18);
        } else { // Helm mit Gesichtsöffnung, Wangen- und Nasenschutz, Kamm
            const Xform shellFrame = headFrame.child({0, 0.15f, 0.008f}, rotX(0.5f));
            addEllipsoid(mesh, shellFrame, {0, 0, 0}, {0.108f, 0.155f, 0.126f}, c, 20, 9, -0.35f);
            for (int side = -1; side <= 1; side += 2) {
                const Xform cheek = headFrame.child({0.094f * (float)side, 0.1f, -0.03f}, rotY(0.25f * (float)side));
                addBox(mesh, cheek, {-0.008f, -0.05f, -0.045f}, {0.008f, 0.06f, 0.04f}, c);
            }
            addBox(mesh, headFrame, {-0.012f, 0.1f, -0.13f}, {0.012f, 0.205f, -0.112f}, itemAccent(head, accentMaterial));
            const Xform crestFrame = headFrame.child({0, 0.15f, 0.008f}, rotX(0.5f));
            addEllipsoid(mesh, crestFrame, {0, 0.15f, 0}, {0.016f, 0.035f, 0.115f}, itemAccent(head, accentMaterial), 10, 5);
        }
    }

    // --- Arme ---
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.0f : 1.0f;
        const ArmPose& a = b.arms[side];
        // Gelenke im Abstand der (je Rasse gekürzten) Knochen; gezeichnet wird in einem entlang des Knochens
        // gestauchten Rahmen (upperArm, lowerArm), die Hand selbst bleibt unverändert
        const Mat3 armSquash = scaled({1, look.armLength, 1});
        const Xform shoulder = chestFrame.child({0.185f * sign, 0.405f, 0}, rotZ(a.roll) * rotX(a.swing));
        const Xform forearm = shoulder.child({0, -kUpperArmLength * look.armLength, 0}, rotX(a.elbow));
        const Xform hand = forearm.child({0, -kForearmLength * look.armLength, 0}, rotX(0.08f) * rotZ(-0.04f * sign));
        const Xform upperArm = shoulder.child({}, armSquash), lowerArm = forearm.child({}, armSquash);

        // Kurzer Ärmel (Hemd in Spielerfarbe) oder langer Ärmel bis kurz vor das Handgelenk (Brustteil)
        if (chest) {
            const Vec3 sleeve = itemColor(chest, 0.9f);
            addLoft(mesh, upperArm, grown(kUpperArm, 0.006f), sleeve, 12);
            addSplitLoft(mesh, lowerArm, kForearm, -0.2f, itemColor(chest, 0.86f), skin, 0.007f);
            if (chest->style == ItemStyle::kArmor) // Schulterplatte
                addEllipsoid(mesh, upperArm, {0.012f * sign, 0.01f, 0}, {0.085f, 0.075f, 0.088f},
                             itemAccent(chest, kMetal), 14, 6, -0.25f);
        } else {
            addSplitLoft(mesh, upperArm, kUpperArm, -0.12f, torsoColor, skin, 0.006f);
            addLoft(mesh, lowerArm, kForearm, skin, 12);
        }

        // Hand mit Daumen, ggf. Handschuh mit Stulpe
        const Vec3 handColor = hands ? itemColor(hands) : skin;
        addLoft(mesh, hand, hands ? grown(kHand, 0.004f) : std::vector<Ring>(std::begin(kHand), std::end(kHand)), handColor, 10);
        const Xform thumb = hand.child({0.006f * sign, -0.035f, -0.04f}, rotX(0.5f));
        addEllipsoid(mesh, thumb, {0, -0.025f, 0}, {0.012f, 0.032f, 0.012f}, handColor, 8, 4);
        if (hands) addShell(mesh, lowerArm, kForearm, -0.255f, -0.19f, 0.012f, itemAccent(hands, materialOf(*hands)), 12, 2);

        // Axt in der rechten Hand: Stiel setzt den Arm fort (Kopf nach unten), Schneide zuerst nach vorne
        if (const ItemDef* tool = worn(pose, kSlotTool); tool && side == 1) {
            const Xform grip = hand.child({-0.004f, -0.085f, -0.004f}, rotX(b.axeTilt) * rotY(b.axeTurn) * rotZ(kPi));
            addAxe(mesh, grip, *tool);
        }
    }

    // --- Beine ---
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.0f : 1.0f;
        const LegPose& l = b.legs[side];
        // wie die Arme: Gelenke im gekürzten Abstand, gezeichnet gestaucht (upperLeg, lowerLeg), Füße unverändert
        const Mat3 legSquash = scaled({1, look.legLength, 1});
        const Xform thighJoint = pelvis.child({0.09f * sign, -0.06f, 0}, rotZ(l.spread * sign) * rotX(l.thigh));
        const Xform shinJoint = thighJoint.child({0, -kThighLength * look.legLength, 0}, rotX(-l.knee));
        const Xform ankle = shinJoint.child({0, -kShinLength * look.legLength, 0}, rotZ(-l.spread * sign) * rotX(l.foot));
        const Xform foot = ankle.child({}, rotX(-kPi * 0.5f)); // Fuß-Loft: y nach vorne, z nach oben
        const Xform thigh = thighJoint.child({}, legSquash), shin = shinJoint.child({}, legSquash);

        if (legs) {
            addLoft(mesh, thigh, kThigh, pantsColor, 12);
            addLoft(mesh, shin, kShin, pantsColor, 12);
            if (legs->style == ItemStyle::kPlated) // Kniekachel
                addEllipsoid(mesh, shin, {0, 0.0f, -0.05f}, {0.055f, 0.06f, 0.03f}, itemAccent(legs, kMetal), 12, 5);
        } else {
            addSplitLoft(mesh, thigh, kThigh, -0.1f, pantsColor, skin, 0.004f); // Unterhose
            addLoft(mesh, shin, kShin, skin, 12);
        }

        if (!feet) {
            addLoft(mesh, foot, kFoot, skin, 10);
            continue;
        }
        const Material shoeMaterial = materialOf(*feet);
        addLoft(mesh, foot, grown(kFoot, 0.008f, 1.06f, 0.002f), itemColor(feet), 12);
        std::vector<Ring> sole = grown(kFoot, 0.01f, 1.08f);
        for (Ring& r : sole) {
            r.rz = std::min(r.rz, 0.008f);
            r.cz = -0.052f;
        }
        addLoft(mesh, foot, sole, itemAccent(feet, shoeMaterial == kMetal ? kMetal : kLeather), 12);
        if (feet->style == ItemStyle::kBoots) {
            addShell(mesh, shin, kShin, -0.41f, -0.17f, 0.012f, itemColor(feet), 12, 4);
            addShell(mesh, shin, kShin, -0.19f, -0.15f, 0.018f, itemAccent(feet, shoeMaterial), 12, 2);
        }
    }
}

// ---------------------------------------------------------------------------
// Ich-Perspektive
// ---------------------------------------------------------------------------
namespace {
// Lage der Axt vor der Kamera (Kamerasystem: x rechts, y oben, z nach hinten)
struct ViewAxe {
    Vec3 grip, handle, blade; // Griffpunkt, Richtung zum Kopf, Richtung der Schneide
};
ViewAxe mix(const ViewAxe& a, const ViewAxe& b, float t) {
    return {a.grip + (b.grip - a.grip) * t, a.handle + (b.handle - a.handle) * t, a.blade + (b.blade - a.blade) * t};
}
// In Ruhe zeigt die Schneide nach vorne (vom Spieler weg, zum Ziel hin): da der Stiel nach vorne geneigt ist,
// heißt das schräg nach unten vorne. Auf dem Bildschirm sieht man die Klinge so von der Kante statt flach.
constexpr ViewAxe kViewRest{{0.33f, -0.4f, -0.46f}, {-0.1f, 0.6f, -0.8f}, {-0.15f, -0.8f, -0.6f}};
constexpr ViewAxe kViewRaised{{0.36f, -0.1f, -0.36f}, {0.15f, 0.95f, 0.25f}, {-0.85f, 0.2f, -0.4f}};
constexpr ViewAxe kViewStruck{{0.02f, -0.36f, -0.5f}, {-0.62f, -0.12f, -0.78f}, {-0.55f, -0.75f, 0.3f}};
} // namespace

void appendFirstPersonTool(MeshData& mesh, const Camera& camera, const PlayerPose& pose) {
    const ItemDef* tool = worn(pose, kSlotTool);
    if (!tool) return;
    const PlayerAnimation& a = pose.animation;

    // Kamerasystem in Weltkoordinaten
    const Vec3 forward = forwardFromYawPitch(camera.yaw, camera.pitch);
    const Vec3 right{std::cos(camera.yaw), 0, std::sin(camera.yaw)};
    const Vec3 up = cross(right, forward);
    const Xform cam{{right, up, -forward}, camera.position};

    // Hieb: ausholen, dann von rechts oben nach links unten durch die Bildmitte; beim Laufen leicht wippen
    ViewAxe v = kViewRest;
    const ChopPhase c = chopPhase(a.chop);
    if (c.weight > 0) v = mix(kViewRest, mix(kViewRaised, kViewStruck, c.strike), c.weight);
    const float walk = a.move * (1.0f - a.air);
    v.grip = v.grip + Vec3{std::sin(a.phase) * 0.012f, -std::abs(std::cos(a.phase)) * 0.018f, 0} * walk +
             Vec3{0, std::sin(a.time * 1.7f) * 0.003f, 0};

    // Axt: y entlang des Stiels, -z = Schneide
    const Vec3 handle = normalize(v.handle);
    const Vec3 bladeDir = normalize(v.blade - handle * dot(v.blade, handle));
    const Vec3 axeX = cross(handle, -bladeDir);
    const Xform axe{cam.r * Mat3{axeX, handle, -bladeDir}, cam.point(v.grip)};
    addAxe(mesh, axe, *tool);

    // Hand um den Griff, Unterarm nach rechts unten aus dem Bild
    const ItemDef* hands = worn(pose, kSlotHands);
    const ItemDef* chest = worn(pose, kSlotChest);
    const Vec3 skin = paint(skinToneOf(pose), kSkin);
    const Vec3 handColor = hands ? paint(hands->color, materialOf(*hands)) : skin;
    addEllipsoid(mesh, axe, {0.004f, -0.015f, 0.01f}, {0.034f, 0.05f, 0.038f}, handColor, 12, 6);
    const Vec3 elbow = v.grip + Vec3{0.2f, -0.42f, 0.3f};
    const Xform arm = frameAlong(cam.point(elbow), cam.dir(v.grip - elbow), cam.dir(Vec3{0, 0, 1}));
    const float len = length(v.grip - elbow);
    const Ring forearm[] = {{0.0f, 0.05f, 0.052f}, {len * 0.55f, 0.043f, 0.045f}, {len - 0.04f, 0.033f, 0.031f},
                            {len, 0.03f, 0.028f}};
    const Vec3 sleeve = chest ? paint(chest->color, materialOf(*chest), 0.9f) : paint(pose.shirtColor, kCloth);
    if (chest) {
        addLoft(mesh, arm, forearm, sleeve, 12);
        const Ring cuff[] = {{len - 0.075f, 0.037f, 0.036f}, {len - 0.05f, 0.036f, 0.034f}};
        addLoft(mesh, arm, cuff, hands ? paint(hands->accent, materialOf(*hands)) : skin, 12);
    } else {
        addLoft(mesh, arm, forearm, skin, 12);
    }
}

// ---------------------------------------------------------------------------
// Lagerbanner
// ---------------------------------------------------------------------------
void appendCampBanner(MeshData& mesh, const Vec3& base, float faceYaw, uint32_t color) {
    const Xform t{rotY(faceYaw), base};
    const Vec3 wood = paint(0x5E4128, kCloth);
    const Vec3 cloth = paint(color, kCloth);
    const Vec3 dark = paint(color, kCloth, 0.55f); // Saum und Rückseite des Musters
    const Vec3 gold = paint(0xC9A13A, kMetal);
    const Vec3 stone = paint(0x7C7A70, kCloth);

    // Steinkreis um den Fuß der Stange
    for (int i = 0; i < 7; ++i) {
        const float a = (float)i / 7.0f * 2.0f * kPi + 0.3f;
        const float r = 0.16f + 0.03f * (float)(i % 3);
        addEllipsoid(mesh, t, {std::cos(a) * 0.55f, 0.03f, std::sin(a) * 0.55f}, {r, r * 0.6f, r * 0.85f}, stone, 8, 4);
    }
    // Stange mit Querholz und goldener Spitze (3,4 m: über den Köpfen von weitem zu sehen)
    constexpr Ring kPole[] = {{-0.05f, 0.0f, 0.0f}, {0.0f, 0.065f, 0.065f}, {3.3f, 0.045f, 0.045f}, {3.4f, 0.0f, 0.0f}};
    addLoft(mesh, t, kPole, wood, 8);
    addBox(mesh, t, {-0.6f, 3.0f, -0.035f}, {0.6f, 3.08f, 0.035f}, wood);
    addEllipsoid(mesh, t, {0, 3.45f, 0}, {0.07f, 0.1f, 0.07f}, gold, 8, 5);

    // Tuch mit Schwalbenschwanz unten, goldenem Saum und einer Raute als Zeichen
    addBox(mesh, t, {-0.5f, 1.75f, 0.045f}, {0.5f, 3.0f, 0.065f}, cloth);
    const Vec3 tail[8] = {{-0.5f, 1.3f, 0.045f}, {0.5f, 1.3f, 0.045f}, {-0.5f, 1.75f, 0.045f}, {0.5f, 1.75f, 0.045f},
                          {-0.5f, 1.3f, 0.065f}, {0.5f, 1.3f, 0.065f}, {-0.5f, 1.75f, 0.065f}, {0.5f, 1.75f, 0.065f}};
    Vec3 left[8], right[8];
    for (int k = 0; k < 8; ++k) {
        left[k] = right[k] = tail[k];
        left[k].x = (k & 1) ? 0.0f : -0.5f;  // linke Hälfte: 0..-0,5 m
        right[k].x = (k & 1) ? 0.5f : 0.0f;  // rechte Hälfte
        if (!(k & 2)) {                      // untere Ecken: Spitzen außen, Einschnitt in der Mitte
            left[k].y = (k & 1) ? 1.55f : 1.3f;
            right[k].y = (k & 1) ? 1.3f : 1.55f;
        }
    }
    addHexa(mesh, t, left, cloth);
    addHexa(mesh, t, right, cloth);
    addBox(mesh, t, {-0.52f, 2.9f, 0.04f}, {0.52f, 2.96f, 0.07f}, gold);
    addBox(mesh, t, {-0.42f, 1.85f, 0.068f}, {0.42f, 1.89f, 0.072f}, dark);
    for (float side : {-1.0f, 1.0f}) { // Raute auf beiden Seiten
        const float z0 = side < 0 ? 0.04f : 0.066f, z1 = side < 0 ? 0.044f : 0.071f;
        const Vec3 diamond[8] = {{0, 2.12f, z0}, {0.17f, 2.4f, z0}, {-0.17f, 2.4f, z0}, {0, 2.68f, z0},
                                 {0, 2.12f, z1}, {0.17f, 2.4f, z1}, {-0.17f, 2.4f, z1}, {0, 2.68f, z1}};
        addHexa(mesh, t, diamond, gold);
    }
}
