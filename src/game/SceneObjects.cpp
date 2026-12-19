#include "game/SceneObjects.h"

#include <cmath>

#include "effects/TorchFire.h"
#include "models/StructureModels.h"
#include "models/ModelKit.h"
#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "models/PropModels.h"
#include "renderer/Renderer.h"
#include "rules/Resources.h"
#include "world/Terrain.h"

namespace {
constexpr float kTorchHeight = 1.6f; // m: pole of the torch at size 1

// Vertical, four-sided pole (torch)
void appendPole(MeshData& mesh, const Vec3& base, float height, float half, const Vec3& color) {
    const uint32_t first = (uint32_t)mesh.vertices.size();
    const Vec3 normals[4] = {{1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}};
    for (int side = 0; side < 4; ++side) {
        const Vec3 n = normals[side], t{-n.z, 0, n.x}; // t: along the side
        const Vec3 c = base + n * half;
        for (const Vec3& corner : {c - t * half, c + t * half, c + t * half + Vec3{0, height, 0}, c - t * half + Vec3{0, height, 0}})
            mesh.vertices.push_back({corner, n, color});
        const uint32_t v = first + (uint32_t)side * 4;
        mesh.indices.insert(mesh.indices.end(), {v, v + 2, v + 1, v, v + 3, v + 2});
    }
}
// Color with material for character.frag (red channel = base color + 2 * material, as in models/BuildingModels.cpp)
constexpr int kMetal = 2, kStone = 7, kGlow = 8;
Vec3 paint(uint32_t srgb, int material, float shade = 1.0f) {
    Vec3 c = linearColorFromHex(srgb) * shade;
    c.x += 2.0f * (float)material;
    return c;
}

// Block of a level (scene/Scene.h sceneBlock): earth or stone with a top layer (grass or light slabs) that overhangs a
// little at the front and back. open: no block directly above – only then is there the top layer. Every block is a
// touch lighter or darker than its neighbor (from its position), so the surface looks painted instead of tiled.
// The colors are chosen light: the camera of the side view looks at the side that mostly lies in shadow
void appendBlock(MeshData& mesh, const BoxCollider& box, int look, bool open) {
    using namespace modelkit;
    const int cell = (int)std::lround(box.minX * 0.5f) * 7 + (int)std::lround(box.bottom) * 13;
    const float shade = 0.9f + 0.05f * (float)(((cell % 5) + 5) % 5);
    const bool stone = look == 1;
    const float cap = open ? 0.35f : 0.0f;
    addBox(mesh, Xform{}, {box.minX, box.bottom, box.minZ}, {box.maxX, box.top - cap, box.maxZ},
           paint(stone ? 0x9A958C : 0xA06C40, kStone, shade));
    if (!open) return;
    addBox(mesh, Xform{}, {box.minX, box.top - cap, box.minZ - 0.08f}, {box.maxX, box.top, box.maxZ + 0.08f},
           paint(stone ? 0xC2BBAC : 0x4F8A2C, kStone, shade));
}
// Colors of the looks of a shape (ShapeLook): sides and top face, material for character.frag
struct ShapePaint {
    uint32_t side, top;
    int      material;
};
constexpr ShapePaint kShapePaints[(int)ShapeLook::Count] = {
    {0x8E8A82, 0xA29D92, kStone}, // stone
    {0x7E5A38, 0x92683F, 0},      // wood (material "cloth" like the planks of the building pieces)
    {0xA06C40, 0x4F8A2C, kStone}, // earth with grass on top, like the blocks
    {0xC2AE84, 0xD3C298, kStone}, // sand
    {0x5A5E62, 0x6A6E70, kMetal}, // metal: dark weathered steel
    {0xB4AC9C, 0xA8A090, kStone}, // plaster: an old white wall gone grey
    {0x8A4E3A, 0x7E5444, kStone}, // brick
    {0x3E4042, 0x46484A, kStone}, // asphalt, concrete in the rain
    {0xA4382A, 0xB04434, kMetal}, // red paint on steel (masts, signs)
};

// One flat triangle, wound so that its normal points away from inside (degenerate ones of a wedge are left out:
// normalize(0) would give NaN in the picture)
void addFlatTriangle(MeshData& mesh, Vec3 a, Vec3 b, Vec3 c, const Vec3& inside, const Vec3& side, const Vec3& top) {
    Vec3 n = cross(b - a, c - a);
    if (length(n) < 1e-6f) return;
    n = normalize(n);
    if (dot(n, (a + b + c) * (1.0f / 3.0f) - inside) < 0) {
        std::swap(b, c);
        n = -n;
    }
    const Vec3 color = n.y > 0.5f ? top : side;
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (const Vec3& p : {a, b, c}) mesh.vertices.push_back({p, n, color});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2});
}

