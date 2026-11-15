#pragma once

#include <algorithm>
#include <cmath>
#include <span>
#include <vector>

#include "math/Math.h"
#include "renderer/MeshData.h"

// Baukasten für prozedurale Modelle (Figuren in PlayerModel.cpp, Anime-Figur in SproutModel.cpp): Rahmen und
// Drehungen, "Lofts" (Folge elliptischer Querschnitte entlang einer Achse), Ellipsoide, Quader, Röhren entlang
// Kurven, dazu das Nacharbeiten für gecullte Toon-Meshes (einheitliche Wicklung, Umriss-Hülle).
// Farben werden fertig kodiert übergeben (Material im Rotkanal, je nach Shader).
namespace modelkit {

// ---------------------------------------------------------------------------
// Transformationen
// ---------------------------------------------------------------------------
struct Mat3 {
    Vec3 x{1, 0, 0}, y{0, 1, 0}, z{0, 0, 1}; // Spalten

    Vec3 operator*(const Vec3& v) const { return x * v.x + y * v.y + z * v.z; }
    Mat3 operator*(const Mat3& o) const { return {*this * o.x, *this * o.y, *this * o.z}; }
};

// Drehung um x: positiver Winkel schwingt das untere Ende eines hängenden Knochens nach vorne (-z)
inline Mat3 rotX(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{1, 0, 0}, {0, c, s}, {0, -s, c}};
}
// Drehung um y wie die Blickrichtung (yaw)
inline Mat3 rotY(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{c, 0, s}, {0, 1, 0}, {-s, 0, c}};
}
// Drehung um z: positiver Winkel schwingt das untere Ende nach rechts (+x)
inline Mat3 rotZ(float a) {
    float c = std::cos(a), s = std::sin(a);
    return {{c, s, 0}, {-s, c, 0}, {0, 0, 1}};
}
// Streckung je Achse (Körperbau der Rassen). Nur mild verwenden: Normalen werden einfach mitgestreckt und
// neu normiert, das ist bei Faktoren nahe 1 nicht vom exakten Ergebnis zu unterscheiden.
inline Mat3 scaled(const Vec3& s) { return {{s.x, 0, 0}, {0, s.y, 0}, {0, 0, s.z}}; }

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
inline Ring ringAt(std::span<const Ring> rings, float y) {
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
inline void addLoft(MeshData& mesh, const Xform& t, std::span<const Ring> rings, std::span<const Vec3> colors, int segments) {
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

inline void addLoft(MeshData& mesh, const Xform& t, std::span<const Ring> rings, const Vec3& color, int segments = 12) {
    std::vector<Vec3> colors(rings.size(), color);
    addLoft(mesh, t, rings, colors, segments);
}

// Körperteil mit zwei Farbzonen, getrennt bei ySplit (Querschnitte von oben nach unten):
// oben z. B. Ärmel (um lip dicker, mit sichtbarer Kante), unten Haut
inline void addSplitLoft(MeshData& mesh, const Xform& t, std::span<const Ring> rings, float ySplit, const Vec3& above,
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
inline void addShell(MeshData& mesh, const Xform& t, std::span<const Ring> body, float yLow, float yHigh, float inflate,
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
inline void addEllipsoid(MeshData& mesh, const Xform& t, const Vec3& center, const Vec3& radii, const Vec3& color,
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
inline void addBox(MeshData& mesh, const Xform& t, const Vec3& lo, const Vec3& hi, const Vec3& color) {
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
inline void addHexa(MeshData& mesh, const Xform& t, const Vec3 (&c)[8], const Vec3& color) {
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
inline Xform frameAlong(const Vec3& origin, const Vec3& dir, const Vec3& side) {
    const Vec3 y = normalize(dir);
    Vec3 x = side - y * dot(side, y);
    x = length(x) < 1e-4f ? Vec3{1, 0, 0} : normalize(x);
    return {{x, y, cross(x, y)}, origin};
}

// Querschnitte um margin vergrößert und um dy/dz verschoben (Schuhe über dem Fuß usw.)
inline std::vector<Ring> grown(std::span<const Ring> rings, float margin, float lengthScale = 1.0f, float dz = 0.0f) {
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

// ---------------------------------------------------------------------------
// Kurven und Röhren (ModelKit.cpp)
// ---------------------------------------------------------------------------
// Kubische Bézierkurve mit count Punkten (einschließlich Anfang und Ende)
std::vector<Vec3> bezier(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, int count);

// Röhre entlang path mit elliptischem Querschnitt: Halbachse width[i] quer (Richtung side, senkrecht zur Kurve
// gemacht), thickness[i] in der dritten Richtung. Breite 0 schließt das Ende spitz. colors: je Punkt.
// Für Haarsträhnen (flach), Bänder und Blätter (sehr flach) und runde Finger (beide gleich).
void addTube(MeshData& mesh, std::span<const Vec3> path, std::span<const float> width, std::span<const float> thickness,
             std::span<const Vec3> side, std::span<const Vec3> colors, int segments);

// ---------------------------------------------------------------------------
// Nacharbeiten für Meshes mit Rückseiten-Culling (toon.vert/toon.frag)
// ---------------------------------------------------------------------------
// Dreiecke ab firstIndex so wickeln, dass ihre Vorderseite in Richtung der Vertexnormalen zeigt (die Lofts sind je
// nach Laufrichtung der Querschnitte mal so, mal so gewickelt – ohne Culling war das egal)
void orientWinding(MeshData& mesh, size_t firstIndex = 0);
// Umrisslinie als "Inverted Hull": Kopie der Dreiecke ab firstIndex mit umgekehrter Wicklung, Farbe outlineColor(c)
// je Vertex (c = bisherige Farbe). toon.vert schiebt sie entlang der Normalen nach außen; mit Culling bleibt von der
// Kopie nur der Rand um die Silhouette sichtbar.
template <class ColorFn>
void appendOutlineHull(MeshData& mesh, size_t firstIndex, ColorFn outlineColor) {
    const size_t indexEnd = mesh.indices.size();
    std::vector<uint32_t> remap(mesh.vertices.size(), UINT32_MAX);
    for (size_t i = firstIndex; i + 2 < indexEnd; i += 3) {
        uint32_t tri[3];
        for (int k = 0; k < 3; ++k) {
            const uint32_t v = mesh.indices[i + (size_t)k];
            if (remap[v] == UINT32_MAX) {
                remap[v] = (uint32_t)mesh.vertices.size();
                Vertex copy = mesh.vertices[v];
                copy.color = outlineColor(copy.color);
                mesh.vertices.push_back(copy);
            }
            tri[k] = remap[v];
        }
        mesh.indices.insert(mesh.indices.end(), {tri[0], tri[2], tri[1]});
    }
}

// Treffer-Aufleuchten: alle Vertices ab first kurz im Material "Glühen" (8, character.frag) und zum Weiß hin – leuchtet
// so auch nachts und im Schatten. Farbe im Rotkanal kodiert wie überall: Farbe + 2 * Material
constexpr float kHitFlashSeconds = 0.1f;
void flashVertices(MeshData& mesh, size_t first);

} // namespace modelkit
