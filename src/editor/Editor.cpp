#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <iomanip>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "game/SceneObjects.h"
#include "effects/TorchFire.h"
#include "game/SkyLight.h"
#include "math/RayMesh.h"
#include "models/ImportedModels.h"
#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "models/PropModels.h"
#include "models/TreeModels.h"
#include "platform/Clock.h"
#include "platform/Keys.h"
#include "renderer/TerrainData.h"
#include "rules/Resources.h"
#include "renderer/passes/HudRenderer.h"
#include "world/DayCycle.h"

namespace {
constexpr float kGlow = 8.0f; // character.frag material "glow": own color, independent of the light

Vec3 glow(uint32_t rgb) {
    const Vec3 c = linearColorFromHex(rgb);
    return {c.x + 2.0f * kGlow, c.y, c.z};
}

// Glowing line (thin prism), for markers in the viewport
void line(MeshData& mesh, const Vec3& a, const Vec3& b, const Vec3& color, float half = 0.03f) {
    const Vec3 d = b - a;
    if (length(d) < 1e-4f) return;
    const Vec3 dir = normalize(d);
    const Vec3 u = normalize(cross(std::abs(dir.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, dir)) * half;
    const Vec3 v = cross(dir, u);
    const Vec3 offsets[4] = {u, v, u * -1.0f, v * -1.0f};
    const uint32_t base = (uint32_t)mesh.vertices.size();
    for (const Vec3& o : offsets) {
        const Vec3 n = normalize(o);
        mesh.vertices.push_back({a + o, n, color});
        mesh.vertices.push_back({b + o, n, color});
    }
    for (uint32_t k = 0; k < 4; ++k) {
        const uint32_t p0 = base + 2 * k, p1 = p0 + 1, q0 = base + 2 * ((k + 1) % 4), q1 = q0 + 1;
        mesh.indices.insert(mesh.indices.end(), {p0, q0, p1, p1, q0, q1});
    }
}

// Circle that follows the terrain (brush, selection)
void groundCircle(MeshData& mesh, const Terrain& terrain, const Vec3& center, float radius, const Vec3& color,
                  float lift = 0.15f) {
    const int segments = std::clamp((int)(radius * 4.0f), 16, 64);
    Vec3 prev;
    for (int i = 0; i <= segments; ++i) {
        const float a = 2.0f * kPi * (float)i / (float)segments;
        const float x = center.x + std::cos(a) * radius, z = center.z + std::sin(a) * radius;
        const Vec3 p{x, terrain.heightAt(x, z) + lift, z};
        if (i > 0) line(mesh, prev, p, color);
        prev = p;
    }
}

// Ray o + d * t against a box rotated about the vertical axis (center, half extents along its own axes, yaw as
// SceneVolume): where the ray enters (t, m) and through which of its axes (0 x, 1 y, 2 z); false = misses
bool rayTurnedBox(const Vec3& o, const Vec3& d, const Vec3& center, const Vec3& half, float yaw, float& t, int& axis) {
    const float c = std::cos(-yaw), s = std::sin(-yaw); // ray into the axes of the box
    const Vec3 rel = o - center;
    const float origin[3] = {c * rel.x - s * rel.z, rel.y, s * rel.x + c * rel.z};
    const float dir[3] = {c * d.x - s * d.z, d.y, s * d.x + c * d.z};
    const float h[3] = {half.x, half.y, half.z};
    float t0 = 0, t1 = 1e9f;
    axis = -1;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(dir[a]) < 1e-6f) {
            if (std::abs(origin[a]) > h[a]) return false; // parallel and beside the box
            continue;
        }
        const float ta = (-h[a] - origin[a]) / dir[a], tb = (h[a] - origin[a]) / dir[a];
        if (std::min(ta, tb) > t0) {
            t0 = std::min(ta, tb);
            axis = a;
        }
        t1 = std::min(t1, std::max(ta, tb));
        if (t0 > t1) return false;
    }
    t = t0;
    return true;
}

// Bounding box of a shape or volume in the world: center, half extents, yaw
void sizedBox(const SceneEntity& e, const WorldPlacement& p, Vec3& center, Vec3& half) {
    half = e.size * (0.5f * p.scale);
    center = p.position + Vec3{0, half.y, 0};
}

// The boxes of the markers, as volumes: only the editor shows them
void appendMarkerBoxes(const Scene& scene, const Terrain& terrain, std::vector<SceneVolume>& boxes) {
    for (const SceneEntity& e : scene.entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Marker && !e.hidden) {
            const WorldPlacement p = scene.placement(e, terrain);
            Vec3 center, half;
            sizedBox(e, p, center, half);
            boxes.push_back({e.id, e.name, center, half, p.yaw});
        }
}

// Ring lying in the plane of a surface (normal n) around center – marker where something is placed
void surfaceRing(MeshData& mesh, const Vec3& center, const Vec3& n, float radius, const Vec3& color) {
    const Vec3 u = normalize(cross(std::abs(n.y) < 0.9f ? Vec3{0, 1, 0} : Vec3{1, 0, 0}, n)), v = cross(n, u);
    const Vec3 lifted = center + n * 0.06f; // a touch above it, so the surface does not cover it
    Vec3 prev;
    for (int i = 0; i <= 32; ++i) {
        const float a = 2.0f * kPi * (float)i / 32.0f;
        const Vec3 p = lifted + (u * std::cos(a) + v * std::sin(a)) * radius;
        if (i > 0) line(mesh, prev, p, color);
        prev = p;
    }
}

} // namespace

// Approximate size of an object for selection and marker: center above the foot point and radius (m)
void Editor::entityBounds(const SceneEntity& e, const WorldPlacement& p, Vec3& center, float& radius) const {
    const AssetDef* def = findAsset(e.asset);
    if (!e.model.empty()) {
        if (const auto* mesh = placedMesh(e)) {
            center = p.position + rotate(quatFromAxisAngle({0, 1, 0}, -p.yaw), mesh->center) * p.scale;
            radius = mesh->radius * p.scale;
            return;
        }
    }
    if (def && def->kind == AssetKind::Light && def->sub == 1) {
        center = p.position;
        radius = 0.19f;
        return;
    }
    const float variant = e.variant;
    float height = 1.6f;
    radius = 0.9f;
    if (e.hasSize()) { // volumes and shapes: their box
        const Vec3 size = e.size * p.scale;
        height = size.y;
        radius = 0.5f * length(size);
    } else if (def && def->kind == AssetKind::Tree) {
        const int species = plants_ ? plants_->meant(e.templateName) : -1;
        const size_t model = species >= 0 ? (size_t)plants_->modelOf(species, variant) : treeData_.models.size();
        if (model < treeData_.models.size()) height = treeData_.models[model].height * p.scale;
        radius = std::max(1.2f, height * 0.22f);
    } else if (def && (def->kind == AssetKind::Crystal || def->kind == AssetKind::Structure)) {
        height = 4.0f * p.scale;
        radius = 2.0f * p.scale;
    } else if (def && def->kind == AssetKind::EnemySpawn) { // its marker
        height = 2.4f;
        radius = 1.4f;
    } else if (def && def->kind == AssetKind::Block) {
        height = kBlockSize;
        radius = 1.3f;
    } else {
        height *= p.scale;
        radius *= p.scale;
    }
    center = p.position + Vec3{0, height * 0.5f, 0};
}

// ---------------------------------------------------------------------------------------------------------------------
// Scene
// ---------------------------------------------------------------------------------------------------------------------
void Editor::newCustomScene(const std::string& name, float halfSize) {
    rememberSceneView();
    scene_ = Scene::customMap(name, halfSize, 0.0f);
    select(0);
    loadSceneWorld();
    camera_ = {.position = {0, 25, std::min(halfSize, 60.0f)}, .yaw = 0, .pitch = radians(-22)};
    changed_ = true;
}

void Editor::newSeedScene(const std::string& name, uint32_t seed, const std::string& landscape) {
    rememberSceneView();
    scene_ = Scene::seedMap(name, seed, landscape);
    select(0);
    loadSceneWorld();
    camera_ = {.position = {0, world_->terrain().heightAt(0, 30) + 20, 30}, .yaw = 0, .pitch = radians(-15)};
    changed_ = true;
}

void Editor::newFlatScene(const std::string& name) {
    rememberSceneView();
    scene_ = Scene::flatMap(name);
    select(0);
    loadSceneWorld();
    flatCamera_ = {.x = 0, .y = 6, .pixels = 4};
    changed_ = true;
}

bool Editor::openScene(const std::string& name, bool adoptProject) {
    std::string error;
    std::optional<Scene> loaded = loadSceneNamed(name, error, project_.name);
    if (!loaded) {
        status_ = tr("Cannot open the scene: ") + error;
        statusUntil_ = time_ + 6;
        logInfo("Editor: {}", status_);
        return false;
    }
    rememberSceneView();
    scene_ = std::move(*loaded);
    if (!adoptProject) project_.takeStandIns(*scene_); // (otherwise below: those of its own project)
    select(0);
    loadSceneWorld();
    changed_ = false;
    logInfo("Editor: scene \"{}\" opened ({} objects, {})", scene_->name, scene_->entities.size(),
            scene_->terrainMode == Scene::TerrainMode::Custom ? "custom map" : "seed mode");
    if (adoptProject) adoptProjectFor(scene_->name);
    project_.takeStandIns(*scene_); // (it may name a template of a package the project made its own since)
    restoreSceneView();
    showPlacedType();
    // Instances of prefabs that changed since the scene was saved follow them now (scene/Prefabs.h)
    if (const int filled = syncScenePrefabs(false); filled > 0)
        say(trn("{} prefab instance follows its changed prefab - save the scene to keep it",
                "{} prefab instances follow their changed prefab - save the scene to keep it", filled),
            6);
    return true;
}

std::string Editor::sceneViewKey(const std::string& name, bool flat) const {
    return project_.name + (flat ? "\t2d\t" : "\t3d\t") + name;
}

Scene::EditorView Editor::currentView() const {
    if (scene_->flat) return {flatCamera_.x, flatCamera_.y, flatCamera_.pixels};
    return {camera_.position.x, camera_.position.y, camera_.position.z, camera_.yaw, camera_.pitch};
}

void Editor::rememberSceneView() {
    if (scene_ && !thumbnails() && !project_.name.empty())
        sceneViews_[sceneViewKey(scene_->name, scene_->flat)] = currentView();
}

void Editor::restoreSceneView() {
    auto view = scene_->flat ? scene_->editorFlatView : scene_->editorView;
    const auto found = sceneViews_.find(sceneViewKey(scene_->name, scene_->flat));
    if (found != sceneViews_.end()) view = found->second;
    if (!scene_->flat) {
        const float h = scene_->groundAt(world_->terrain(), 0, 30);
        camera_ = {.position = {0, h + 20, 30}, .yaw = 0, .pitch = radians(-18)};
        if (view) camera_ = {.position = {view->x, view->y, view->z}, .yaw = view->yaw, .pitch = view->pitch};
    } else if (view) {
        flatCamera_ = {.x = view->x, .y = view->y, .pixels = view->z};
    } else {
        flatCamera_ = {.x = 0, .y = 6, .pixels = 4};
        if (const PixelGround& g = scene_->ground; !g.empty()) { // painted ground: all of it, as large as it fits
            const float wide = (viewRight() - viewLeft()) / FlatView::kPixelsPerMeter / std::max(g.right() - g.left, 1.0f);
            const float tall = (viewBottom() - viewTop()) / FlatView::kPixelsPerMeter / std::max(g.top() - g.bottom, 1.0f);
            const float fits = std::min(wide, tall);
            flatCamera_ = {.x = (g.left + g.right()) * 0.5f, .y = (g.bottom + g.top()) * 0.5f,
                           .pixels = fits < 1.0f ? kMinFlatPixels : std::min(std::floor(fits), 4.0f)};
        }
        for (const SceneEntity& e : scene_->entities)
            if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Spawn) {
                const WorldPlacement p = scene_->placement(e, world_->terrain());
                flatCamera_.x = p.position.x + 6.0f;
                flatCamera_.y = p.position.y + 3.0f;
                break;
            }
    }
}

// Explicit save still supplies a starting view for anyone opening the scene for the first time.
void Editor::keepView() {
    if (!scene_) return;
    (scene_->flat ? scene_->editorFlatView : scene_->editorView) = currentView();
}

// Whether the view moved since the scene was saved (saving then keeps it, even with nothing else changed)
bool Editor::viewMoved() const {
    if (!scene_) return false;
    auto differs = [](const std::optional<Scene::EditorView>& kept, Scene::EditorView now) {
        return !kept || std::abs(kept->x - now.x) + std::abs(kept->y - now.y) + std::abs(kept->z - now.z) > 0.05f ||
               std::abs(kept->yaw - now.yaw) + std::abs(kept->pitch - now.pitch) > 0.01f;
    };
    return differs(scene_->flat ? scene_->editorFlatView : scene_->editorView, currentView());
}