// Part of a shape (scene/Scene.h sceneShape): sphere, or box with its top face as the two triangles of the collision
void appendShapePart(MeshData& mesh, const ShapeCollider& s, int look, float shade) {
    const ShapePaint& paintOf = kShapePaints[std::clamp(look, 0, (int)ShapeLook::Count - 1)];
    const Vec3 side = paint(paintOf.side, paintOf.material, shade), top = paint(paintOf.top, paintOf.material, shade);
    if (s.radius > 0) {
        const int segments = std::clamp((int)(s.radius * 10.0f), 16, 40); // finer when large: a round silhouette
        modelkit::addEllipsoid(mesh, modelkit::Xform{}, {s.x, s.bottom + s.radius, s.z}, {s.radius, s.radius, s.radius},
                               look == (int)ShapeLook::Grass ? top : side, segments, segments / 2);
        return;
    }
    const float c = std::cos(s.yaw), sn = std::sin(s.yaw);
    const float lx[4] = {-s.halfWidth, s.halfWidth, s.halfWidth, -s.halfWidth};
    const float lz[4] = {-s.halfLength, -s.halfLength, s.halfLength, s.halfLength};
    Vec3 low[4], high[4];
    float sumTop = 0;
    for (int i = 0; i < 4; ++i) { // rotated like rotateYaw in Scene.cpp
        const float x = s.x + c * lx[i] - sn * lz[i], z = s.z + sn * lx[i] + c * lz[i];
        low[i] = {x, s.bottom, z};
        high[i] = {x, std::max(s.top[i], s.bottom), z};
        sumTop += high[i].y;
    }
    const Vec3 inside{s.x, (s.bottom + sumTop * 0.25f) * 0.5f, s.z};
    addFlatTriangle(mesh, low[0], low[1], low[2], inside, side, top); // bottom
    addFlatTriangle(mesh, low[0], low[2], low[3], inside, side, top);
    addFlatTriangle(mesh, high[0], high[1], high[2], inside, side, top); // top: diagonal 0-2 as shapeTopAt
    addFlatTriangle(mesh, high[0], high[2], high[3], inside, side, top);
    for (int i = 0; i < 4; ++i) { // sides
        const int j = (i + 1) % 4;
        addFlatTriangle(mesh, low[i], low[j], high[j], inside, side, top);
        addFlatTriangle(mesh, low[i], high[j], high[i], inside, side, top);
    }
}
} // namespace

// A road (scene/Scene.h SceneRoad) as one ribbon over the samples, following the terrain: across it curb, asphalt,
// white edge line, asphalt, a dashed center line, and the same mirrored – every strip its own quads, so the colors
// stay sharp (a texture would need its own material; this way it is part of the fixed scene mesh)
namespace {
// Four corners as one face with its normal (the order goes around it; the normal is given, not computed)
void addQuad(MeshData& mesh, const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, const Vec3& normal, const Vec3& color) {
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (const Vec3& p : {a, b, c, d}) mesh.vertices.push_back({p, normal, color});
    mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    mesh.indices.insert(mesh.indices.end(), {base, base + 2, base + 1, base, base + 3, base + 2}); // seen from both sides
}

// What a raised road stands on (scene/Scene.h SceneRoad::raised): the sides of its dam down to the ground, over the
// opening of a bridge only a deck of kDeck with its underside and the faces of the dam towards the opening, and rails
// on the curbs from kRoadRailFrom above the ground
template <class Corner, class Side>
void appendRoadDam(MeshData& mesh, const SceneRoad& road, const Terrain& terrain, const Corner& corner, const Side& sideOf) {
    constexpr float kDeck = 0.8f;                     // m thickness of a bridge deck
    constexpr float kRailHeight = 0.7f, kRail = 0.25f; // m
    const size_t count = road.center.size();
    const float edge = road.halfWidth + kRoadCurb;
    const Vec3 stone = paint(0x8C8478, kStone), dark = paint(0x6E675E, kStone), white = paint(0xE6E3DA, kStone),
               red = paint(0xB83A2E, kStone);
    auto ground = [&](const Vec3& p) { return Vec3{p.x, terrain.heightAt(p.x, p.z), p.z}; };
    auto down = [](Vec3 p, float by) { p.y -= by; return p; };
    const size_t pieces = road.closed ? count : count - 1;
    for (size_t i = 0; i < pieces; ++i) {
        const size_t j = (i + 1) % count;
        if (std::max(road.raised[i], road.raised[j]) < 0.05f) continue;
        const bool open = road.underpass[i] && road.underpass[j];
        for (float sideSign : {-1.0f, 1.0f}) { // the two sides of the dam or deck
            const Vec3 a = corner(i, sideSign * edge), b = corner(j, sideSign * edge);
            const Vec3 out = sideOf(i) * sideSign;
            addQuad(mesh, a, b, open ? down(b, kDeck) : ground(b), open ? down(a, kDeck) : ground(a), out, stone);
            if (std::min(road.raised[i], road.raised[j]) < kRoadRailFrom) continue;
            // Rail: a low wall on the outer edge of the curb, striped like the curbs
            const Vec3 in = out * -kRail, up{0, kRailHeight, 0};
            const Vec3 color = ((int)std::floor(road.distance[i] / 3.0f) % 2) ? red : white;
            addQuad(mesh, a + up, b + up, b, a, out, color);
            addQuad(mesh, a + in, b + in, b + in + up, a + in + up, out * -1.0f, color);
            addQuad(mesh, a + up, a + in + up, b + in + up, b + up, {0, 1, 0}, color);
        }
        if (open) { // underside of the deck
            const Vec3 l0 = down(corner(i, -edge), kDeck), r0 = down(corner(i, edge), kDeck);
            const Vec3 l1 = down(corner(j, -edge), kDeck), r1 = down(corner(j, edge), kDeck);
            addQuad(mesh, l0, r0, r1, l1, {0, -1, 0}, dark);
        }
        // Where the opening begins or ends: the face of the dam towards it, from the ground to the deck
        if (road.underpass[i] != road.underpass[j]) {
            const size_t at = road.underpass[i] ? j : i; // the sample of the dam
            const Vec3 l = corner(at, -edge), r = corner(at, edge);
            const Vec3 along = road.center[j] - road.center[i];
            const Vec3 facing = normalize(Vec3{along.x, 0, along.z}) * (road.underpass[i] ? -1.0f : 1.0f);
            addQuad(mesh, down(l, kDeck), down(r, kDeck), ground(r), ground(l), facing, stone);
        }
    }
}
} // namespace

