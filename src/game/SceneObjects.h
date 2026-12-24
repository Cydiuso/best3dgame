#pragma once

#include <span>
#include <vector>

#include "models/Materials.h"
#include "renderer/LightData.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "renderer/ParticleData.h"
#include "rules/Match.h"
#include "scene/Scene.h"

class Renderer;
class Terrain;

// Objects of a scene that no dedicated renderer draws (trees stand in the World) – shared by editor and game
// (best3dgame --scene), so both show the same.
//
// Split by cost: the static things (camp banner, gathering spots, building pieces, fallback bed) are built once and
// uploaded fixed; the moving things (the crystal, torches with flame and light, models from files) every frame.
//
// parts (optional): which object of the scene produced which triangles and model placements – the editor draws the
// outline of the selection from it.
struct SceneParts {
    struct Triangles {
        uint32_t entity = 0, firstIndex = 0, indexCount = 0; // in the mesh passed along
    };
    struct Model {
        uint32_t entity = 0, instance = 0; // index in the models passed along
    };
    std::vector<Triangles> triangles;
    std::vector<Model>     models;
    std::vector<Triangles> surfaces; // triangles in the surface mesh (shapes covered with a material: buildSurfaces)
};

// Shapes covered with a material of the project (SceneEntity::material, models/Materials.h) are no part of the mesh
// the other objects go into: appendSceneStatic and appendSceneLive only note them here, and buildSurfaces then makes
// their mesh - the triangles of a material together, so the renderer draws each material once. Without materials
// (nullptr, or the project does not have the one a shape names) a shape shows its built-in look
struct SurfaceBatch {
    std::span<const MaterialLook> materials; // of the project (MaterialSet::looks)
    struct Shape {
        int    material = 0; // index into materials
        size_t entity = 0;   // index into Scene::entities
    };
    std::vector<Shape> shapes;
    // The material a shape is covered with, -1 = its look (none named, not one of the project, collision only)
    int materialOf(const SceneEntity& entity) const;
};
// The mesh of the shapes noted (appended to mesh; the batch is empty afterwards). parts: which object made which
// triangles of it (SceneParts::surfaces)
void buildSurfaces(const Scene& scene, const Terrain& terrain, SurfaceBatch& batch, SurfaceMesh& mesh,
                   SceneParts* parts = nullptr);

// Append the static things to mesh. match: the scene is the map of a match on the server – gathering spots, building
// pieces, structures and the camp of the enemies then come from there (changing state) and are left out here
// gatherDefs: the templates of the gathering spots of the project (their look); without them a placed spot is drawn
// as branches, or as an older scene names it
// surfaces: shapes covered with a material of the project are noted there instead (see SurfaceBatch)
void appendSceneStatic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, MeshData& mesh,
                       bool match = false, SceneParts* parts = nullptr, std::span<const GatherDef> gatherDefs = {},
                       SurfaceBatch* surfaces = nullptr);

// Live objects of a match (scene/LiveObjects.h: what the logic moves, turns and hides): their blocks, shapes and
// fallback models as they stand right now – every frame, because they move. The fixed mesh leaves them out
// (SceneEntity::moves), hidden ones are not drawn. indices: into Scene::entities (LiveObject::members)
void appendSceneLive(const Scene& scene, const Terrain& terrain, const Renderer& renderer, std::span<const size_t> indices,
                     MeshData& mesh, SurfaceBatch* surfaces = nullptr);

// Index of a model file including its requested grid size, or files.size() if missing.
size_t sceneModelIndex(const SceneEntity& entity, std::span<const ModelSpec> files);

// Moving things of this frame: time = game time (s, flicker and crystal), wind = direction * strength (flames)
// modelFiles: the model files of the project as uploaded behind the fixed models (index = ModelId::Count + position;
// models/ImportedModels.h loadProjectModels) – objects of the kind ModelFile show theirs; one that is not loaded is a
// bare pole, so it can still be seen and selected
void appendSceneDynamic(const Scene& scene, const Terrain& terrain, const Renderer& renderer, double time,
                        const Vec3& wind, MeshData& mesh, std::vector<ModelInstance>& models,
                        std::vector<PointLight>& lights, std::vector<ParticleInstance>& particles, bool match = false,
                        SceneParts* parts = nullptr, std::span<const ModelSpec> modelFiles = {});

