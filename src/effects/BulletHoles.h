#pragma once

#include <span>
#include <vector>

#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "renderer/ParticleData.h"

class Terrain;

// Only the server can decide that a bullet hit something. Resolve the last part of the ray
// against the visible map here: its cladding, stairs etc. may stand proud of a simpler collider.
class BulletHoles {
public:
    // The same mesh can stand in many places. Keep just its positions and fixed opaque triangles.
    size_t addModel(const ModelData& model);
    void place(size_t mesh, Vec3 position, float yaw, float scale);
    void addWorld(const MeshData& fixed, const SurfaceMesh& covered);

    // From the eye along a unit direction. On a hit, shorten/extend distance to the visible surface.
    bool trace(Vec3 eye, Vec3 direction, float& distance, Vec3& normal) const;
    static bool traceGround(const Terrain& terrain, Vec3 eye, Vec3 direction, float& distance, Vec3& normal);

    void stamp(Vec3 position, Vec3 normal, Vec3 direction, uint16_t shot);
    std::span<const ParticleInstance> marks() const { return marks_; }
    static constexpr size_t kMaxMarks = 192;

private:
    struct Geometry {
        struct Point { Vec3 position; };
        struct Batch {
            Vec3 lo, hi;
            uint32_t first, last;
        };
        std::vector<Point> vertices;
        std::vector<uint32_t> indices;
        std::vector<Batch> batches;
        void build();
        bool trace(Vec3 origin, Vec3 direction, float& distance, Vec3& normal) const;
    };
    struct Instance {
        size_t mesh;
        Vec3 position;
        Quat rotation, inverse;
        float scale;
    };
    std::vector<Geometry> meshes_;
    std::vector<Instance> instances_;
    std::vector<ParticleInstance> marks_; // oldest first, drawn behind sparks and smoke
};