void appendRoad(MeshData& mesh, const SceneRoad& road, const Terrain& terrain) {
    const size_t count = road.center.size();
    if (count < 2) return;
    const float hw = road.halfWidth, line = std::min(0.25f, hw * 0.08f), inset = std::min(0.3f, hw * 0.08f);
    // Edges of the strips from the left outside to the right outside (m from the middle)
    const float across[] = {-(hw + kRoadCurb), -hw, -hw + inset, -hw + inset + line, -0.12f, 0.12f,
                            hw - inset - line, hw - inset, hw, hw + kRoadCurb};
    enum Strip { Curb, Asphalt, Edge, Center };
    const Strip strips[] = {Curb, Asphalt, Edge, Asphalt, Center, Asphalt, Edge, Asphalt, Curb};
    const Vec3 asphalt = paint(0x3B3E44, kStone), white = paint(0xE6E3DA, kStone), red = paint(0xB83A2E, kStone);
    auto sideOf = [&](size_t i) { // across the road at sample i (horizontal, to the right of the direction)
        const size_t a = i == 0 ? (road.closed ? count - 1 : 0) : i - 1, b = i + 1 == count ? (road.closed ? 0 : i) : i + 1;
        const float tx = road.center[b].x - road.center[a].x, tz = road.center[b].z - road.center[a].z;
        const float len = std::max(std::hypot(tx, tz), 1e-4f);
        return Vec3{-tz / len, 0, tx / len};
    };
    auto corner = [&](size_t i, float offset) {
        const Vec3 side = sideOf(i), c = road.center[i];
        const float x = c.x + side.x * offset, z = c.z + side.z * offset;
        const bool curb = std::abs(offset) > hw + 0.01f;
        // On the ground the surface follows the terrain across; raised it is level across (a deck)
        const float level = std::clamp(road.raised[i] / 0.5f, 0.0f, 1.0f);
        const float base = terrain.heightAt(x, z) + (c.y - terrain.heightAt(x, z)) * level;
        return Vec3{x, base + road.lift[i] + (curb ? 0.03f : 0.0f), z};
    };
    // The surface faces up along the road: on a ramp it leans with the slope (the light shows the rise)
    std::vector<Vec3> normals(count);
    for (size_t i = 0; i < count; ++i) {
        const size_t a = i == 0 ? (road.closed ? count - 1 : 0) : i - 1, b = i + 1 == count ? (road.closed ? 0 : i) : i + 1;
        const Vec3 along = corner(b, 0.0f) - corner(a, 0.0f);
        const Vec3 up = cross(sideOf(i), along); // (side = to the right of the direction: this points up)
        normals[i] = length(up) > 1e-4f ? normalize(up) : Vec3{0, 1, 0};
        if (normals[i].y < 0) normals[i] = normals[i] * -1.0f;
    }
    const size_t pieces = road.closed ? count : count - 1;
    for (size_t i = 0; i < pieces; ++i) {
        const size_t j = (i + 1) % count;
        const float middle = road.distance[i] + 0.5f * kRoadStep; // m along the road (patterns)
        for (size_t k = 0; k < std::size(strips); ++k) {
            Vec3 color = asphalt;
            if (strips[k] == Edge) color = white;
            if (strips[k] == Curb) color = ((int)std::floor(middle / 2.0f) % 2) ? red : white;
            if (strips[k] == Center && std::fmod(middle, 6.0f) < 3.0f) color = white;
            const uint32_t base = (uint32_t)mesh.vertices.size();
            mesh.vertices.push_back({corner(i, across[k]), normals[i], color});
            mesh.vertices.push_back({corner(i, across[k + 1]), normals[i], color});
            mesh.vertices.push_back({corner(j, across[k + 1]), normals[j], color});
            mesh.vertices.push_back({corner(j, across[k]), normals[j], color});
            mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    }
    appendRoadDam(mesh, road, terrain, corner, sideOf);
}

void appendShape(MeshData& mesh, const SceneEntity& entity, ShapeKind kind, const WorldPlacement& placement) {
    std::vector<ShapeCollider> parts;
    sceneShape(entity, kind, placement, parts);
    // Every shape a touch lighter or darker than its neighbor (from its number): painted rather than uniform. And by
    // the same number a few millimeters larger in the picture (not for collision): where two shapes overlap with a
    // face in the same plane (the sides of an octagon in a blockout meet so) the larger one always wins - otherwise
    // the two shades would fight for the pixels and flicker. Shapes of the same shade are the same size: if they
    // overlap, both look the same
    const int   tone = (int)(entity.id % 4);
    const float shade = 0.92f + 0.04f * (float)tone, grow = 0.001f * (float)tone; // m
    for (ShapeCollider part : parts) {
        part.halfWidth += grow;
        part.halfLength += grow;
        part.bottom -= grow;
        for (float& top : part.top) top += grow;
        if (part.radius > 0) part.radius += grow;
        appendShapePart(mesh, part, entity.look, shade);
    }
}

void appendLooseProp(MeshData& mesh, LooseKind kind, const Vec3& position, const Quat& rotation) {
    using namespace modelkit;
    const Xform t{{rotate(rotation, {1, 0, 0}), rotate(rotation, {0, 1, 0}), rotate(rotation, {0, 0, 1})}, position};
    if (kind == LooseKind::Crate) { // planks: a light body, darker edges along the twelve edges
        const Vec3 wood = paint(0xC08E55, kStone), edge = paint(0x84592F, kStone);
        addBox(mesh, t, {-0.38f, 0.02f, -0.38f}, {0.38f, 0.78f, 0.38f}, wood);
        constexpr float e = 0.4f, w = 0.07f;
        for (float a : {-1.0f, 1.0f})
            for (float b : {-1.0f, 1.0f}) {
                addBox(mesh, t, {a * e - w, 0, b * e - w}, {a * e + w, 0.8f, b * e + w}, edge);         // upright
                addBox(mesh, t, {-e, 0.4f + a * 0.4f - w, b * e - w}, {e, 0.4f + a * 0.4f + w, b * e + w}, edge); // along x
                addBox(mesh, t, {b * e - w, 0.4f + a * 0.4f - w, -e}, {b * e + w, 0.4f + a * 0.4f + w, e}, edge); // along z
            }
        return;
    }
    // Traffic cone: dark rubber foot, orange cone with a white band (the same size as its body in PropPhysics)
    const Vec3 orange = paint(0xD8622B, kStone), white = paint(0xE8E4DA, kStone), foot = paint(0x2C2B2E, kStone);
    addBox(mesh, t, {-0.2f, 0, -0.2f}, {0.2f, 0.04f, 0.2f}, foot);
    const Ring rings[] = {{0.04f, 0.16f, 0.16f}, {0.32f, 0.108f, 0.108f}, {0.321f, 0.108f, 0.108f}, {0.46f, 0.082f, 0.082f},
                          {0.461f, 0.082f, 0.082f}, {0.70f, 0.036f, 0.036f}, {0.71f, 0.0f, 0.0f}};
    const Vec3 colors[] = {orange, orange, white, white, orange, orange, orange};
    addLoft(mesh, t, rings, colors, 12);
}

void appendBullet(MeshData& mesh, const Vec3& position, const Vec3& velocity, float maxStreak) {
    using namespace modelkit;
    const float speed = length(velocity);
    if (speed < 1e-3f) return;
    const Vec3 along = velocity * (1.0f / speed);
    // Across it: horizontal, or any when it flies straight up or down
    const Vec3 flat = cross(Vec3{0, 1, 0}, along);
    const Vec3 side = length(flat) > 1e-3f ? normalize(flat) : Vec3{1, 0, 0};
    const Vec3 up = cross(along, side);
    const Xform t{{side, up, along}, position};
    constexpr float kSlug = 0.018f, kSlugLength = 0.07f; // m: half its thickness, its length
    addBox(mesh, t, {-kSlug, -kSlug, -kSlugLength}, {kSlug, kSlug, 0}, paint(0xB08A48, kMetal));
    // The streak: the air it has just passed, as long as about 1/100 s of the flight (at most 3 m: a fast bullet is
    // seen for a few frames only - the streak shows where it flew; maxStreak: not longer than the way it has come)
    const float streak = std::min({3.0f, maxStreak, speed * 0.01f}), thin = 0.008f;
    addBox(mesh, t, {-thin, -thin, -kSlugLength - streak}, {thin, thin, -kSlugLength}, paint(0xD8CDB4, kStone));
}

void appendPickup(MeshData& mesh, const Vec3& position, int kind, float time) {
    using namespace modelkit;
    if (kind == 1) { // item box: a cube that turns on its corner, golden with glowing bands around it
        const float bob = 0.15f * std::sin(time * 2.0f + position.x + position.z);
        const Xform t{rotY(time * 1.3f) * rotX(0.62f) * rotZ(0.79f), position + Vec3{0, 1.15f + bob, 0}};
        constexpr float h = 0.5f, b = 0.09f;
        addBox(mesh, t, {-h, -h, -h}, {h, h, h}, paint(0xE2A63A, kMetal));
        Vec3 glow = linearColorFromHex(0xFFE9A8);
        glow.x += 2.0f * (float)kGlow;
        addBox(mesh, t, {-h - 0.02f, -b, -h - 0.02f}, {h + 0.02f, b, h + 0.02f}, glow);
        addBox(mesh, t, {-b, -h - 0.02f, -h - 0.02f}, {b, h + 0.02f, h + 0.02f}, glow);
        addBox(mesh, t, {-h - 0.02f, -h - 0.02f, -b}, {h + 0.02f, h + 0.02f, b}, glow);
        return;
    }
    // The jump spring: a coil spring of four discs with a glowing cap
    const float bob = 0.12f * std::sin(time * 2.4f + position.x);
    const Xform t{rotY(time * 1.6f), position + Vec3{0, 0.55f + bob, 0}};
    for (int k = 0; k < 4; ++k) {
        const float y = (float)k * 0.17f, half = 0.3f - 0.02f * (float)k;
        addBox(mesh, t, {-half, y, -half}, {half, y + 0.07f, half}, paint(0xC9C2B0, kMetal));
    }
    Vec3 glow = linearColorFromHex(0x6FD8E8);
    glow.x += 2.0f * (float)kGlow;
    addBox(mesh, t, {-0.34f, 0.68f, -0.34f}, {0.34f, 0.8f, 0.34f}, glow);
}

namespace {
// Notes for parts what an object added to the mesh and the models since begin was created
struct PartNote {
    SceneParts*                       parts;
    uint32_t                          entity;
    const MeshData&                   mesh;
    const std::vector<ModelInstance>* models;
    size_t                            firstIndex, firstModel;

    PartNote(SceneParts* parts, uint32_t entity, const MeshData& mesh, const std::vector<ModelInstance>* models = nullptr)
        : parts(parts), entity(entity), mesh(mesh), models(models), firstIndex(mesh.indices.size()),
          firstModel(models ? models->size() : 0) {}
    ~PartNote() {
        if (!parts) return;
        if (mesh.indices.size() > firstIndex)
            parts->triangles.push_back({entity, (uint32_t)firstIndex, (uint32_t)(mesh.indices.size() - firstIndex)});
        for (size_t i = firstModel; models && i < models->size(); ++i) parts->models.push_back({entity, (uint32_t)i});
    }
};
} // namespace

int SurfaceBatch::materialOf(const SceneEntity& entity) const {
    if (entity.material.empty() || entity.collisionOnly) return -1;
    for (size_t i = 0; i < materials.size(); ++i)
        if (materials[i].name == entity.material) return (int)i;
    return -1;
}

namespace {
// Whether the logic of a match may move the object: it or one above it in the tree is live (as LiveObjects::load
// marks them – asked of the scene itself, so the editor and a scene played alone lay its picture the same way)
bool movedByLogic(const Scene& scene, const SceneEntity& entity) {
    const SceneEntity* e = &entity;
    for (int depth = 0; e && depth < 64; ++depth) {
        if (e->live || !e->rune.empty()) return true;
        e = e->parent != 0 ? scene.find(e->parent) : nullptr;
    }
    return false;
}
} // namespace

void buildSurfaces(const Scene& scene, const Terrain& terrain, SurfaceBatch& batch, SurfaceMesh& mesh, SceneParts* parts) {
    // The shapes of a material together (in the order of the scene within it): one part of the mesh per material
    std::ranges::stable_sort(batch.shapes, {}, &SurfaceBatch::Shape::material);
    std::vector<ShapeCollider> pieces;
    for (const SurfaceBatch::Shape& shape : batch.shapes) {
        const SceneEntity& e = scene.entities[shape.entity];
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const WorldPlacement placement = scene.placement(e, terrain);
        const uint32_t first = (uint32_t)mesh.indices.size();
        pieces.clear();
        sceneShape(e, (ShapeKind)def->sub, placement, pieces);
        // What stands counts its picture from the origin of the world: shapes side by side show one unbroken
        // picture. What the logic moves counts from its own foot point, so the picture moves with it
        const Vec3 anchor = movedByLogic(scene, e) ? placement.position : Vec3{};
        // (a few millimeters larger by its number, as appendShape: where two shapes of different materials share a
        // plane the larger one always wins instead of flickering)
        const float grow = 0.001f * (float)(e.id % 4); // m
        for (ShapeCollider piece : pieces) {
            piece.halfWidth += grow;
            piece.halfLength += grow;
            piece.bottom -= grow;
            for (float& top : piece.top) top += grow;
            if (piece.radius > 0) piece.radius += grow;
            appendSurfaceShape(mesh, piece, batch.materials[(size_t)shape.material], anchor);
        }
        const uint32_t count = (uint32_t)mesh.indices.size() - first;
        if (count == 0) continue;
        if (parts) parts->surfaces.push_back({e.id, first, count});
        if (!mesh.parts.empty() && mesh.parts.back().material == (uint32_t)shape.material) mesh.parts.back().indexCount += count;
        else mesh.parts.push_back({(uint32_t)shape.material, first, count});
    }
    batch.shapes.clear();
}

void appendSceneStatic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, MeshData& mesh,
                       bool match, SceneParts* parts, std::span<const GatherDef> gatherDefs, SurfaceBatch* surfaces) {
    const std::vector<BoxCollider> blocks = scene.blocks(terrain); // for "is there a block above?"
    const std::vector<SceneRoad> roads = scene.roads(terrain);
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || e.moves) continue; // (live objects of a match: appendSceneLive, every frame)
        if (def->kind == AssetKind::Shape && surfaces)
            if (const int material = surfaces->materialOf(e); material >= 0) { // (covered with a material: buildSurfaces)
                surfaces->shapes.push_back({material, (size_t)(&e - scene.entities.data())});
                continue;
            }
        const WorldPlacement p = scene.placement(e, terrain);
        const PartNote note(parts, e.id, mesh);
        switch (def->kind) {
        case AssetKind::Block: {
            const BoxCollider box = sceneBlock(p);
            bool open = true;
            for (const BoxCollider& other : blocks)
                open &= !(other.minX == box.minX && other.minZ == box.minZ && other.bottom < box.top + 0.5f &&
                          other.bottom > box.bottom);
            appendBlock(mesh, box, def->sub, open);
            break;
        }
        case AssetKind::Shape:
            if (!e.collisionOnly) appendShape(mesh, e, (ShapeKind)def->sub, p);
            break;
        case AssetKind::Road:
            for (const SceneRoad& road : roads)
                if (road.entity == e.id) appendRoad(mesh, road, terrain);
            break;
        case AssetKind::Model:
            if (!renderer.hasModel(def->model)) appendBed(mesh, p.position, p.yaw, 0x8E2E22); // fallback model
            break;
        case AssetKind::Banner: appendCampBanner(mesh, p.position, p.yaw, 0xB8402C); break;
        case AssetKind::Resource:
            if (!match) {
                ResourceNode node;
                placedNode(gatherDefs, {e.templateName, p.position, p.yaw, p.scale}, node);
                appendResourceNode(mesh, node, (int)e.id, 0);
            }
            break;
        case AssetKind::Village: // only for viewing (editor, scene alone): in the match it only stands during the attack
            if (!match) appendVillage(mesh, terrain, p.position, scene.seed + e.id);
            break;
        case AssetKind::Light:
            if (def->sub == 0) appendPole(mesh, p.position, kTorchHeight * p.scale, 0.05f * p.scale, linearColorFromHex(0x4A3220));
            break;
        case AssetKind::Loose: // in the match the physics moves it: the game draws it (Game::drawProps) - unless it
                               // stands fixed or is a decoration
            if (!match || !e.solid || e.fixed) appendLooseProp(mesh, (LooseKind)def->sub, p.position, quatFromAxisAngle({0, 1, 0}, -p.yaw));
            break;
        default: break; // trees: World; structures and models: moving; groups and spawn points: invisible
        }
    }
}