void Editor::saveScene() {
    if (!scene_) return;
    followProjectName();
    if (nameTaken()) return;
    keepView();
    std::string error;
    // (into the project: its scenes belong to it – one opened from the shared folder becomes its own copy)
    if (scene_->save(sceneDirFor(scene_->name, project_.name), error)) {
        changed_ = false;
        recoveryAfterSave();
        sceneListAt_ = -100; // a new scene gets its card in the asset browser
        status_ = tr("Saved: ") + scene_->name;
    } else {
        status_ = tr("Saving failed: ") + error;
    }
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

void Editor::playScene() {
    // Like "Play" in Unreal/Unity: save, then start the game with this scene in its own window (best3dgame --scene
    // NAME, locally; figure at the spawn point). A game still running from before is replaced
    if (!scene_) return;
    // If the scene is the map of the loaded project, both belong together: play as a match with its rules and play
    // style (otherwise e.g. a jump-and-run level would run without side view, as a scene alone)
    // So does a project that starts as a player starts it (its "play" line: title or save) - always that way
    // And a level the rules build from a scene (a template names it): the project begins with it right away
    if (sceneIsPlan()) {
        if (!playsInEditor()) saveScene();
        if (!playsInEditor() && changed_) return;
        tryScene_ = scene_->name;
        playProject();
        tryScene_.clear();
        return;
    }
    if ((!project_.map.empty() && project_.map == scene_->name) || project_.playStart != Project::PlayStart::Map) {
        playProject();
        return;
    }
    stopPlaying();
    if (playsInEditor()) { // (plays the scene as it is, saved or not)
        startPlayInEditor(false);
        return;
    }
    saveScene();
    if (changed_) return; // saving did not work (the message is shown at the top)
#ifdef _WIN32
    const std::filesystem::path program = executableDir() / "best3dgame.exe";
#else
    const std::filesystem::path program = executableDir() / "best3dgame";
#endif
    std::string error;
    const std::filesystem::path log = userDataDir() / "editor" / "play.log"; // output of the game
    std::vector<std::string> args{"--scene", scene_->name, "--project", project_.name};
    for (std::string& a : playArguments()) args.push_back(std::move(a));
    if (startProcess(program, args, log, playProcess_, error)) {
        // (a scene alone is no match: there is no server for it – online needs the scene as the map of the project)
        status_ = playMode_ == PlayMode::TwoPlayers
                      ? trf("{} plays alone in a window - online only plays the map of the project", scene_->name)
                      : tr("The game is starting: ") + scene_->name;
    } else {
        status_ = tr("The game cannot be started: ") + error;
    }
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

Project Editor::shownProject() const {
    Project shown = project_;
    shown.applySettings({});
    return shown;
}

// What the landscape of the project makes of the open scene
WorldSettings Editor::sceneWorldSettings() const { return shownProject().worldSettings({}, &*scene_); }

// A landscape from a seed follows the templates of the project (its landscape changed in another tab, undo); a map of
// its own only takes over sky and clock
void Editor::followLandscape() {
    if (!scene_ || !world_) return;
    const WorldSettings now = sceneWorldSettings();
    if (now == sceneSettings_) return;
    if (scene_->terrainMode == Scene::TerrainMode::Seed) loadSceneWorld(false);
    else sceneSettings_ = now;
}

WorldClock Editor::sceneClock() const {
    WorldClock day;
    day.setWorld(sceneSettings_); // (when the sun rises and sets)
    return clockAtHours(scene_->hours, 0.5f, day);
}

void Editor::loadSceneWorld(bool fresh) {
    Clock clock;
    if (fresh) {
        ++documents_; // another scene: nothing to undo
        treeFolded_.clear(); // ... and the aids of the list of the objects begin anew
        hiddenIds_.clear();
        lockedIds_.clear();
        hiddenAll_.clear();
        lockedAll_.clear();
        treeSearch_.clear();
    }
    refreshPlants();
    plantsChanged_ = false;
    sceneSettings_ = sceneWorldSettings();
    if (scene_->terrainMode == Scene::TerrainMode::Custom)
        world_ = std::make_unique<World>(scene_->seed, scene_->worldGrid(), std::span<const Tree>{}, WorldSettings{}, plants_);
    else
        world_ = std::make_unique<World>(scene_->seed, sceneSettings_, plants_);
    wind_.reset(scene_->seed);
    std::vector<WaterSurface> surfaces;
    const MeshData water = world_->buildWaterMesh(surfaces);
    // (a custom map keeps its terrain data: the brush then only computes the part it changed anew)
    terrainData_ = world_->buildTerrainData();
    renderer_.uploadWorld(terrainData_, world_->buildTerrainShadowMesh(), water, surfaces);
    renderer_.showGround(!scene_->noGround);
    if (scene_->terrainMode != Scene::TerrainMode::Custom) terrainData_ = {};
    terrainRectValid_ = false;
    renderer_.uploadWaterfalls(world_->buildWaterfallMesh());
    sceneDetails_ = Project::detailsOf(shownProject().templates, project_.groundLandscape(&*scene_));
    reloadGround();
    uploadDetails();
    renderer_.uploadBuildings({});
    if (!hasTreeData_ || treeSeed_ != scene_->seed) {
        treeData_ = buildTreeData({}, plants_ ? *plants_ : noPlants(), scene_->seed); // models once per seed
        treeSeed_ = scene_->seed;
        hasTreeData_ = true;
        treeModelsUploaded_ = false;
    }
    uploadTrees();
    grass_.reset(*world_, scene_->seed);
    setGrassBare();
    terrainDirty_ = false;
    logInfo("Editor: world built in {:.0f} ms", clock.tick() * 1000.0f);
}

// After the heights of a custom map have changed (brush, undo). Only the rectangle that changed (terrainRect_) is
// computed and loaded anew, without waiting for the GPU – the whole terrain took 60 to 80 ms, the part of a brush
// stroke takes well below 1 ms. finished: the change is done (mouse released) – then grass, trees and the mesh for
// ray-traced shadows follow
void Editor::uploadTerrain(bool finished) {
    Clock clock;
    const bool part = terrainRectValid_ && !terrainWhole_ && terrainData_.detailStride > 0;
    if (part) {
        const TerrainRows rows = world_->updateTerrainData(terrainData_, terrainRect_[0], terrainRect_[1], terrainRect_[2], terrainRect_[3]);
        renderer_.updateTerrain(terrainData_, rows);
    } else {
        std::vector<WaterSurface> surfaces;
        const MeshData water = world_->buildWaterMesh(surfaces);
        terrainData_ = world_->buildTerrainData();
        renderer_.uploadWorld(terrainData_, world_->buildTerrainShadowMesh(), water, surfaces);
        renderer_.showGround(!scene_->noGround);
    }
    // (built as a whole and waits for the GPU: only when ray-traced shadows are on – setGfxLevel catches up otherwise)
    if (part && finished && renderer_.shadowMode() == ShadowMode::Ray)
        renderer_.uploadTerrainShadowMesh(world_->buildTerrainShadowMesh());
    else if (part && finished) terrainShadowStale_ = true;
    // Grass and trees follow the new heights when the change is done: setting the trees up waits for the GPU (one
    // frame), and grass set up anew several times per second would never be there while painting
    if (finished || !part) {
        grass_.reset(*world_, scene_->seed);
        setGrassBare();
        if (std::ranges::any_of(scene_->entities, [](const SceneEntity& e) { return e.asset == "plant"; }) || !part)
            uploadTrees();
    }
    if (!part) terrainShadowStale_ = false; // (the whole terrain went up with its shadow mesh)
    terrainDirty_ = false;
    terrainRectValid_ = terrainWhole_ = false;
    lastTerrainUpload_ = time_;
    if (finished || !part) logInfo("Editor: terrain uploaded anew in {:.1f} ms{}", clock.tick() * 1000.0f, part ? " (the changed part)" : "");
}

// The heights in this rectangle (m) have changed: uploadTerrain loads it anew
void Editor::noteTerrainChange(float x0, float z0, float x1, float z1) {
    // One grid point more on every side (their normals); a change at the edge of the map changes the flat land beyond
    // it as far as the world reaches – then the whole terrain is loaded
    const float margin = HeightGrid::kSpacing, edge = scene_->grid ? scene_->grid->halfSize - margin : 0.0f;
    x0 -= margin, z0 -= margin, x1 += margin, z1 += margin;
    if (x0 <= -edge || z0 <= -edge || x1 >= edge || z1 >= edge) terrainWhole_ = true;
    if (!terrainRectValid_) {
        terrainRect_[0] = x0, terrainRect_[1] = z0, terrainRect_[2] = x1, terrainRect_[3] = z1;
    } else {
        terrainRect_[0] = std::min(terrainRect_[0], x0), terrainRect_[1] = std::min(terrainRect_[1], z0);
        terrainRect_[2] = std::max(terrainRect_[2], x1), terrainRect_[3] = std::max(terrainRect_[3], z1);
    }
    terrainRectValid_ = true;
    terrainDirty_ = true;
}

bool Editor::clearingsChanged() {
    std::vector<GrassBare> now;
    if (scene_ && world_ && scene_->terrainMode == Scene::TerrainMode::Seed) now = shownScene().treeClearings(world_->terrain());
    if (now == treeClearings_) return false;
    treeClearings_ = std::move(now);
    return true;
}

void Editor::uploadTrees() {
    const Terrain& terrain = world_->terrain();
    clearingsChanged();
    std::vector<Tree> trees;
    trees.reserve(world_->trees().size());
    for (const Tree& t : world_->trees())
        if (!World::inClearing(t.x, t.z, treeClearings_)) trees.push_back(t);
    worldTrees_ = (uint32_t)trees.size();
    const std::vector<Tree> placed = shownScene().trees(terrain, world_->plants()); // (without what the list hides)
    trees.insert(trees.end(), placed.begin(), placed.end());
    setTreePlacements(treeData_, trees, scene_->seed);
    // Models only once per seed; afterwards only the placements change (much faster, no new mesh)
    if (treeModelsUploaded_) {
        renderer_.updateTreePlacements(treeData_);
    } else {
        renderer_.uploadTrees(treeData_);
        treeModelsUploaded_ = true;
        previewPlant_.reset();
    }
}

void Editor::uploadDetails() {
    const bool land = scene_->terrainMode == Scene::TerrainMode::Seed && sceneSettings_.generated();
    renderer_.uploadProps(land ? buildProps(*world_, scene_->seed, loadDetails(sceneDetails_, projectDirFor(project_.name) / "models", &materials_, &project_),
                                            Project::gatherDefsOf(project_.templates))
                               : MeshData{});
    detailModelsChanged_ = false;
    detailsRevision_ = projectRevision_;
}

bool Editor::detailsChanged() {
    if (detailsRevision_ == projectRevision_ && !detailModelsChanged_) return false;
    detailsRevision_ = projectRevision_;
    std::vector<DetailDef> now = Project::detailsOf(shownProject().templates, project_.groundLandscape(&*scene_));
    if (now == sceneDetails_ && !(detailModelsChanged_ && std::ranges::any_of(now, [](const DetailDef& d) { return !d.model.empty(); }))) {
        detailModelsChanged_ = false;
        return false;
    }
    sceneDetails_ = std::move(now);
    return true;
}

void Editor::refreshPlants() {
    std::shared_ptr<const PlantCatalog> now = Project::plantCatalogOf(shownProject().templates);
    if (now ? plants_ && *now == *plants_ : !plants_) return;
    plants_ = std::move(now);
    hasTreeData_ = false; // (other models)
    plantsChanged_ = true;
}

void Editor::markChanged(bool trees) {
    changed_ = true;
    if (trees || clearingsChanged()) uploadTrees(); // (a house moved: the plants of the landscape make room elsewhere)
    if (world_) setGrassBare(); // (a slab moved: the grass follows)
}

void Editor::setGrassBare() {
    if (scene_->noGround || !sceneSettings_.generated() || !sceneSettings_.grass) // (no ground or a bare one: no grass)
        grass_.setBare({GrassBare{.halfWidth = Terrain::kHalfSize, .halfLength = Terrain::kHalfSize}});
    else
        grass_.setBare(shownScene().grassBare(world_->terrain())); // no grass under roads, floors and blocks
}

// ---------------------------------------------------------------------------------------------------------------------
// Viewport
// ---------------------------------------------------------------------------------------------------------------------
bool Editor::overViewport() const {
    const Input& in = window_->input();
    if (dividerBusy() || scrollDrag_ || scenesOpen_) return false; // belongs to the edge, to the bar that is held
    return in.mouseX() >= viewLeft() && in.mouseX() < viewRight() && in.mouseY() >= viewTop() &&
           in.mouseY() < viewBottom();
}

bool Editor::cursorRay(Vec3& origin, Vec3& dir) const {
    // The scene only lies in the section between the panels (Renderer::setSceneRect)
    const float W = viewRight() - viewLeft(), H = viewBottom() - viewTop();
    if (W <= 0 || H <= 0) return false;
    const Input& in = window_->input();
    const float nx = 2.0f * (in.mouseX() - viewLeft()) / W - 1.0f, ny = 2.0f * (in.mouseY() - viewTop()) / H - 1.0f;
    const float t = std::tan(radians(camera_.fovYDegrees) * 0.5f);
    // Axes like fpsView: forward, right, up
    const Vec3 f = forwardFromYawPitch(camera_.yaw, camera_.pitch);
    const Vec3 r{std::cos(camera_.yaw), 0.0f, std::sin(camera_.yaw)};
    const Vec3 u = cross(r, f);
    origin = camera_.position;
    dir = normalize(f + r * (nx * t * W / H) - u * (ny * t));
    return true;
}

// Where an object lands under the mouse: the nearest of terrain and the surfaces of the objects of the scene (their
// triangles as the frame draws them – boxes, shapes, building pieces, ...). On a wall or underside too: the
// object then sticks in it at that height
bool Editor::groundUnderCursor(Vec3& out, Vec3* normal, bool skipSelection) const {
    if (flatScene()) { // a map in 2D: the point of the plane (EditorFlat.cpp)
        if (normal) *normal = {0, 1, 0};
        return flatPoint(out);
    }
    float best = 1e9f;
    bool hit = terrainUnderCursor(out, best);
    Vec3 n{0, 1, 0};
    if (hit) n = world_->terrain().normalAt(out.x, out.z);
    Vec3 o, d;
    float t = 0;
    Vec3 surface;
    if (world_ && scene_ && cursorRay(o, d) && sceneHit(o, d, best, skipSelection, t, surface)) {
        hit = true;
        out = o + d * t;
        n = surface;
        // Also on a wall or underside: the object sits right there (its foot point on the surface, it sticks in the
        // wall). A touch in front of it, so that a block placed at the side of a block means the neighboring column
        out = out + surface * 0.02f;
    }
    if (normal) *normal = n;
    return hit;
}

// The surface straight below a point: an object of the scene or the terrain (n: its normal)
Vec3 Editor::surfaceBelow(const Vec3& from, bool skipSelection, Vec3* n) const {
    const Terrain& terrain = world_->terrain();
    const float ground = scene_->groundAt(terrain, from.x, from.z); // (no ground: the plane y = 0)
    float t = 0;
    Vec3 surface;
    if (from.y > ground && sceneHit(from, {0, -1, 0}, from.y - ground, skipSelection, t, surface)) {
        if (n) *n = surface;
        return from - Vec3{0, t, 0};
    }
    if (n) *n = terrain.normalAt(from.x, from.z);
    return {from.x, ground, from.z};
}

namespace {
// Transform the ray once, leaving the triangle data shared by all placements.
bool rayModel(const ModelData& mesh, const WorldPlacement& pose, Vec3 o, Vec3 d, float& t, Vec3& normal) {
    if (pose.scale <= 0) return false;
    const Quat inverse = quatFromAxisAngle({0, 1, 0}, pose.yaw);
    o = rotate(inverse, o - pose.position) * (1 / pose.scale);
    d = rotate(inverse, d);
    const Vec3 offset = o - mesh.center;
    const float b = dot(offset, d), c = dot(offset, offset) - mesh.radius * mesh.radius;
    if (c > 0 && (b > 0 || b * b < c)) return false;
    float distance = t / pose.scale;
    if (!rayMesh(mesh, 0, (uint32_t)mesh.indices.size(), o, d, distance, normal)) return false;
    t = distance * pose.scale;
    normal = rotate(quatFromAxisAngle({0, 1, 0}, -pose.yaw), normal);
    return true;
}
} // namespace

// Nearest hit of the ray o + d * t (t < maxT) with the triangles of the objects of the scene – meshes_ as the last frame
// built it, by object (sceneParts_; markers of the editor are not among them). skipSelection: not the selected objects
// and what is below them (when dragging them). Objects whose bounds the ray misses are skipped
bool Editor::sceneHit(const Vec3& o, const Vec3& d, float maxT, bool skipSelection, float& t, Vec3& normal) const {
    if (!scene_ || !world_) return false;
    const Terrain& terrain = world_->terrain();
    bool hit = false;
    t = maxT;
    for (const SceneParts::Triangles& part : sceneParts_.triangles) {
        if (skipSelection && selectionCovers(part.entity)) continue;
        if (const SceneEntity* e = scene_->find(part.entity)) {
            Vec3 c;
            float r;
            entityBounds(*e, scene_->placement(*e, terrain), c, r);
            r = r * 1.5f + 1.0f; // the bounds are only approximate
            const Vec3 oc = o - c;
            const float b = dot(oc, d), cc = dot(oc, oc) - r * r;
            if (cc > 0 && (b > 0 || b * b < cc)) continue; // misses the sphere
        }
        const uint32_t last = std::min<uint32_t>(part.firstIndex + part.indexCount, (uint32_t)meshes_.indices.size());
        hit |= rayMesh(meshes_, part.firstIndex, last, o, d, t, normal);
    }
    for (const SceneParts::Triangles& part : sceneParts_.surfaces) { // (shapes covered with a material)
        if (skipSelection && selectionCovers(part.entity)) continue;
        const uint32_t last = std::min<uint32_t>(part.firstIndex + part.indexCount, (uint32_t)surfaces_.indices.size());
        hit |= rayMesh(surfaces_, part.firstIndex, last, o, d, t, normal);
    }
    for (const auto& part : sceneParts_.models) {
        if (skipSelection && selectionCovers(part.entity)) continue;
        const auto* e = scene_->find(part.entity);
        if (!e || e->sky || e->model.empty()) continue;
        if (const auto* mesh = placedMesh(*e))
            hit |= rayModel(*mesh, scene_->placement(*e, terrain), o, d, t, normal);
    }
    return hit;
}

bool Editor::terrainUnderCursor(Vec3& out, float& distance) const {
    Vec3 o, d;
    if (!world_ || !cursorRay(o, d)) return false;
    if (scene_ && scene_->noGround) { // a map without a ground: things are placed on the plane y = 0
        if (std::abs(d.y) < 1e-4f || -o.y / d.y <= 0) return false;
        distance = -o.y / d.y;
        out = o + d * distance;
        return true;
    }
    const Terrain& terrain = world_->terrain();
    // Steps along the ray until it changes the side of the ground, then halve the transition. The camera may be below
    // the ground (it has no collision): then the hit is where the ray comes out of it
    auto below = [&](float t) {
        const Vec3 p = o + d * t;
        return p.y <= terrain.heightAt(p.x, p.z);
    };
    const bool startsBelow = below(0);
    float prev = 0, step = 0.5f;
    for (float t = 0.5f; t < 4000.0f; t += step) {
        if (below(t) != startsBelow) {
            float a = prev, b = t;
            for (int i = 0; i < 20; ++i) {
                const float m = 0.5f * (a + b);
                (below(m) != startsBelow ? b : a) = m;
            }
            out = o + d * b;
            distance = b;
            return true;
        }
        prev = t;
        step = std::min(step * 1.03f, 8.0f);
    }
    return false;
}

uint32_t Editor::pickEntity(bool volumesOnly) const {
    if (flatScene()) return flatPick(volumesOnly); // (by the pictures of a map in 2D: EditorFlat.cpp)
    Vec3 o, d;
    if (!scene_ || !cursorRay(o, d)) return 0;
    return pickRay(o, d, volumesOnly);
}

uint32_t Editor::pickRay(const Vec3& o, const Vec3& d, bool volumesOnly) const {
    uint32_t best = 0;
    float bestT = 1e9f;
    // Volumes: where the ray enters the box. They only count if nothing else is hit – a large volume would otherwise
    // swallow every click on the objects inside it
    uint32_t bestVolume = 0;
    float bestVolumeT = 1e9f;
    // (hidden and locked objects are not selected by a click: the list of the objects still selects them)
    auto skipped = [&](uint32_t id) { return hiddenInEditor(id) || lockedInEditor(id); };
    std::vector<SceneVolume> boxes = scene_->volumes(world_->terrain());
    if (!volumesOnly) appendMarkerBoxes(*scene_, world_->terrain(), boxes);
    for (const SceneVolume& v : boxes) {
        float t = 0;
        int axis = 0;
        if (!skipped(v.entity) && rayTurnedBox(o, d, v.center, v.half, v.yaw, t, axis) && t < bestVolumeT) {
            bestVolumeT = t;
            bestVolume = v.entity;
        }
    }
    if (volumesOnly) return bestVolume;
    for (const SceneFog& f : scene_->fogs(world_->terrain())) { // boxes of mist likewise (a pit full of mist)
        float t = 0;
        int axis = 0;
        if (!skipped(f.entity) && rayTurnedBox(o, d, f.center, f.half, f.yaw, t, axis) && t < bestVolumeT) {
            bestVolumeT = t;
            bestVolume = f.entity;
        }
    }
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        if (e.sky || e.collisionOnly || (def && (def->kind == AssetKind::Volume || def->kind == AssetKind::Fog || def->kind == AssetKind::Marker)) ||
            skipped(e.id))
            continue; // volumes, markers and mist: above
        const WorldPlacement p = scene_->placement(e, world_->terrain());
        if (!e.model.empty()) {
            if (const auto* mesh = placedMesh(e)) {
                Vec3 normal;
                if (rayModel(*mesh, p, o, d, bestT, normal)) best = e.id;
                continue;
            }
        }
        if (def && def->kind == AssetKind::Shape) { // a body of any size: its box instead of a sphere around it
            Vec3 center, half;
            sizedBox(e, p, center, half);
            float t = 0;
            int axis = 0;
            if (rayTurnedBox(o, d, center, half, p.yaw, t, axis) && t < bestT) {
                bestT = t;
                best = e.id;
            }
            continue;
        }
        Vec3 c;
        float r;
        entityBounds(e, p, c, r);
        // Ray against sphere
        const Vec3 oc = o - c;
        const float b = dot(oc, d), cc = dot(oc, oc) - r * r, disc = b * b - cc;
        if (disc < 0) continue;
        const float t = -b - std::sqrt(disc);
        if (t > 0 && t < bestT) {
            bestT = t;
            best = e.id;
        }
    }
    return best ? best : bestVolume;
}

// Side or corner of the selected volume or shape under the mouse: a corner if the mouse is near one that faces the
// camera, otherwise the side of its box the ray enters through
bool Editor::pickPart(Handle& kind, int& index) const {
    const SceneEntity* e = scene_ && alsoSelected_.empty() ? scene_->find(selected_) : nullptr;
    SizeBox b;
    Vec3 o, d;
    if (!e || !sizeBoxOf(*e, b) || !cursorRay(o, d)) return false;
    const Input& in = window_->input();
    auto faceShown = [&](int f) { return dot(b.normal(f), camera_.position - b.face(f)) > 0; };
    float bestCorner = 12 * s();
    index = -1;
    for (int k = 0; k < 8 && !b.sphere; ++k) {
        float x, y;
        if (!(faceShown(k & 1 ? 0 : 1) || faceShown(k & 2 ? 2 : 3) || faceShown(k & 4 ? 4 : 5)) || !project(b.corner(k), x, y))
            continue;
        const float dist = std::hypot(in.mouseX() - x, in.mouseY() - y);
        if (dist < bestCorner) {
            bestCorner = dist;
            index = k;
        }
    }
    if (index >= 0) {
        kind = Handle::Corner;
        return true;
    }
    const Vec3 center = b.foot + Vec3{0, b.size.y * 0.5f, 0};
    float t = 0;
    int axis = -1;
    if (!rayTurnedBox(o, d, center, b.size * 0.5f, b.yaw, t, axis) || axis < 0) return false;
    const Vec3 rel = o + d * t - center;
    const float along = axis == 0 ? dot(rel, b.ax) : axis == 1 ? rel.y : dot(rel, b.az);
    kind = Handle::Face;
    index = axis * 2 + (along >= 0 ? 0 : 1);
    return true;
}

void Editor::placeAsset(const std::string& key, const Vec3& ground, const std::string& templateName, Vec3 surface) {
    if (key == kPrefabKey) { // a prefab: an instance of it at this spot (EditorPrefabs.cpp)
        placePrefab(placingName_, ground);
        return;
    }
    // Put into the group of the selected one if a group is selected
    uint32_t parent = 0;
    if (const SceneEntity* sel = scene_->find(selected_))
        if (const AssetDef* def = findAsset(sel->asset); def && def->kind == AssetKind::Group) parent = sel->id;
    // Height above the terrain: 0 on the ground; on a block (groundUnderCursor also hits blocks) its top edge
    const Terrain& terrain = world_->terrain();
    const AssetDef* placed = findAsset(key);
    Vec3 at{ground.x, std::max(0.0f, ground.y - scene_->groundAt(terrain, ground.x, ground.z)), ground.z};
    if (scene_->flat) { // a map in 2D: in the plane where the mouse is (heights above y = 0)
        at = {ground.x, ground.y, 0};
        if (placed && placed->kind == AssetKind::Block) { // into the cell under the mouse
            at.x = std::floor(ground.x / kBlockSize) * kBlockSize + kBlockSize * 0.5f;
            at.y = std::floor(ground.y / kBlockSize) * kBlockSize;
        } else if (placed && placed->kind != AssetKind::Volume) { // on the block below, if it is close
            at.x = std::round(at.x / 0.25f) * 0.25f;
            for (const BoxCollider& box : scene_->blocks(terrain))
                if (at.x >= box.minX && at.x < box.maxX && box.top <= ground.y + 0.6f && box.top >= ground.y - 2.0f)
                    at.y = box.top;
            if (!scene_->ground.empty()) // ... or on the ground of pixels right below the mouse
                if (const float top = scene_->ground.surfaceBelow(at.x - 0.1f, at.x + 0.1f, ground.y + 0.6f, 1.6f); top != PixelGround::kNone)
                    at.y = top;
        }
    } else if (placed && placed->kind == AssetKind::Block) {
        // Block: into the grid and stacked on the blocks already standing in this column
        at.x = std::floor(ground.x / kBlockSize) * kBlockSize + kBlockSize * 0.5f;
        at.z = std::round(ground.z / kBlockSize) * kBlockSize;
        at.y = 0;
        const BoxCollider self = sceneBlock({{at.x, terrain.heightAt(at.x, at.z), at.z}, 0, 1});
        for (const BoxCollider& box : scene_->blocks(terrain))
            if (box.minX == self.minX && box.minZ == self.minZ) at.y = std::max(at.y, box.top - terrain.heightAt(at.x, at.z));
    }
    // Snapping on: the new object stands on the grid (blocks have their own; a structure whose template stands in
    // the 2 m grid snaps into it by itself, in the picture and in the match)
    if (snapOn_ && placed && placed->kind != AssetKind::Block && !scene_->flat) {
        at.x = std::round(at.x / snapMove_) * snapMove_;
        at.z = std::round(at.z / snapMove_) * snapMove_;
    }
    const uint32_t id = scene_->add(key, 0, at, 0);
    if (parent) scene_->reparent(id, parent, world_->terrain());
    SceneEntity* e = scene_->find(id);
    // Named like the asset in the project, otherwise in the language of the user (the scene itself knows only English)
    if (placed) e->name = !placingName_.empty() && placing_ == key ? placingName_ : tr(placed->name);
    // Plants: growth different per spot (otherwise the same one would stand everywhere)
    if (const AssetDef* def = findAsset(key); def && def->kind == AssetKind::Tree) {
        e->variant = std::fmod(std::abs(ground.x * 0.37f + ground.z * 0.61f), 1.0f);
        e->yaw = std::fmod(std::abs(ground.x * 13.1f + ground.z * 7.7f), 360.0f);
    }
    if (placed && placed->kind == AssetKind::ModelFile) {
        e->model = placingData_;
        reloadProjectModels();
        if (const auto* mesh = placedMesh(*e)) {
            e->grid = mesh->grid.original;
            if (!scene_->flat && mesh->light.reach > 0) {
                e->glow = mesh->light.reach;
                e->glowColor = mesh->light.color;
                // The fixture faces local -Z. Attach to the clicked wall even in groundless scenes.
                if (std::abs(surface.y) < 0.5f) {
                    const WorldPlacement p = scene_->placement(*e, terrain);
                    e->yaw += (std::atan2(surface.x, -surface.z) - p.yaw) * 180.0f / kPi;
                    scene_->setGrounded(*e, false, terrain);
                    scene_->setWorldXZ(*e, ground.x, ground.z, terrain);
                    e->position.y += ground.y - p.position.y;
                }
            }
        }
    }
    if (placed && placed->kind == AssetKind::Light && (scene_->flat || placed->sub == 1)) e->glow = kTorchGlow; // (a torch shines; 0 = out)
    select(id);
    const AssetDef* def = findAsset(key);
    if (def && def->kind == AssetKind::Marker) { // as large as its template says, else as its picture (or 2 m)
        e->templateName = templateName;
        e->name = shownName(templateName);
        const int index = project_.templateIndex(templateName);
        float     w = 0, h = 0;
        if (index >= 0) {
            w = (float)project_.templates[(size_t)index].value("width");
            h = (float)project_.templates[(size_t)index].value("height");
        }
        const ScreenSprites::Sprite* s = scene_->flat ? screenSprites_.find(markerPicture(templateName)) : nullptr;
        const float aspect = s && s->height > 0 ? (float)(s->width / std::max(1, s->frames)) / (float)s->height : 1.0f;
        if (w <= 0) w = h > 0 ? h * aspect : 2.0f;
        if (h <= 0) h = w / std::max(aspect, 0.01f);
        e->size = {w, h, w};
        if (scene_->flat) e->yaw = 90.0f; // (to the right, as a start)
    }
    if (const std::string_view base = def ? baseOf(def->kind) : std::string_view(); !base.empty()) {
        // Named like its template (without one: the first of its base type); an enemy looks towards the map center
        e->templateName = templateName;
        for (const AssetTemplate& t : project_.templates)
            if (e->templateName.empty() && t.base == base) e->templateName = t.name;
        if (!e->templateName.empty()) e->name = shownName(e->templateName);
        if (def->kind == AssetKind::Enemy && scene_->flat) e->yaw = ground.x > 0 ? -90.0f : 90.0f; // (towards x = 0)
        else if (def->kind == AssetKind::Enemy && std::hypot(ground.x, ground.z) > 1.0f)
            e->yaw = std::atan2(-ground.x, ground.z) * 180.0f / kPi;
    }
    markChanged(def && def->kind == AssetKind::Tree);
}

void Editor::focusSelected() {
    const SceneEntity* e = scene_ ? scene_->find(selected_) : nullptr;
    if (!e) return;
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    if (scene_->flat) { // a map in 2D: the view moves to it
        flatCamera_.x = p.position.x;
        flatCamera_.y = p.position.y + 1.0f;
        return;
    }
    Vec3 c;
    float r;
    entityBounds(*e, p, c, r);
    const float distance = std::max(6.0f, r * 5.0f);
    const Vec3 f = forwardFromYawPitch(camera_.yaw, camera_.pitch);
    camera_.position = c - f * distance;
}

void Editor::updateCamera(float dt) {
    if (flatScene()) { // a map in 2D: its own view (EditorFlat.cpp)
        updateFlatCamera();
        return;
    }
    Input& in = window_->input();
    const bool rmb = in.isRightMouseDown();
    if (rmb && !looking_ && overViewport()) {
        looking_ = true;
        window_->setMouseCaptured(true);
        ui_->focus(-1);
    } else if (!rmb && looking_) {
        looking_ = false;
        window_->setMouseCaptured(false);
    }
    if (looking_) {
        constexpr float kTurn = 0.0025f; // radians per pixel
        camera_.yaw += in.mouseDeltaX() * kTurn;
        camera_.pitch = std::clamp(camera_.pitch - in.mouseDeltaY() * kTurn, radians(-89), radians(89));
        if (in.wheel() != 0) flySpeed_ = std::clamp(flySpeed_ * std::pow(1.25f, in.wheel()), 1.0f, 600.0f);
    } else if (in.wheel() != 0 && overViewport()) { // mouse wheel: forward/back
        camera_.position = camera_.position + forwardFromYawPitch(camera_.yaw, camera_.pitch) * (in.wheel() * flySpeed_ * 0.4f);
    }
    if (ui_->typing() || in.isKeyHeld(VK_CONTROL)) return;
    if (!looking_) return; // WASD only with the right button held (otherwise they are shortcuts)
    const Vec3 f = forwardFromYawPitch(camera_.yaw, camera_.pitch);
    const Vec3 r{std::cos(camera_.yaw), 0.0f, std::sin(camera_.yaw)};
    Vec3 move{};
    if (in.isKeyHeld('W')) move = move + f;
    if (in.isKeyHeld('S')) move = move - f;
    if (in.isKeyHeld('D')) move = move + r;
    if (in.isKeyHeld('A')) move = move - r;
    if (in.isKeyHeld('E')) move.y += 1.0f;
    if (in.isKeyHeld('Q')) move.y -= 1.0f;
    const float speed = flySpeed_ * (in.isKeyHeld(VK_SHIFT) ? 4.0f : 1.0f);
    // No collision at all: the camera flies through the ground, blocks and everything else (as in other editors) –
    // into a cave or a building, or below the map to look at it from underneath
    if (length(move) > 0) camera_.position = camera_.position + normalize(move) * (speed * dt);
}

void Editor::sculpt(const Vec3& at, float dt) {
    HeightGrid& g = *scene_->grid;
    const int r = (int)std::ceil(brushRadius_ / HeightGrid::kSpacing);
    const int cx = (int)std::lround(g.gridX(at.x)), cz = (int)std::lround(g.gridX(at.z));
    const std::vector<float> before = brush_ == Brush::Smooth ? g.heights : std::vector<float>{};
    for (int iz = std::max(cz - r, 0); iz <= std::min(cz + r, g.stride - 1); ++iz)
        for (int ix = std::max(cx - r, 0); ix <= std::min(cx + r, g.stride - 1); ++ix) {
            const float x = -g.halfSize + (float)ix * HeightGrid::kSpacing;
            const float z = -g.halfSize + (float)iz * HeightGrid::kSpacing;
            const float d = std::hypot(x - at.x, z - at.z) / brushRadius_;
            if (d >= 1.0f) continue;
            const float w = 1.0f - smoothstep(0.0f, 1.0f, d); // soft edge
            float& h = g.at(ix, iz);
            switch (brush_) {
            case Brush::Raise: h += brushStrength_ * w * dt; break;
            case Brush::Lower: h -= brushStrength_ * w * dt; break;
            case Brush::Flatten: h += (flattenHeight_ - h) * std::min(1.0f, w * brushStrength_ * dt); break;
            case Brush::Smooth: {
                if (ix == 0 || iz == 0 || ix == g.stride - 1 || iz == g.stride - 1) break;
                auto old = [&](int i, int j) { return before[(size_t)j * (size_t)g.stride + (size_t)i]; };
                const float mean = (old(ix - 1, iz) + old(ix + 1, iz) + old(ix, iz - 1) + old(ix, iz + 1)) * 0.25f;
                h += (mean - h) * std::min(1.0f, w * brushStrength_ * dt);
                break;
            }
            }
        }
    noteTerrainChange(at.x - brushRadius_, at.z - brushRadius_, at.x + brushRadius_, at.z + brushRadius_);
    terrainTouched_ = true; // (undo keeps the patch that changed)
    changed_ = true;
}

void Editor::updateViewport(float dt) {
    Input& in = window_->input();
    if (!scene_ || looking_) return;
    const bool over = overViewport();
    if (!volumePick_.rune.empty()) { // a pin of the logic waits for a volume: clicks pick it (EditorRunes.cpp)
        updateVolumePick();
        return;
    }
    // Shortcuts (not while typing)
    if (!ui_->typing() && gizmoDrag_ == Handle::None) {
        const bool ctrl = in.isKeyHeld(VK_CONTROL);
        if (ctrl && in.wasKeyPressed('D') && selected_) duplicateSelection();
        if (ctrl && in.wasKeyPressed('C') && selected_) copySelection();
        if (ctrl && in.wasKeyPressed('X') && selected_) cutSelection();
        if (ctrl && in.wasKeyPressed('V')) pasteClipboard();
        if (in.wasKeyPressed(VK_DELETE) && selected_) deleteSelection();
        if (!ctrl && in.wasKeyPressed('F')) focusSelected();
        // Gizmo as in Unity/Unreal: W move, E rotate, R scale
        if (!ctrl && gizmoDrag_ == Handle::None) {
            const GizmoMode before = gizmoMode_;
            if (in.wasKeyPressed('W')) gizmoMode_ = GizmoMode::Move;
            if (in.wasKeyPressed('E')) gizmoMode_ = GizmoMode::Rotate;
            if (in.wasKeyPressed('R')) gizmoMode_ = GizmoMode::Scale;
            if (gizmoMode_ != before) tool_ = Tool::Select;
        }
        if (in.wasKeyPressed(VK_ESCAPE)) {
            if (!placing_.empty()) placing_.clear();
            else if (tool_ == Tool::Sculpt) tool_ = Tool::Select;
            else if (partActive()) clearPart(); // back to the whole object
            else select(0);
        }
    }

    if (flatScene()) { // a map in 2D: clicks and dragging in its view (EditorFlat.cpp)
        updateFlatClicks();
        return;
    }
    if (tool_ == Tool::Sculpt && scene_->grid) {
        Vec3 ground;
        if (in.isMouseDown() && (over || terrainDirty_) && groundUnderCursor(ground)) {
            if (in.wasMouseClicked()) {
                flattenHeight_ = ground.y;
                ui_->focus(-1);
            }
            sculpt(ground, dt);
        }
        // Load the changed part anew: while painting a few times per second is enough for the eye, on release at once
        // (then with the mesh for ray-traced shadows)
        if (terrainDirty_ && (!in.isMouseDown() || time_ - lastTerrainUpload_ > 0.05)) uploadTerrain(!in.isMouseDown());
        return;
    }

    // Dragging the gizmo: keeps going even if the mouse passes over a panel meanwhile
    if (gizmoDrag_ != Handle::None) {
        if (in.wasKeyPressed(VK_ESCAPE)) { // cancel: back to the pose when grabbing
            restoreGrabs();
            gizmoDrag_ = Handle::None;
            markChanged(true);
        } else if (in.isMouseDown()) {
            updateGizmoDrag();
        } else {
            gizmoDrag_ = Handle::None;
            bool trees = false; // they are only set up anew if one has moved (alone or in a group)
            for (const Grab& g : grabs_) {
                const SceneEntity* e = scene_->find(g.id);
                const AssetDef* def = e ? findAsset(e->asset) : nullptr;
                trees |= !def || def->kind == AssetKind::Tree || def->kind == AssetKind::Group;
            }
            markChanged(trees);
        }
        return;
    }
    gizmoHot_ = over && placing_.empty() ? gizmoHandleAt(gizmoFrame(), &gizmoHotPart_) : Handle::None;
    if (over && in.wasMouseClicked()) {
        ui_->focus(-1);
        Vec3 ground;
        if (!placing_.empty()) {
            // Placing: afterwards the new object is selected (with gizmo) and the mouse selects again;
            // Shift keeps the asset for more
            Vec3 surface;
            if (groundUnderCursor(ground, &surface)) placeAsset(placing_, ground, placingTemplate_, surface);
            if (!in.isKeyHeld(VK_SHIFT)) placing_.clear();
        } else if (gizmoHot_ != Handle::None) {
            beginGizmoDrag(gizmoHot_);
        } else {
            // Shift (or Ctrl): the object joins the selection or leaves it; otherwise only it is selected – a click
            // into empty space clears the selection
            const uint32_t hit = pickEntity();
            const bool adding = in.isKeyHeld(VK_SHIFT) || in.isKeyHeld(VK_CONTROL);
            Handle kind = Handle::None;
            int index = -1;
            if (!adding && hit != 0 && hit == selected_ && alsoSelected_.empty() && pickPart(kind, index)) {
                // A second click on the selected volume or shape: its side or corner there (the gizmo moves to it)
                part_ = kind;
                partIndex_ = index;
                partOwner_ = selected_;
            } else if (adding) {
                toggleSelected(hit);
            } else {
                select(hit);
            }
            // Held and dragged from here: a frame that selects what lies in it
            marquee_ = 1;
            marqueeX_ = in.mouseX();
            marqueeY_ = in.mouseY();
        }
    }
    updateMarquee();
}

// ---------------------------------------------------------------------------------------------------------------------
// Objects no dedicated renderer draws, and markers
// ---------------------------------------------------------------------------------------------------------------------
void Editor::buildSceneMeshes() {
    meshes_.clear();
    models_.clear();
    lights_.clear();
    particles_.clear();
    if (!scene_ || !world_) return;
    const Terrain& terrain = world_->terrain();
    // The same objects as in the game (game/SceneObjects); anew every frame here because they change while editing
    sceneParts_.triangles.clear();
    sceneParts_.models.clear();
    sceneParts_.surfaces.clear();
    surfaces_.clear();
    // (without what the list of the objects hides: shownScene)
    const Scene& shown = shownScene();
    // (placed gathering spots with the look of their template)
    std::vector<GatherDef> gatherDefs;
    if (std::ranges::any_of(shown.entities, [](const SceneEntity& e) { return e.asset == "gather"; }))
        gatherDefs = Project::gatherDefsOf(project_.templates);
    // (shapes covered with a material of the project: their own mesh, one draw per material)
    SurfaceBatch covered{.materials = materials_.looks};
    appendSceneStatic(shown, terrain, renderer_, meshes_, false, &sceneParts_, gatherDefs, &covered);
    buildSurfaces(shown, terrain, covered, surfaces_, &sceneParts_);
    appendSceneDynamic(shown, terrain, renderer_, time_, {}, meshes_, models_, lights_, particles_, false, &sceneParts_,
                       projectModelFiles_);
    fogVolumes_.clear();
    appendSceneFogs(shown, terrain, fogVolumes_);
    // Placed enemies with the look of their template (in the game the server places them as guards)
    std::vector<MonsterDef> enemyDefs;
    if (std::ranges::any_of(shown.entities, [](const SceneEntity& e) { return e.asset == "enemy"; })) {
        enemyDefs = sceneEnemyDefs();
        appendSceneEnemies(shown, terrain, enemyDefs, (float)time_, camera_.position, meshes_, models_, &sceneParts_);
    }
    // Placed structures likewise (in the game the server places them)
    if (std::ranges::any_of(shown.entities, [](const SceneEntity& e) { return e.asset == "structure"; })) {
        std::vector<StructureDef> defs = project_.structureDefs();
        for (StructureDef& def : defs) def.modelIndex = def.model.empty() ? -1 : projectModelIndex(def.model);
        appendSceneStructures(shown, terrain, defs, (float)time_, meshes_, models_, &sceneParts_);
    }
    // A standalone point light has no housing. Give it a pickable marker in the editor.
    for (const SceneEntity& e : shown.entities) {
        if (e.asset != "light.point") continue;
        const Vec3 at = shown.placement(e, terrain).position;
        const Vec3 color = glow(selectionCovers(e.id) ? 0xFFFFFF : e.glow > 0 ? e.glowColor : 0x666666);
        for (const Vec3 axis : {Vec3{.13f, 0, 0}, Vec3{0, .13f, 0}, Vec3{0, 0, .13f}})
            line(meshes_, at - axis, at + axis, color, .012f);
    }
    // Only the editor shows spawn points: ring, pole, view direction
    for (const SceneEntity& e : shown.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Spawn) continue;
        const WorldPlacement p = shown.placement(e, terrain);
        const Vec3 c = glow(0x5FB8E8);
        groundCircle(meshes_, terrain, p.position, 0.8f, c);
        line(meshes_, p.position, p.position + Vec3{0, 1.8f, 0}, c);
        const Vec3 f{std::sin(p.yaw), 0, -std::cos(p.yaw)}; // view direction at the start
        line(meshes_, p.position + Vec3{0, 1.7f, 0}, p.position + Vec3{0, 1.7f, 0} + f * 0.8f, c);
    }

    // Only the editor shows volumes: the edges of the box (the game never draws them); selected ones brighter. Boxes
    // of mist too, grey-blue (their mist is drawn as in the game - the edges show where they end)
    std::vector<SceneVolume> boxes = shown.volumes(terrain);
    const size_t volumeCount = boxes.size();
    appendMarkerBoxes(shown, terrain, boxes);
    const size_t markerEnd = boxes.size();
    for (const SceneFog& f : shown.fogs(terrain)) boxes.push_back({f.entity, {}, f.center, f.half, f.yaw});
    for (size_t b = 0; b < boxes.size(); ++b) {
        const SceneVolume& v = boxes[b];
        const bool chosen = selectionCovers(v.entity), picked = v.entity == volumePick_.hover && volumePick_.hover;
        const Vec3 color = glow(picked ? 0xFFD070 : b >= markerEnd ? (chosen ? 0xB0D0F0 : 0x6080A0) : b >= volumeCount ? (chosen ? 0xB0FFE0 : 0x50D0A0)
                                : chosen ? 0xF0A0FF : 0xA050D0); // (under the mouse while picking one)
        const float c = std::cos(v.yaw), s = std::sin(v.yaw);
        Vec3 corner[8];
        for (int i = 0; i < 8; ++i) {
            const float x = (i & 1 ? v.half.x : -v.half.x), y = (i & 2 ? v.half.y : -v.half.y), z = (i & 4 ? v.half.z : -v.half.z);
            corner[i] = v.center + Vec3{c * x - s * z, y, s * x + c * z}; // as SceneVolume::contains turns it
        }
        for (int i = 0; i < 8; ++i)
            for (int bit : {1, 2, 4})
                if (!(i & bit)) line(meshes_, corner[i], corner[i | bit], color, picked ? 0.09f : chosen ? 0.05f : 0.03f);
    }
    // Points of roads (only the editor shows them): a post with a cross on top, to grab and move like any object
    for (const SceneEntity& e : shown.entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::RoadPoint) continue;
        const bool chosen = selectionCovers(e.id);
        const Vec3 color = glow(chosen ? 0xFFE08A : 0xE0A030), base = shown.placement(e, terrain).position;
        const Vec3 top = base + Vec3{0, 2.4f, 0};
        line(meshes_, base, top, color, chosen ? 0.14f : 0.1f);
        line(meshes_, top - Vec3{0.8f, 0, 0}, top + Vec3{0.8f, 0, 0}, color, 0.1f);
        line(meshes_, top - Vec3{0, 0, 0.8f}, top + Vec3{0, 0, 0.8f}, color, 0.1f);
    }

    buildOutline();
    // Chosen side or corner of the selection: its edges (side) or a small cross (corner) glow light blue (the outline
    // of the selection is orange)
    if (SizeBox b; partActive() && sizeBoxOf(*scene_->find(selected_), b)) {
        const Vec3 mark = glow(0x8FDCFF);
        if (part_ == Handle::Face) {
            const int axis = partIndex_ / 2, bit = 1 << axis, want = partIndex_ % 2 == 0 ? bit : 0;
            for (int k = 0; k < 8; ++k)
                for (int other : {1, 2, 4})
                    if (other != bit && (k & bit) == want && !(k & other))
                        line(meshes_, b.corner(k), b.corner(k | other), mark, 0.06f);
        } else {
            const Vec3 c = b.corner(partIndex_);
            for (const Vec3& a : {b.ax, Vec3{0, 1, 0}, b.az}) line(meshes_, c - a * 0.25f, c + a * 0.25f, mark, 0.06f);
        }
    }
    // Selected objects: glowing ring, groups also their children
    for (uint32_t id : selection()) {
        const SceneEntity* sel = scene_->find(id);
        if (!sel) continue;
        const WorldPlacement p = scene_->placement(*sel, terrain);
        Vec3 c;
        float r;
        entityBounds(*sel, p, c, r);
        // (the outline shows the selection; no ring on the ground)
        if (sel->asset == "enemy") { // guard: red the attention (it attacks from there), outside the radius in
                                      // which it chases players
            groundCircle(meshes_, terrain, p.position, sceneEnemyDef(*sel, enemyDefs).aggroRange, glow(0xE0483A));
            groundCircle(meshes_, terrain, p.position, kGuardLeash, glow(0x8C7A62));
        }
    }
    // Brush or spot to place under the mouse
    Vec3 ground, surface;
    if ((tool_ == Tool::Sculpt || !placing_.empty()) && !thumbnails() && !looking_ && overViewport() && groundUnderCursor(ground, &surface)) {
        if (tool_ == Tool::Sculpt) {
            groundCircle(meshes_, terrain, ground, brushRadius_, glow(0xE8BE6A));
            groundCircle(meshes_, terrain, ground, brushRadius_ * 0.5f, glow(0x8C7A62));
        } else if (!placing_.empty()) {
            // Where it lands: a ring lying on that surface (terrain, a box, a ramp, a roof ...) and a short pin
            surfaceRing(meshes_, ground, surface, 0.7f, glow(0x9CCB78));
            line(meshes_, ground, ground + surface * 0.6f, glow(0x9CCB78));
        }
    }
}

