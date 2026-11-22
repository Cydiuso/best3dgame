#include "game/SceneObjects.h"

#include <cmath>

#include "effects/TorchFire.h"
#include "models/BuildingModels.h"
#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "models/PropModels.h"
#include "renderer/Renderer.h"
#include "rules/Building.h"
#include "rules/Resources.h"
#include "world/Terrain.h"

namespace {
constexpr float kTorchHeight = 1.6f; // m: Pfahl der Fackel bei Größe 1

// Senkrechter, vierkantiger Pfahl (Fackel)
void appendPole(MeshData& mesh, const Vec3& base, float height, float half, const Vec3& color) {
    const uint32_t first = (uint32_t)mesh.vertices.size();
    const Vec3 normals[4] = {{1, 0, 0}, {0, 0, 1}, {-1, 0, 0}, {0, 0, -1}};
    for (int side = 0; side < 4; ++side) {
        const Vec3 n = normals[side], t{-n.z, 0, n.x}; // t: entlang der Seite
        const Vec3 c = base + n * half;
        for (const Vec3& corner : {c - t * half, c + t * half, c + t * half + Vec3{0, height, 0}, c - t * half + Vec3{0, height, 0}})
            mesh.vertices.push_back({corner, n, color});
        const uint32_t v = first + (uint32_t)side * 4;
        mesh.indices.insert(mesh.indices.end(), {v, v + 2, v + 1, v, v + 3, v + 2});
    }
}
} // namespace

void appendSceneStatic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, MeshData& mesh,
                       bool match) {
    std::vector<Piece> pieces;
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const WorldPlacement p = scene.placement(e, terrain);
        switch (def->kind) {
        case AssetKind::Model:
            if (!renderer.hasModel(def->model)) appendBed(mesh, p.position, p.yaw, 0x8E2E22); // Ersatzmodell
            break;
        case AssetKind::Banner: appendCampBanner(mesh, p.position, p.yaw, 0xB8402C); break;
        case AssetKind::Resource:
            if (!match) appendResourceNode(mesh, sceneResource(*def, p), (int)e.id, 0);
            break;
        case AssetKind::Piece:
            if (!match) pieces.push_back(scenePiece((PieceKind)def->sub, p));
            break;
        case AssetKind::Village: // nur zum Ansehen (Editor, Szene allein): in der Partie steht es nur im Angriff
            if (!match) appendVillage(mesh, terrain, p.position, scene.seed + e.id);
            break;
        case AssetKind::Light:
            appendPole(mesh, p.position, kTorchHeight * p.scale, 0.05f * p.scale, linearColorFromHex(0x4A3220));
            break;
        default: break; // Bäume: World; Nexus und Modelle: bewegt; Gruppen und Spawnpunkte: unsichtbar
        }
    }
    for (const Piece& piece : pieces) appendPiece(mesh, piece, terrain);
}

void appendSceneDynamic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, double time,
                        const Vec3& wind, MeshData& mesh, std::vector<ModelInstance>& models,
                        std::vector<PointLight>& lights, std::vector<ParticleInstance>& particles, bool match) {
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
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
        case AssetKind::Light: { // Flamme und Licht wie eine getragene Fackel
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
                        const Vec3& eye, MeshData& mesh, std::vector<ModelInstance>& models) {
    for (const SceneEntity& e : scene.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Enemy) continue;
        const WorldPlacement p = scene.placement(e, terrain);
        if (length(p.position - eye) > kFigureRange) continue;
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