void appendSceneLive(const Scene& scene, const Terrain& terrain, const Renderer& renderer, std::span<const size_t> indices,
                     MeshData& mesh, SurfaceBatch* surfaces) {
    for (size_t index : indices) {
        const SceneEntity& e = scene.entities[index];
        const AssetDef* def = findAsset(e.asset);
        if (!def || e.hidden) continue;
        if (def->kind == AssetKind::Shape && surfaces)
            if (const int material = surfaces->materialOf(e); material >= 0) {
                surfaces->shapes.push_back({material, index});
                continue;
            }
        const WorldPlacement p = scene.placement(e, terrain);
        switch (def->kind) {
        case AssetKind::Block: appendBlock(mesh, sceneBlock(p), def->sub, true); break;
        case AssetKind::Shape:
            if (!e.collisionOnly) appendShape(mesh, e, (ShapeKind)def->sub, p);
            break;
        case AssetKind::Model:
            if (!renderer.hasModel(def->model)) appendBed(mesh, p.position, p.yaw, 0x8E2E22);
            break;
        case AssetKind::Banner: appendCampBanner(mesh, p.position, p.yaw, 0xB8402C); break;
        case AssetKind::Light:
            if (def->sub == 0) appendPole(mesh, p.position, kTorchHeight * p.scale, 0.05f * p.scale, linearColorFromHex(0x4A3220));
            break;
        default: break; // models, torches, pickups: appendSceneDynamic draws them where they are now
        }
    }
}

