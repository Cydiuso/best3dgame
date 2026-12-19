#pragma once

#include <cstdint>

#include "math/Math.h"

// Nearest intersection of a unit ray with an indexed triangle range, up to t metres.
// The returned face normal is oriented toward the ray origin.
template<class Mesh>
bool rayMesh(const Mesh& mesh, uint32_t first, uint32_t last, const Vec3& o, const Vec3& d, float& t, Vec3& normal) {
    bool hit = false;
    for (uint32_t i = first; i + 2 < last; i += 3) {
        const Vec3& a = mesh.vertices[mesh.indices[i]].position;
        const Vec3 e1 = mesh.vertices[mesh.indices[i + 1]].position - a;
        const Vec3 e2 = mesh.vertices[mesh.indices[i + 2]].position - a;
        // Möller–Trumbore, both sides
        const Vec3 p = cross(d, e2);
        const float det = dot(e1, p);
        if (std::abs(det) < 1e-9f) continue;
        const float inv = 1.0f / det;
        const Vec3 s = o - a;
        const float u = dot(s, p) * inv;
        if (u < 0 || u > 1) continue;
        const Vec3 q = cross(s, e1);
        const float v = dot(d, q) * inv;
        if (v < 0 || u + v > 1) continue;
        const float at = dot(e2, q) * inv;
        if (at <= 1e-4f || at >= t) continue;
        Vec3 nn = cross(e1, e2);
        if (length(nn) < 1e-9f) continue;
        nn = normalize(nn);
        if (dot(nn, d) > 0) nn = -nn; // towards the viewer
        t = at;
        normal = nn;
        hit = true;
    }
    return hit;
}