// Outline of the selection in the picture: the selected objects and everything below them in the tree – their triangles
// and models as buildSceneMeshes has just created them (sceneParts_), their trees by number
void Editor::buildOutline() {
    outlineTrees_.clear();
    outlineRanges_.clear();
    outlineModels_.clear();
    outlineSurfaces_.clear();
    outline_ = {};
    if (!scene_ || !world_ || !scene_->find(selected_)) return;
    auto chosen = [&](uint32_t id) { return selectionCovers(id); };
    for (const SceneParts::Triangles& t : sceneParts_.triangles)
        if (chosen(t.entity)) outlineRanges_.push_back({t.firstIndex, t.indexCount});
    for (const SceneParts::Triangles& t : sceneParts_.surfaces)
        if (chosen(t.entity)) outlineSurfaces_.push_back({t.firstIndex, t.indexCount});
    for (const SceneParts::Model& m : sceneParts_.models)
        if (chosen(m.entity) && m.instance < models_.size()) outlineModels_.push_back(models_[m.instance]);
    uint32_t tree = worldTrees_; // scene trees follow those of the world (uploadTrees)
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Tree || !plants_) continue;
        if (chosen(e.id)) outlineTrees_.push_back(tree);
        ++tree;
    }
    outline_.trees = outlineTrees_;
    outline_.meshRanges = outlineRanges_;
    outline_.surfaceRanges = outlineSurfaces_;
    outline_.models = outlineModels_;
    outline_.width = std::max(2.0f, 2.2f * s());
}

