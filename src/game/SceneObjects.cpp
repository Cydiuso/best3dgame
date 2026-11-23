#include "game/SceneObjects.h"

#include <cmath>

#include "effects/TorchFire.h"
#include "models/BuildingModels.h"
#include "models/ModelKit.h"
#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "models/PropModels.h"
#include "renderer/Renderer.h"
#include "rules/Building.h"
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
} // namespace

void appendPickup(MeshData& mesh, const Vec3& position, int kind, float time) {
    using namespace modelkit;
    (void)kind; // only the jump spring so far: a coil spring of four discs with a glowing cap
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

void appendSceneStatic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, MeshData& mesh,
                       bool match, SceneParts* parts) {
    struct PlacedPiece {
        Piece    piece;
        uint32_t entity;
    };
    std::vector<PlacedPiece> pieces;
    const std::vector<BoxCollider> blocks = scene.blocks(terrain); // for "is there a block above?"
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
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
        case AssetKind::Model:
            if (!renderer.hasModel(def->model)) appendBed(mesh, p.position, p.yaw, 0x8E2E22); // fallback model
            break;
        case AssetKind::Banner: appendCampBanner(mesh, p.position, p.yaw, 0xB8402C); break;
        case AssetKind::Resource:
            if (!match) appendResourceNode(mesh, sceneResource(*def, p), (int)e.id, 0);
            break;
        case AssetKind::Piece:
            if (!match) pieces.push_back({scenePiece((PieceKind)def->sub, p), e.id});
            break;
        case AssetKind::Village: // only for viewing (editor, scene alone): in the match it only stands during the attack
            if (!match) appendVillage(mesh, terrain, p.position, scene.seed + e.id);
            break;
        case AssetKind::Light:
            appendPole(mesh, p.position, kTorchHeight * p.scale, 0.05f * p.scale, linearColorFromHex(0x4A3220));
            break;
        default: break; // trees: World; nexus and models: moving; groups and spawn points: invisible
        }
    }
    for (const PlacedPiece& placed : pieces) {
        const PartNote note(parts, placed.entity, mesh);
        appendPiece(mesh, placed.piece, terrain);
    }
}

void appendSceneDynamic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, double time,
                        const Vec3& wind, MeshData& mesh, std::vector<ModelInstance>& models,
                        std::vector<PointLight>& lights, std::vector<ParticleInstance>& particles, bool match,
                        SceneParts* parts) {
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const PartNote note(parts, e.id, mesh, &models);
        switch (def->kind) {
        case AssetKind::Nexus:
            if (!match) appendNexus(mesh, scene.placement(e, terrain).position, 1.0f, (float)time);
            break;
        case AssetKind::Model:
            if (renderer.hasModel(def->model)) {
                const WorldPlacement p = scene.placement(e, terrain);
                models.push_back({def->model, p.position, p.yaw, {0.55f, 0.18f, 0.12f}});
            }
            break;
        case AssetKind::Pickup:
            if (!match) appendPickup(mesh, scene.placement(e, terrain).position, def->sub, (float)time);
            break;
        case AssetKind::Light: { // flame and light like a carried torch
            const WorldPlacement p = scene.placement(e, terrain);
            const Vec3 flame = p.position + Vec3{0, kTorchHeight * p.scale + 0.12f, 0};
            addTorchFire({flame, std::fmod(e.variant * 7.3f, 1.0f)}, time, wind, particles, lights);
            break;
        }
        default: break;
        }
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