size_t sceneModelIndex(const SceneEntity& entity, std::span<const ModelSpec> files) {
    return (size_t)(std::ranges::find_if(files, [&](const ModelSpec& spec) {
        return spec.matches(entity.model, entity.grid.cells);
    }) - files.begin());
}

void appendSceneDynamic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, double time,
                        const Vec3& wind, MeshData& mesh, std::vector<ModelInstance>& models,
                        std::vector<PointLight>& lights, std::vector<ParticleInstance>& particles, bool match,
                        SceneParts* parts, std::span<const ModelSpec> modelFiles) {
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || e.hidden) continue;
        const PartNote note(parts, e.id, mesh, &models);
        switch (def->kind) {
        case AssetKind::Nexus: { // (only a model; what enemies attack is a structure)
            const WorldPlacement p = scene.placement(e, terrain);
            appendNexus(mesh, p.position, 1.0f, (float)time, 0x6FD3FF, p.scale);
            break;
        }
        case AssetKind::Model:
            if (renderer.hasModel(def->model)) {
                const WorldPlacement p = scene.placement(e, terrain);
                models.push_back({def->model, p.position, p.yaw, {0.55f, 0.18f, 0.12f}});
            }
            break;
        case AssetKind::ModelFile: { // a model file of the project, in its own colors
            const WorldPlacement p = scene.placement(e, terrain);
            const size_t index = sceneModelIndex(e, modelFiles);
            const ModelId id = (ModelId)((size_t)ModelId::Count + index);
            if (index < modelFiles.size() && renderer.hasModel(id)) {
                const ModelSpec* file = &modelFiles[index];
                ModelInstance instance{.model = id, .position = p.position, .yaw = p.yaw, .scale = p.scale, .sky = e.sky};
                if (file->light.reach > 0 && !e.sky) {
                    const auto& o = file->light.offset;
                    const Vec3 origin = p.position + rotate(modelRotation(instance), Vec3{o[0], o[1], o[2]} * p.scale);
                    instance.tint = e.glow > 0 ? linearColorFromHex(e.glowColor) : Vec3{};
                    if (e.glow > 0) lights.push_back({origin, e.glow, instance.tint * 5.0f});
                    instance.tint = instance.tint * file->light.lensIntensity;
                }
                models.push_back(instance);
            } else appendPole(mesh, p.position, 1.6f * p.scale, 0.06f * p.scale, linearColorFromHex(0x8A8A90));
            break;
        }
        case AssetKind::Pickup:
            if (!match) appendPickup(mesh, scene.placement(e, terrain).position, def->sub, (float)time);
            break;
        case AssetKind::Light: { // flame and light like a carried torch
            const WorldPlacement p = scene.placement(e, terrain);
            if (def->sub == 1) {
                if (e.glow > 0) lights.push_back({p.position, e.glow, linearColorFromHex(e.glowColor) * 5.0f});
                break;
            }
            const Vec3 flame = p.position + Vec3{0, kTorchHeight * p.scale + 0.12f, 0};
            addTorchFire({flame, std::fmod(e.variant * 7.3f, 1.0f)}, time, wind, particles, lights);
            break;
        }
        default: break;
        }
    }
}