std::vector<MonsterDef> Editor::sceneEnemyDefs() const {
    std::vector<MonsterDef> defs = project_.monsterDefs();
    for (MonsterDef& def : defs) def.style.modelIndex = def.style.model.empty() ? -1 : projectModelIndex(def.style.model);
    return defs;
}

// ---------------------------------------------------------------------------------------------------------------------
// Test script (--script): steps separated by ";", one every 3 frames:
//   place ASSET X Z          place the asset on the ground at (X, Z) (gets selected; a map in 2D: X and the height
//                            Y in the plane, a block into the cell there)
//   place enemy X Z TEMPLATE enemy of this template of the project (without a name: the first)
//   place structure X Z TEMPLATE  structure of this template (base type "structure"; the rules know it by its name)
//   place plant X Z TEMPLATE plant of this species (base type "plant"; without a name: the first)
//   sculpt BRUSH X Z RADIUS SECONDS   hold the brush raise|lower|smooth|flatten at (X, Z) this long
//   parent ID PARENT         hang object ID under PARENT (0 = top level)
//   rotate ID DEG, scale ID FACTOR, height ID M, ground ID 0|1, save, open NAME, play (like F5)
//   box ID WIDTH HEIGHT DEPTH  size of a volume or shape in m (place volume X Z puts one there)
//   solid ID 0|1, look ID N, steps ID N, corners ID A B C D   values of a shape (collision also for blocks)
//   resize ID SIDE M [both], corner ID K DX DY DZ [both]      like dragging the handles of the gizmo (R)
//   part ID side|corner N [ARROW M]  choose a side/corner (click on the selected object), drag an arrow of its gizmo
//   select ID [ID ...]       select these objects (the first is the one the inspector shows)
//   group, duplicate, delete the selection: into a new group, Ctrl+D, Del
//   size NAME UNITS (area, sizeName; panel left|right|bottom UNITS = the three of the scene), theme KEY,
//   projects (project selection), new-project NAME [side] / open-project NAME (as on that page), scenes (list of the
//   scenes), save-all (button "Save"), menu (open the menu of the title bar), options (open the options),
//   ui-scale PERCENT, font-size PERCENT, graphics NAME LEVEL (options)
//   wait N (N steps in which nothing happens, e.g. until a game started with "play" runs),
//   click-at|press-at|move-at|release-at X Y, wheel-at X Y NOTCHES, type TEXT, press enter|esc|tab (mouse and keys of
//   the editor's interface),
//   undo, redo; move ID PARENT [BEFORE] (list of the objects: below PARENT, in front of BEFORE; 0 = top level / last),
//   copy, cut, paste (the selection; pasted 2 m next to where it was copied),
//   fold ID / hide ID / lock ID (toggle the arrow, the eye, the lock of a row), tree-search [TEXT],
//   color ID N (color of its row, 0 = none), tree-menu ID / rename-object ID (show the menu of a row / the field to
//   rename it); asset browser: see runAssetScript (EditorAssets.cpp)
// ---------------------------------------------------------------------------------------------------------------------
void Editor::runScript(int frame) {
    const int index = frame / 3;
    if (frame % 3 != 1 || index >= (int)scriptSteps_.size()) return;
    std::istringstream in(scriptSteps_[(size_t)index]);
    std::string cmd;
    in >> cmd;
    if (cmd == "wait") return; // (one of the steps of "wait N")
    logInfo("Editor script: {}", scriptSteps_[(size_t)index]);
    // The mouse and the keyboard of the editor's own interface, as a person would use them (tests of widgets):
    // click-at X Y, right-click-at X Y (a click at that pixel of the window), type TEXT (characters into the field with focus),
    // press enter|esc|tab|up|down|pageup|pagedown|f1|f5 (one key), wheel-at X Y NOTCHES (the wheel over that pixel, negative = down)
    if (cmd == "click-at" || cmd == "press-at" || cmd == "move-at" || cmd == "release-at" ||
        cmd == "right-click-at" || cmd == "wheel-at" || cmd == "type" || cmd == "press") {
        Input& input = window_->input();
        if (cmd.ends_with("-at")) {
            float x = 0, y = 0;
            in >> x >> y;
            if (cmd == "click-at" || cmd == "press-at") input.onClick(x, y);
            if (cmd == "click-at" || cmd == "release-at") input.onRelease(x, y);
            if (cmd == "right-click-at") input.onRightClick(x, y), input.onRightRelease();
            if (cmd == "move-at" || cmd == "wheel-at") input.onCursor(x, y);
            if (float notches = 0; cmd == "wheel-at" && in >> notches) input.onWheel(notches);
        } else if (cmd == "type") {
            std::string text;
            std::getline(in >> std::ws, text);
            for (size_t pos = 0; pos < text.size();) input.onChar(nextCodepoint(text, pos));
        } else {
            std::string key;
            in >> key;
            const int code = key == "enter" ? VK_RETURN : key == "esc" ? VK_ESCAPE : key == "tab" ? VK_TAB : key == "up" ? VK_UP : key == "down" ? VK_DOWN
                             : key == "pageup" ? VK_PRIOR : key == "pagedown" ? VK_NEXT : key == "f1" ? VK_F1 : key == "f5" ? VK_F1 + 4 : 0;
            if (code) {
                input.onKey(code, true);
                input.onKey(code, false);
            }
        }
        return;
    }
    // Direct commands bypass noteInput. Simulated mouse and key events above go through it as usual.
    historyPending_ = true;
    if (runProjectScript(scriptSteps_[(size_t)index])) return; // logic and templates (EditorLogic.cpp)
    if (cmd == "open") {
        std::string name;
        std::getline(in >> std::ws, name);
        if (openScene(name)) scenesOpen_ = false;
        return;
    }
    if (cmd == "panel" || cmd == "size") { // panel left|right|bottom SIZE; size NAME SIZE (sizeName, UI units)
        std::string side;
        float value = 0;
        in >> side >> value;
        if (cmd == "panel") side = "scene-" + side;
        for (int i = 0; i < kSizeCount; ++i)
            if (side == sizeName((Size)i)) size_[i] = value;
        return;
    }
    if (cmd == "options" || cmd == "menu") { // open the options / the menu of the title bar
        (cmd == "options" ? optionsOpen_ : menuOpen_) = true;
        return;
    }
    if (cmd == "ui-scale" || cmd == "font-size") { // options: percent
        int percent = 100;
        in >> percent;
        if (cmd == "ui-scale") uiScalePercent_ = std::clamp(percent, kMinUiScale, kMaxUiScale);
        else Overlay::setTextScale((float)(fontPercent_ = std::clamp(percent, 80, 125)) / 100.0f);
        return;
    }
    if (cmd == "graphics") { // graphics NAME LEVEL (gfxName without "gfx-": shadows, antialiasing, render-scale ...)
        std::string name;
        int level = 0;
        in >> name >> level;
        for (int i = 0; i < kGfxCount; ++i)
            if ("gfx-" + name == gfxName((Gfx)i)) setGfxLevel((Gfx)i, level);
        return;
    }
    if (cmd == "theme") { // theme KEY (EditorTheme.h)
        std::string key;
        in >> key;
        applyTheme(key);
        return;
    }
    if (cmd == "projects") { // back to the project selection (unsaved changes are discarded)
        changed_ = projectDirty_ = false;
        closeProject();
        return;
    }
    // new-project NAME [EXAMPLE] (the name of an example: exampleProjects; without: empty); open-project NAME
    // (a name with spaces in quotes: new-project "Rennen (wird ersetzt)" Rennen)
    if (cmd == "new-project" || cmd == "open-project") {
        std::string name, base;
        in >> std::quoted(name) >> base;
        if (cmd == "open-project") {
            openProject(name);
        } else {
            newProjectName_ = name;
            const ExampleProject* example = findExample(base);
            newProjectBase_ = example ? 1 + (int)(example - exampleProjects().data()) : 0;
            if (newProjectBase_ == 0 && !base.empty() && base != "empty")
                logInfo("Editor: no example is called \"{}\" - {} starts empty", base, name);
            refreshProjects();
            createProject();
        }
        return;
    }
    // The project selection: its search, the folder of the projects (- = the standard one), the picture of a project
    // (as an image file dropped onto its card; - = remove its own), and in a project its view as its picture
    if (cmd == "project-search") {
        std::getline(in >> std::ws, projectSearch_);
        return;
    }
    if (cmd == "projects-templates") { // projects-templates [0]: into the folder of the templates (0 = back)
        int open = 1;
        if (!(in >> open)) open = 1;
        openTemplates(open != 0);
        return;
    }
    if (cmd == "loading-screen") { // loading-screen NAME: as it looks while this project opens, until the end of the run
        std::string name;
        std::getline(in >> std::ws, name);
        beginOpening(name, {{trKey("Reading the project ..."), [] {}}, {trKey("Building the scene ..."), [] {}}});
        openingAt_ = 1;
        openingHeld_ = true;
        return;
    }
    if (cmd == "projects-scroll") { // projects-scroll UNITS: the cards, this far down
        in >> projectScroll_;
        projectScroll_ *= s();
        return;
    }
    if (cmd == "projects-folder") {
        std::string dir;
        std::getline(in >> std::ws, dir);
        changeProjectsFolder(dir == "-" ? std::filesystem::path() : std::filesystem::path(std::u8string(dir.begin(), dir.end())));
        return;
    }
    if (cmd == "add-project" || cmd == "forget-project") { // add-project PATH (one that lies elsewhere) | forget-project NAME
        std::string what;
        std::getline(in >> std::ws, what);
        if (cmd == "add-project") addProject(std::filesystem::path(std::u8string(what.begin(), what.end())));
        else forgetProject(what);
        return;
    }
    if (cmd == "add-project-field" || cmd == "add-project-dialog") { // the field for its path, or as the button "Add project"
        if (cmd == "add-project-field") openFolderField(true);
        else chooseProject();
        return;
    }
    if (cmd == "project-picture") { // project-picture view | project-picture NAME FILE|-
        std::string name, file;
        in >> name;
        if (name == "view") {
            wishPicture(PictureWish::Own);
            return;
        }
        std::getline(in >> std::ws, file);
        if (file == "-") removeOwnPicture(name);
        else setOwnPicture(name, std::filesystem::path(std::u8string(file.begin(), file.end())));
        refreshProjects();
        return;
    }
    if (cmd == "project-menu") { // the right click menu of a card
        std::string name;
        std::getline(in >> std::ws, name);
        projectMenu(name);
        return;
    }
    if (cmd == "scenes") { // list of the scenes
        closeScene();
        return;
    }
    if (cmd == "save-all") {
        saveAll();
        return;
    }
    if (cmd == "copy" || cmd == "cut" || cmd == "paste") { // as Ctrl+C, Ctrl+X, Ctrl+V (pasted next to the original)
        if (cmd == "copy") copySelection();
        else if (cmd == "cut") cutSelection();
        else pasteClipboard();
        return;
    }
    if (cmd == "undo" || cmd == "redo") { // as Ctrl+Z, Ctrl+Y
        updateHistory(true); // (the step before it is a change of its own)
        if (cmd == "undo") undo();
        else redo();
        return;
    }
    // Playing needs no open scene (a project without a map, e.g. a 2D game, plays as a match)
    if (cmd == "play") { // like the button "Play (F5)": the open scene alone, otherwise the project as a match
        play();
        return;
    }
    if (cmd == "play-stop") { // like Shift+F5: end the game in the editor
        stopPlayInEditor();
        return;
    }
    if (cmd == "play-mode") { // play-mode editor|window|fullscreen|two-players: what Play / F5 starts
        std::string mode;
        in >> mode;
        for (int i = 0; i < (int)PlayMode::Count; ++i)
            if (mode == playModeKey((PlayMode)i)) playMode_ = (PlayMode)i;
        return;
    }
    if (cmd == "help") { // as F1: the overview of keys and mouse
        helpOpen_ = !helpOpen_;
        return;
    }
    if (!scene_) return;
    if (cmd == "tree-menu" || cmd == "rename-object") { // the right click menu of a row; the field of "Rename" (F2)
        uint32_t id = 0;
        in >> id;
        if (const SceneEntity* e = scene_->find(id)) {
            select(id);
            if (cmd == "tree-menu") treeMenu(id);
            else beginRename(std::format("object {}", id), e->name);
        }
        return;
    }
    if (cmd == "fold" || cmd == "hide" || cmd == "lock") { // list of the objects: toggle the arrow, the eye, the lock
        uint32_t id = 0;
        in >> id;
        std::unordered_set<uint32_t>& marked = cmd == "fold" ? treeFolded_ : cmd == "hide" ? hiddenIds_ : lockedIds_;
        if (!marked.erase(id)) marked.insert(id);
        updateTreeFlags();
        if (cmd == "hide" && world_) uploadTrees();
        return;
    }
    if (cmd == "tree-search") { // tree-search [TEXT]: the field above the list of the objects
        std::getline(in >> std::ws, treeSearch_);
        return;
    }
    if (cmd == "move" || cmd == "color") {
        uint32_t id = 0, parent = 0, before = 0;
        in >> id >> parent >> before;
        if (cmd == "move" && world_ && scene_->moveInTree(id, parent, before, world_->terrain())) markChanged(true);
        if (SceneEntity* e = cmd == "color" ? scene_->find(id) : nullptr) {
            e->color = (uint8_t)std::clamp((int)parent, 0, kEntityColors);
            changed_ = true;
        }
        return;
    }
    if (cmd == "snap") { // snap 0|1 [METRES [DEGREES]]: the setting of the strip above the scene
        int   on = 0;
        float move = snapMove_, turn = snapTurn_;
        in >> on >> move >> turn;
        snapOn_ = on != 0;
        snapMove_ = std::clamp(move, 0.05f, 100.0f);
        snapTurn_ = std::clamp(turn, 1.0f, 180.0f);
        return;
    }
    if (cmd == "gizmo") { // gizmo move|rotate|scale
        std::string mode;
        in >> mode;
        gizmoMode_ = mode == "rotate" ? GizmoMode::Rotate : mode == "scale" ? GizmoMode::Scale : GizmoMode::Move;
        tool_ = Tool::Select;
        return;
    }
    if (cmd == "place") {
        std::string asset;
        float x = 0, z = 0;
        in >> asset >> x >> z;
        std::string templateName; // enemies and structures only: rest of the line (the name may contain spaces)
        std::getline(in >> std::ws, templateName);
        // on the terrain or on the top object at this spot (like a click from above); a map in 2D: that point of the
        // plane (like a click there)
        const Vec3 at = scene_->flat ? Vec3{x, z, 0} : surfaceBelow({x, world_->terrain().heightAt(x, z) + 1000.0f, z}, false);
        if (!findAsset(asset)) logInfo("Editor script: unknown asset {}", asset);
        else placeAsset(asset, at, templateName);
    } else if (cmd == "sculpt" && scene_->grid) {
        std::string brush;
        float x = 0, z = 0, seconds = 1;
        in >> brush >> x >> z >> brushRadius_ >> seconds;
        brush_ = brush == "lower"     ? Brush::Lower
                 : brush == "smooth"  ? Brush::Smooth
                 : brush == "flatten" ? Brush::Flatten
                                      : Brush::Raise;
        const Vec3 at{x, world_->terrain().heightAt(x, z), z};
        flattenHeight_ = at.y;
        for (float t = 0; t < seconds; t += 1.0f / 60.0f) sculpt(at, 1.0f / 60.0f);
        uploadTerrain();
    } else if (cmd == "parent") {
        uint32_t id = 0, parent = 0;
        in >> id >> parent;
        if (scene_->reparent(id, parent, world_->terrain())) markChanged(true);
    } else if (cmd == "height" || cmd == "ground") { // height ID M; ground ID 0|1 (stick to the ground)
        uint32_t id = 0;
        float v = 0;
        in >> id >> v;
        if (SceneEntity* e = scene_->find(id)) {
            if (cmd == "height") e->position.y = v;
            else scene_->setGrounded(*e, v != 0, world_->terrain());
            markChanged(true);
        }
    } else if (cmd == "pick-center") {
        select(pickRay(camera_.position, forwardFromYawPitch(camera_.yaw, camera_.pitch), false));
        logInfo("Picked object {}", selected_);
    } else if (cmd == "grid") { // grid ID X Y Z: counts of cells, as in the inspector
        uint32_t id = 0;
        CellCounts cells{};
        in >> id >> cells[0] >> cells[1] >> cells[2];
        reloadProjectModels();
        if (SceneEntity* e = scene_->find(id); e && !in.fail() && resizeGridModel(*e, cells)) markChanged(false);
    } else if (cmd == "box") { // box ID WIDTH HEIGHT DEPTH: size of a volume (m)
        uint32_t id = 0;
        Vec3 size{};
        in >> id >> size.x >> size.y >> size.z;
        if (SceneEntity* e = scene_->find(id); e && !in.fail()) {
            e->size = {std::max(size.x, 0.1f), std::max(size.y, 0.1f), std::max(size.z, 0.1f)};
            markChanged(false);
        }
    } else if (cmd == "live" || cmd == "usable") { // live ID 0|1, usable ID 0|1 (live object of the logic)
        uint32_t id = 0;
        int on = 1;
        in >> id >> on;
        if (SceneEntity* e = scene_->find(id); e && !in.fail()) {
            if (cmd == "live") e->live = on != 0;
            else e->usable = on != 0, e->live |= on != 0;
            markChanged(false);
        }
    } else if (cmd == "hint") { // hint ID TEXT|- (what using the object does, shown at it)
        uint32_t id = 0;
        std::string text;
        in >> id;
        std::getline(in >> std::ws, text);
        if (SceneEntity* e = scene_->find(id); e && !in.fail()) {
            e->hint = text == "-" ? std::string() : text;
            markChanged(false);
        }
    } else if (cmd == "surface") { // surface ID NAME|- (the material of the project a shape is covered with)
        uint32_t id = 0;
        std::string name;
        in >> id;
        std::getline(in >> std::ws, name);
        if (SceneEntity* e = scene_->find(id); e && !in.fail()) {
            e->material = name == "-" ? std::string() : name;
            markChanged(false);
        }
    } else if (cmd == "object-rune") { // object-rune ID PATH|- (its own rune; makes it live)
        uint32_t id = 0;
        std::string path;
        in >> id;
        std::getline(in >> std::ws, path);
        if (SceneEntity* e = scene_->find(id); e && !path.empty()) {
            e->rune = path == "-" ? std::string() : path;
            e->live |= !e->rune.empty();
            markChanged(false);
        }
    } else if (cmd == "picture") { // picture ID FILE|- (a map in 2D: an image of the project it is drawn as)
        uint32_t id = 0;
        std::string file;
        in >> id;
        std::getline(in >> std::ws, file);
        if (SceneEntity* e = scene_->find(id); e && !file.empty()) {
            e->picture = file == "-" ? std::string() : file;
            markChanged(false);
        }
    } else if (cmd == "glow") { // glow ID REACH [RRGGBB] (a map in 2D: the light an object gives, 0 = none)
        uint32_t id = 0;
        float reach = 0;
        std::string color;
        in >> id >> reach >> color;
        if (SceneEntity* e = scene_->find(id); e && std::isfinite(reach)) {
            e->glow = std::clamp(reach, 0.0f, kMaxGlow);
            if (color.size() == 6) e->glowColor = (uint32_t)std::strtoul(color.c_str(), nullptr, 16);
            markChanged(false);
        }
    } else if (cmd == "backdrop") { // backdrop FILE|- (a map in 2D: one more image behind the level, far to near; - = none)
        std::string file;
        std::getline(in >> std::ws, file);
        if (file == "-") {
            scene_->backdrops.clear();
            markChanged(false);
        } else if (!file.empty() && scene_->backdrops.size() < Scene::kMaxBackdrops) {
            scene_->backdrops.push_back(file);
            markChanged(false);
        }
    } else if (cmd == "road") { // road ID WIDTH CLOSED (width of the surface in m, 1 = a closed loop)
        uint32_t id = 0;
        float width = 10;
        int closed = 0;
        in >> id >> width >> closed;
        if (SceneEntity* e = scene_->find(id); e && !in.fail()) {
            e->roadWidth = std::clamp(width, 1.0f, 60.0f);
            e->roadClosed = closed != 0;
            markChanged(false);
        }
    } else if (cmd == "road-point") { // road-point ID: "Add point" at this road
        uint32_t id = 0;
        in >> id;
        addRoadPoint(id);
    } else if (cmd == "goto-rune") { // goto-rune N: like a click on the N-th entry of "Used in runes" (0 = first)
        int index = 0;
        in >> index;
        gotoRuneUse_ = index;
    } else if (cmd == "solid" || cmd == "look" || cmd == "steps" || cmd == "corners") {
        // solid ID 0|1 (collision), look ID N (ShapeLook), steps ID N (stairs), corners ID A B C D (top face, 0..1)
        uint32_t id = 0;
        float v[4] = {1, 1, 1, 1};
        in >> id >> v[0];
        if (cmd == "corners") in >> v[1] >> v[2] >> v[3];
        if (SceneEntity* e = scene_->find(id); e && !in.fail()) {
            if (cmd == "solid") e->solid = v[0] != 0;
            else if (cmd == "look") e->look = (uint8_t)std::clamp((int)v[0], 0, (int)ShapeLook::Count - 1);
            else if (cmd == "steps") e->steps = std::clamp((int)v[0], kMinSteps, kMaxSteps);
            else
                for (int i = 0; i < 4; ++i) e->corners[i] = std::clamp(v[i], 0.0f, 1.0f);
            markChanged(false);
        }
    } else if (cmd == "resize" || cmd == "corner") {
        // As dragging the handles of the gizmo (R): resize ID SIDE METERS [both] – SIDE +x -x +y -y +z -z, the side moves
        // outwards by METERS; corner ID K DX DY DZ [both] – corner K (bits +x 1, +y 2, +z 4) moves by DX/DY/DZ m along the
        // axes of the object
        uint32_t id = 0;
        std::string side, both;
        float grow[3] = {0, 0, 0}, sign[3] = {1, 1, 1};
        in >> id;
        if (cmd == "resize") {
            float meters = 0;
            in >> side >> meters >> both;
            const int axis = side.size() == 2 ? (side[1] == 'x' ? 0 : side[1] == 'y' ? 1 : 2) : 0;
            sign[axis] = side[0] == '-' ? -1.0f : 1.0f;
            grow[axis] = meters;
        } else {
            int k = 0;
            float move[3] = {};
            in >> k >> move[0] >> move[1] >> move[2] >> both;
            for (int axis = 0; axis < 3; ++axis) {
                sign[axis] = (k & (1 << axis)) ? 1.0f : -1.0f;
                grow[axis] = move[axis] * sign[axis];
            }
        }
        const bool fromMiddle = both == "both";
        if (fromMiddle)
            for (float& g : grow) g *= 2.0f;
        select(id);
        tool_ = Tool::Select;
        gizmoMode_ = GizmoMode::Scale;
        if (const SceneEntity* e = scene_->find(id); e && sizeBox(grabBox_)) {
            grabs_ = {Grab{id, grabBox_.foot, e->position.y, e->yaw, e->scale, e->size}};
            applySizeGrowth(grow, sign, fromMiddle, false);
            markChanged(false);
        }
    } else if (cmd == "part") {
        // part ID side|corner N [ARROW METERS]: choose a side (0..5: +x -x +y -y +z -z) or corner (bits +x 1, +y 2, +z 4)
        // of a volume or shape as with a click on it; with ARROW METERS also drag that arrow of its gizmo outwards
        uint32_t id = 0;
        std::string kind;
        int number = 0, arrow = -1;
        float meters = 0;
        in >> id >> kind >> number >> arrow >> meters;
        select(id);
        tool_ = Tool::Select;
        part_ = kind == "corner" ? Handle::Corner : Handle::Face;
        partIndex_ = std::clamp(number, 0, kind == "corner" ? 7 : 5);
        partOwner_ = id;
        if (const SceneEntity* e = scene_->find(id); e && arrow >= 0 && sizeBoxOf(*e, grabBox_)) {
            grabs_ = {Grab{id, grabBox_.foot, e->position.y, e->yaw, e->scale, e->size}};
            applyPartMove(arrow, meters, false, false);
            markChanged(false);
        }
    } else if (cmd == "rotate" || cmd == "scale") {
        uint32_t id = 0;
        float v = 0;
        in >> id >> v;
        if (SceneEntity* e = scene_->find(id)) {
            (cmd == "rotate" ? e->yaw : e->scale) = v;
            markChanged(true);
        }
    } else if (cmd == "select") {
        uint32_t id = 0; // select ID [ID ...]: the first is the one the inspector shows
        select(0);
        while (in >> id) {
            if (!selected_) selected_ = id;
            else if (!isSelected(id)) alsoSelected_.push_back(id);
        }
    } else if (cmd == "focus") { // focus: the view moves to the selected object (key F)
        focusSelected();
    } else if (cmd == "hours") { // hours H: the time of day of the scene (0..24, the inspector's "Time of day")
        float hours = 0;
        if (in >> hours && std::isfinite(hours)) {
            scene_->hours = std::fmod(std::fmod(hours, 24.0f) + 24.0f, 24.0f);
            markChanged(false);
        }
    } else if (cmd == "flat-frame") { // flat-frame X0 Y0 X1 Y1 [add]: a map in 2D, like a frame drawn over the plane
        float v[4] = {};
        std::string add;
        in >> v[0] >> v[1] >> v[2] >> v[3] >> add;
        logInfo("Frame: {} objects selected", selectInFlatFrame(std::min(v[0], v[2]), std::min(v[1], v[3]),
                                                                 std::max(v[0], v[2]), std::max(v[1], v[3]), add == "add"));
    } else if (cmd == "ground-tool") { // the tool "Paint ground" of a map in 2D (its rows in the inspector)
        tool_ = Tool::Sculpt;
        placing_.clear();
    } else if (cmd == "ground-add") { // like the button "Add ground"
        addFlatGround();
    } else if (cmd == "ground-size") { // ground-size LEFT BOTTOM WIDTH HEIGHT (m): place and size of the ground of pixels
        float l = 0, b = 0, w = 0, h = 0;
        in >> l >> b >> w >> h;
        scene_->ground.reframe(l, b, (int)std::lround(w * scene_->ground.pixelsPerMeter()), (int)std::lround(h * scene_->ground.pixelsPerMeter()));
        markChanged(false);
    } else if (cmd == "ground-material") { // ground-material N FILL [TOP]: picture(s) of material N (one more: a new one)
        size_t n = 0;
        std::string fill, top;
        in >> n >> fill >> top;
        auto& materials = scene_->ground.materials;
        if (n == materials.size() + 1 && (int)n <= PixelGround::kMaxMaterials) materials.push_back({});
        if (n >= 1 && n <= materials.size()) {
            materials[n - 1].fill = fill == "-" ? std::string() : fill;
            materials[n - 1].top = top == "-" ? std::string() : top;
            scene_->ground.materialsChanged();
            markChanged(false);
        }
    } else if (cmd == "ground-hard") { // ground-hard N 0|1: material N cannot be dug
        size_t n = 0;
        int hard = 1;
        in >> n >> hard;
        if (n >= 1 && n <= scene_->ground.materials.size()) {
            scene_->ground.materials[n - 1].hard = hard != 0;
            markChanged(false);
        }
    } else if (cmd == "ground-hits") { // ground-hits N K: material N takes K blows to be dug (2: cracked by the first)
        size_t n = 0;
        int hits = 1;
        in >> n >> hits;
        if (n >= 1 && n <= scene_->ground.materials.size()) {
            scene_->ground.materials[n - 1].hits = std::clamp(hits, 1, PixelGround::kMaxHits);
            markChanged(false);
        }
    } else if (cmd == "ground-paint") { // ground-paint X Y RADIUS MATERIAL (m; 0 = air): one dab of the brush
        float x = 0, y = 0, r = 1;
        int m = 1;
        in >> x >> y >> r >> m;
        scene_->ground.paint(x, y, r, m);
        markChanged(false);
    } else if (cmd == "group") { // the selected objects into a new group (button of the inspector)
        groupSelection();
    } else if (cmd == "duplicate") { // like Ctrl+D
        duplicateSelection();
    } else if (cmd == "delete") { // like Del
        deleteSelection();
    } else if (cmd == "save") {
        saveScene();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------------------------------------------------
int Editor::run(const EditorOptions& options) {
    options_ = options;
    Clock startClock;
    for (size_t pos = 0; pos < options.script.size();) {
        size_t end = options.script.find(';', pos);
        if (end == std::string::npos) end = options.script.size();
        std::string step = options.script.substr(pos, end - pos);
        step.erase(0, step.find_first_not_of(' '));
        step.erase(step.find_last_not_of(' ') + 1);
        // "wait N": N steps in which nothing happens (3 frames each) – e.g. until a game started with "play" runs
        if (step.starts_with("wait "))
            scriptSteps_.insert(scriptSteps_.end(), (size_t)std::clamp(std::atoi(step.c_str() + 5), 1, 100000), "wait");
        else if (!step.empty()) scriptSteps_.push_back(step);
        pos = end + 1;
    }
    const bool testRun = options.maxFrames > 0;
    resetSizes();
    loadSettings();
    if (testRun) { // test runs look the same on every machine: the options at their defaults
        uiScalePercent_ = fontPercent_ = 100;
        openLastAtStart_ = false;
        std::fill(std::begin(gfx_), std::end(gfx_), -1);
    }
    Overlay::setTextScale((float)fontPercent_ / 100.0f);
    chooseStartLanguage(options.language, language_, testRun);
    // Test runs look the same on every machine: the default theme unless one is named
    applyTheme(!options.theme.empty() ? options.theme : testRun ? std::string() : themeKey_);
    newName_ = tr("New scene");
    // As last time: on the same monitor, maximized if it was closed like that (test runs always the same: 1600 x 900)
    // Without the system's frame: the editor draws its own title bar (drawTitleBar)
    window_->setAppId("best3dgame-editor"); // (not the game's: desktop rules for its window must not hit the editor)
    window_->setHidden(options.hidden && testRun);
    // First the small window of the project selection or of the loading screen (fitWindowToPage). It appears with its
    // first picture: nobody looks at an empty window while the graphics card starts
    window_->setShowLater(true);
    const bool direct = !options.openScene.empty() || !options.newScene.empty() || !options.project.empty() ||
                        !options.workspace.empty() || !options.script.empty();
    // (straight into a project: the small window too, with the loading screen - a test run draws no such thing first)
    launcherShown_ = !testRun || !direct;
    startingInProject_ = !launcherShown_; // (the selection stays the page until the thumbnails are done)
    const int width = launcherShown_ ? (int)kLauncherW : testRun ? 1600 : editorSize_[0];
    const int height = launcherShown_ ? (int)kLauncherH : testRun ? 900 : editorSize_[1];
    if (testRun) window_->create("best3dgame Editor", width, height, {}, DisplayMode::Windowed, false, true);
    else window_->create("best3dgame Editor", width, height, startMonitor_, DisplayMode::Windowed, false, true);
    if (launcherShown_ && !testRun) resizeToLauncher(); // (the same size in units: a dense display, interface size)
    renderer_.init(mainWindow_, {.msaaSamples = 4, .shadows = ShadowMode::Ray, .vsync = options.vsync});
    if (renderer_.integratedGpu()) {
        // Like the game at the first start (Game::chooseIntegratedGpuPreset): ray tracing costs many times as much
        // there
        renderer_.setLowShadowDetail(true);
        renderer_.setShadowMode(ShadowMode::Map);
        renderer_.setMsaaSamples(1);
        renderer_.setRenderScale(Renderer::kAutoRenderScale);
    }
    // The preview of a screen rune as the game shows it on this GPU
    renderer_.setPicture(PictureQuality::level(renderer_.pictureLevelByGpu()));
    screenPreview_.setPlants(renderer_.picture().growth());
    for (int i = 0; i < kGfxCount; ++i) // graphics of the preview as chosen in the options
        if (gfx_[i] >= 0) setGfxLevel((Gfx)i, gfx_[i]);
    initThumbnails(options.rebuildThumbnails);
    sceneList_ = listScenes(project_.name, project_.map);
    refreshProjects();
    ui_->focus(-1);

    // Named on the command line what to edit: straight into the project (an example if none is named). Otherwise the
    // project selection. Building a world waits for the thumbnails (whenReady)
    if (direct) {
        const auto firstProject = [this] {
            const auto& examples = exampleProjects();
            return !options_.project.empty() || examples.empty() ? options_.project : examples.back().name;
        };
        auto open = [this, firstProject] {
            const EditorOptions& o = options_;
            loadProject(firstProject());
            sceneList_ = listScenes(project_.name, project_.map);
            page_ = Page::Editor;
            if (!o.workspace.empty()) runTabScript({"workspace", o.workspace});
            // --project named explicitly: stay with it even if the scene belongs to another one
            if (!o.openScene.empty()) openScene(o.openScene, o.project.empty());
            else if (o.newScene == "custom") newCustomScene("Testkarte", 128.0f);
            else if (o.newScene == "seed") newSeedScene("Testtal", 1337, project_.firstLandscape());
            else if (o.newScene == "flat") newFlatScene("Testlevel");
            if (scene_ && o.hours >= 0) scene_->hours = o.hours;
            if (scene_ && o.camera) camera_ = *o.camera;
            ui_->focus(-1);
        };
        if (testRun) whenReady(open);
        else whenReady([this, open, firstProject] {
            beginOpening(firstProject(),
                         {{trKey("Reading the project ..."), open}});
        });
    } else if (openLastAtStart_ && !recent_.empty()) {
        // Option "Open the last project at the start" – if it still exists
        for (const ProjectEntry& e : projectList_)
            if (e.name == recent_.front()) openProject(e.name);
    }
    whenReady([this] { startingInProject_ = false; }); // (after the opening: if it did not open, the small window)

    bool closing = false; // the window was closed (it goes once the picture of the project is taken)
    Clock clock;
    int frames = 0; // counted from the moment the thumbnails are done (test runs: script and --frames start there)
    double measured = 0;
    int measuredFrames = 0;
    while (true) {
        // Closing the window: first the picture of the open project (its scene as it is shown, a few frames)
        if (!window_->processMessages()) {
            if (!closing) {
                closing = true;
                if (page_ == Page::Editor && !testRun && !game_ && !opening()) wishPicture(PictureWish::Auto);
            }
            if (!pictureBusy() || window_->isMinimized()) break; // (minimized nothing is drawn: no picture would come)
        }
        fitWindowToPage();
        if (window_->isMinimized()) {
            if (std::exchange(heldFrames_, 0) > 0) window_->holdBack(false);
            window_->waitForMessages();
            clock.tick();
            continue;
        }
        if (window_->consumeResized()) renderer_.onWindowResized();
        if (!testRun) { // (the window may move to another display)
            const float scale = window_->displayScale();
            if (scale != displayScale_)
                logInfo("Editor: display scale {:.2f}, interface size {} % -> {:.2f} pixels per unit, window {} x {}", scale,
                        uiScalePercent_, (displayScale_ = scale, s()), window_->clientWidth(), window_->clientHeight());
        }
        const float frameTime = clock.tick();
        const bool fixedStep = testRun && !options.screenshotPath.empty();
        const float dt = fixedStep ? 1.0f / 60.0f : std::min(frameTime, 0.1f);
        time_ += dt;

        ui_->newFrame();
        overlay_->clear();
        ++frameNo_;
        if (frameNo_ > 1) updateThumbnails(); // (first the window appears: the map of the thumbnails takes a moment)
        if (frameNo_ == 2) { // what the first picture of a world needs is computed while the user still chooses a project:
            std::string note; // most likely the one opened last - a game in 2D needs nothing of it
            const std::string likely = !options_.project.empty() || recent_.empty() ? options_.project : recent_.front();
            if (const Project project = Project::forName(likely, note); likely.empty() || project.showsLand())
                Renderer::precomputeWorld(likely.empty() ? ~0u : project.standardGround(project.landscape));
        }
        updateOpening();
        if (rasterizeIcons()) renderer_.uploadUiImages(thumbAtlas_); // the interface has a new size
        // (the small map of the thumbnails is the world right now, or a project is opening)
        updateExport();
        const bool busy = thumbnailsPending() || (opening() && !openingHeld_) || (exporting() && exportHolds_);
        if (testRun && !busy && frames >= options.maxFrames / 2) {
            measured += frameTime;
            ++measuredFrames;
        }
        if (!scriptSteps_.empty() && !busy) runScript(frames);
        // Files dragged onto the window: a model becomes an asset of the open project
        for (const std::string& file : window_->takeDroppedFiles())
            if (page_ == Page::Projects) dropOnProjects(std::filesystem::path(std::u8string(file.begin(), file.end())));
            else if (page_ == Page::Editor && importImageFile(std::filesystem::path(std::u8string(file.begin(), file.end())))) {
            } else if (page_ == Page::Editor && importSoundFile(std::filesystem::path(std::u8string(file.begin(), file.end())))) {
            } else if (page_ == Page::Editor && importModelFile(std::filesystem::path(std::u8string(file.begin(), file.end()))))
                say(trf("{} is now an asset of the project - click its card, then into the scene", pathName(cardChosen_)), 5);
        updateFolderChoice();
        updateSoundPreview();
        updateMedia();
        followProjectName();
        noteInput();   // (before the menus hide it)
        if (openingUnseen()) window_->input().swallowFrame(); // (nobody sees yet what a click would hit)
        updateMenu();  // an open menu takes the input of this frame before anything else sees it
        updateScriptPicker(); // ... the list over a script (before F1, F5, Ctrl+Z ... of the editor)
        updateHelp();  // ... and so does the overview of keys and mouse (F1)
        updateMediaView(); // ... and the large view of an image or sound
        updatePopup(); // likewise a context menu
        updateDropList(); // ... and an open drop-down list
        updateKeyWait(); // ... and a button waiting for the key it shall show
        ui_->begin(*overlay_, window_->input(), *window_, s(), (float)time_);
        beginDividers();
        hint_.clear();
        panelHint_.clear();
        figures_.clear();
        figuresColor_ = 0;
        previewW_ = previewH_ = 0;
        reloadMaterials(); // (only if the materials of the project or their image files changed)
        reloadGround();    // (likewise the ground of the landscape)
        if (thumbnails()) buildSceneMeshes(); // objects of the asset in front of the camera
        optionsWidth_ = 0;
        screenPictureRect_[2] = 0;
        const bool gameAlone = game_ && gameFullscreen_ && !coveredByPage() && page_ == Page::Editor;
        if (opening() && !openingUnseen()) {
            drawOpening(); // instead of any page
        } else if (optionsOpen_) {
            drawOptionsPage(); // instead of the page below it
        } else if (page_ == Page::Projects) {
            drawProjectsPage(); // covers the whole window (also the thumbnails being rendered behind it)
        } else if (gameAlone) {
            updatePlayInEditor(); // play mode "Fullscreen": the game has the whole window, the editor draws nothing
        } else {
            // The window of the export lies over the workspace, which is drawn but sees no mouse and no key
            const std::optional<Input> ofExport = exportOpen_ ? std::optional(window_->input()) : std::nullopt;
            if (ofExport) {
                window_->input().swallowFrame();
                ui_->setInert(true);
            }
            // The search in the project lies over the lower end of every workspace: what is meant for it, they do not see
            const bool wasCaptured = window_->input().isMouseCaptured();
            const Input seen = window_->input();
            const bool searchHas = hideInputOfSearch();
            if (searchShown()) divider(SearchPanel, false, contentBottom(), 0, (float)window_->clientWidth(), -1, kLeastSearchH, 2000);
            if (recoveryFound_) updateRecoveryBanner(); // (its buttons before everything below it)
            updateScripts(); // (likewise the strip that names an error of a script in the running match)
            updateAutosave();
            if (game_) updatePlayInEditor(); // playing in the editor: in the area of the scene (EditorPlay.cpp)
            Input& in = window_->input();
            if (!ui_->typing() && gizmoDrag_ == Handle::None) { // the same in every workspace
                const bool ctrl = in.isKeyHeld(VK_CONTROL);
                if (ctrl && in.wasKeyPressed('S')) saveAll();
                if (in.wasKeyPressed(VK_F1 + 4) && !game_) play(); // F5
                // Undo and redo, in every workspace (not in the middle of a drag)
                if (!in.isMouseDown() && logicDrag_ == LogicDrag::None) {
                    if (ctrl && in.wasKeyPressed('Z') && in.isKeyHeld(VK_SHIFT)) redo();
                    else if (ctrl && in.wasKeyPressed('Z')) undo();
                    else if (ctrl && in.wasKeyPressed('Y')) redo();
                }
            }
            if (compiledRevision_ != projectRevision_) compileProject(); // (changed in another window)
            // (a rune tab shows its canvas while the game runs: what the match does in it, EditorPlay.cpp)
            const bool gameFills = game_ && workspace_ != Workspace::Logic && workspace_ != Workspace::Templates &&
                                   !(workspace_ == Workspace::Scene && scene_ && !scenesOpen_);
            if (gameFills) {} // (the game covers the workspace of this tab)
            else if (workspace_ == Workspace::Logic) drawLogicWorkspace();
            else if (workspace_ == Workspace::Templates) {
                const uint64_t before = projectRevision_;
                drawTemplatesWorkspace();
                if (watchRevision_ == before) watchRevision_ = projectRevision_; // (no graph has changed)
            }
            else if (workspace_ == Workspace::Project) drawProjectWorkspace();
            else if (workspace_ == Workspace::Translations) drawTranslationsWorkspace();
            else drawSceneWorkspace(dt);
            if (searchHas) {
                const bool captured = in.isMouseCaptured(); // (a match that begins catches the mouse meanwhile)
                in = seen;
                if (captured != wasCaptured) in.setCaptured(captured);
            }
            drawSearch();
            drawMainBar();
            drawStatusBar();
            drawDividers();
            drawScriptFault();
            drawRecoveryBanner();
            if (ofExport) {
                in = *ofExport;
                ui_->setInert(false);
                drawExportWindow();
            }
            updateHistory(); // what this frame has changed becomes a step to undo
            if (game_) updatePlayedTemplates();
        }
        if (openingUnseen()) { // the picture made so far goes unseen: the loading screen lies over it
            overlay_->clear();
            drawOpening();
        }
        if (opening()) {
            drawTitleBar();
            menuOpen_ = false;
        } else if (!gameAlone) {
            drawTitleBar(); // above the pages
            drawMediaView(); // the large view of an image or sound: above the pages
            drawTip();      // explanation of the thing under the mouse: above the pages
            drawHelp();     // the overview of keys and mouse (F1)
            drawMenu();     // last: above everything
            drawPopup();
            drawDropList();
        }
        ui_->end();
        // Mouse cursor: the double arrow over an edge that can be dragged, the four arrows while something is moved
        window_->setCursor(dividerBusy() && !coveredByPage() && page_ == Page::Editor
                              ? (dividerVertical_ ? CursorShape::ResizeHorizontal : CursorShape::ResizeVertical)
                              : scrubCursor_ ? CursorShape::ResizeHorizontal // on the label of a number: drag to change it
                              : treeDragging_ || cardDragging_ || tabDragging_ ? CursorShape::Move
                              : game_ && game_->pointsAtControl()              ? CursorShape::Hand
                                                                               : CursorShape::Arrow);
        scrubCursor_ = false;
        drawTabWindows(); // tabs in their own windows

        if (!options.screenshotPath.empty() && !busy && frames + 1 == options.maxFrames)
            renderer_.requestScreenshot(options.screenshotPath);
        // (test runs: the first tab window one frame earlier, as FILE.window.bmp)
        else if (!options.screenshotPath.empty() && !busy && frames + 2 == options.maxFrames && !tabWindows_.empty())
            renderer_.requestScreenshot(options.screenshotPath + ".window.bmp", tabWindows_.front()->shown);
        // The scene: the whole window for a thumbnail, between the areas in the workspace Scene, otherwise not at all
        // (the options show it next to their column: what the graphics levels do)
        const bool sceneShown = optionsOpen_ ? optionsWidth_ > 0
                                             : page_ == Page::Editor && workspace_ == Workspace::Scene && scene_ && world_ &&
                                                   !scenesOpen_;
        // The plants of the project have changed, or the preview of a template took the place of the scene's
        if (sceneShown && scene_ && world_ && !thumbnails() && !game_) {
            if (plantsChanged_) loadSceneWorld(false);
            else if (!treeModelsUploaded_) uploadTrees();
            if (detailsChanged()) uploadDetails();
        }
        if (!opening()) { // (the picture of the loading screen lies in their rows)
            if (drawPlantPictures()) renderer_.uploadUiImages(thumbAtlas_);
            flushMedia();
        }
        FrameData frame{.overlay = overlay_, .windowOverlays = windowOverlays_};
        const bool flatShown = sceneShown && !thumbnails() && !optionsOpen_ && flatScene();
        if (game_ && gameFrameReady_ && !coveredByPage()) { // the picture of the game, in its section
            frame = gameFrame_;
            frame.overlay = overlay_;
            frame.windowOverlays = windowOverlays_;
            renderer_.setSceneRect(gameView_[0], gameView_[1], gameView_[2], gameView_[3]);
        } else if (flatShown) { // a map in 2D: its picture is in the overlay (drawFlatScene), no world in 3D
            renderer_.setSceneRect(0, 0, 0, 0);
            frame.screenOnly = true;
        } else if (thumbnails() || sceneShown) {
            if (thumbnails()) renderer_.setSceneRect(0, 0, 0, 0);
            else if (optionsOpen_)
                renderer_.setSceneRect((int)optionsWidth_, (int)titleBottom(), window_->clientWidth() - (int)optionsWidth_,
                                       window_->clientHeight() - (int)titleBottom());
            else
                renderer_.setSceneRect((int)viewLeft(), (int)viewTop(), (int)(viewRight() - viewLeft()),
                                       (int)(viewBottom() - viewTop()));
            if (!thumbnails() && grass_.update(camera_.position)) renderer_.uploadGrass(grass_.data());
            WorldClock clockState = sceneClock();
            clockState.clouds = scene_->atmosphere ? scene_->atmosphere->cover : 0.25f;
            clockState.wind = 0.3f;
            const Wind wind = wind_.at(clockState, time_);
            Environment env = environmentAt(clockState);
            applyClouds(env, cloudCover(clockState, time_, scene_->seed), wind);
            env.cirrus = cirrusAmount(clockState, time_, scene_->seed);
            if (scene_->atmosphere) applyAtmosphere(env, *scene_->atmosphere, time_);
            frame.camera = camera_;
            frame.environment = env;
            frame.time = (float)time_;
            frame.dynamicObjects = &meshes_;
            if (!surfaces_.empty()) frame.surfaces = &surfaces_;
            frame.models = models_;
            frame.particles = particles_;
            frame.fogVolumes = fogVolumes_;
            frame.lights = lights_;
            frame.treeMotions = treeMotions_;
            if (!thumbnails() && !outline_.empty() && !pictureBusy()) frame.outline = &outline_; // (not in a picture)
        } else if (!coveredByPage() && page_ == Page::Editor && workspace_ == Workspace::Templates && previewW_ > 0) {
            // Preview of the chosen template: only the model in front of a plain background, in the section next to the
            // values
            renderer_.setSceneRect((int)previewX_, (int)previewY_, (int)previewW_, (int)previewH_);
            frame.camera = previewCamera_;
            frame.environment = environmentAt(clockAtHours(14.5f, 0.5f));
            frame.time = (float)time_;
            frame.dynamicObjects = &previewMesh_;
            if (!previewToon_.indices.empty()) frame.toonObjects = &previewToon_;
            if (!previewSurfaces_.empty()) frame.surfaces = &previewSurfaces_;
            frame.models = previewModels_;
            frame.studioBackground = linearColorFromHex(th().backdrop);
            frame.studioTrees = previewPlant_ && templateSelected_ >= 0 && templateSelected_ < (int)project_.templates.size() &&
                                project_.templates[(size_t)templateSelected_].base == "plant";
        } else { // nothing of a world to show: only the interface, and the renderer loads nothing a world needs
            renderer_.setSceneRect(0, 0, 0, 0);
            frame.screenOnly = true;
        }
        updatePicture(sceneShown && !thumbnails() && !(game_ && gameFrameReady_));
        renderer_.drawFrame(frame);
        if (frameNo_ == 1) { // the window was waiting for its first picture
            window_->reveal();
            logInfo("Editor: window there after {:.0f} ms", startClock.tick() * 1000.0f);
        }
        if (heldFrames_ > 0 && --heldFrames_ == 0) {
            window_->holdBack(false);
            if (page_ == Page::Editor) logInfo("Editor: project open after {:.0f} ms", openingClock_.tick() * 1000.0f);
        }
        if (testRun && !busy && ++frames >= options.maxFrames) break;
        // While a game started here is being played (its window has the focus, not one of the editor) the editor
        // rests: about 15 pictures per second instead of all the monitor allows – GPU and CPU belong to the game.
        // Asked twice per second (whether the game still runs is a system call)
        if (!testRun && time_ - playCheckAt_ > 0.5) {
            playCheckAt_ = time_;
            resting_ = playing() && !window_->hasFocus() &&
                       std::ranges::none_of(tabWindows_, [](const auto& tab) { return tab->window.hasFocus(); });
        }
        if (resting_) std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    if (!playing()) stopProcess(playServer_); // (players still running keep their server)
    if (testRun) {
        if (!options.screenshotPath.empty()) writeThumbnailSheet(options.screenshotPath + ".thumbnails.bmp");
        logUntranslatedTexts();
        logInfo("{} frames, {} validation errors, {:.2f} ms per frame (second half)", frames, renderer_.validationErrorCount(),
                measuredFrames ? measured / measuredFrames * 1000.0 : 0.0);
        if (page_ == Page::Editor) logProjectSummary();
        else logInfo("Project selection: {} projects", projectList_.size());
        if (scene_ && page_ == Page::Editor) {
            const auto view = currentView();
            logInfo("Editor view: {} {} {} {} {}", view.x, view.y, view.z, view.yaw, view.pitch);
            logInfo("Scene \"{}\": {} objects, {}", scene_->name, scene_->entities.size(),
                    scene_->terrainMode == Scene::TerrainMode::Custom ? "custom map" : "seed mode");
            for (uint32_t id : scene_->treeOrder()) {
                const SceneEntity* e = scene_->find(id);
                const WorldPlacement p = scene_->placement(*e, world_->terrain());
                logInfo("  {}{} [{}{}] #{} at ({:.1f}, {:.1f}, {:.1f})", std::string((size_t)scene_->depth(id) * 2, ' '),
                        e->name, e->asset, e->templateName.empty() ? std::string() : " " + e->templateName, e->id,
                        p.position.x, p.position.y, p.position.z);
            }
        }
    }
    if (game_) { // (the editor closes while a game runs in it)
        game_->end();
        game_.reset();
    }
    // Left in the normal way: the copy of unsaved work is not needed (a test run ends like a crash – what its script
    // step "autosave" wrote stays for the next run; a copy the user has not answered yet stays too)
    if (options_.maxFrames <= 0 && !recoveryFound_) clearRecovery();
    rememberSceneView();
    saveSettings(); // with the window state (maximized, monitor) for the next start
    preview_.reset(); // (the audio thread ends before the window goes)
    for (auto& tab : tabWindows_) tab->window.hide();
    mainWindow_.hide();
    renderer_.destroy(); // (with the pictures of the tab windows)
    for (auto& tab : tabWindows_) tab->window.destroy();
    tabWindows_.clear();
    mainWindow_.destroy();
    return 0;
}
