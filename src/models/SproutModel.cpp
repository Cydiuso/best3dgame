#include "models/SproutModel.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "math/Random.h"
#include "models/ModelKit.h"

// Aufbau (Körpersystem wie PlayerModel: x = rechts, y = oben, z = hinten, die Figur schaut nach -z; Meter):
// Rumpf, Hals und Kopf als Lofts entlang y; Arme und Beine als Lofts entlang ihrer Knochen; Haare, Bänder und Blätter
// als Röhren entlang Bézierkurven. Augen, Wimpern, Mund und Wangenröte sind auf die Kopfoberfläche "gemalt": flache
// Flächen, die der Form des Kopfes folgen und knapp darüber liegen (Decals). Alles außer den Decals bekommt eine
// Umriss-Hülle (toon.vert), wie die Tuschelinie einer Zeichnung.

namespace {

using namespace modelkit;

// Material im Rotkanal, wie toon.frag
enum ToonMaterial { kCloth = 0, kSkin = 1, kHair = 2, kFlat = 3, kOutline = 4, kGloss = 5 };

Vec3 toon(uint32_t srgb, ToonMaterial material) {
    Vec3 c = linearColorFromHex(srgb);
    c.x += 2.0f * (float)material;
    return c;
}

// Palette des Konzeptbilds
constexpr uint32_t kGreen = 0x99AF5D;
constexpr uint32_t kDarkBrown = 0x634334;
constexpr uint32_t kBrown = 0x76503D;
constexpr uint32_t kCream = 0xEDDCC9;
// aus der Zeichnung selbst
constexpr uint32_t kSkinTone = 0xF6DBC8;
constexpr uint32_t kBlush = 0xF2B9AA;
constexpr uint32_t kHairRoot = 0x5A3A2A, kHairMid = 0x8D6045, kHairTip = 0xA87B57, kHairOlive = 0x8E8450;
constexpr uint32_t kDarkGreen = 0x6F8640; // Blattadern, Säume, Innenseite der Kapuze
constexpr uint32_t kLine = 0x3A2419;      // Wimpern, Pupillenrand
constexpr uint32_t kIris = 0x857A3A, kIrisDark = 0x5C5224, kIrisLight = 0xBDB063, kPupil = 0x33290F;
constexpr uint32_t kMouth = 0x8E3B3A, kTongue = 0xE0807A;
constexpr uint32_t kEyeWhite = 0xFBF6F0;

// Umrisslinie: dunkles Braun, leicht in Richtung der Flächenfarbe (wie farbige Tuschelinien)
Vec3 outlineOf(Vec3 color) {
    const int material = (int)std::floor(color.x * 0.5f);
    const Vec3 albedo{color.x - 2.0f * (float)material, color.y, color.z};
    Vec3 c = linearColorFromHex(kLine) * 0.75f + albedo * 0.12f;
    c.x += 2.0f * (float)kOutline;
    return c;
}

Vec3 mixColor(uint32_t a, uint32_t b, float t, ToonMaterial m) {
    Vec3 c = linearColorFromHex(a) * (1.0f - t) + linearColorFromHex(b) * t;
    c.x += 2.0f * (float)m;
    return c;
}

// ---------------------------------------------------------------------------
// Fläche eines Lofts von vorne: dorthin werden Decals projiziert
// ---------------------------------------------------------------------------
struct LoftSurface {
    std::span<const Ring> rings;
    Xform                 frame;
    float                 inflate = 0; // m nach außen (z. B. Jacke über dem Rumpf)

