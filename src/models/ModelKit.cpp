#include "models/ModelKit.h"

namespace modelkit {

std::vector<Vec3> bezier(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, int count) {
    std::vector<Vec3> out;
    for (int i = 0; i < count; ++i) {
        const float t = (float)i / (float)std::max(1, count - 1), u = 1.0f - t;
        out.push_back(p0 * (u * u * u) + p1 * (3 * u * u * t) + p2 * (3 * u * t * t) + p3 * (t * t * t));
    }
    return out;
}

void addTube(MeshData& mesh, std::span<const Vec3> path, std::span<const float> width, std::span<const float> thickness,
             std::span<const Vec3> side, std::span<const Vec3> colors, int segments) {
    const size_t n = path.size();
    if (n < 2) return;
    // Querschnitte: Richtung entlang der Kurve, quer (side ohne Anteil entlang der Kurve), dritte Richtung
    std::vector<Vec3> across(n), up(n);
    for (size_t i = 0; i < n; ++i) {
        const Vec3 tangent = normalize(path[std::min(i + 1, n - 1)] - path[i > 0 ? i - 1 : 0]);
        Vec3 a = side[i] - tangent * dot(side[i], tangent);
        if (length(a) < 1e-5f) a = std::abs(tangent.y) < 0.9f ? cross(tangent, Vec3{0, 1, 0}) : Vec3{1, 0, 0};
        across[i] = normalize(a);
        up[i] = cross(tangent, across[i]);
    }
    std::vector<Vec3> p(n * (size_t)segments);
    for (size_t i = 0; i < n; ++i)
        for (int j = 0; j < segments; ++j) {
            const float ang = 2.0f * kPi * (float)j / (float)segments;
            p[i * (size_t)segments + (size_t)j] =
                path[i] + across[i] * (width[i] * std::cos(ang)) + up[i] * (thickness[i] * std::sin(ang));
        }
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (size_t i = 0; i < n; ++i) {
        const size_t i0 = i > 0 ? i - 1 : 0, i1 = std::min(i + 1, n - 1);
        for (int j = 0; j < segments; ++j) {
            const size_t k = i * (size_t)segments + (size_t)j;
            Vec3 normal;
            if (width[i] <= 1e-6f && thickness[i] <= 1e-6f) {
                normal = normalize(path[i] - path[i == 0 ? 1 : i - 1]); // Spitze: entlang der Kurve nach außen
            } else {
                // Normale der Ellipse im Querschnitt, leicht entlang der Kurve geneigt, wo sich die Breite ändert
                const float ang = 2.0f * kPi * (float)j / (float)segments;
                const float w = std::max(width[i], 1e-5f), h = std::max(thickness[i], 1e-5f);
                normal = normalize(across[i] * (std::cos(ang) / w) + up[i] * (std::sin(ang) / h));
                const Vec3 along = p[i1 * (size_t)segments + (size_t)j] - p[i0 * (size_t)segments + (size_t)j];
                const Vec3 around = p[i * (size_t)segments + (size_t)((j + 1) % segments)] -
                                    p[i * (size_t)segments + (size_t)((j + segments - 1) % segments)];
                Vec3 surface = cross(along, around);
                if (length(surface) > 1e-9f) {
                    surface = normalize(surface);
                    if (dot(surface, normal) < 0) surface = -surface;
                    normal = normalize(normal + surface);
                }
            }
            mesh.vertices.push_back({p[k], normal, colors[i]});
        }
    }
    for (size_t i = 0; i + 1 < n; ++i)
        for (int j = 0; j < segments; ++j) {
            const uint32_t a = base + (uint32_t)(i * (size_t)segments + (size_t)j);
            const uint32_t b = base + (uint32_t)(i * (size_t)segments + (size_t)((j + 1) % segments));
            const uint32_t c = b + (uint32_t)segments, d = a + (uint32_t)segments;
            mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
        }
}

void orientWinding(MeshData& mesh, size_t firstIndex) {
    for (size_t i = firstIndex; i + 2 < mesh.indices.size(); i += 3) {
        const Vertex& a = mesh.vertices[mesh.indices[i]];
        const Vertex& b = mesh.vertices[mesh.indices[i + 1]];
        const Vertex& c = mesh.vertices[mesh.indices[i + 2]];
        const Vec3 face = cross(b.position - a.position, c.position - a.position);
        // Vorderseite (gegen den Uhrzeigersinn im Bild) = Dreiecksnormale nach außen, wie die Vertexnormalen
        if (dot(face, a.normal + b.normal + c.normal) < 0) std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
    }
}

void flashVertices(MeshData& mesh, size_t first) {
    constexpr float kGlowMaterial = 8.0f;
    for (size_t v = first; v < mesh.vertices.size(); ++v) {
        Vec3& c = mesh.vertices[v].color;
        const float material = std::floor(c.x / 2.0f);
        const Vec3 base{c.x - 2.0f * material, c.y, c.z};
        // Halb zum warmen Weiß, etwas gedämpft: klar ein Aufblitzen, aber nicht grell (die Fläche ist unbeleuchtet)
        const Vec3 lit = (base + (Vec3{1.0f, 0.93f, 0.8f} - base) * 0.5f) * 0.75f;
        c = {lit.x + 2.0f * kGlowMaterial, lit.y, lit.z};
    }
}

} // namespace modelkit
