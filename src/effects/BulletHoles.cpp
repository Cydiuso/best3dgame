#include "effects/BulletHoles.h"

#include <algorithm>
#include <cmath>

#include "math/RayMesh.h"
#include "world/Terrain.h"

namespace {
Vec3 lower(Vec3 a, Vec3 b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3 upper(Vec3 a, Vec3 b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
}

void BulletHoles::Geometry::build() {
    // Nearby triangles usually follow each other in the index stream. Skip whole runs outside
    // the short impact segment without building or duplicating a spatial tree per placement.
    constexpr uint32_t batch = 32 * 3;
    for (uint32_t first = 0; first < indices.size(); first += batch) {
        const auto last = std::min(first + batch, (uint32_t)indices.size());
        Vec3 lo = vertices[indices[first]].position, hi = lo;
        for (auto i = first + 1; i < last; ++i) {
            const Vec3 point = vertices[indices[i]].position;
            lo = lower(lo, point);
            hi = upper(hi, point);
        }
        batches.push_back({lo, hi, first, last});
    }
}

bool BulletHoles::Geometry::trace(Vec3 origin, Vec3 direction, float& distance, Vec3& normal) const {
    const Vec3 end = origin + direction * distance;
    const Vec3 lo = lower(origin, end), hi = upper(origin, end);
    bool hit = false;
    for (const Batch& b : batches) {
        if (hi.x < b.lo.x || lo.x > b.hi.x || hi.y < b.lo.y || lo.y > b.hi.y || hi.z < b.lo.z || lo.z > b.hi.z)
            continue;
        hit |= rayMesh(*this, b.first, b.last, origin, direction, distance, normal);
    }
    return hit;
}

size_t BulletHoles::addModel(const ModelData& model) {
    Geometry& mesh = meshes_.emplace_back();
    mesh.vertices.reserve(model.vertices.size());
    for (const ModelVertex& v : model.vertices) mesh.vertices.push_back({v.position});
    const uint32_t opaque = model.shadowIndexCount();
    if (model.spins.empty()) {
        mesh.indices.assign(model.indices.begin(), model.indices.begin() + opaque);
    } else {
        for (const auto& node : model.nodes) {
            if (node.spin || node.index + node.indices > opaque) continue;
            const auto first = model.indices.begin() + node.index;
            mesh.indices.insert(mesh.indices.end(), first, first + node.indices);
        }
    }
    mesh.build();
    return meshes_.size() - 1;
}

void BulletHoles::place(size_t mesh, Vec3 position, float yaw, float scale) {
    if (scale > 0) instances_.push_back({mesh, position, quatFromAxisAngle({0, 1, 0}, -yaw),
                                       quatFromAxisAngle({0, 1, 0}, yaw), scale});
}

void BulletHoles::addWorld(const MeshData& fixed, const SurfaceMesh& covered) {
    if (fixed.indices.empty() && covered.indices.empty()) return;
    Geometry& mesh = meshes_.emplace_back();
    mesh.vertices.reserve(fixed.vertices.size() + covered.vertices.size());
    for (const Vertex& v : fixed.vertices) mesh.vertices.push_back({v.position});
    for (const ModelVertex& v : covered.vertices) mesh.vertices.push_back({v.position});
    mesh.indices = fixed.indices;
    for (uint32_t i : covered.indices) mesh.indices.push_back((uint32_t)fixed.vertices.size() + i);
    mesh.build();
    place(meshes_.size() - 1, {}, 0, 1);
}

bool BulletHoles::trace(Vec3 eye, Vec3 direction, float& distance, Vec3& normal) const {
    // The server tests at most every 40 cm. Allow another metre for cladding and a small
    // recess behind the collider. Never cross the whole room to mark a different wall.
    const float start = std::max(0.0f, distance - 1.4f);
    const Vec3 from = eye + direction * start;
    float nearest = distance - start + 0.18f;
    bool hit = false;
    for (const Instance& i : instances_) {
        const Vec3 o = rotate(i.inverse, from - i.position) * (1.0f / i.scale);
        float t = nearest / i.scale;
        Vec3 n;
        if (meshes_[i.mesh].trace(o, rotate(i.inverse, direction), t, n)) {
            nearest = t * i.scale;
            normal = rotate(i.rotation, n);
            hit = true;
        }
    }
    if (hit) distance = start + nearest;
    return hit;
}

bool BulletHoles::traceGround(const Terrain& terrain, Vec3 eye, Vec3 direction, float& distance, Vec3& normal) {
    auto above = [&](float t) {
        const Vec3 point = eye + direction * t;
        return point.y > terrain.heightAt(point.x, point.z);
    };
    float lo = std::max(0.0f, distance - 0.41f), hi = distance;
    if (!above(lo) || above(hi)) return false;
    for (int i = 0; i < 12; ++i) {
        const float middle = (lo + hi) * 0.5f;
        if (above(middle)) lo = middle;
        else hi = middle;
    }
    distance = lo;
    const Vec3 point = eye + direction * lo;
    normal = terrain.normalAt(point.x, point.z);
    return true;
}

void BulletHoles::stamp(Vec3 position, Vec3 normal, Vec3 direction, uint16_t shot) {
    // Repeated fire at the same spot renews one mark rather than stacking translucent halos.
    std::erase_if(marks_, [&](const ParticleInstance& p) {
        return length(position - p.position) < 0.012f && dot(normal, p.color) > 0.95f;
    });
    if (marks_.size() >= kMaxMarks) marks_.erase(marks_.begin());
    const float seed = (float)(((uint32_t)shot * 2654435761u) >> 8) / 16777216.0f;
    const Vec3 right = normalize(cross(std::abs(normal.y) > 0.98f ? Vec3{0, 0, 1} : Vec3{0, 1, 0}, normal));
    const float angle = std::atan2(dot(direction, cross(normal, right)), dot(direction, right));
    const float stretch = 1.0f + 0.65f * (1.0f - std::abs(dot(normal, direction)));
    marks_.push_back({position, 0.056f + 0.012f * seed, normal, 1, (float)ParticleKind::BulletHole, angle, stretch, seed});
}