bool structureIsStatic(const StructureDef& def) { return def.modelIndex < 0 && structureLookIsPiece(def.look); }

void appendStructure(MeshData& mesh, std::vector<ModelInstance>& models, const StructureDef& def, const StructureView& s,
                     const Terrain* terrain, const StructureDraw& draw) {
    const float health = s.maxHealth > 0 ? (float)s.health / (float)s.maxHealth : 1.0f;
    // One that stands free on its box stands on the lowest ground below it (like its collision)
    Vec3 base = s.position;
    if (terrain && !def.inGrid() && def.hasBox())
        base.y = std::min(base.y, structureGround(*terrain, def, s.position.x, s.position.z, s.yaw));
    if (draw.ghost && (def.modelIndex >= 0 || !structureLookIsPiece(def.look))) {
        // Preview of one that is no building piece: its box (or its foot) glowing
        Vec3 color = linearColorFromHex(draw.ok ? 0x5FE07A : 0xF05A4A) * 0.55f;
        color.x += 2.0f * 8.0f; // material "glow" of character.frag
        const float hx = def.hasBox() ? def.boxWidth * 0.5f : def.radius, hz = def.hasBox() ? def.boxDepth * 0.5f : def.radius;
        const float top = def.hasBox() ? def.boxHeight : 0.3f;
        modelkit::addBox(mesh, modelkit::Xform{modelkit::rotY(s.yaw), base}, {-hx, -0.3f, -hz}, {hx, top, hz}, color);
        return;
    }
    if (def.modelIndex >= 0) {
        ModelInstance instance;
        instance.model = (ModelId)def.modelIndex;
        instance.position = base;
        instance.yaw = s.yaw;
        instance.scale = def.scale;
        models.push_back(instance);
        return;
    }
    if (structureLookIsPiece(def.look)) {
        PieceSpot spot{.center = s.position, .dir = s.dir, .low = s.position.y, .high = s.position.y};
        if (def.inGrid() && terrain) gridBase(def, s.i, s.j, s.dir, *terrain, spot.low, spot.high);
        else if (def.inGrid()) spot.dir = s.dir;
        else spot.dir = ((int)std::lround(s.yaw / (kPi * 0.5f)) % 4 + 4) % 4; // (free: where it is, in quarter turns)
        appendStructurePiece(mesh, def.look, spot, health, draw.ghost, draw.ok);
        return;
    }
    if (def.look == StructureLook::Bed) {
        if (draw.bedModel) // model from the file; blanket somewhat muted as with the fallback model (0.85)
            models.push_back({.model = ModelId::Bed, .position = base, .yaw = s.yaw,
                              .tint = linearColorFromHex(draw.blanket) * 0.85f});
        else appendBed(mesh, s.position, s.yaw, draw.blanket);
        return;
    }
    appendNexus(mesh, s.position, health, draw.time, def.glow, def.scale);
}