    // Punkt der Vorderseite (kleinstes z) über (x, y) im Loftsystem
    Vec3 local(float x, float y) const {
        const Ring r = ringAt(rings, y);
        const float rx = r.rx + inflate, rz = r.rz + inflate;
        const float u = std::clamp((x - r.cx) / std::max(rx, 1e-4f), -0.985f, 0.985f);
        return {x, y, r.cz - rz * std::sqrt(1.0f - u * u)};
    }
    // Weltpunkt lift m über der Fläche und die Normale dort
    void at(float x, float y, float lift, Vec3& point, Vec3& normal) const {
        const float e = 0.0015f;
        const Vec3 p = local(x, y);
        const Vec3 dx = local(x + e, y) - local(x - e, y), dy = local(x, y + e) - local(x, y - e);
        Vec3 n = normalize(cross(dy, dx)); // zeigt nach vorn (-z)
        if (n.z > 0) n = -n;
        point = frame.point(p + n * lift);
        normal = normalize(frame.dir(n));
    }
};

// Ausgefüllte Ellipse (Mitte c, Halbachsen r, gedreht um rot) auf der Fläche, in Ringen unterteilt (folgt der Wölbung)
void addEllipseDecal(MeshData& mesh, const LoftSurface& s, float cx, float cy, float rx, float ry, float rot, float lift,
                     const Vec3& color, int segments = 28, int rings = 4) {
    const uint32_t base = (uint32_t)mesh.vertices.size();
    const float cr = std::cos(rot), sr = std::sin(rot);
    Vec3 p, n;
    s.at(cx, cy, lift, p, n);
    mesh.vertices.push_back({p, n, color});
    for (int k = 1; k <= rings; ++k) {
        const float f = (float)k / (float)rings;
        for (int j = 0; j < segments; ++j) {
            const float a = 2.0f * kPi * (float)j / (float)segments;
            const float ex = std::cos(a) * rx * f, ey = std::sin(a) * ry * f;
            s.at(cx + ex * cr - ey * sr, cy + ex * sr + ey * cr, lift, p, n);
            mesh.vertices.push_back({p, n, color});
        }
    }
    for (int j = 0; j < segments; ++j) {
        const uint32_t a = base + 1 + (uint32_t)j, b = base + 1 + (uint32_t)((j + 1) % segments);
        mesh.indices.insert(mesh.indices.end(), {base, a, b});
    }
    for (int k = 1; k < rings; ++k)
        for (int j = 0; j < segments; ++j) {
            const uint32_t a = base + 1 + (uint32_t)((k - 1) * segments + j);
            const uint32_t b = base + 1 + (uint32_t)((k - 1) * segments + (j + 1) % segments);
            const uint32_t c = b + (uint32_t)segments, d = a + (uint32_t)segments;
            mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
        }
}

// Band entlang einer Linie (2D im Loftsystem) mit Breite je Punkt (Wimpern, Brauen, Mundlinie)
void addBandDecal(MeshData& mesh, const LoftSurface& s, std::span<const float> xs, std::span<const float> ys,
                  std::span<const float> widths, float lift, const Vec3& color) {
    const size_t n = xs.size();
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (size_t i = 0; i < n; ++i) {
        const size_t i0 = i > 0 ? i - 1 : 0, i1 = std::min(i + 1, n - 1);
        float tx = xs[i1] - xs[i0], ty = ys[i1] - ys[i0];
        const float len = std::max(std::hypot(tx, ty), 1e-6f);
        const float nx = -ty / len, ny = tx / len; // quer zur Linie
        for (float side : {-1.0f, 1.0f}) {
            Vec3 p, nn;
            s.at(xs[i] + nx * widths[i] * 0.5f * side, ys[i] + ny * widths[i] * 0.5f * side, lift, p, nn);
            mesh.vertices.push_back({p, nn, color});
        }
    }
    for (size_t i = 0; i + 1 < n; ++i) {
        const uint32_t a = base + (uint32_t)(2 * i), b = a + 1, c = a + 3, d = a + 2;
        mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
    }
}

// Ausgefüllte Form aus Umrisspunkten (2D, gegen den Uhrzeigersinn), als Fächer um ihren Mittelpunkt mit Zwischenringen
void addShapeDecal(MeshData& mesh, const LoftSurface& s, std::span<const float> xs, std::span<const float> ys, float lift,
                   const Vec3& color, int rings = 3) {
    const size_t n = xs.size();
    float mx = 0, my = 0;
    for (size_t i = 0; i < n; ++i) {
        mx += xs[i] / (float)n;
        my += ys[i] / (float)n;
    }
    const uint32_t base = (uint32_t)mesh.vertices.size();
    Vec3 p, nn;
    s.at(mx, my, lift, p, nn);
    mesh.vertices.push_back({p, nn, color});
    for (int k = 1; k <= rings; ++k) {
        const float f = (float)k / (float)rings;
        for (size_t i = 0; i < n; ++i) {
            s.at(mx + (xs[i] - mx) * f, my + (ys[i] - my) * f, lift, p, nn);
            mesh.vertices.push_back({p, nn, color});
        }
    }
    const uint32_t m = (uint32_t)n;
    for (uint32_t j = 0; j < m; ++j) mesh.indices.insert(mesh.indices.end(), {base, base + 1 + j, base + 1 + (j + 1) % m});
    for (int k = 1; k < rings; ++k)
        for (uint32_t j = 0; j < m; ++j) {
            const uint32_t a = base + 1 + (uint32_t)(k - 1) * m + j, b = base + 1 + (uint32_t)(k - 1) * m + (j + 1) % m;
            mesh.indices.insert(mesh.indices.end(), {a, b, b + m, a, b + m, a + m});
        }
}

// ---------------------------------------------------------------------------
// Teile
// ---------------------------------------------------------------------------
// Offene Hülle um einen Loft (Jacke): vorne zwischen den Winkeln -π/2 ± gap[i] offen, außen und innen (zweiseitig)
void addOpenShell(MeshData& mesh, const Xform& t, std::span<const Ring> rings, std::span<const float> gap,
                  const Vec3& outer, const Vec3& inner, float thickness, int segments) {
    for (int side = 0; side < 2; ++side) {
        const float inset = side == 0 ? 0.0f : -thickness;
        const uint32_t base = (uint32_t)mesh.vertices.size();
        const size_t n = rings.size();
        std::vector<Vec3> p(n * (size_t)(segments + 1));
        for (size_t i = 0; i < n; ++i) {
            const Ring& r = rings[i];
            const float a0 = -kPi * 0.5f + gap[i], a1 = -kPi * 0.5f + 2.0f * kPi - gap[i];
            for (int j = 0; j <= segments; ++j) {
                const float a = a0 + (a1 - a0) * (float)j / (float)segments;
                p[i * (size_t)(segments + 1) + (size_t)j] = {r.cx + (r.rx + inset) * std::cos(a), r.y,
                                                             r.cz + (r.rz + inset) * std::sin(a)};
            }
        }
        for (size_t i = 0; i < n; ++i)
            for (int j = 0; j <= segments; ++j) {
                const Ring& r = rings[i];
                const Vec3& q = p[i * (size_t)(segments + 1) + (size_t)j];
                Vec3 normal = normalize(Vec3{(q.x - r.cx) / std::max(r.rx * r.rx, 1e-6f), 0,
                                             (q.z - r.cz) / std::max(r.rz * r.rz, 1e-6f)});
                if (side == 1) normal = -normal;
                mesh.vertices.push_back({t.point(q), normalize(t.dir(normal)), side == 0 ? outer : inner});
            }
        for (size_t i = 0; i + 1 < n; ++i)
            for (int j = 0; j < segments; ++j) {
                const uint32_t a = base + (uint32_t)(i * (size_t)(segments + 1) + (size_t)j), b = a + 1;
                const uint32_t c = b + (uint32_t)(segments + 1), d = a + (uint32_t)(segments + 1);
                mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
            }
    }
}

// Zweiseitige Hülle (offene Röhre, z. B. Ärmel, Hosenbein): außen die Farbe, innen etwas dunkler
void addSleeve(MeshData& mesh, const Xform& t, std::span<const Ring> rings, const Vec3& outer, const Vec3& inner,
               int segments) {
    addLoft(mesh, t, rings, outer, segments);
    std::vector<Ring> in(rings.begin(), rings.end());
    for (Ring& r : in) {
        r.rx = std::max(0.0f, r.rx - 0.003f);
        r.rz = std::max(0.0f, r.rz - 0.003f);
    }
    const uint32_t vbase = (uint32_t)mesh.vertices.size();
    addLoft(mesh, t, in, inner, segments);
    for (uint32_t v = vbase; v < mesh.vertices.size(); ++v) mesh.vertices[v].normal = -mesh.vertices[v].normal;
}

// Flaches Blatt: von base in Richtung dir, Blattfläche quer dazu entlang across; leicht gewölbt (bend: Spitze
// biegt in Richtung bendDir). Mit Mittelrippe.
void addLeaf(MeshData& mesh, const Vec3& base, const Vec3& dir, const Vec3& across, const Vec3& bendDir, float length,
             float width, float bend, const Vec3& color, const Vec3& rib) {
    const int n = 14;
    const Vec3 d = normalize(dir);
    const std::vector<Vec3> path = bezier(base, base + d * (length * 0.35f), base + d * (length * 0.7f) + bendDir * (bend * 0.4f),
                                          base + d * length + bendDir * bend, n);
    std::vector<float> w(n), th(n);
    std::vector<Vec3> side(n, across), colors(n, color), ribColors(n, rib);
    std::vector<float> rw(n), rth(n);
    for (int i = 0; i < n; ++i) {
        const float t = (float)i / (float)(n - 1);
        // Blattform: schmaler Stiel, breit im ersten Drittel bis zur Mitte, lange Spitze
        w[(size_t)i] = width * std::pow(std::sin(kPi * std::pow(t, 0.75f)), 0.85f);
        th[(size_t)i] = 0.0022f + 0.0015f * (1.0f - t);
        rw[(size_t)i] = t < 0.92f ? 0.0018f * (1.0f - t) + 0.0006f : 0.0f;
        rth[(size_t)i] = th[(size_t)i] + 0.0007f;
    }
    w.back() = th.back() = 0.0f;
    addTube(mesh, path, w, th, side, colors, 16);
    rw.back() = rth.back() = 0.0f;
    addTube(mesh, path, rw, rth, side, ribColors, 6);
}

// Haarsträhne: von der Wurzel über zwei Stützpunkte zur Spitze, flach (quer zu side), zur Spitze dünner
void addStrand(MeshData& mesh, const Vec3& root, const Vec3& c1, const Vec3& c2, const Vec3& tip, const Vec3& side,
               float width, float thick, uint32_t tipColor) {
    const int n = 16;
    const std::vector<Vec3> path = bezier(root, c1, c2, tip, n);
    std::vector<float> w(n), th(n);
    std::vector<Vec3> sides(n, side), colors(n);
    for (int i = 0; i < n; ++i) {
        const float t = (float)i / (float)(n - 1);
        // Büschel statt Stachel: an der Wurzel etwas schmaler, lange voll breit, erst im letzten Drittel spitz
        w[(size_t)i] = width * std::min(1.0f, 0.7f + t * 2.0f) * (1.0f - std::pow(t, 2.4f));
        th[(size_t)i] = thick * (1.0f - std::pow(t, 1.6f));
        colors[(size_t)i] = t < 0.45f ? mixColor(kHairRoot, kHairMid, t / 0.45f, kHair)
                                      : mixColor(kHairMid, tipColor, (t - 0.45f) / 0.55f, kHair);
    }
    w.back() = th.back() = 0.0f;
    addTube(mesh, path, w, th, sides, colors, 14);
}

// ---------------------------------------------------------------------------
// Maße
// ---------------------------------------------------------------------------
constexpr Ring kTorso[] = {
    {0.700f, 0.000f, 0.000f, 0, 0.000f}, {0.706f, 0.070f, 0.055f, 0, 0.000f}, {0.740f, 0.118f, 0.082f, 0, 0.004f},
    {0.800f, 0.132f, 0.088f, 0, 0.006f}, {0.860f, 0.122f, 0.083f, 0, 0.004f}, {0.920f, 0.103f, 0.073f, 0, 0.000f},
    {0.980f, 0.108f, 0.076f, 0, -0.003f}, {1.040f, 0.118f, 0.083f, 0, -0.006f}, {1.090f, 0.123f, 0.084f, 0, -0.006f},
    {1.140f, 0.126f, 0.076f, 0, -0.002f}, {1.175f, 0.110f, 0.064f, 0, 0.002f},  {1.200f, 0.070f, 0.050f, 0, 0.004f},
    {1.215f, 0.035f, 0.035f, 0, 0.005f}, {1.220f, 0.000f, 0.000f, 0, 0.005f},
};
// Kopf, Ursprung unter dem Kinn: großer runder Oberkopf, breite Wangen, spitzes Kinn
constexpr Ring kHead[] = {
    {0.000f, 0.000f, 0.000f, 0, -0.060f}, {0.006f, 0.013f, 0.011f, 0, -0.058f}, {0.020f, 0.031f, 0.029f, 0, -0.049f},
    {0.040f, 0.051f, 0.050f, 0, -0.035f}, {0.065f, 0.067f, 0.069f, 0, -0.021f}, {0.090f, 0.077f, 0.083f, 0, -0.011f},
    {0.115f, 0.083f, 0.092f, 0, -0.004f}, {0.145f, 0.087f, 0.098f, 0, 0.001f},  {0.175f, 0.086f, 0.099f, 0, 0.005f},
    {0.205f, 0.077f, 0.091f, 0, 0.008f},  {0.228f, 0.057f, 0.069f, 0, 0.010f},  {0.243f, 0.029f, 0.037f, 0, 0.011f},
    {0.249f, 0.000f, 0.000f, 0, 0.011f},
};
constexpr float kHeadBase = 1.272f; // m: Kinn über dem Boden

// ---------------------------------------------------------------------------
// Gesicht
// ---------------------------------------------------------------------------
void addFace(MeshData& mesh, const Xform& head) {
    const LoftSurface face{kHead, head};
    for (int s = -1; s <= 1; s += 2) {
        const float sign = (float)s;
        const float ex = 0.0355f * sign, ey = 0.104f; // Augenmitte
        // Weiß, leicht schräg (außen etwas höher)
        addEllipseDecal(mesh, face, ex, ey, 0.0175f, 0.0205f, 0.08f * sign, 0.0006f, toon(kEyeWhite, kFlat));
        // Iris: oben dunkler (Schatten des Lids), unten heller; Pupille; zwei Lichtpunkte
        addEllipseDecal(mesh, face, ex - 0.001f * sign, ey - 0.0015f, 0.0142f, 0.0188f, 0.0f, 0.0010f, toon(kIrisDark, kFlat));
        addEllipseDecal(mesh, face, ex - 0.001f * sign, ey - 0.0042f, 0.0126f, 0.0145f, 0.0f, 0.0012f, toon(kIris, kFlat));
        addEllipseDecal(mesh, face, ex - 0.001f * sign, ey - 0.0085f, 0.0095f, 0.0075f, 0.0f, 0.0014f, toon(kIrisLight, kFlat));
        addEllipseDecal(mesh, face, ex - 0.001f * sign, ey - 0.0005f, 0.0058f, 0.0088f, 0.0f, 0.0016f, toon(kPupil, kFlat));
        addEllipseDecal(mesh, face, ex + 0.0045f * sign, ey + 0.0072f, 0.0042f, 0.0048f, 0.0f, 0.0019f, toon(0xFFFFFF, kFlat));
        addEllipseDecal(mesh, face, ex - 0.0055f * sign, ey - 0.0095f, 0.0019f, 0.0019f, 0.0f, 0.0019f, toon(0xFFFFFF, kFlat));

        // Obere Wimpernlinie: dicker Bogen über dem Auge, außen mit Schwung nach unten
        std::vector<float> xs, ys, ws;
        for (int i = 0; i <= 14; ++i) {
            const float a = kPi * (0.04f + 0.9f * (float)i / 14.0f); // außen -> innen
            const float ang = s > 0 ? a : kPi - a;
            xs.push_back(ex + std::cos(ang) * 0.0188f);
            ys.push_back(ey + std::sin(ang) * 0.0215f + 0.001f);
            const float t = (float)i / 14.0f;
            ws.push_back(0.0016f + 0.0042f * std::sin(kPi * std::min(1.0f, t * 1.4f)) * (1.0f - t * 0.5f));
        }
        xs.insert(xs.begin(), ex + 0.0215f * sign);
        ys.insert(ys.begin(), ey - 0.0005f);
        ws.insert(ws.begin(), 0.0010f);
        addBandDecal(mesh, face, xs, ys, ws, 0.0021f, toon(kLine, kFlat));
        // Untere Wimpern: kurzer, dünner Strich außen
        xs.clear();
        ys.clear();
        ws.clear();
        for (int i = 0; i <= 6; ++i) {
            const float a = -kPi * (0.12f + 0.3f * (float)i / 6.0f);
            const float ang = s > 0 ? a : kPi - a;
            xs.push_back(ex + std::cos(ang) * 0.0182f);
            ys.push_back(ey + std::sin(ang) * 0.0205f);
            ws.push_back(0.0011f * (1.0f - (float)i / 7.0f));
        }
        addBandDecal(mesh, face, xs, ys, ws, 0.0021f, toon(0x6B4432, kFlat));
        // Augenbraue: dünner Bogen (meist unter dem Pony)
        xs.clear();
        ys.clear();
        ws.clear();
        for (int i = 0; i <= 8; ++i) {
            const float t = (float)i / 8.0f;
            xs.push_back((0.018f + 0.034f * t) * sign);
            ys.push_back(0.141f + 0.006f * std::sin(kPi * t) - 0.004f * t);
            ws.push_back(0.0018f * (1.0f - 0.6f * t));
        }
        addBandDecal(mesh, face, xs, ys, ws, 0.0008f, toon(0x6B4432, kFlat));
        // Wangenröte
        addEllipseDecal(mesh, face, 0.049f * sign, 0.074f, 0.0145f, 0.0068f, 0.0f, 0.0005f, toon(kBlush, kFlat), 24, 3);
    }
    // Nase: nur ein kleiner Schatten
    addEllipseDecal(mesh, face, 0.0f, 0.071f, 0.0028f, 0.0018f, 0.0f, 0.0006f, toon(0xE6B39D, kFlat), 12, 2);
    // Offener, fröhlicher Mund: oben gerade mit angehobenen Winkeln, unten rund; Zunge
    std::vector<float> mx, my;
    for (int i = 0; i <= 16; ++i) { // untere Rundung von rechts nach links
        const float a = -kPi * (float)i / 16.0f;
        mx.push_back(std::cos(a) * 0.0155f);
        my.push_back(0.0465f + std::sin(a) * 0.0145f);
    }
    for (int i = 1; i < 8; ++i) { // Oberkante von links nach rechts, Mitte etwas tiefer
        const float t = (float)i / 8.0f;
        mx.push_back(-0.0155f + 0.031f * t);
        my.push_back(0.0475f - 0.0016f * std::sin(kPi * t));
    }
    addShapeDecal(mesh, face, mx, my, 0.0007f, toon(kMouth, kFlat));
    addEllipseDecal(mesh, face, 0.0f, 0.0355f, 0.0092f, 0.0048f, 0.0f, 0.0010f, toon(kTongue, kFlat), 20, 2);
}

// ---------------------------------------------------------------------------
// Haare und Stirnband
// ---------------------------------------------------------------------------
// Haarkappe im Kopfsystem: Ellipsoid etwas größer als der Oberkopf
const Vec3 kScalpCenter{0, 0.148f, 0.006f};
const Vec3 kScalpRadii{0.097f, 0.112f, 0.108f};

// Punkt auf der Kappe: azimut 0 = vorn (-z), π/2 = rechts (+x); elev 0 = Äquator, π/2 = Scheitel
Vec3 scalp(float azimut, float elev, float grow = 1.0f) {
    return kScalpCenter + Vec3{kScalpRadii.x * std::cos(elev) * std::sin(azimut), kScalpRadii.y * std::sin(elev),
                               -kScalpRadii.z * std::cos(elev) * std::cos(azimut)} *
                              grow;
}
Vec3 horizontal(float azimut) { return {std::sin(azimut), 0, -std::cos(azimut)}; }

void addHair(MeshData& mesh, const Xform& head) {
    Random rng(0x5A70u);
    auto H = [&](const Vec3& p) { return head.point(p); };
    auto D = [&](const Vec3& d) { return head.dir(d); };
    auto jitter = [&](float amount) { return (rng.uniform() - 0.5f) * 2.0f * amount; };
    auto tipColor = [&]() { return rng.uniform() < 0.35f ? kHairOlive : kHairTip; };
    const LoftSurface face{kHead, head};

    // Kappe (dunkel: Lücken zwischen Strähnen wirken wie Tiefe)
    addEllipsoid(mesh, head.child(kScalpCenter, rotX(0.38f)), {0, 0, 0}, kScalpRadii * 0.99f, toon(kHairRoot, kHair), 32,
                 14, -0.42f);

    // Pony: Strähnen von oben vorn über die Stirn, stehen etwas ab (Volumen), verschieden lang, teils überkreuzt;
    // eine fällt zwischen die Augen
    constexpr int kBangs = 9;
    for (int i = 0; i < kBangs; ++i) {
        const float u = ((float)i + 0.5f) / (float)kBangs * 2.0f - 1.0f; // -1..1 links..rechts
        const float az = u * 1.0f + jitter(0.06f);
        const Vec3 root = scalp(az, 0.92f + rng.uniform() * 0.2f);
        const float tipX = u * 0.078f + jitter(0.016f);
        float tipY = 0.118f + std::abs(u) * 0.016f + rng.uniform() * 0.02f;
        if (std::abs(u) < 0.1f) tipY = 0.104f;
        const Vec3 tip = face.local(tipX, tipY) + Vec3{0, 0, -0.008f - rng.uniform() * 0.008f};
        const Vec3 c1 = root + Vec3{jitter(0.01f), 0.02f, -0.06f};
        const Vec3 c2 = face.local(tipX * 0.9f, tipY + 0.045f) + Vec3{0, 0, -0.034f};
        addStrand(mesh, H(root), H(c1), H(c2), H(tip), D({1, 0, 0}), 0.024f + rng.uniform() * 0.008f, 0.009f,
                  tipColor());
    }
    // Seitensträhnen vor den Ohren bis über das Kinn, leicht gewellt, Spitzen nach innen bzw. außen
    for (int s = -1; s <= 1; s += 2) {
        const float sign = (float)s;
        for (int k = 0; k < 3; ++k) {
            const float az = sign * (1.0f + 0.25f * (float)k);
            const Vec3 root = scalp(az, 0.6f);
            const Vec3 tip{sign * (0.08f + 0.02f * (float)k), 0.0f + 0.018f * (float)k + jitter(0.01f),
                           -0.03f + 0.022f * (float)k};
            const Vec3 c1 = root + horizontal(az) * 0.045f + Vec3{0, -0.01f, 0};
            const Vec3 c2 = tip + Vec3{sign * (0.03f - 0.03f * (float)(k % 2)), 0.055f, -0.005f};
            addStrand(mesh, H(root), H(c1), H(c2), H(tip), D({0, 0, 1}), 0.026f, 0.01f, tipColor());
        }
    }
    // Seiten und Hinterkopf in mehreren Lagen: breit und wuschelig, Spitzen nach außen und oben geschnippt.
    // Die oberen Lagen stehen weiter ab (Volumen auf Augenhöhe wie im Bild), die unteren reichen in den Nacken
    // Oberste Lage beginnt am Scheitel und legt sich über den Hinterkopf (sonst bliebe dort ein Knubbel)
    for (int row = 0; row < 4; ++row) {
        const int count = 15 - row * 2;
        for (int i = 0; i < count; ++i) {
            const float az = 1.3f + (2.0f * kPi - 2.6f) * ((float)i + 0.5f * (float)(row % 2)) / (float)count + jitter(0.08f);
            const float elev = 0.12f + 0.34f * (float)row + rng.uniform() * 0.08f;
            const Vec3 out = horizontal(az);
            const Vec3 root = scalp(az, elev, 0.98f);
            const float reach = 0.125f + 0.012f * (float)row + rng.uniform() * 0.035f; // m von der Kopfachse
            const float tipY = -0.035f + 0.035f * (float)row + rng.uniform() * 0.04f;
            const float flick = 0.012f + rng.uniform() * 0.025f;
            const Vec3 c1 = root + out * (0.05f + 0.01f * (float)row) + Vec3{0, 0.01f, 0};
            const Vec3 c2 = Vec3{0, tipY + 0.045f, 0.012f} + out * (reach - flick * 0.5f);
            const Vec3 tip = Vec3{0, tipY + flick * 0.7f, 0.012f} + out * (reach + flick * 0.4f) +
                             cross(Vec3{0, 1, 0}, out) * jitter(0.02f);
            const Vec3 side = cross(Vec3{0, 1, 0}, out); // quer um den Kopf
            addStrand(mesh, H(root), H(c1), H(c2), H(tip), D(side), 0.042f + rng.uniform() * 0.014f, 0.013f, tipColor());
        }
    }
    // Abstehende Strähne oben ("Antenne")
    const Vec3 ahogeRoot = scalp(0.3f, 1.35f, 0.98f);
    addStrand(mesh, H(ahogeRoot), H(ahogeRoot + Vec3{0, 0.045f, -0.01f}), H(ahogeRoot + Vec3{0.03f, 0.065f, -0.03f}),
              H(ahogeRoot + Vec3{0.04f, 0.05f, -0.05f}), D({0, 0, 1}), 0.008f, 0.004f, kHairMid);
}

void addHeadband(MeshData& mesh, const Xform& head) {
    // Band in einer leicht nach vorn gekippten Ebene über den Kopf, von Ohr zu Ohr, auf dem Haar
    constexpr int n = 28;
    const float tilt = 0.22f; // rad
    const Vec3 center{0, 0.146f, 0.004f};
    const float rx = 0.111f, ry = 0.122f;
    std::vector<Vec3> path, side;
    std::vector<float> w, th;
    std::vector<Vec3> colors(n, toon(kGreen, kCloth));
    const Vec3 planeNormal = head.dir(Vec3{0, std::sin(tilt), std::cos(tilt)});
    auto bandPoint = [&](float a) {
        const float y = ry * std::sin(a);
        return center + Vec3{rx * std::cos(a), y * std::cos(tilt), -y * std::sin(tilt)};
    };
    for (int i = 0; i < n; ++i) {
        const float a = kPi * (0.1f + 0.8f * (float)i / (float)(n - 1));
        path.push_back(head.point(bandPoint(a)));
        side.push_back(planeNormal);
        w.push_back(i == 0 || i == n - 1 ? 0.004f : 0.0105f);
        th.push_back(i == 0 || i == n - 1 ? 0.002f : 0.0035f);
    }
    addTube(mesh, path, w, th, side, colors, 14);

    // Zwei große Blätter oben wie Ohren, zwei kleine seitlich
    const Vec3 green = toon(kGreen, kCloth), rib = toon(kDarkGreen, kCloth);
    struct LeafSpot {
        float a, length, width, out;
    };
    for (const LeafSpot& spot : {LeafSpot{0.40f, 0.115f, 0.034f, 0.75f}, LeafSpot{0.60f, 0.115f, 0.034f, 0.75f},
                                 LeafSpot{0.30f, 0.065f, 0.02f, 1.25f}, LeafSpot{0.70f, 0.065f, 0.02f, 1.25f}}) {
        const float a = kPi * spot.a;
        const float sign = std::cos(a) > 0 ? 1.0f : -1.0f;
        const Vec3 base = bandPoint(a) + Vec3{0, 0.004f, 0};
        const Vec3 dir = normalize(Vec3{sign * spot.out, 1.0f, 0.15f});
        const Vec3 across = normalize(cross(Vec3{0, 0, -1}, dir));
        addLeaf(mesh, head.point(base), head.dir(dir), head.dir(across), head.dir(Vec3{sign, -0.3f, 0}), spot.length,
                spot.width, 0.025f, green, rib);
    }
}

// Rahmen eines Gliedes: wie parent, aber um pivot (Koordinaten von parent) um die Querachse gedreht (positiv = nach
// vorn, -z). So schwingt alles, was mit diesem Rahmen gebaut wird, um das Gelenk
Xform jointAt(const Xform& parent, const Vec3& pivot, float angle) {
    const Mat3 turn = rotX(angle); // ModelKit: positiv schwingt ein hängender Knochen nach vorn
    return {parent.r * turn, parent.point(pivot) - parent.r * (turn * pivot)};
}

// ---------------------------------------------------------------------------
// Arme und Hände
// ---------------------------------------------------------------------------
void addArm(MeshData& mesh, const Xform& torso, float sign, float swing, float bend) {
    const Vec3 skin = toon(kSkinTone, kSkin), jacket = toon(kDarkBrown, kCloth), lining = toon(kBrown, kCloth);
    const Vec3 glove = toon(kDarkBrown, kCloth), green = toon(kGreen, kCloth);
    const Vec3 shoulder{0.148f * sign, 1.158f, 0.004f};
    const Vec3 upperDir = normalize(Vec3{0.2f * sign, -1.0f, 0.03f});
    const Vec3 elbow = shoulder + upperDir * 0.245f;
    const Vec3 lowerDir = normalize(Vec3{0.1f * sign, -1.0f, -0.16f});
    const Vec3 wrist = elbow + lowerDir * 0.222f;
    const Vec3 handDir = normalize(Vec3{0.03f * sign, -1.0f, -0.08f});
    // Oberarm schwingt in der Schulter, Unterarm und Hand dazu im Ellbogen
    const Xform body = jointAt(torso, shoulder, swing), lower = jointAt(body, elbow, bend);

    const Xform upperArm = frameAlong(body.point(shoulder), body.dir(upperDir), body.dir({1, 0, 0}));
    const Xform forearm = frameAlong(lower.point(elbow), lower.dir(lowerDir), lower.dir({1, 0, 0}));
    constexpr Ring kUpper[] = {{-0.02f, 0.0f, 0.0f},     {-0.012f, 0.026f, 0.026f}, {0.02f, 0.035f, 0.034f},
                               {0.10f, 0.032f, 0.031f},  {0.20f, 0.028f, 0.027f},   {0.245f, 0.026f, 0.025f},
                               {0.255f, 0.0f, 0.0f}};
    constexpr Ring kLower[] = {{-0.012f, 0.0f, 0.0f},    {-0.004f, 0.025f, 0.024f}, {0.05f, 0.028f, 0.026f},
                               {0.13f, 0.024f, 0.022f},  {0.20f, 0.019f, 0.016f},   {0.222f, 0.018f, 0.0155f},
                               {0.232f, 0.0f, 0.0f}};
    addLoft(mesh, upperArm, kUpper, skin, 28);
    addLoft(mesh, forearm, kLower, skin, 28);

    // Kurzer, weiter Ärmel der Jacke mit grünem Saum
    constexpr Ring kSleeve[] = {{-0.035f, 0.044f, 0.047f}, {0.03f, 0.047f, 0.048f}, {0.10f, 0.051f, 0.051f},
                                {0.150f, 0.055f, 0.055f}};
    addSleeve(mesh, upperArm, kSleeve, jacket, lining, 32);
    constexpr Ring kHem[] = {{0.140f, 0.056f, 0.056f}, {0.158f, 0.059f, 0.059f}};
    addSleeve(mesh, upperArm, kHem, green, toon(kDarkGreen, kCloth), 32);
    addEllipsoid(mesh, torso.child({0.142f * sign, 1.152f, 0.004f}), {0, 0, 0}, {0.046f, 0.036f, 0.048f}, jacket, 24, 10);
    // Blattflicken außen am Ärmel
    const Vec3 outward = body.dir(normalize(Vec3{sign, 0, 0.1f}));
    addLeaf(mesh, upperArm.point({0.052f * sign, 0.03f, 0}) + outward * 0.01f, upperArm.dir({0, 1, 0}),
            body.dir({0, 0, -1}), outward, 0.07f, 0.02f, 0.006f, green, toon(kDarkGreen, kCloth));

    // Hand: Handfläche zum Oberschenkel, Finger leicht gekrümmt; fingerloser Handschuh mit Stulpe
    const Xform hand = frameAlong(lower.point(wrist), lower.dir(handDir), lower.dir({1, 0, 0}));
    constexpr Ring kPalm[] = {{-0.01f, 0.0f, 0.0f},      {0.0f, 0.016f, 0.02f},   {0.02f, 0.012f, 0.029f},
                              {0.055f, 0.0115f, 0.031f}, {0.078f, 0.011f, 0.03f}, {0.088f, 0.0f, 0.0f}};
    addLoft(mesh, hand, grown(kPalm, 0.0015f), glove, 24);
    constexpr Ring kCuff[] = {{-0.012f, 0.021f, 0.024f}, {0.012f, 0.021f, 0.025f}};
    addSleeve(mesh, hand, kCuff, toon(kBrown, kCloth), glove, 24);
    // Finger: Länge je Finger (Zeige- bis kleiner Finger), am Ansatz im Handschuh
    const float fingerZ[4] = {-0.021f, -0.007f, 0.007f, 0.02f};
    const float fingerLen[4] = {0.052f, 0.058f, 0.055f, 0.044f};
    for (int f = 0; f < 4; ++f) {
        const Vec3 start = hand.point({0, 0.076f, fingerZ[f]});
        const Vec3 d0 = hand.dir({0, 1, 0}), curl = hand.dir({-sign * 1.0f, 0, 0}); // zur Handfläche hin
        const float len = fingerLen[f];
        const std::vector<Vec3> path = bezier(start, start + d0 * (len * 0.4f), start + d0 * (len * 0.75f) + curl * (len * 0.2f),
                                              start + d0 * (len * 0.85f) + curl * (len * 0.45f), 10);
        std::vector<float> r(10), th(10);
        std::vector<Vec3> sides(10, hand.dir({0, 0, 1})), colors(10);
        for (int i = 0; i < 10; ++i) {
            const float t = (float)i / 9.0f;
            r[(size_t)i] = (0.0078f - 0.0018f * t) * (i == 9 ? 0.0f : 1.0f);
            th[(size_t)i] = r[(size_t)i] * 0.92f;
            colors[(size_t)i] = t < 0.38f ? glove : skin;
        }
        r[8] *= 0.75f;
        th[8] *= 0.75f;
        addTube(mesh, path, r, th, sides, colors, 12);
    }
    // Daumen: nach vorn unten, zur Handfläche gedreht
    {
        const Vec3 start = hand.point({-sign * 0.006f, 0.022f, -0.026f});
        const Vec3 d = normalize(hand.dir({-sign * 0.35f, 1.0f, -0.55f}));
        const std::vector<Vec3> path = bezier(start, start + d * 0.018f, start + d * 0.034f, start + d * 0.046f, 8);
        std::vector<float> r(8), th(8);
        std::vector<Vec3> sides(8, hand.dir({1, 0, 0})), colors(8);
        for (int i = 0; i < 8; ++i) {
            const float t = (float)i / 7.0f;
            r[(size_t)i] = i == 7 ? 0.0f : 0.0092f - 0.002f * t;
            th[(size_t)i] = r[(size_t)i] * 0.9f;
            colors[(size_t)i] = t < 0.5f ? glove : skin;
        }
        addTube(mesh, path, r, th, sides, colors, 12);
    }
}

// ---------------------------------------------------------------------------
// Beine und Schuhe
// ---------------------------------------------------------------------------
void addLeg(MeshData& mesh, const Xform& torso, float sign, float swing, float bend) {
    const Vec3 skin = toon(kSkinTone, kSkin), shorts = toon(kDarkBrown, kCloth), green = toon(kGreen, kCloth);
    const Vec3 brown = toon(kBrown, kCloth), dark = toon(kDarkBrown, kCloth), cream = toon(kCream, kCloth);
    const Vec3 hip{0.07f * sign, 0.775f, 0.004f};
    const Vec3 knee{0.068f * sign, 0.425f, -0.004f};
    const Vec3 ankle{0.064f * sign, 0.078f, 0.012f};
    // Oberschenkel schwingt in der Hüfte, Unterschenkel und Schuh dazu im Knie (nach hinten gebeugt)
    const Xform body = jointAt(torso, hip, swing), foot = jointAt(body, knee, -bend);
    const Xform thigh = frameAlong(body.point(hip), body.dir(knee - hip), body.dir({1, 0, 0}));
    const Xform shin = frameAlong(foot.point(knee), foot.dir(ankle - knee), foot.dir({1, 0, 0}));
    const float thighLen = length(knee - hip), shinLen = length(ankle - knee);
    const Ring kThigh[] = {{-0.03f, 0.0f, 0.0f},         {-0.02f, 0.05f, 0.052f},       {0.03f, 0.064f, 0.066f},
                           {0.12f, 0.058f, 0.06f},        {0.24f, 0.048f, 0.05f},        {thighLen - 0.01f, 0.041f, 0.043f},
                           {thighLen + 0.012f, 0.0f, 0.0f}};
    addLoft(mesh, thigh, kThigh, skin, 32);
    const Ring kShin[] = {{-0.012f, 0.0f, 0.0f},          {-0.004f, 0.04f, 0.042f},
                          {0.07f, 0.044f, 0.046f, 0, 0.006f}, {0.15f, 0.04f, 0.042f, 0, 0.005f},
                          {0.24f, 0.03f, 0.031f},          {shinLen - 0.01f, 0.025f, 0.026f},
                          {shinLen + 0.012f, 0.0f, 0.0f}};
    addLoft(mesh, shin, kShin, skin, 32);
    addEllipsoid(mesh, body.child(knee), {0, 0, 0}, {0.042f, 0.046f, 0.044f}, skin, 24, 10);

    // Hosenbein: weit, kurz, mit grünem Blattflicken außen
    constexpr Ring kLeg[] = {{-0.06f, 0.084f, 0.085f}, {0.02f, 0.083f, 0.084f}, {0.09f, 0.086f, 0.087f},
                             {0.13f, 0.089f, 0.09f}};
    addSleeve(mesh, thigh, kLeg, shorts, brown, 36);
    const Vec3 outward = body.dir({sign, 0, 0});
    addLeaf(mesh, thigh.point({0.088f * sign, 0.11f, 0}) + outward * 0.004f, body.dir({0, 1, 0.1f}),
            body.dir({0, 0, -1}), outward, 0.085f, 0.026f, 0.008f, green, toon(kDarkGreen, kCloth));

    // Stulpe über dem Knöchel: gerafft (wellige Querschnitte), oben braun umgeschlagen, darunter grün
    std::vector<Ring> warmer;
    std::vector<Vec3> warmerColors;
    for (int i = 0; i <= 12; ++i) {
        const float y = shinLen - 0.105f + 0.11f * (float)i / 12.0f;
        const Ring base = ringAt(kShin, std::min(y, shinLen - 0.01f));
        const float bump = 0.006f + 0.004f * std::cos((float)i * 1.9f);
        warmer.push_back({y, base.rx + bump, base.rz + bump, base.cx, base.cz});
        warmerColors.push_back(i < 4 ? brown : green);
    }
    addLoft(mesh, shin, warmer, warmerColors, 32);

    // Sneaker: klobig, Sohle cremefarben, Kappe und Ferse braun, Schnürung
    const Xform shoe = foot.child({ankle.x, 0, ankle.z + 0.005f}, rotY(0.1f * sign) * rotX(-kPi * 0.5f)); // y vorn, z oben
    constexpr Ring kUpperShoe[] = {
        {-0.088f, 0.0f, 0.0f, 0, 0.052f},   {-0.084f, 0.03f, 0.036f, 0, 0.052f}, {-0.06f, 0.043f, 0.05f, 0, 0.056f},
        {-0.02f, 0.047f, 0.056f, 0, 0.056f}, {0.03f, 0.049f, 0.046f, 0, 0.046f}, {0.08f, 0.049f, 0.037f, 0, 0.037f},
        {0.125f, 0.044f, 0.029f, 0, 0.031f}, {0.158f, 0.033f, 0.021f, 0, 0.028f}, {0.17f, 0.0f, 0.0f, 0, 0.028f},
    };
    addLoft(mesh, shoe, kUpperShoe, green, 32);
    std::vector<Ring> sole = grown(kUpperShoe, 0.006f, 1.04f);
    for (Ring& r : sole) {
        r.rz = std::min(r.rz, 0.0125f);
        r.cz = 0.0125f;
    }
    addLoft(mesh, shoe, sole, cream, 32);
    // Kappe vorne und Fersenkappe in Braun (etwas größer, nur der jeweilige Abschnitt)
    std::vector<Ring> toe, heel;
    for (const Ring& r : kUpperShoe) {
        Ring g = r;
        if (g.rx > 0) {
            g.rx += 0.0025f;
            g.rz += 0.0025f;
        }
        if (r.y >= 0.085f) toe.push_back(g);
        if (r.y <= -0.035f) heel.push_back(g);
    }
    toe.insert(toe.begin(), ringAt(kUpperShoe, 0.085f));
    toe.front().rx += 0.0025f;
    toe.front().rz += 0.0025f;
    addLoft(mesh, shoe, toe, brown, 32);
    heel.push_back(ringAt(kUpperShoe, -0.035f));
    heel.back().rx += 0.0025f;
    heel.back().rz += 0.0025f;
    addLoft(mesh, shoe, heel, brown, 32);
    // Schaft oben (High-Top) und Schnürung
    constexpr Ring kCollar[] = {{0.07f, 0.0f, 0.0f}, {0.075f, 0.037f, 0.04f}, {0.115f, 0.035f, 0.037f}};
    addLoft(mesh, foot.child({ankle.x, 0, ankle.z}), kCollar, dark, 28);
    for (int k = 0; k < 4; ++k) {
        const float y = -0.005f + 0.024f * (float)k;
        const Ring r = ringAt(kUpperShoe, y);
        addBox(mesh, shoe.child({0, y, r.cz + r.rz - 0.001f}, rotX(0.25f)), {-0.022f, -0.004f, -0.002f},
               {0.022f, 0.004f, 0.003f}, toon(kCream, kCloth));
    }
}

// ---------------------------------------------------------------------------
// Rumpf: Shirt, Jacke, Kapuze, Hose, Gürtel
// ---------------------------------------------------------------------------
void addTorso(MeshData& mesh, const Xform& body) {
    const Vec3 cream = toon(kCream, kCloth), skin = toon(kSkinTone, kSkin), green = toon(kGreen, kCloth);
    const Vec3 jacket = toon(kDarkBrown, kCloth), lining = toon(kBrown, kCloth), shorts = toon(kDarkBrown, kCloth);
    const Vec3 darkGreen = toon(kDarkGreen, kCloth);

    addLoft(mesh, body, kTorso, cream, 48);
    constexpr Ring kNeck[] = {{1.16f, 0.034f, 0.033f, 0, 0.006f}, {1.24f, 0.031f, 0.030f, 0, 0.008f},
                              {1.30f, 0.030f, 0.030f, 0, 0.010f}};
    addLoft(mesh, body, kNeck, skin, 28);
    // V-Ausschnitt: Haut auf der Vorderseite des Shirts
    const LoftSurface chest{kTorso, body};
    const float vx[] = {-0.038f, 0.0f, 0.038f, 0.02f, -0.02f};
    const float vy[] = {1.205f, 1.135f, 1.205f, 1.214f, 1.214f};
    addShapeDecal(mesh, chest, vx, vy, 0.0008f, skin, 4);

    // Hose: über dem Becken bis zur Taille
    constexpr Ring kShorts[] = {{0.695f, 0.0f, 0.0f, 0, 0.0f},    {0.700f, 0.075f, 0.06f, 0, 0.0f},
                                {0.735f, 0.125f, 0.088f, 0, 0.004f}, {0.800f, 0.140f, 0.095f, 0, 0.006f},
                                {0.860f, 0.131f, 0.090f, 0, 0.004f}, {0.925f, 0.112f, 0.081f, 0, 0.0f},
                                {0.950f, 0.110f, 0.080f, 0, -0.001f}};
    addLoft(mesh, body, kShorts, shorts, 48);
    // Gürtel mit Schnalle
    constexpr Ring kBelt[] = {{0.912f, 0.118f, 0.087f, 0, 0.0f}, {0.948f, 0.115f, 0.086f, 0, -0.001f}};
    addLoft(mesh, body, kBelt, green, 48);
    const Xform buckle = body.child({0.0f, 0.93f, -0.087f - 0.002f});
    addBox(mesh, buckle, {-0.024f, -0.017f, -0.004f}, {0.024f, -0.011f, 0.002f}, toon(0x7E9246, kGloss));
    addBox(mesh, buckle, {-0.024f, 0.011f, -0.004f}, {0.024f, 0.017f, 0.002f}, toon(0x7E9246, kGloss));
    addBox(mesh, buckle, {-0.024f, -0.017f, -0.004f}, {-0.018f, 0.017f, 0.002f}, toon(0x7E9246, kGloss));
    addBox(mesh, buckle, {0.018f, -0.017f, -0.004f}, {0.024f, 0.017f, 0.002f}, toon(0x7E9246, kGloss));
    // Große Blätter an den Hüften, vom Gürtel herab
    for (int s = -1; s <= 1; s += 2) {
        const float sign = (float)s;
        const Vec3 base = body.point({0.112f * sign, 0.935f, -0.03f});
        addLeaf(mesh, base, body.dir(normalize(Vec3{0.25f * sign, -1.0f, -0.35f})), body.dir(normalize(Vec3{0.3f, 0, sign})),
                body.dir({sign, 0, -0.4f}), 0.17f, 0.045f, 0.03f, green, darkGreen);
    }

    // Jacke: kurz (endet über dem Gürtel), vorne offen – oben schmal um den Hals, nach unten weiter offen
    std::vector<Ring> jacketRings;
    std::vector<float> gap;
    for (int i = 0; i <= 16; ++i) {
        const float y = 0.985f + (1.205f - 0.985f) * (float)i / 16.0f;
        Ring r = ringAt(kTorso, y);
        const float infl = 0.012f + 0.005f * (1.0f - (float)i / 16.0f); // unten etwas weiter
        r.rx += infl;
        r.rz += infl;
        if (y > 1.16f) r.rx = std::max(r.rx, 0.128f - (y - 1.16f) * 1.4f); // Schultern: Ärmel setzen an
        jacketRings.push_back(r);
        gap.push_back(0.62f - 0.32f * (float)i / 16.0f);
    }
    addOpenShell(mesh, body, jacketRings, gap, jacket, lining, 0.004f, 56);
    // Grüner Saum unten und an der Öffnung
    {
        Ring lo = jacketRings[0], hi = jacketRings[1];
        lo.rx += 0.003f;
        lo.rz += 0.003f;
        hi.rx += 0.003f;
        hi.rz += 0.003f;
        hi.y = lo.y + 0.018f;
        const Ring hem[] = {lo, hi};
        const float hemGap[] = {gap[0] - 0.02f, gap[0] - 0.02f};
        addOpenShell(mesh, body, hem, hemGap, green, darkGreen, 0.004f, 56);
    }
    // Grüne Blattflicken vorne auf der Jacke
    for (int s = -1; s <= 1; s += 2) {
        const float sign = (float)s;
        const LoftSurface jacketFront{jacketRings, body, 0.0015f};
        Vec3 p, n;
        jacketFront.at(0.075f * sign, 1.03f, 0.0f, p, n);
        addLeaf(mesh, p, body.dir(normalize(Vec3{-0.4f * sign, 1.0f, 0})), body.dir(normalize(Vec3{1.0f, 0.4f * sign, 0})),
                n, 0.075f, 0.022f, 0.004f, green, darkGreen);
        jacketFront.at(0.09f * sign, 1.12f, 0.0f, p, n);
        addLeaf(mesh, p, body.dir(normalize(Vec3{0.5f * sign, 0.8f, 0})), body.dir(normalize(Vec3{0.8f, -0.5f * sign, 0})),
                n, 0.05f, 0.016f, 0.004f, green, darkGreen);
    }

    // Kapuze: dicker grüner Kragen um den Hals (vorn links über hinten nach vorn rechts), hinten höher und dicker;
    // dahinter der zusammengefallene Kapuzenbeutel
    constexpr int n = 28;
    std::vector<Vec3> path, side, colors(n, green);
    std::vector<float> w, th;
    for (int i = 0; i < n; ++i) {
        const float t = (float)i / (float)(n - 1);
        const float phi = -0.28f * kPi - 1.44f * kPi * t; // 0 = vorn, ±π = hinten
        const float back = 0.5f - 0.5f * std::cos(phi);   // 0 vorn .. 1 hinten
        path.push_back(body.point({std::sin(phi) * 0.098f, 1.178f + 0.03f * back, -std::cos(phi) * 0.088f + 0.012f}));
        side.push_back(body.dir({0, 1, 0}));
        const float ends = std::sin(kPi * t);
        w.push_back((0.018f + 0.022f * back) * std::pow(ends, 0.35f) + 0.004f);
        th.push_back((0.016f + 0.014f * back) * std::pow(ends, 0.35f) + 0.003f);
    }
    addTube(mesh, path, w, th, side, colors, 24);
    addEllipsoid(mesh, body.child({0, 1.16f, 0.092f}, rotX(-0.3f)), {0, 0, 0}, {0.095f, 0.07f, 0.045f}, green, 32, 12);
    addEllipsoid(mesh, body.child({0, 1.185f, 0.1f}, rotX(-0.3f)), {0, 0, -0.01f}, {0.055f, 0.035f, 0.035f}, darkGreen, 24,
                 8);
}

} // namespace