// The boxes of mist of the scene (AssetKind::Fog, not hidden) for the renderer (FrameData::fogVolumes)
void appendSceneFogs(const Scene& scene, const Terrain& terrain, std::vector<FogVolumeInstance>& fogs);

// Shape (AssetKind::Shape): box with a slanting top, wedge, stairs or sphere in its look – the same parts as its
// collision (sceneShape)
void appendShape(MeshData& mesh, const SceneEntity& entity, ShapeKind kind, const WorldPlacement& placement);

// Loose object (AssetKind::Loose, world/PropPhysics.h): traffic cone or crate standing on position, turned by rotation
// (in the match the game draws it where the physics has it)
void appendLooseProp(MeshData& mesh, LooseKind kind, const Vec3& position, const Quat& rotation);

// Pickups (AssetKind::Pickup, kind = AssetDef::sub; 0 = jump spring): float, rotate and glow. In the match the game
// only draws what currently lies there (MatchState::pickupsTaken)
void appendPickup(MeshData& mesh, const Vec3& position, int kind, float time);

// A projectile of the logic with the look "bullet" ("Shoot projectile", ProjectileLook::Bullet): a brass slug pointing
// along its flight and a thin pale streak behind it - lit like the map around it, it gives no light of its own
void appendBullet(MeshData& mesh, const Vec3& position, const Vec3& velocity, float maxStreak = 3.0f);

// Placed enemies (AssetKind::Enemy) as standing figures – only for viewing (editor, scene alone): in a match the server
// places them as guards, then they come from there like all enemies. defs: enemy kinds of the project (MonsterDef::name
// = template; empty = a template without values). eye: camera – every figure is its own mesh per frame, those farther away
// than kFigureRange are left out
constexpr float kFigureRange = 250.0f; // m, like the models from files (ModelRenderer)
void appendSceneEnemies(const Scene& scene, const Terrain& terrain, std::span<const MonsterDef> defs, float time,
                        const Vec3& eye, MeshData& mesh, std::vector<ModelInstance>& models,
                        SceneParts* parts = nullptr);
// Enemy kind of a placed enemy: the template with its name, otherwise the first (without defs: one without values)
const MonsterDef& sceneEnemyDef(const SceneEntity& entity, std::span<const MonsterDef> defs);

// A structure (rules/Structure.h) with the look of its template: its model from the project, otherwise the built-in
// one – a crystal above a stone base that shows the damage, a building piece (models/StructureModels.h), a bed
struct StructureDraw {
    float    time = 0;            // s (the crystal moves)
    uint32_t blanket = 0x7A6A58;  // a bed: the color of its owner (sRGB; nobody: undyed wool)
    bool     bedModel = false;    // the bed from its model file is loaded (otherwise the fallback model)
    bool     ghost = false;       // preview while building: glowing green (ok) or red
    bool     ok = true;
};
// terrain: the ground it stands on (walls reach down on a slope); nullptr = flat at the height of its position
void appendStructure(MeshData& mesh, std::vector<ModelInstance>& models, const StructureDef& def, const StructureView& s,
                     const Terrain* terrain, const StructureDraw& draw);
// Its picture never changes by itself (a building piece without a model of its own): the game keeps those of a match
// in one fixed mesh instead of building them per frame
bool structureIsStatic(const StructureDef& def);
// The structure a placed object of a map is: its spot from the pose of the object (snapped into the grid if its
// template stands there), full health
StructureView sceneStructureView(const StructureDef& def, const WorldPlacement& placement, const Terrain& terrain);
// Placed structures (AssetKind::Structure) – only for viewing (editor, scene alone): in a match the server places them
// and they come from there. defs: the templates of the project (StructureDef::name; empty = the built-in look)
void appendSceneStructures(const Scene& scene, const Terrain& terrain, std::span<const StructureDef> defs, float time,
                           bool bedModel, MeshData& mesh, std::vector<ModelInstance>& models, SceneParts* parts = nullptr);
// Template of a placed structure: the one with its name ("look:KEY" from an older scene: the first with that look),
// otherwise the first of the base type (without: the default)
const StructureDef& sceneStructureDef(const SceneEntity& entity, std::span<const StructureDef> defs);

// Start point of the scene: first spawn point (position and view direction in radians); false = none placed
bool sceneSpawn(const Scene& scene, const Terrain& terrain, Vec3& feet, float& yaw);