const StructureDef& sceneStructureDef(const SceneEntity& entity, std::span<const StructureDef> defs) {
    static const StructureDef fallback;
    const StructureDef* first = nullptr;
    const bool byLook = entity.templateName.starts_with("look:");
    for (const StructureDef& def : defs) {
        if (!def.structure) continue;
        if (byLook ? std::string_view(entity.templateName).substr(5) == structureLookKey(def.look)
                   : def.name == entity.templateName)
            return def;
        if (!first) first = &def;
    }
    return first ? *first : fallback;
}

StructureView sceneStructureView(const StructureDef& def, const WorldPlacement& placement, const Terrain& terrain) {
    StructureView s;
    setStructureSpot(s, def, placement.position.x, placement.position.z, placement.yaw, terrain);
    if (!def.inGrid()) s.position.y = placement.position.y; // (as the map has it: on a platform)
    s.health = s.maxHealth = (uint16_t)std::clamp(def.health, 0, 65535);
    s.grid = def.inGrid();
    return s;
}

void appendSceneStructures(const Scene& scene, const Terrain& terrain, std::span<const StructureDef> defs, float time,
                           bool bedModel, MeshData& mesh, std::vector<ModelInstance>& models, SceneParts* parts) {
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Structure || e.hidden) continue;
        const WorldPlacement p = scene.placement(e, terrain);
        const PartNote note(parts, e.id, mesh, &models);
        const StructureDef& structure = sceneStructureDef(e, defs);
        appendStructure(mesh, models, structure, sceneStructureView(structure, p, terrain), &terrain,
                        {.time = time, .bedModel = bedModel});
    }
}