void appendSproutModel(MeshData& mesh, const Vec3& feet, float yaw, const SproutPose& pose) {
    const size_t firstIndex = mesh.indices.size();
    const Xform body{rotY(yaw) * rotX(-pose.lean), feet + Vec3{0, pose.lift, 0}};
    // Kopf leicht geneigt (freundlich)
    const Xform head = body.child({0, kHeadBase, -0.006f}, rotZ(0.05f) * rotX(-0.04f));

    addTorso(mesh, body);
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.0f : 1.0f;
        addArm(mesh, body, sign, pose.arm[side], pose.elbow[side]);
        addLeg(mesh, body, sign, pose.leg[side], pose.knee[side]);
    }
    addLoft(mesh, head, kHead, toon(kSkinTone, kSkin), 48);
    for (int s = -1; s <= 1; s += 2) // Ohren (meist unter dem Haar)
        addEllipsoid(mesh, head, {0.083f * (float)s, 0.098f, 0.014f}, {0.011f, 0.021f, 0.015f}, toon(kSkinTone, kSkin), 16, 8);
    addHair(mesh, head);
    addHeadband(mesh, head);

    // Einheitlich wickeln (Culling), dann die Umriss-Hülle für alles bis hierher
    orientWinding(mesh, firstIndex);
    appendOutlineHull(mesh, firstIndex, outlineOf);

    // Aufgemaltes zuletzt: ohne Umriss
    const size_t decals = mesh.indices.size();
    addFace(mesh, head);
    orientWinding(mesh, decals);
}

SproutPose sproutPoseFrom(const PlayerAnimation& a) {
    SproutPose p;
    const float ground = a.move * (1.0f - a.air); // läuft am Boden
    for (int side = 0; side < 2; ++side) {
        const float s = std::sin(a.phase + (side == 0 ? 0.0f : kPi)); // die Beine gegengleich
        const float lift = std::max(0.0f, std::cos(a.phase + (side == 0 ? 0.0f : kPi))); // Bein schwingt gerade vor
        p.leg[side] = 0.55f * s * ground;
        p.knee[side] = (0.15f + 0.85f * lift) * ground;
        p.arm[side] = -0.5f * s * ground;       // Arme gegen die Beine
        p.elbow[side] = 0.25f + 0.45f * ground; // beim Laufen angewinkelt
    }
    // Sprung: das vordere Knie hoch, das andere Bein gestreckt nach hinten, Arme seitlich hoch
    p.leg[0] += 0.9f * a.air;
    p.knee[0] += 1.2f * a.air;
    p.leg[1] -= 0.35f * a.air;
    p.knee[1] += 0.3f * a.air;
    p.arm[0] += 0.9f * a.air;
    p.arm[1] += 1.3f * a.air;
    p.elbow[0] += 0.3f * a.air;
    p.lean = 0.14f * ground + 0.06f * a.air;
    p.lift = std::abs(std::sin(a.phase)) * 0.04f * ground;
    // Atmen im Stehen
    p.arm[0] += 0.03f * std::sin(a.time * 1.7f) * (1.0f - a.move);
    p.arm[1] += 0.03f * std::sin(a.time * 1.7f + 0.6f) * (1.0f - a.move);
    return p;
}

void appendSproutFigure(MeshData& toon, const Vec3& feet, float yaw, const PlayerAnimation& animation) {
    appendSproutModel(toon, feet, yaw, sproutPoseFrom(animation));
}