const MonsterDef& sceneEnemyDef(const SceneEntity& entity, std::span<const MonsterDef> defs) {
    static const MonsterDef fallback;
    for (const MonsterDef& def : defs)
        if (def.name == entity.templateName) return def;
    return defs.empty() ? fallback : defs.front();
}

void appendSceneEnemies(const Scene& scene, const Terrain& terrain, std::span<const MonsterDef> defs, float time,
                        const Vec3& eye, MeshData& mesh, std::vector<ModelInstance>& models, SceneParts* parts) {
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Enemy) continue;
        const WorldPlacement p = scene.placement(e, terrain);
        if (length(p.position - eye) > kFigureRange) continue;
        const PartNote note(parts, e.id, mesh, &models);
        MonsterPose pose;
        pose.style = sceneEnemyDef(e, defs).style;
        pose.feet = p.position;
        pose.yaw = p.yaw;
        pose.time = time;
        pose.look = (uint16_t)e.id;
        if (pose.style.modelIndex >= 0) models.push_back(monsterModelInstance(pose));
        else appendMonsterModel(mesh, pose);
    }
}

bool sceneSpawn(const Scene& scene, const Terrain& terrain, Vec3& feet, float& yaw) {
    for (const SceneEntity& e : scene.entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Spawn) {
            const WorldPlacement p = scene.placement(e, terrain);
            feet = p.position;
            yaw = p.yaw;
            return true;
        }
    return false;
}

void appendSceneFogs(const Scene& scene, const Terrain& terrain, std::vector<FogVolumeInstance>& fogs) {
    for (const SceneFog& f : scene.fogs(terrain))
        fogs.push_back({f.center, f.yaw, f.half, f.density, linearColorFromHex(f.color)});
}
