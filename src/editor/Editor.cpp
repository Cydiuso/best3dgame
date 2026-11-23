#include "editor/Editor.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "game/SceneObjects.h"
#include "effects/TorchFire.h"
#include "game/SkyLight.h"
#include "models/BuildingModels.h"
#include "models/ImportedModels.h"
#include "models/MonsterModel.h"
#include "models/PlayerModel.h"
#include "models/PropModels.h"
#include "models/TreeModels.h"
#include "platform/Clock.h"
#include "platform/Keys.h"
#include "renderer/TerrainData.h"
#include "rules/Building.h"
#include "rules/Resources.h"
#include "renderer/passes/HudRenderer.h"
#include "world/DayCycle.h"

namespace {
// Dimensions of the panels in UI units (times s())
constexpr float kToolbarH = 34, kPad = 8, kRowH = 24;
// Own title bar (instead of the system's): height and width of one of its three buttons
constexpr float kTitleH = 26, kTitleButtonW = 44;
constexpr uint32_t kTitleBar = 0x3B2B1DFF;      // warm bronze brown, clearly lighter than the panels below: the strip
                                                // you grab to move the window
constexpr uint32_t kCloseHot = 0xB5372CFF;      // "close" under the mouse: red as usual, in the palette's tone
// Limits of the draggable panels (units) and the smallest scene between them
constexpr float kMinSideW = 160, kMinBottomH = 90, kMinView = 240;
constexpr float kGrip = 5; // pixels around an edge in which you grab it
constexpr float kMinScale = 0.01f; // smallest size of an object (open upwards)
constexpr float kMapSizes[] = {64.0f, 128.0f, 256.0f, 512.0f}; // half edge length (m) of a new custom map
constexpr const char* kMapSizeNames[] = {"128 m", "256 m", "512 m", "1024 m"};
constexpr uint32_t kEditorPanel = 0x14100CFF; // like UiColor::kPanel, opaque (the scene only runs in between)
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

// Approximate size of an object for selection and marker: center above the foot point and radius (m)
void entityBounds(const AssetDef* def, const WorldPlacement& p, float variant, Vec3& center, float& radius) {
    float height = 1.6f;
    radius = 0.9f;
    if (def && def->kind == AssetKind::Tree) {
        Tree t;
        t.type = def->treeType;
        t.scale = p.scale;
        t.variant = def->variantMin + (def->variantMax - def->variantMin) * variant;
        height = treeHeight(t);
        radius = std::max(1.2f, height * 0.22f);
    } else if (def && def->kind == AssetKind::Nexus) {
        height = 4.0f * p.scale;
        radius = 2.0f * p.scale;
    } else if (def && def->kind == AssetKind::Piece) {
        height = 2.2f;
        radius = 1.5f;
    } else if (def && def->kind == AssetKind::Village) { // huts in a circle around the totem
        height = 4.0f;
        radius = 12.0f;
    } else if (def && def->kind == AssetKind::Block) {
        height = kBlockSize;
        radius = 1.3f;
    } else {
        height *= p.scale;
        radius *= p.scale;
    }
    center = p.position + Vec3{0, height * 0.5f, 0};
}

std::string formatNumber(float v) {
    std::string s = std::format("{:.2f}", v);
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}
} // namespace

float Editor::s() const {
    const float H = (float)window_.clientHeight(), W = (float)window_.clientWidth();
    return std::max(0.6f, std::min(H / 760.0f, W / 1280.0f));
}
float Editor::viewLeft() const { return std::round(leftW_ * s()); }
float Editor::viewRight() const { return (float)window_.clientWidth() - std::round(rightW_ * s()); }
float Editor::titleBottom() const { return std::round(kTitleH * s()); }
float Editor::viewTop() const { return titleBottom() + std::round(kToolbarH * s()); }
float Editor::viewBottom() const { return (float)window_.clientHeight() - std::round(bottomH_ * s()); }

// ---------------------------------------------------------------------------------------------------------------------
// Panels
// ---------------------------------------------------------------------------------------------------------------------
void Editor::clampPanels() {
    const float S = s(), W = (float)window_.clientWidth() / S, H = (float)window_.clientHeight() / S;
    // First the sides, then the bottom; every panel leaves the scene at least kMinView
    rightW_ = std::clamp(rightW_, kMinSideW, std::max(kMinSideW, W - kMinView - kMinSideW));
    leftW_ = std::clamp(leftW_, kMinSideW, std::max(kMinSideW, W - kMinView - rightW_));
    bottomH_ = std::clamp(bottomH_, kMinBottomH, std::max(kMinBottomH, H - kTitleH - kToolbarH - kMinView * 0.5f));
}

Editor::Split Editor::splitterAt(float x, float y) const {
    if (y < viewTop()) return Split::None;
    if (std::abs(x - viewLeft()) <= kGrip) return Split::Left;
    if (std::abs(x - viewRight()) <= kGrip) return Split::Right;
    if (x > viewLeft() + kGrip && x < viewRight() - kGrip && std::abs(y - viewBottom()) <= kGrip) return Split::Bottom;
    return Split::None;
}

void Editor::updateSplitters() {
    const Input& in = window_.input();
    const float S = s(), mx = in.mouseX(), my = in.mouseY();
    if (splitDrag_ != Split::None) {
        if (!in.isMouseDown()) {
            splitDrag_ = Split::None;
            savePanels();
        } else if (splitDrag_ == Split::Left) {
            leftW_ = (mx - splitGrab_) / S;
        } else if (splitDrag_ == Split::Right) {
            rightW_ = ((float)window_.clientWidth() - (mx - splitGrab_)) / S;
        } else {
            bottomH_ = ((float)window_.clientHeight() - (my - splitGrab_)) / S;
        }
    }
    clampPanels();
    splitHot_ = looking_ || splitDrag_ != Split::None ? splitDrag_ : splitterAt(mx, my);
    if (splitHot_ != Split::None && splitDrag_ == Split::None && in.wasMouseClicked()) {
        splitDrag_ = splitHot_;
        splitGrab_ = splitHot_ == Split::Left    ? mx - viewLeft()
                     : splitHot_ == Split::Right ? mx - viewRight()
                                                 : my - viewBottom();
        ui_.focus(-1);
    }
}

void Editor::drawSplitters() {
    if (splitHot_ == Split::None) return;
    const float S = s(), t = std::max(2.0f, 3 * S), H = (float)window_.clientHeight();
    const uint32_t color = splitDrag_ != Split::None ? UiColor::kAccent : 0xE6B414A0;
    if (splitHot_ == Split::Left) overlay_.rect(viewLeft() - t * 0.5f, viewTop(), t, H - viewTop(), color);
    if (splitHot_ == Split::Right) overlay_.rect(viewRight() - t * 0.5f, viewTop(), t, H - viewTop(), color);
    if (splitHot_ == Split::Bottom) overlay_.rect(viewLeft(), viewBottom() - t * 0.5f, viewRight() - viewLeft(), t, color);
}

namespace {
std::filesystem::path panelFile() { return userDataDir() / "editor" / "panels.txt"; }
} // namespace

void Editor::loadPanels() {
    std::ifstream in(panelFile());
    std::string line;
    while (std::getline(in, line)) {
        // "KEY VALUE"; the monitor name may contain spaces (Linux: model according to SDL)
        const size_t gap = line.find(' ');
        if (gap == std::string::npos) continue;
        const std::string key = line.substr(0, gap), value = line.substr(gap + 1);
        const float number = std::strtof(value.c_str(), nullptr);
        if (key == "left") leftW_ = number;
        else if (key == "right") rightW_ = number;
        else if (key == "bottom") bottomH_ = number;
        else if (key == "maximized") startMaximized_ = number != 0;
        else if (key == "monitor") startMonitor_ = value;
        else if (key == "language") language_ = value;
    }
    // Language not chosen in the editor yet: the one of the game (its settings.txt)
    if (language_.empty()) {
        std::ifstream settings(userConfigDir() / "best3dgame" / "settings.txt");
        while (std::getline(settings, line))
            if (line.starts_with("language=")) language_ = line.substr(9);
    }
}

void Editor::savePanels() const {
    if (options_.maxFrames > 0) return; // test runs change no settings
    std::error_code ec;
    std::filesystem::create_directories(panelFile().parent_path(), ec);
    std::ofstream out(panelFile());
    out << std::format("left {:.0f}\nright {:.0f}\nbottom {:.0f}\nmaximized {}\nmonitor {}\n", leftW_, rightW_,
                       bottomH_, window_.isMaximized() ? 1 : 0, window_.monitorName());
    if (!language_.empty()) out << "language " << language_ << "\n";
}

// ---------------------------------------------------------------------------------------------------------------------
// Scene
// ---------------------------------------------------------------------------------------------------------------------
void Editor::newCustomScene(const std::string& name, float halfSize) {
    scene_ = Scene::customMap(name, halfSize, 0.0f);
    selected_ = 0;
    loadSceneWorld();
    camera_ = {.position = {0, 25, std::min(halfSize, 60.0f)}, .yaw = 0, .pitch = radians(-22)};
    changed_ = true;
}

void Editor::newSeedScene(const std::string& name, uint32_t seed, const WorldSettings& settings) {
    scene_ = Scene::seedMap(name, seed, settings);
    selected_ = 0;
    loadSceneWorld();
    camera_ = {.position = {0, world_->terrain().heightAt(0, 30) + 20, 30}, .yaw = 0, .pitch = radians(-15)};
    changed_ = true;
}

bool Editor::openScene(const std::string& name, bool adoptProject) {
    std::string error;
    std::optional<Scene> loaded = loadSceneNamed(name, error);
    if (!loaded) {
        status_ = tr("Cannot open the scene: ") + error;
        statusUntil_ = time_ + 6;
        logInfo("Editor: {}", status_);
        return false;
    }
    scene_ = std::move(*loaded);
    selected_ = 0;
    loadSceneWorld();
    const float h = world_->terrain().heightAt(0, 30);
    camera_ = {.position = {0, h + 20, 30}, .yaw = 0, .pitch = radians(-18)};
    changed_ = false;
    logInfo("Editor: scene \"{}\" opened ({} objects, {})", scene_->name, scene_->entities.size(),
            scene_->terrainMode == Scene::TerrainMode::Custom ? "custom map" : "seed mode");
    if (adoptProject) adoptProjectFor(scene_->name);
    return true;
}

void Editor::saveScene() {
    if (!scene_) return;
    std::string error;
    if (scene_->save(sceneDirFor(scene_->name), error)) {
        changed_ = false;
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
    if (!project_.map.empty() && project_.map == scene_->name) {
        playProject();
        return;
    }
    saveScene();
    if (changed_) return; // saving did not work (the message is shown at the top)
    stopProcess(playProcess_);
#ifdef _WIN32
    const std::filesystem::path program = executableDir() / "best3dgame.exe";
#else
    const std::filesystem::path program = executableDir() / "best3dgame";
#endif
    std::string error;
    const std::filesystem::path log = userDataDir() / "editor" / "play.log"; // output of the game
    if (startProcess(program, {"--scene", scene_->name}, log, playProcess_, error)) {
        status_ = tr("The game is starting: ") + scene_->name;
    } else {
        status_ = tr("The game cannot be started: ") + error;
    }
    statusUntil_ = time_ + 4;
    logInfo("Editor: {}", status_);
}

void Editor::loadSceneWorld() {
    Clock clock;
    if (scene_->terrainMode == Scene::TerrainMode::Custom)
        world_ = std::make_unique<World>(scene_->seed, scene_->grid, std::span<const Tree>{});
    else
        world_ = std::make_unique<World>(scene_->seed, scene_->settings);
    wind_.reset(scene_->seed);
    std::vector<WaterSurface> surfaces;
    const MeshData water = world_->buildWaterMesh(surfaces);
    renderer_.uploadWorld(world_->buildTerrainData(), world_->buildTerrainShadowMesh(), water, surfaces);
    renderer_.uploadWaterfalls(world_->buildWaterfallMesh());
    renderer_.uploadProps(scene_->terrainMode == Scene::TerrainMode::Seed ? buildProps(*world_, scene_->seed)
                                                                           : MeshData{});
    renderer_.uploadBuildings({});
    if (!hasTreeData_ || treeSeed_ != scene_->seed) {
        treeData_ = buildTreeData({}, scene_->seed); // models once per seed
        treeSeed_ = scene_->seed;
        hasTreeData_ = true;
        treeModelsUploaded_ = false;
    }
    uploadTrees();
    grass_.reset(*world_, scene_->seed);
    terrainDirty_ = false;
    logInfo("Editor: world built in {:.0f} ms", clock.tick() * 1000.0f);
}

void Editor::uploadTerrain() {
    Clock clock;
    std::vector<WaterSurface> surfaces;
    const MeshData water = world_->buildWaterMesh(surfaces);
    renderer_.uploadWorld(world_->buildTerrainData(), world_->buildTerrainShadowMesh(), water, surfaces);
    grass_.reset(*world_, scene_->seed); // tufts stand at the new height
    uploadTrees();                       // trees likewise
    terrainDirty_ = false;
    lastTerrainUpload_ = time_;
    logInfo("Editor: terrain uploaded anew in {:.0f} ms", clock.tick() * 1000.0f);
}

void Editor::uploadTrees() {
    const Terrain& terrain = world_->terrain();
    std::vector<Tree> trees(world_->trees().begin(), world_->trees().end());
    for (const Tree& t : scene_->trees(terrain))
    {
        trees.push_back(makeTree(terrain, t.type, t.x, t.z, t.scale, t.rotation, t.variant));
        trees.back().y = t.y; // height from the scene (above the ground or free in the air)
    }
    setTreePlacements(treeData_, trees, scene_->seed);
    // Models only once per seed; afterwards only the placements change (much faster, no new mesh)
    if (treeModelsUploaded_) {
        renderer_.updateTreePlacements(treeData_);
    } else {
        renderer_.uploadTrees(treeData_);
        treeModelsUploaded_ = true;
    }
}

void Editor::markChanged(bool trees) {
    changed_ = true;
    if (trees) uploadTrees();
}

// ---------------------------------------------------------------------------------------------------------------------
// Viewport
// ---------------------------------------------------------------------------------------------------------------------
bool Editor::overViewport() const {
    const Input& in = window_.input();
    if (splitHot_ != Split::None || splitDrag_ != Split::None) return false; // belongs to the edge
    return in.mouseX() >= viewLeft() && in.mouseX() < viewRight() && in.mouseY() >= viewTop() &&
           in.mouseY() < viewBottom();
}

bool Editor::cursorRay(Vec3& origin, Vec3& dir) const {
    // The scene only lies in the section between the panels (Renderer::setSceneRect)
    const float W = viewRight() - viewLeft(), H = viewBottom() - viewTop();
    if (W <= 0 || H <= 0) return false;
    const Input& in = window_.input();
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

bool Editor::groundUnderCursor(Vec3& out) const {
    float best = 1e9f;
    const bool terrain = terrainUnderCursor(out, best);
    // Blocks of the scene: the ray hits a box (this is how you put something on a block or blocks next to each other).
    // Hit at the top: exactly there; at the side: a touch in front, so the neighboring column is meant
    Vec3 o, d;
    if (!world_ || !scene_ || !cursorRay(o, d)) return terrain;
    bool hit = terrain;
    for (const BoxCollider& box : scene_->blocks(world_->terrain())) {
        const float lo[3] = {box.minX, box.bottom, box.minZ}, hi[3] = {box.maxX, box.top, box.maxZ};
        const float from[3] = {o.x, o.y, o.z}, dir[3] = {d.x, d.y, d.z};
        float enter = 0.0f, leave = best;
        int axis = -1;
        for (int k = 0; k < 3 && enter <= leave; ++k) {
            if (std::abs(dir[k]) < 1e-6f) {
                if (from[k] < lo[k] || from[k] > hi[k]) enter = leave + 1.0f;
                continue;
            }
            float a = (lo[k] - from[k]) / dir[k], b = (hi[k] - from[k]) / dir[k];
            if (a > b) std::swap(a, b);
            if (a > enter) {
                enter = a;
                axis = k;
            }
            leave = std::min(leave, b);
        }
        if (enter > leave || axis < 0 || enter >= best) continue;
        best = enter;
        hit = true;
        out = o + d * enter;
        if (axis == 0) out.x += d.x > 0 ? -0.02f : 0.02f;
        else if (axis == 2) out.z += d.z > 0 ? -0.02f : 0.02f;
        else if (d.y < 0) out.y = box.top;
    }
    return hit;
}

bool Editor::terrainUnderCursor(Vec3& out, float& distance) const {
    Vec3 o, d;
    if (!world_ || !cursorRay(o, d)) return false;
    const Terrain& terrain = world_->terrain();
    // Steps along the ray, then halve the transition
    float prev = 0, step = 0.5f;
    for (float t = 0.5f; t < 4000.0f; t += step) {
        const Vec3 p = o + d * t;
        if (p.y <= terrain.heightAt(p.x, p.z)) {
            float a = prev, b = t;
            for (int i = 0; i < 20; ++i) {
                const float m = 0.5f * (a + b);
                const Vec3 q = o + d * m;
                (q.y <= terrain.heightAt(q.x, q.z) ? b : a) = m;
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

uint32_t Editor::pickEntity() const {
    Vec3 o, d;
    if (!scene_ || !cursorRay(o, d)) return 0;
    uint32_t best = 0;
    float bestT = 1e9f;
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        const WorldPlacement p = scene_->placement(e, world_->terrain());
        Vec3 c;
        float r;
        entityBounds(def, p, e.variant, c, r);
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
    return best;
}

void Editor::placeAsset(const std::string& key, const Vec3& ground, const std::string& templateName) {
    // Put into the group of the selected one if a group is selected
    uint32_t parent = 0;
    if (const SceneEntity* sel = scene_->find(selected_))
        if (const AssetDef* def = findAsset(sel->asset); def && def->kind == AssetKind::Group) parent = sel->id;
    // Height above the terrain: 0 on the ground; on a block (groundUnderCursor also hits blocks) its top edge
    const Terrain& terrain = world_->terrain();
    const AssetDef* placed = findAsset(key);
    Vec3 at{ground.x, std::max(0.0f, ground.y - terrain.heightAt(ground.x, ground.z)), ground.z};
    if (placed && placed->kind == AssetKind::Block) {
        // Block: into the grid and stacked on the blocks already standing in this column
        at.x = std::floor(ground.x / kBlockSize) * kBlockSize + kBlockSize * 0.5f;
        at.z = std::round(ground.z / kBlockSize) * kBlockSize;
        at.y = 0;
        const BoxCollider self = sceneBlock({{at.x, terrain.heightAt(at.x, at.z), at.z}, 0, 1});
        for (const BoxCollider& box : scene_->blocks(terrain))
            if (box.minX == self.minX && box.minZ == self.minZ) at.y = std::max(at.y, box.top - terrain.heightAt(at.x, at.z));
    }
    const uint32_t id = scene_->add(key, 0, at, 0);
    if (parent) scene_->reparent(id, parent, world_->terrain());
    SceneEntity* e = scene_->find(id);
    if (placed) e->name = tr(placed->name); // named in the language of the user (the scene itself knows only English)
    // Trees: growth different per spot (otherwise the same tree would stand everywhere)
    if (const AssetDef* def = findAsset(key); def && def->kind == AssetKind::Tree) {
        e->variant = std::fmod(std::abs(ground.x * 0.37f + ground.z * 0.61f), 1.0f);
        e->yaw = std::fmod(std::abs(ground.x * 13.1f + ground.z * 7.7f), 360.0f);
    }
    selected_ = id;
    const AssetDef* def = findAsset(key);
    if (def && def->kind == AssetKind::Enemy) { // enemy: named like its template, looks towards the map center
        e->templateName = templateName.empty() && !project_.templates.empty() ? project_.templates.front().name : templateName;
        if (!e->templateName.empty()) e->name = e->templateName;
        if (std::hypot(ground.x, ground.z) > 1.0f) e->yaw = std::atan2(-ground.x, ground.z) * 180.0f / kPi;
    }
    markChanged(def && def->kind == AssetKind::Tree);
}

void Editor::focusSelected() {
    const SceneEntity* e = scene_ ? scene_->find(selected_) : nullptr;
    if (!e) return;
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    Vec3 c;
    float r;
    entityBounds(findAsset(e->asset), p, e->variant, c, r);
    const float distance = std::max(6.0f, r * 5.0f);
    const Vec3 f = forwardFromYawPitch(camera_.yaw, camera_.pitch);
    camera_.position = c - f * distance;
}

void Editor::updateCamera(float dt) {
    Input& in = window_.input();
    const bool rmb = in.isRightMouseDown();
    if (rmb && !looking_ && overViewport()) {
        looking_ = true;
        window_.setMouseCaptured(true);
        ui_.focus(-1);
    } else if (!rmb && looking_) {
        looking_ = false;
        window_.setMouseCaptured(false);
    }
    if (looking_) {
        constexpr float kTurn = 0.0025f; // radians per pixel
        camera_.yaw += in.mouseDeltaX() * kTurn;
        camera_.pitch = std::clamp(camera_.pitch - in.mouseDeltaY() * kTurn, radians(-89), radians(89));
        if (in.wheel() != 0) flySpeed_ = std::clamp(flySpeed_ * std::pow(1.25f, in.wheel()), 1.0f, 600.0f);
    } else if (in.wheel() != 0 && overViewport()) { // mouse wheel: forward/back
        camera_.position = camera_.position + forwardFromYawPitch(camera_.yaw, camera_.pitch) * (in.wheel() * flySpeed_ * 0.4f);
    }
    if (ui_.typing() || in.isKeyHeld(VK_CONTROL)) return;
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
    if (length(move) > 0) camera_.position = camera_.position + normalize(move) * (speed * dt);
    if (world_) camera_.position.y = std::max(camera_.position.y, world_->terrain().heightAt(camera_.position.x,
                                                                                               camera_.position.z) + 0.3f);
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
    terrainDirty_ = true;
    changed_ = true;
}

void Editor::updateViewport(float dt) {
    Input& in = window_.input();
    if (!scene_ || looking_) return;
    const bool over = overViewport();
    // Shortcuts (not while typing)
    if (!ui_.typing() && gizmoDrag_ == Handle::None) {
        const bool ctrl = in.isKeyHeld(VK_CONTROL);
        if (ctrl && in.wasKeyPressed('S')) saveScene();
        if (ctrl && in.wasKeyPressed('D') && selected_) {
            selected_ = scene_->duplicate(selected_, tr(" (copy)"));
            markChanged(true);
        }
        if (in.wasKeyPressed(VK_DELETE) && selected_) {
            scene_->remove(selected_);
            selected_ = 0;
            markChanged(true);
        }
        if (!ctrl && in.wasKeyPressed('F')) focusSelected();
        if (in.wasKeyPressed(VK_F1 + 4)) playScene(); // F5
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
            else selected_ = 0;
        }
    }

    if (tool_ == Tool::Sculpt && scene_->grid) {
        Vec3 ground;
        if (in.isMouseDown() && (over || terrainDirty_) && groundUnderCursor(ground)) {
            if (in.wasMouseClicked()) {
                flattenHeight_ = ground.y;
                ui_.focus(-1);
            }
            sculpt(ground, dt);
        }
        // Upload anew throttled (whole terrain), immediately on release
        if (terrainDirty_ && (!in.isMouseDown() || time_ - lastTerrainUpload_ > 0.3)) uploadTerrain();
        return;
    }

    // Dragging the gizmo: keeps going even if the mouse passes over a panel meanwhile
    if (gizmoDrag_ != Handle::None) {
        if (in.wasKeyPressed(VK_ESCAPE)) { // cancel: back to the pose when grabbing
            if (SceneEntity* e = scene_->find(selected_)) {
                scene_->setWorldXZ(*e, grabPos_.x, grabPos_.z, world_->terrain());
                e->position.y = grabHeight_;
                e->yaw = grabYaw_;
                e->scale = grabScale_;
            }
            gizmoDrag_ = Handle::None;
            markChanged(true);
        } else if (in.isMouseDown()) {
            updateGizmoDrag();
        } else {
            gizmoDrag_ = Handle::None;
            const SceneEntity* e = scene_->find(selected_);
            const AssetDef* def = e ? findAsset(e->asset) : nullptr;
            markChanged(!def || def->kind == AssetKind::Tree || def->kind == AssetKind::Group);
        }
        return;
    }
    gizmoHot_ = over && placing_.empty() ? gizmoHandleAt(gizmoFrame()) : Handle::None;
    if (over && in.wasMouseClicked()) {
        ui_.focus(-1);
        Vec3 ground;
        if (!placing_.empty()) {
            // Placing: afterwards the new object is selected (with gizmo) and the mouse selects again;
            // Shift keeps the asset for more
            if (groundUnderCursor(ground)) placeAsset(placing_, ground, placingTemplate_);
            if (!in.isKeyHeld(VK_SHIFT)) placing_.clear();
        } else if (gizmoHot_ != Handle::None) {
            beginGizmoDrag(gizmoHot_);
        } else {
            selected_ = pickEntity(); // a click into empty space clears the selection
        }
    }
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
    appendSceneStatic(*scene_, terrain, renderer_, meshes_);
    appendSceneDynamic(*scene_, terrain, renderer_, time_, {}, meshes_, models_, lights_, particles_);
    // Placed enemies with the look of their template (in the game the server places them as guards)
    std::vector<MonsterDef> enemyDefs;
    if (std::ranges::any_of(scene_->entities, [](const SceneEntity& e) { return e.asset == "enemy"; })) {
        enemyDefs = sceneEnemyDefs();
        appendSceneEnemies(*scene_, terrain, enemyDefs, (float)time_, camera_.position, meshes_, models_);
    }
    // Only the editor shows spawn points: ring, pole, view direction
    for (const SceneEntity& e : scene_->entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Spawn) continue;
        const WorldPlacement p = scene_->placement(e, terrain);
        const Vec3 c = glow(0x5FB8E8);
        groundCircle(meshes_, terrain, p.position, 0.8f, c);
        line(meshes_, p.position, p.position + Vec3{0, 1.8f, 0}, c);
        const Vec3 f{std::sin(p.yaw), 0, -std::cos(p.yaw)}; // view direction at the start
        line(meshes_, p.position + Vec3{0, 1.7f, 0}, p.position + Vec3{0, 1.7f, 0} + f * 0.8f, c);
    }

    // Selected object: glowing ring, groups also their children
    if (const SceneEntity* sel = scene_->find(selected_)) {
        const WorldPlacement p = scene_->placement(*sel, terrain);
        Vec3 c;
        float r;
        entityBounds(findAsset(sel->asset), p, sel->variant, c, r);
        // Ring on the ground under the object (even if it hangs in the air); the gizmo "Drehen" shows the direction
        groundCircle(meshes_, terrain, p.position, r, glow(0xE8BE6A));
        if (sel->asset == "enemy") { // guard: red the attention (it attacks from there), outside the radius in
                                      // which it chases players
            groundCircle(meshes_, terrain, p.position, sceneEnemyDef(*sel, enemyDefs).aggroRange, glow(0xE0483A));
            groundCircle(meshes_, terrain, p.position, kGuardLeash, glow(0x8C7A62));
        }
        if (p.position.y > terrain.heightAt(p.position.x, p.position.z) + 0.3f) // plumb line from the object to the ground
            line(meshes_, {p.position.x, terrain.heightAt(p.position.x, p.position.z), p.position.z}, p.position,
                 glow(0x8C7A62), 0.02f);
        for (const SceneEntity& e : scene_->entities)
            if (scene_->isAncestor(sel->id, e.id))
                groundCircle(meshes_, terrain, scene_->placement(e, terrain).position, 0.5f, glow(0xB5AA96));
    }
    // Brush or spot to place under the mouse
    Vec3 ground;
    if (!thumbnails() && !looking_ && overViewport() && groundUnderCursor(ground)) {
        if (tool_ == Tool::Sculpt) {
            groundCircle(meshes_, terrain, ground, brushRadius_, glow(0xE8BE6A));
            groundCircle(meshes_, terrain, ground, brushRadius_ * 0.5f, glow(0x8C7A62));
        } else if (!placing_.empty()) {
            groundCircle(meshes_, terrain, ground, 0.7f, glow(0x9CCB78));
        }
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------------------------------------------------
bool Editor::numberField(std::string_view label, float& value, float x, float y, float w, float h, float labelWidth) {
    // Number as a text field: typing goes into editText_, taken over with Enter or when leaving the field
    const bool editing = editLabel_ == label;
    std::string text = editing ? editText_ : formatNumber(value);
    const std::string shown = text;
    const bool enter = ui_.textField(label, text, 16, x, y, w, h, labelWidth * s());
    if (text != shown) {
        editLabel_ = label;
        editText_ = text;
    }
    if (editLabel_ == label && (enter || (!ui_.typing() && editing))) {
        float parsed = value;
        std::string normalized = editText_; // comma like a dot
        std::replace(normalized.begin(), normalized.end(), ',', '.');
        const auto [end, ec] = std::from_chars(normalized.data(), normalized.data() + normalized.size(), parsed);
        (void)end;
        editLabel_.clear();
        if (ec == std::errc{} && std::isfinite(parsed) && parsed != value) {
            value = parsed;
            return true;
        }
    }
    return false;
}

void Editor::drawToolbar() {
    // top: below the title bar
    const float S = s(), W = (float)window_.clientWidth(), H = kToolbarH * S, top = titleBottom();
    overlay_.rect(0, top, W, H, kEditorPanel);
    overlay_.rect(0, top + H - std::max(1.0f, S), W, std::max(1.0f, S), UiColor::kPanelBorder);
    float x = kPad * S;
    const float y = top + 4 * S, h = H - 8 * S;
    // Right: messages (the name of the scene or project stands in the title bar)
    auto statusText = [&] {
        if (time_ >= statusUntil_) return;
        const float tw = Overlay::textWidth(status_, S, FontStyle::Bold);
        overlay_.text(std::max(x, W - tw - kPad * S), y + (h - Overlay::lineHeight(S)) * 0.5f, status_, UiColor::kAccent,
                      S, true, FontStyle::Bold);
    };
    // Buttons as wide as their label needs (the labels differ in length per language)
    auto buttonWidth = [&](std::string_view label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 28 * S; };
    auto button = [&](std::string_view label) {
        const float w = buttonWidth(label);
        const bool  clicked = ui_.button(label, x, y, w, h);
        x += w + 6 * S;
        return clicked;
    };
    // Areas: scene (build a map), logic (rules of the game mode as a graph), templates (assets with properties)
    static const char* kWorkspaces[] = {trKey("Scene"), trKey("Logic"), trKey("Templates")};
    for (int i = 0; i < 3; ++i) {
        const float tw = Overlay::textWidth(tr(kWorkspaces[i]), S, FontStyle::Bold) + 22 * S;
        if (ui_.tab(tr(kWorkspaces[i]), x, y, tw, h, (int)workspace_ == i)) {
            workspace_ = (Workspace)i;
            ui_.focus(-1);
            editLabel_.clear();
        }
        x += tw + 4 * S;
    }
    x += 12 * S;
    if (workspace_ != Workspace::Scene) {
        if (button(tr("Save"))) saveProject();
        if (button(tr("Play (F5)"))) playProject();
        // Switch project: the built-in examples and the own ones
        if (time_ - projectChoicesAt_ > 2.0) {
            projectChoices_ = projectNames();
            projectChoicesAt_ = time_;
        }
        if (std::find(projectChoices_.begin(), projectChoices_.end(), project_.name) == projectChoices_.end())
            projectChoices_.push_back(project_.name); // new and never saved
        const int at = (int)(std::find(projectChoices_.begin(), projectChoices_.end(), project_.name) - projectChoices_.begin());
        if (const int step = ui_.choice(tr("Project"), project_.name, x, top + 2 * S, 300 * S, H - 4 * S, at, (int)projectChoices_.size())) {
            const int next = std::clamp(at + step, 0, (int)projectChoices_.size() - 1);
            if (projectDirty_) {
                status_ = tr("The project has unsaved changes - save first");
                statusUntil_ = time_ + 4;
            } else if (next != at) {
                loadProject(projectChoices_[(size_t)next]);
            }
        }
        x += 310 * S;
        statusText();
        return;
    }
    if (button(tr("New"))) {
        scene_.reset();
        world_.reset();
        sceneList_ = listScenes();
    }
    if (button(tr("Open"))) {
        scene_.reset();
        sceneList_ = listScenes();
    }
    if (scene_ && button(tr("Save"))) saveScene();
    if (!scene_) {
        statusText();
        return;
    }
    if (button(tr("Play (F5)"))) playScene();
    x += 12 * S;
    auto toolButton = [&](std::string_view label, bool active) {
        if (active) overlay_.rect(x, y + h, buttonWidth(label), std::max(2.0f, 2 * S), UiColor::kAccent);
        return button(label);
    };
    auto gizmoButton = [&](std::string_view label, GizmoMode mode) {
        if (toolButton(label, tool_ == Tool::Select && gizmoMode_ == mode)) {
            tool_ = Tool::Select;
            gizmoMode_ = mode;
        }
    };
    gizmoButton(tr("Move (W)"), GizmoMode::Move);
    gizmoButton(tr("Rotate (E)"), GizmoMode::Rotate);
    gizmoButton(tr("Scale (R)"), GizmoMode::Scale);
    if (scene_->grid && toolButton(tr("Shape terrain"), tool_ == Tool::Sculpt)) {
        tool_ = Tool::Sculpt;
        placing_.clear();
    }
    x += 12 * S;
    float hours = scene_->hours;
    if (ui_.slider(tr("Time of day"), hours, 0.0f, 24.0f, std::format("{:02d}:{:02d}", (int)hours, (int)(std::fmod(hours, 1.0f) * 60)),
                   x, top + 2 * S, 220 * S, H - 4 * S, 0.25f)) {
        scene_->hours = hours;
        changed_ = true;
    }
    x += 230 * S;
    statusText();
}

// Next language of the list (core/Text.h), after the last one the first again; applies at once and is remembered
void Editor::nextLanguage() {
    const std::vector<Language>& all = languages();
    size_t at = 0;
    for (size_t i = 0; i < all.size(); ++i)
        if (all[i].code == currentLanguage()) at = i;
    language_ = all[(at + 1) % all.size()].code;
    setLanguage(language_);
    windowDocument_ = "\x01"; // the window title names the document in the new language
    savePanels();
}

// Own title bar at the top edge of the window (the window has no system frame, Window::create ownTitleBar): name of
// the program, in the middle what is being edited ("*" = unsaved), on the right minimize, maximize/restore, close.
// Dragging the bar moves the window, a double click maximizes it – the window does that itself (setTitleBarArea).
void Editor::drawTitleBar() {
    const float S = s(), W = (float)window_.clientWidth(), H = titleBottom();
    const float line = std::max(1.0f, std::round(S));
    overlay_.rect(0, 0, W, H, kTitleBar);
    overlay_.rect(0, H - line, W, line, UiColor::kPanelBorder); // sets the bar off from the toolbar
    const float textY = (H - Overlay::lineHeight(S)) * 0.5f;
    const float nameEnd = kPad * S + overlay_.text(kPad * S, textY, "best3dgame Editor", UiColor::kAccent, S, false,
                                                   FontStyle::Bold); // text returns the width

    // What is being edited – also as the window's title for the taskbar
    std::string document;
    if (workspace_ != Workspace::Scene) document = trf("Project {}{}", project_.name, projectDirty_ ? " *" : "");
    else if (scene_) document = scene_->name + (changed_ ? " *" : "");
    if (document != windowDocument_) {
        windowDocument_ = document;
        window_.setTitle(document.empty() ? "best3dgame Editor" : (document + " - best3dgame Editor").c_str());
    }
    const float buttonW = std::round(kTitleButtonW * S), buttonsX = W - 4 * buttonW;
    const float docW = Overlay::textWidth(document, S, FontStyle::Bold);
    // Centered in the window; if that does not fit, between program name and buttons
    const float docX = std::clamp((W - docW) * 0.5f, nameEnd + 16 * S, std::max(nameEnd + 16 * S, buttonsX - docW - 8 * S));
    if (docX + docW < buttonsX) overlay_.text(docX, textY, document, UiColor::kText, S, false, FontStyle::Bold);

    // Buttons: act on release over the button that was pressed (a window minimized on the press would never see the
    // release – the mouse would count as held when it comes back)
    const Input& in = window_.input();
    const bool   maximized = window_.isMaximized();
    int          hot = -1;
    if (in.mouseY() >= 0 && in.mouseY() < H && in.mouseX() >= buttonsX && in.mouseX() < W)
        hot = std::min(3, (int)((in.mouseX() - buttonsX) / buttonW));
    if (in.wasMouseClicked()) titlePressed_ = hot;
    int released = -1;
    if (in.wasMouseReleased()) {
        if (hot == titlePressed_) released = hot;
        titlePressed_ = -1;
    }
    const float icon = std::round(10 * S), t = std::max(1.0f, std::round(1.2f * S));
    for (int i = 0; i < 4; ++i) { // language, minimize, maximize/restore, close
        const float bx = buttonsX + (float)i * buttonW;
        const bool  lit = hot == i && (titlePressed_ == -1 || titlePressed_ == i) && !in.isRightMouseDown();
        const uint32_t back = lit ? (i == 3 ? kCloseHot : UiColor::kButtonHot) : kTitleBar;
        if (lit) overlay_.rect(bx, 0, buttonW, H, back);
        const float ix = std::round(bx + (buttonW - icon) * 0.5f), iy = std::round((H - icon) * 0.5f);
        const uint32_t color = lit ? UiColor::kText : UiColor::kTextDim;
        if (i == 0) { // language: its code, a click switches to the next one
            std::string code = currentLanguage();
            for (char& c : code) c = (char)std::toupper((unsigned char)c);
            overlay_.textCentered(bx + buttonW * 0.5f, textY, code, color, S, false, FontStyle::Bold);
        } else if (i == 1) { // minimize: a line at the bottom
            overlay_.rect(ix, iy + icon - t, icon, t, color);
        } else if (i == 2 && !maximized) { // maximize: a frame
            overlay_.outline(ix, iy, icon, icon, t, color);
        } else if (i == 2) { // restore: a smaller frame in front of a second one
            const float small = icon - 2 * t, shift = 2 * t;
            overlay_.outline(ix + shift, iy, small, small, t, color);
            overlay_.rect(ix, iy + shift, small, small, back);
            overlay_.outline(ix, iy + shift, small, small, t, color);
        } else { // close: a cross of small squares along both diagonals
            for (float d = 0; d + t <= icon; d += 1.0f) {
                overlay_.rect(ix + d, iy + d, t, t, color);
                overlay_.rect(ix + icon - t - d, iy + d, t, t, color);
            }
        }
    }
    if (released == 0) nextLanguage();
    else if (released == 1) window_.minimize();
    else if (released == 2) window_.toggleMaximized();
    else if (released == 3) window_.requestClose();

    // The window has no frame of the system: a thin line around it sets it off from what lies behind (not maximized)
    if (!maximized) overlay_.outline(0, 0, W, (float)window_.clientHeight(), line, UiColor::kPanelBorder);
    window_.setTitleBarArea((int)H, 0, (int)buttonsX);
}

void Editor::drawSceneTree() {
    const float S = s(), x = 0, y = viewTop(), w = viewLeft(), h = (float)window_.clientHeight() - y;
    overlay_.rect(x, y, w, h, kEditorPanel);
    overlay_.rect(x + w - std::max(1.0f, S), y, std::max(1.0f, S), h, UiColor::kPanelBorder);
    overlay_.text(x + kPad * S, y + 6 * S, tr("Scene"), UiColor::kAccent, S, true, FontStyle::Bold);
    const float buttonsY = y + h - (kRowH + kPad) * S;
    // Buttons at the bottom: new group, delete
    if (ui_.button(tr("+ Group"), x + kPad * S, buttonsY, (w - 3 * kPad * S) * 0.5f, kRowH * S)) {
        selected_ = scene_->add("group", 0, {camera_.position.x, 0, camera_.position.z}, 0);
        scene_->find(selected_)->name = tr("Group");
        markChanged(false);
    }
    if (selected_ && ui_.button(tr("Delete"), x + w * 0.5f + kPad * 0.5f * S, buttonsY, (w - 3 * kPad * S) * 0.5f, kRowH * S)) {
        scene_->remove(selected_);
        selected_ = 0;
        markChanged(true);
    }

    // Rows (parents before children, indented); the mouse wheel over the list scrolls
    const float listTop = y + 28 * S, listBottom = buttonsY - kPad * S, rowH = 20 * S;
    const std::vector<uint32_t> order = scene_->treeOrder();
    const Input& in = window_.input();
    const bool overList = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= listTop && in.mouseY() < listBottom;
    if (overList && in.wheel() != 0) treeScroll_ -= in.wheel() * rowH * 3;
    treeScroll_ = std::clamp(treeScroll_, 0.0f, std::max(0.0f, (float)order.size() * rowH - (listBottom - listTop)));
    if (order.empty())
        overlay_.text(x + kPad * S, listTop, tr("(empty - choose an asset below)"), UiColor::kTextDim, S);
    for (size_t i = 0; i < order.size(); ++i) {
        const float ry = listTop + (float)i * rowH - treeScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        const SceneEntity* e = scene_->find(order[i]);
        const AssetDef* def = findAsset(e->asset);
        const float indent = (float)scene_->depth(e->id) * 14 * S;
        const bool sel = e->id == selected_;
        const bool hot = in.mouseX() >= x && in.mouseX() < x + w - 2 * S && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (sel) overlay_.rect(x + 2 * S, ry, w - 4 * S, rowH, 0x3A2A18F0);
        else if (hot) overlay_.rect(x + 2 * S, ry, w - 4 * S, rowH, 0xFFE6B414);
        const char* mark = def && def->kind == AssetKind::Group ? "+ " : "  ";
        overlay_.text(x + kPad * S + indent, ry + 2 * S, std::string(mark) + e->name, sel ? UiColor::kAccent : UiColor::kText, S);
        if (hot && in.wasMouseClicked()) {
            selected_ = e->id;
            ui_.focus(-1);
        }
    }
}

void Editor::drawInspector() {
    const float S = s(), x0 = viewRight(), y0 = viewTop(), w0 = (float)window_.clientWidth() - x0,
                h0 = (float)window_.clientHeight() - y0;
    overlay_.rect(x0, y0, w0, h0, kEditorPanel);
    overlay_.rect(x0, y0, std::max(1.0f, S), h0, UiColor::kPanelBorder);
    const float x = x0 + kPad * S, w = w0 - 2 * kPad * S, rowH = kRowH * S, gap = 6 * S;
    float y = y0 + 6 * S;
    auto heading = [&](std::string_view text) {
        overlay_.text(x, y, text, UiColor::kAccent, S, true, FontStyle::Bold);
        y += 22 * S;
    };

    if (tool_ == Tool::Sculpt) {
        heading(tr("Shape terrain"));
        static const char* kBrushNames[] = {trKey("Raise"), trKey("Lower"), trKey("Smooth"), trKey("Flatten")};
        const int step = ui_.choice(tr("Brush"), tr(kBrushNames[(int)brush_]), x, y, w, rowH, (int)brush_, 4);
        if (step != 0) brush_ = (Brush)std::clamp((int)brush_ + step, 0, 3);
        y += rowH + gap;
        ui_.slider(tr("Radius"), brushRadius_, 2.0f, 60.0f, std::format("{:.0f} m", brushRadius_), x, y, w, 40 * S, 1.0f);
        y += 40 * S + gap;
        ui_.slider(tr("Strength"), brushStrength_, 0.5f, 20.0f, std::format("{:.1f}", brushStrength_), x, y, w, 40 * S, 0.5f);
        y += 40 * S + gap;
        overlay_.text(x, y, tr("Paint with the left button. Flatten:"), UiColor::kTextDim, S);
        overlay_.text(x, y + 18 * S, tr("to the height at the click. Esc: back."), UiColor::kTextDim, S);
        return;
    }

    SceneEntity* e = scene_->find(selected_);
    if (!e) {
        heading(tr("Inspector"));
        overlay_.text(x, y, tr("Nothing selected."), UiColor::kTextDim, S);
        y += 26 * S;
        const char* help[] = {trKey("Right mouse button + WASD/Q/E: fly"), trKey("Mouse wheel: forward/back, with RMB speed"),
                              trKey("Left: select, drag at the gizmo"), trKey("W/E/R: move/rotate/scale"),
                              trKey("(Shift while dragging: snap)"), trKey("Choose an asset below, click into the scene"),
                              trKey("(Shift: place several)"), trKey("Del deletes, Ctrl+D duplicates"),
                              trKey("F: look at it, Ctrl+S: save"), trKey("F5: play the scene")};
        for (const char* line : help) {
            overlay_.text(x, y, tr(line), UiColor::kTextDim, S * 0.9f);
            y += 18 * S;
        }
        return;
    }
    const AssetDef* def = findAsset(e->asset);
    heading(def ? tr(def->name) : e->asset);
    std::string name = e->name;
    ui_.textField(tr("Name"), name, 60, x, y, w, rowH, 70 * S);
    if (name != e->name) {
        e->name = name;
        changed_ = true;
    }
    y += rowH + gap;
    const bool enemy = def && def->kind == AssetKind::Enemy;
    if (enemy) { // template of the project: values and look come from there (area "Templates")
        std::vector<std::string> names;
        for (const AssetTemplate& t : project_.templates)
            if (t.base == "enemy") names.push_back(t.name);
        const auto it = std::find(names.begin(), names.end(), e->templateName);
        const int at = it == names.end() ? -1 : (int)(it - names.begin());
        const std::string shown = at >= 0 ? e->templateName : e->templateName.empty() ? tr("(first)") : e->templateName + " ?";
        const int step = ui_.choice(tr("Template"), shown, x, y, w, rowH, std::max(at, 0), std::max(1, (int)names.size()));
        if (step != 0 && !names.empty()) {
            const std::string before = e->templateName;
            e->templateName = names[(size_t)std::clamp(std::max(at, 0) + (at < 0 ? 0 : step), 0, (int)names.size() - 1)];
            if (e->name == before || e->name == tr("Enemy") || e->name == "Enemy") e->name = e->templateName; // as long as it is not named separately
            changed_ = true;
        }
        y += rowH + gap;
        if (at < 0 && !e->templateName.empty()) {
            overlay_.text(x, y, tr("Missing in the project: the first applies."), UiColor::kError, S * 0.9f);
            y += 20 * S;
        }
    }

    // Parent: all that are not itself or one of its children
    std::vector<uint32_t> parents{0};
    for (uint32_t id : scene_->treeOrder())
        if (id != e->id && !scene_->isAncestor(e->id, id)) parents.push_back(id);
    const auto at = std::find(parents.begin(), parents.end(), e->parent);
    const int index = at == parents.end() ? 0 : (int)(at - parents.begin());
    const SceneEntity* parent = scene_->find(e->parent);
    const int step = ui_.choice(tr("Parent"), parent ? parent->name : tr("(none)"), x, y, w, rowH, index, (int)parents.size());
    if (step != 0) {
        const int next = std::clamp(index + step, 0, (int)parents.size() - 1);
        if (scene_->reparent(e->id, parents[(size_t)next], world_->terrain())) markChanged(true);
        e = scene_->find(selected_);
    }
    y += rowH + gap;

    const bool tree = def && def->kind == AssetKind::Tree;
    bool moved = false;
    moved |= numberField("X", e->position.x, x, y, w, rowH);
    y += rowH + gap;
    moved |= numberField("Z", e->position.z, x, y, w, rowH);
    y += rowH + gap;
    moved |= numberField(tr("Height"), e->position.y, x, y, w, rowH);
    y += rowH + gap;
    // On the ground: height above the terrain, follows when shaping; off: fixed height, free in the air
    if (ui_.checkbox(tr("On the ground"), e->grounded, x, y, w, rowH, e->grounded ? tr("follows the terrain") : tr("fixed height"))) {
        scene_->setGrounded(*e, !e->grounded, world_->terrain());
        moved = true;
    }
    y += rowH + gap;
    float yaw = std::fmod(std::fmod(e->yaw, 360.0f) + 360.0f, 360.0f);
    if (ui_.slider(tr("Rotation"), yaw, 0.0f, 360.0f, std::format("{:.0f}°", yaw), x, y, w, 40 * S, 5.0f)) {
        e->yaw = yaw;
        moved = true;
    }
    y += 40 * S + gap;
    // Size: number field without an upper limit, below it a slider for the usual range up to 3 (stands at the end for
    // larger values and only changes them when dragged)
    if (!enemy) { // the size of an enemy is determined by its template
        if (numberField(tr("Size"), e->scale, x, y, w, rowH)) {
            e->scale = std::max(e->scale, kMinScale);
            moved = true;
        }
        y += rowH + 2 * S;
        if (ui_.slider("", e->scale, 0.1f, 3.0f, "", x, y, w, 20 * S, 0.05f)) moved = true;
        y += 20 * S + gap;
    }
    if (tree || (def && def->kind == AssetKind::Light)) {
        if (ui_.slider(tree ? tr("Growth") : tr("Flicker"), e->variant, 0.0f, 1.0f, std::format("{:.2f}", e->variant), x, y, w,
                       40 * S, 0.01f))
            moved = true;
        y += 40 * S + gap;
    }
    if (moved) {
        // While a slider is dragged, the trees stand at the new spot via TreeMotion (buildDragMotions); uploading anew
        // happens on release
        const bool trees = tree || (def && def->kind == AssetKind::Group);
        if (trees && window_.input().isMouseDown()) {
            changed_ = true;
            treesPending_ = true;
        } else {
            markChanged(trees);
        }
    }
    // Position in the world (for orientation)
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    overlay_.text(x, y, trf("World: {:.1f}, {:.1f}, {:.1f}", p.position.x, p.position.y, p.position.z),
                  UiColor::kTextDim, S);
    y += 24 * S;
    const float half = (w - gap) * 0.5f;
    if (ui_.button(tr("Duplicate"), x, y, half, rowH)) {
        selected_ = scene_->duplicate(e->id, tr(" (copy)"));
        markChanged(true);
    } else if (ui_.button(tr("Look at it (F)"), x + half + gap, y, half, rowH)) {
        focusSelected();
    }
    if (enemy) {
        y += rowH + 2 * gap;
        const char* help[] = {trKey("Guard: stays at this spot and"), trKey("attacks whoever enters the red"),
                              trKey("circle; chases up to the outer one."), trKey("In the game: scene as the map of a"),
                              trKey("project (area Logic, F5).")};
        for (const char* line : help) {
            overlay_.text(x, y, tr(line), UiColor::kTextDim, S * 0.9f);
            y += 18 * S;
        }
    }
}

void Editor::drawAssets() {
    const float S = s(), x0 = viewLeft(), y0 = viewBottom(), w0 = viewRight() - viewLeft(),
                h0 = (float)window_.clientHeight() - y0;
    overlay_.rect(x0, y0, w0, h0, kEditorPanel);
    overlay_.rect(x0, y0, w0, std::max(1.0f, S), UiColor::kPanelBorder);
    // Tabs per category (order as in the catalog)
    std::vector<std::string> categories;
    for (const AssetDef& a : assetCatalog())
        if (std::find(categories.begin(), categories.end(), a.category) == categories.end())
            categories.push_back(a.category);
    float x = x0 + kPad * S;
    const float tabH = 24 * S;
    for (const std::string& c : categories) { // c: English key of the catalog
        const float tw = Overlay::textWidth(tr(c), S, FontStyle::Bold) + 20 * S;
        if (ui_.tab(tr(c), x, y0 + 4 * S, tw, tabH, c == assetCategory_)) {
            assetCategory_ = c;
            assetScroll_ = 0;
        }
        x += tw + 4 * S;
    }
    // Cards of the assets in rows (a taller panel shows more of them); the mouse wheel over the cards scrolls
    const float gridTop = y0 + tabH + 12 * S, gridBottom = y0 + h0 - 6 * S, gap = 6 * S;
    const float cardH = std::min(gridBottom - gridTop, 128 * S), cardW = std::max(104 * S, cardH - 18 * S);
    const int perRow = std::max(1, (int)((w0 - 2 * kPad * S + gap) / (cardW + gap)));
    // Cards of the category: one per asset; for "Gegner" one per enemy template of the project
    struct Card {
        const AssetDef*      def;
        const AssetTemplate* tmpl; // enemy: its template
    };
    std::vector<Card> cards;
    for (const AssetDef& a : assetCatalog()) {
        if (assetCategory_ != a.category) continue;
        if (a.kind != AssetKind::Enemy) {
            cards.push_back({&a, nullptr});
            continue;
        }
        for (const AssetTemplate& t : project_.templates)
            if (t.base == "enemy") cards.push_back({&a, &t});
    }
    const int count = (int)cards.size();
    const int rows = (count + perRow - 1) / perRow;
    const Input& in = window_.input();
    const bool overGrid = in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= gridTop && in.mouseY() < gridBottom;
    if (overGrid && in.wheel() != 0) assetScroll_ -= in.wheel() * (cardH + gap);
    assetScroll_ = std::clamp(assetScroll_, 0.0f, std::max(0.0f, (float)rows * (cardH + gap) - gap - (gridBottom - gridTop)));
    int slot = 0;
    for (const Card& card : cards) {
        const AssetDef& a = *card.def;
        const int col = slot % perRow, row = slot / perRow;
        ++slot;
        x = x0 + kPad * S + (float)col * (cardW + gap);
        const float cardY = gridTop + (float)row * (cardH + gap) - assetScroll_;
        if (cardY < gridTop - 1 || cardY + cardH > gridBottom + 1) continue; // only whole cards
        const bool armed = placing_ == a.key && (!card.tmpl || placingTemplate_ == card.tmpl->name);
        if (ui_.card(x, cardY, cardW, cardH, armed)) {
            placing_ = armed ? std::string() : std::string(a.key);
            placingTemplate_ = card.tmpl ? card.tmpl->name : std::string();
            tool_ = Tool::Select;
        }
        const size_t index = (size_t)(&a - assetCatalog().data());
        if (card.tmpl) {
            // Enemy template: drawn icon in its colors (follows every change to the template right away), with a custom
            // model its file stands above it
            const MonsterDef look = Project::monsterDefsOf({card.tmpl, 1}).front();
            const float pic = std::min(cardW - 8 * S, cardH - 26 * S);
            drawTemplateIcon(x + (cardW - pic) * 0.5f, cardY + 4 * S, pic, look.style);
            if (!look.style.model.empty())
                overlay_.textCentered(x + cardW * 0.5f, cardY + 5 * S, look.style.model, UiColor::kTextDim, S * 0.8f);
            overlay_.textCentered(x + cardW * 0.5f, cardY + cardH - 20 * S, card.tmpl->name,
                                  armed ? UiColor::kAccent : UiColor::kText, S, true, FontStyle::Bold);
        } else if (index < hasThumb_.size() && hasThumb_[index]) {
            // Thumbnail at the top, name below it
            const float pic = std::min(cardW - 8 * S, cardH - 26 * S);
            const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
            const float atlas = (float)HudRenderer::kImageAtlasSize, cell = (float)kThumbSize / atlas;
            const float u = (float)((int)index % perRow) * cell, v = (float)((int)index / perRow) * cell;
            overlay_.image(x + (cardW - pic) * 0.5f, cardY + 4 * S, pic, pic, u, v, u + cell, v + cell,
                           armed ? 0xFFFFFFFF : 0xE6E6E6FF);
            overlay_.textCentered(x + cardW * 0.5f, cardY + cardH - 20 * S, tr(a.name),
                                  armed ? UiColor::kAccent : UiColor::kText, S, true, FontStyle::Bold);
        } else {
            overlay_.textCentered(x + cardW * 0.5f, cardY + cardH * 0.5f - Overlay::lineHeight(S) * 0.5f, tr(a.name),
                                  armed ? UiColor::kAccent : UiColor::kText, S, true, FontStyle::Bold);
        }
        if (armed) overlay_.outline(x, cardY, cardW, cardH, std::max(2.0f, 2 * S), UiColor::kAccent);
    }
}

// Icon of an enemy template made of rectangles: torso, head, arms and legs in the body color, growth on head and
// shoulders, two eyes, antlers by their size. Width and size of the template shape it too. A custom model (file) cannot
// be shown this way – then a gray block
void Editor::drawTemplateIcon(float x, float y, float size, const MonsterStyle& style) {
    auto rgba = [](uint32_t rgb) { return (rgb << 8) | 0xFFu; };
    const bool file = !style.model.empty();
    const uint32_t body = rgba(file ? 0x5A5A60 : style.body), growth = rgba(file ? 0x6E6E76 : style.growth),
                   eyes = rgba(file ? 0xC9C2B0 : style.eyes);
    const float k = size * (0.70f + 0.15f * std::clamp(style.scale, 0.4f, 2.0f)); // height of the figure
    const float wide = file ? 1.2f : std::clamp(style.width, 0.6f, 1.8f);
    const float cx = x + size * 0.5f, foot = y + size * 0.97f;
    auto box = [&](float left, float top, float w, float h, uint32_t color) { // dimensions in shares of the figure height
        overlay_.rect(cx + left * k, foot - top * k, w * k, h * k, color);
    };
    const float torso = 0.34f * wide, head = 0.24f;
    box(-0.15f * wide, 0.16f, 0.11f * wide, 0.16f, body);          // legs
    box(0.04f * wide, 0.16f, 0.11f * wide, 0.16f, body);
    box(-torso * 0.5f, 0.58f, torso, 0.44f, body);                 // torso
    box(-torso * 0.5f - 0.09f, 0.56f, 0.08f, 0.36f, body);         // arms
    box(torso * 0.5f + 0.01f, 0.56f, 0.08f, 0.36f, body);
    box(-head * 0.5f, 0.80f, head, 0.22f, body);                   // head
    box(-torso * 0.5f - 0.10f, 0.62f, torso + 0.20f, 0.07f, growth); // growth: shoulders, crown
    box(-head * 0.5f - 0.02f, 0.84f, head + 0.04f, 0.06f, growth);
    box(-0.075f, 0.72f, 0.045f, 0.045f, eyes);
    box(0.03f, 0.72f, 0.045f, 0.045f, eyes);
    if (!file && style.antlers > 0.05f) {
        const float reach = 0.10f * std::clamp(style.antlers, 0.0f, 2.0f);
        box(-head * 0.5f - 0.01f, 0.84f + reach, 0.03f, reach, body);
        box(head * 0.5f - 0.02f, 0.84f + reach, 0.03f, reach, body);
        box(-head * 0.5f - 0.01f - reach * 0.6f, 0.84f + reach, reach * 0.6f, 0.03f, body);
        box(head * 0.5f + 0.01f, 0.84f + reach, reach * 0.6f, 0.03f, body);
    }
}

std::vector<MonsterDef> Editor::sceneEnemyDefs() const {
    std::vector<MonsterDef> defs = project_.monsterDefs();
    for (MonsterDef& def : defs) def.style.modelIndex = def.style.model.empty() ? -1 : projectModelIndex(def.style.model);
    return defs;
}

void Editor::drawStartPage() {
    const float S = s(), W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    overlay_.rect(0, 0, W, H, 0x0B0907FF);
    const float w = std::min(W - 40 * S, 860 * S), x0 = (W - w) * 0.5f, y0 = viewTop() + 30 * S;
    overlay_.text(x0, y0, "best3dgame Editor", UiColor::kAccent, 1.6f * S, true, FontStyle::Title);
    const float colW = (w - 30 * S) * 0.5f, rowH = kRowH * 1.15f * S, gap = 8 * S;

    // Left: new scene
    float x = x0, y = y0 + 50 * S;
    overlay_.text(x, y, tr("New scene"), UiColor::kText, S, true, FontStyle::Bold);
    y += 26 * S;
    ui_.textField(tr("Name"), newName_, 48, x, y, colW, rowH, 90 * S);
    y += rowH + gap;
    static const char* kModes[] = {trKey("Custom map"), trKey("Seed (valley)")};
    if (const int st = ui_.choice(tr("Terrain"), tr(kModes[newMode_]), x, y, colW, rowH, newMode_, 2))
        newMode_ = std::clamp(newMode_ + st, 0, 1);
    y += rowH + gap;
    if (newMode_ == 0) {
        if (const int st = ui_.choice(tr("Size"), kMapSizeNames[newSize_], x, y, colW, rowH, newSize_, 4))
            newSize_ = std::clamp(newSize_ + st, 0, 3);
        y += rowH + gap;
    } else {
        ui_.textField(tr("Seed"), newSeed_, 10, x, y, colW, rowH, 90 * S);
        y += rowH + gap;
        auto level = [&](std::string_view label, uint8_t& v, const char* (*name)(int)) {
            if (const int st = ui_.choice(label, tr(name(v)), x, y, colW, rowH, v, WorldSettings::kLevels))
                v = (uint8_t)std::clamp((int)v + st, 0, WorldSettings::kLevels - 1);
            y += rowH + gap;
        };
        level(tr("Mountains"), newSettings_.mountains, mountainsName);
        level(tr("In the valley"), newSettings_.valleyMountains, valleyMountainsName);
        level(tr("Lakes"), newSettings_.lakes, lakesName);
        level(tr("Rivers"), newSettings_.rivers, riversName);
        level(tr("Forest"), newSettings_.trees, treesName);
    }
    if (ui_.button(tr("Create"), x, y + 6 * S, colW, rowH * 1.2f)) {
        const std::string name = newName_.empty() ? tr("New scene") : newName_;
        if (newMode_ == 0) newCustomScene(name, kMapSizes[newSize_]);
        else newSeedScene(name, (uint32_t)std::strtoul(newSeed_.c_str(), nullptr, 10), newSettings_);
        ui_.focus(-1);
    }

    // Right: existing scenes
    x = x0 + colW + 30 * S;
    y = y0 + 50 * S;
    overlay_.text(x, y, tr("Open scenes"), UiColor::kText, S, true, FontStyle::Bold);
    y += 26 * S;
    if (sceneList_.empty()) overlay_.text(x, y, tr("(none saved yet)"), UiColor::kTextDim, S);
    for (const std::string& name : sceneList_) {
        if (y + rowH > H - 20 * S) break;
        if (ui_.button(name, x, y, colW, rowH)) {
            openScene(name);
            ui_.focus(-1);
            break;
        }
        y += rowH + gap;
    }
    overlay_.text(x0, H - 28 * S, trf("Scenes lie in {}", [] { const std::u8string u = scenesDir().u8string(); return std::string(u.begin(), u.end()); }()), UiColor::kTextDim, S * 0.85f);
}

// ---------------------------------------------------------------------------------------------------------------------
// Thumbnails
// ---------------------------------------------------------------------------------------------------------------------
void Editor::stageThumbnail(int asset) {
    const AssetDef& def = assetCatalog()[(size_t)asset];
    scene_->entities.clear();
    selected_ = 0;
    const uint32_t id = scene_->add(def.key, 0, {0, 0, 0}, def.kind == AssetKind::Piece ? 0.0f : 35.0f);
    SceneEntity& e = *scene_->find(id);
    e.variant = 0.6f;
    // Torch at night (otherwise you hardly see its light), everything else in the afternoon
    scene_->hours = def.kind == AssetKind::Light ? 21.5f : 15.0f;
    uploadTrees();

    // Camera so far away that the object fills the image well; obliquely from the front and a bit from above
    const WorldPlacement p = scene_->placement(e, world_->terrain());
    Vec3 center;
    float radius;
    entityBounds(&def, p, e.variant, center, radius);
    if (def.kind == AssetKind::Tree) {
        Tree t;
        t.type = def.treeType;
        t.variant = def.variantMin + (def.variantMax - def.variantMin) * e.variant;
        const float h = treeHeight(t);
        center = p.position + Vec3{0, h * 0.5f, 0};
        radius = h * 0.55f;
    } else if (def.kind == AssetKind::Resource) {
        radius = def.sub >= 2 ? 1.2f : 0.6f; // rocks and ore veins larger than branches and stones
        center = p.position + Vec3{0, radius * 0.4f, 0};
    } else if (def.kind == AssetKind::Piece) {
        center = pieceCenter(scenePiece((PieceKind)def.sub, p), world_->terrain()) + Vec3{0, 0.3f, 0};
        radius = 2.4f;
    } else if (def.kind == AssetKind::Banner) { // tall mast
        center = p.position + Vec3{0, 1.7f, 0};
        radius = 2.3f;
    } else if (def.kind == AssetKind::Village) { // totem and huts filling the image
        center = p.position + Vec3{0, 1.5f, 0};
        radius = 9.5f;
    } else if (def.kind == AssetKind::Block) {
        center = p.position + Vec3{0, 1.0f, 0};
        radius = 2.6f;
    } else if (def.kind == AssetKind::Pickup) {
        center = p.position + Vec3{0, 1.0f, 0};
        radius = 0.9f;
    } else {
        radius *= 1.2f;
    }
    camera_.fovYDegrees = 35.0f;
    camera_.yaw = radians(-25.0f);
    camera_.pitch = radians(-18.0f);
    const float distance = radius / std::sin(radians(camera_.fovYDegrees) * 0.5f);
    camera_.position = center - forwardFromYawPitch(camera_.yaw, camera_.pitch) * distance;
}

void Editor::storeThumbnail(int asset, const std::vector<uint32_t>& rgba, uint32_t w, uint32_t h) {
    // Square from the center of the image, box filter to kThumbSize² (per target pixel the mean of its block)
    const uint32_t side = std::min(w, h), x0 = (w - side) / 2, y0 = (h - side) / 2;
    const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
    const int slotX = (asset % perRow) * kThumbSize, slotY = (asset / perRow) * kThumbSize;
    if (slotY + kThumbSize > (int)HudRenderer::kImageAtlasSize) return;
    for (int ty = 0; ty < kThumbSize; ++ty)
        for (int tx = 0; tx < kThumbSize; ++tx) {
            const uint32_t sx0 = x0 + (uint32_t)tx * side / kThumbSize, sx1 = x0 + (uint32_t)(tx + 1) * side / kThumbSize;
            const uint32_t sy0 = y0 + (uint32_t)ty * side / kThumbSize, sy1 = y0 + (uint32_t)(ty + 1) * side / kThumbSize;
            uint32_t sum[3] = {}, count = 0;
            for (uint32_t sy = sy0; sy < std::max(sy1, sy0 + 1); ++sy)
                for (uint32_t sx = sx0; sx < std::max(sx1, sx0 + 1); ++sx) {
                    const uint32_t c = rgba[(size_t)sy * w + sx];
                    sum[0] += c & 0xFF;
                    sum[1] += (c >> 8) & 0xFF;
                    sum[2] += (c >> 16) & 0xFF;
                    ++count;
                }
            thumbAtlas_[(size_t)(slotY + ty) * HudRenderer::kImageAtlasSize + (size_t)(slotX + tx)] =
                (sum[0] / count) | ((sum[1] / count) << 8) | ((sum[2] / count) << 16) | 0xFF000000u;
        }
    hasThumb_[(size_t)asset] = true;
}

uint64_t Editor::thumbKey() const {
    // FNV-1a over everything that determines a thumbnail (except the models themselves: kThumbVersion for that)
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](const void* data, size_t size) {
        for (size_t i = 0; i < size; ++i) h = (h ^ ((const uint8_t*)data)[i]) * 1099511628211ull;
    };
    const uint32_t fixed[] = {kThumbVersion, (uint32_t)kThumbSize, HudRenderer::kImageAtlasSize, (uint32_t)kThumbFrames};
    mix(fixed, sizeof fixed);
    for (const AssetDef& a : assetCatalog()) {
        mix(a.key, std::strlen(a.key));
        const float values[] = {(float)a.kind, (float)a.treeType, a.variantMin, a.variantMax, (float)a.model, (float)a.sub};
        mix(values, sizeof values);
    }
    return h;
}

namespace {
std::filesystem::path thumbnailFile() { return userDataDir() / "editor" / "thumbnails.bin"; }
constexpr char kThumbMagic[4] = {'B', '3', 'D', 'V'};
} // namespace

bool Editor::loadThumbnails() {
    std::ifstream in(thumbnailFile(), std::ios::binary);
    char magic[4] = {};
    uint64_t key = 0;
    uint32_t count = 0;
    in.read(magic, 4);
    in.read(reinterpret_cast<char*>(&key), sizeof key);
    in.read(reinterpret_cast<char*>(&count), sizeof count);
    if (!in || std::memcmp(magic, kThumbMagic, 4) != 0 || key != thumbKey() || count != assetCatalog().size())
        return false;
    std::vector<uint8_t> flags(count);
    in.read(reinterpret_cast<char*>(flags.data()), count);
    in.read(reinterpret_cast<char*>(thumbAtlas_.data()), (std::streamsize)(thumbAtlas_.size() * 4));
    if (!in) return false;
    for (uint32_t i = 0; i < count; ++i) hasThumb_[i] = flags[i] != 0;
    return true;
}

void Editor::saveThumbnails() const {
    std::error_code ec;
    std::filesystem::create_directories(thumbnailFile().parent_path(), ec);
    std::ofstream out(thumbnailFile(), std::ios::binary | std::ios::trunc);
    const uint64_t key = thumbKey();
    const uint32_t count = (uint32_t)hasThumb_.size();
    out.write(kThumbMagic, 4);
    out.write(reinterpret_cast<const char*>(&key), sizeof key);
    out.write(reinterpret_cast<const char*>(&count), sizeof count);
    for (bool b : hasThumb_) out.put(b ? 1 : 0);
    out.write(reinterpret_cast<const char*>(thumbAtlas_.data()), (std::streamsize)(thumbAtlas_.size() * 4));
    if (!out) logInfo("Editor: could not save the thumbnails");
}

void Editor::drawThumbnailProgress() {
    // Covers the scene (the thumbnails are grabbed before the UI, so you do not see them)
    const float S = s(), W = (float)window_.clientWidth(), H = (float)window_.clientHeight();
    overlay_.rect(0, 0, W, H, 0x0B0907FF);
    overlay_.textCentered(W * 0.5f, H * 0.42f, "best3dgame Editor", UiColor::kAccent, 1.6f * S, true, FontStyle::Title);
    const int count = (int)assetCatalog().size();
    const float barW = 320 * S, barH = 6 * S, bx = (W - barW) * 0.5f, by = H * 0.52f;
    overlay_.textCentered(W * 0.5f, by - 26 * S, tr("Creating the thumbnails ..."), UiColor::kTextDim, S);
    overlay_.rect(bx, by, barW, barH, UiColor::kPanelBorder);
    overlay_.rect(bx, by, barW * (float)std::max(thumbAsset_, 0) / (float)count, barH, UiColor::kAccent);
}

// ---------------------------------------------------------------------------------------------------------------------
// Test script (--script): steps separated by ";", one every 3 frames:
//   place ASSET X Z          place the asset on the ground at (X, Z) (gets selected)
//   place enemy X Z TEMPLATE enemy of this template of the project (without a name: the first)
//   sculpt BRUSH X Z RADIUS SECONDS   hold the brush raise|lower|smooth|flatten at (X, Z) this long
//   parent ID PARENT         hang object ID under PARENT (0 = top level)
//   rotate ID DEG, scale ID FACTOR, height ID M, ground ID 0|1, select ID, save, open NAME, play (like F5)
// ---------------------------------------------------------------------------------------------------------------------
void Editor::runScript(int frame) {
    const int index = frame / 3;
    if (frame % 3 != 1 || index >= (int)scriptSteps_.size()) return;
    std::istringstream in(scriptSteps_[(size_t)index]);
    std::string cmd;
    in >> cmd;
    logInfo("Editor script: {}", scriptSteps_[(size_t)index]);
    if (runProjectScript(scriptSteps_[(size_t)index])) return; // logic and templates (EditorLogic.cpp)
    if (cmd == "open") {
        std::string name;
        std::getline(in >> std::ws, name);
        openScene(name);
        return;
    }
    if (cmd == "panel") { // panel left|right|bottom SIZE (UI units)
        std::string side;
        float value = 0;
        in >> side >> value;
        (side == "left" ? leftW_ : side == "right" ? rightW_ : bottomH_) = value;
        clampPanels();
        return;
    }
    if (cmd == "category") { // category NAME: tab of the asset browser, in English or as displayed (e.g. Templates)
        std::getline(in >> std::ws, assetCategory_);
        for (const AssetDef& a : assetCatalog())
            if (assetCategory_ == tr(a.category)) assetCategory_ = a.category;
        assetScroll_ = 0;
        return;
    }
    if (!scene_) return;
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
        std::string templateName; // enemies only: rest of the line (the name may contain spaces)
        std::getline(in >> std::ws, templateName);
        // on the terrain or on the top block at this spot (like a click from above)
        float y = world_->terrain().heightAt(x, z);
        for (const BoxCollider& box : scene_->blocks(world_->terrain()))
            if (x >= box.minX && x <= box.maxX && z >= box.minZ && z <= box.maxZ) y = std::max(y, box.top);
        if (!findAsset(asset)) logInfo("Editor script: unknown asset {}", asset);
        else placeAsset(asset, {x, y, z}, templateName);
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
    } else if (cmd == "rotate" || cmd == "scale") {
        uint32_t id = 0;
        float v = 0;
        in >> id >> v;
        if (SceneEntity* e = scene_->find(id)) {
            (cmd == "rotate" ? e->yaw : e->scale) = v;
            markChanged(true);
        }
    } else if (cmd == "select") {
        in >> selected_;
    } else if (cmd == "save") {
        saveScene();
    } else if (cmd == "play") { // like the button "Play (F5)" in the area scene (starts the game as a separate program)
        playScene();
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Main loop
// ---------------------------------------------------------------------------------------------------------------------
int Editor::run(const EditorOptions& options) {
    options_ = options;
    for (size_t pos = 0; pos < options.script.size();) {
        size_t end = options.script.find(';', pos);
        if (end == std::string::npos) end = options.script.size();
        std::string step = options.script.substr(pos, end - pos);
        step.erase(0, step.find_first_not_of(' '));
        step.erase(step.find_last_not_of(' ') + 1);
        if (!step.empty()) scriptSteps_.push_back(step);
        pos = end + 1;
    }
    loadPanels();
    chooseStartLanguage(options.language, language_, options.maxFrames > 0);
    newName_ = tr("New scene");
    // As last time: on the same monitor, maximized if it was closed like that (test runs always the same: 1600 x 900)
    // Without the system's frame: the editor draws its own title bar (drawTitleBar)
    if (options.maxFrames > 0) window_.create("best3dgame Editor", 1600, 900, {}, DisplayMode::Windowed, false, true);
    else window_.create("best3dgame Editor", 1600, 900, startMonitor_, DisplayMode::Windowed, startMaximized_, true);
    renderer_.init(window_, {.msaaSamples = 4, .shadows = ShadowMode::Ray, .vsync = options.vsync});
    if (renderer_.integratedGpu()) {
        // Like the game at the first start (Game::chooseIntegratedGpuPreset): ray tracing costs many times as much
        // there
        renderer_.setLowShadowDetail(true);
        renderer_.setShadowMode(ShadowMode::Map);
        renderer_.setMsaaSamples(1);
        renderer_.setRenderScale(Renderer::kAutoRenderScale);
    }
    renderer_.uploadModels(loadImportedModels());
    loadProject(options.project.empty() ? std::string(kDefaultProject) : options.project);
    if (!options.project.empty()) project_.name = options.project; // new project: copy of the example under this name
    workspace_ = options.workspace == "logic"       ? Workspace::Logic
                 : options.workspace == "templates" ? Workspace::Templates
                                                    : Workspace::Scene;
    sceneList_ = listScenes();
    // First the thumbnails (small custom map, one asset after the other), then the requested scene
    thumbAtlas_.assign((size_t)HudRenderer::kImageAtlasSize * HudRenderer::kImageAtlasSize, 0u);
    hasThumb_.assign(assetCatalog().size(), false);
    const bool cached = !options.rebuildThumbnails && loadThumbnails();
    if (!cached) { // create anew (first start, changed catalog or --new-thumbnails)
        scene_ = Scene::customMap("Vorschau", 32.0f, 0.0f);
        loadSceneWorld();
        thumbAsset_ = 0;
        thumbFrame_ = 0;
    }
    Clock thumbClock;
    int startFrame = 0; // frame from which the test script counts (after the thumbnails)
    auto startup = [&] {
        scene_.reset();
        world_.reset();
        camera_ = {};
        renderer_.uploadUiImages(thumbAtlas_);
        if (!cached) saveThumbnails();
        if (options.maxFrames > 0 && !options.screenshotPath.empty()) { // test run: look at all thumbnails
            const uint32_t n = HudRenderer::kImageAtlasSize, rowSize = n * 3;
            std::string file(54 + (size_t)rowSize * n, '\0');
            auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&file[at], &v, 4); };
            file[0] = 'B';
            file[1] = 'M';
            put32(2, (uint32_t)file.size());
            put32(10, 54);
            put32(14, 40);
            put32(18, n);
            put32(22, n);
            file[26] = 1;
            file[28] = 24;
            for (uint32_t y = 0; y < n; ++y)
                for (uint32_t x = 0; x < n; ++x) {
                    const uint32_t c = thumbAtlas_[(size_t)(n - 1 - y) * n + x];
                    char* d = &file[54 + (size_t)y * rowSize + x * 3];
                    d[0] = (char)(c >> 16);
                    d[1] = (char)(c >> 8);
                    d[2] = (char)c;
                }
            std::ofstream(options.screenshotPath + ".thumbnails.bmp", std::ios::binary) << file;
        }
        logInfo("Editor: {} thumbnails {} in {:.0f} ms", std::count(hasThumb_.begin(), hasThumb_.end(), true),
                cached ? "loaded" : "created", thumbClock.tick() * 1000.0f);
        // --project named explicitly: stay with it even if the scene belongs to another one
        if (!options.openScene.empty()) openScene(options.openScene, options.project.empty());
        else if (options.newScene == "custom") newCustomScene("Testkarte", 128.0f);
        else if (options.newScene == "seed") newSeedScene("Testtal", 1337, {});
        if (scene_ && options.hours >= 0) scene_->hours = options.hours;
        if (scene_ && options.camera) camera_ = *options.camera;
        ui_.focus(-1);
    };
    if (cached) startup();

    Clock clock;
    int frames = 0;
    double measured = 0;
    int measuredFrames = 0;
    while (window_.processMessages()) {
        if (window_.isMinimized()) {
            window_.waitForMessages();
            clock.tick();
            continue;
        }
        if (window_.consumeResized()) renderer_.onWindowResized();
        const float frameTime = clock.tick();
        const bool fixedStep = options.maxFrames > 0 && !options.screenshotPath.empty();
        const float dt = fixedStep ? 1.0f / 60.0f : std::min(frameTime, 0.1f);
        time_ += dt;
        if (options.maxFrames > 0 && frames >= options.maxFrames / 2) {
            measured += frameTime;
            ++measuredFrames;
        }

        ui_.newFrame();
        overlay_.clear();
        if (thumbnails()) {
            // One asset after the other: set it up, draw a few frames, fetch the last image
            const int count = (int)assetCatalog().size();
            std::vector<uint32_t> rgba;
            uint32_t cw = 0, ch = 0;
            if (renderer_.takeCapture(rgba, cw, ch)) {
                storeThumbnail(thumbAsset_, rgba, cw, ch);
                ++thumbAsset_;
                thumbFrame_ = 0;
            }
            // Groups are invisible; the asset browser shows enemies per template as an icon (drawTemplateIcon)
            while (thumbAsset_ < count && (assetCatalog()[(size_t)thumbAsset_].kind == AssetKind::Group ||
                                           assetCatalog()[(size_t)thumbAsset_].kind == AssetKind::Enemy))
                ++thumbAsset_;
            if (thumbAsset_ >= count) {
                thumbAsset_ = -1;
                startup();
                startFrame = frames;
            } else {
                if (thumbFrame_ == 0) stageThumbnail(thumbAsset_);
                if (++thumbFrame_ == kThumbFrames) renderer_.requestCapture();
            }
        }
        if (!scriptSteps_.empty() && !thumbnails()) runScript(frames - startFrame);
        ui_.begin(overlay_, window_.input(), window_, s(), (float)time_);
        if (thumbnails()) {
            buildSceneMeshes();
            drawThumbnailProgress(); // only lies on the screen, not in the grabbed image
        } else if (workspace_ != Workspace::Scene) {
            // Logic and templates: whole area, the scene rests
            if (workspace_ == Workspace::Logic) drawLogicWorkspace();
            else drawTemplatesWorkspace();
            drawToolbar();
        } else if (!scene_) {
            drawStartPage();
            drawToolbar();
        } else {
            updateSplitters();
            updateCamera(dt);
            updateViewport(dt);
            buildSceneMeshes();
            if (treesPending_ && !window_.input().isMouseDown()) {
                treesPending_ = false;
                uploadTrees();
            }
            buildDragMotions();
            drawGizmo(); // before the panels: they cover what sticks out of the scene
            drawToolbar();
            drawSceneTree();
            drawInspector();
            drawAssets();
            drawSplitters();
        }
        drawTitleBar(); // last: above everything
        ui_.end();

        if (!options.screenshotPath.empty() && frames + 1 == options.maxFrames)
            renderer_.requestScreenshot(options.screenshotPath);
        // Draw the scene only between the panels (thumbnails and start page: whole window)
        const bool showScene = scene_ && world_ && (thumbnails() || workspace_ == Workspace::Scene);
        if (scene_ && !thumbnails() && showScene)
            renderer_.setSceneRect((int)viewLeft(), (int)viewTop(), (int)(viewRight() - viewLeft()),
                                   (int)(viewBottom() - viewTop()));
        else
            renderer_.setSceneRect(0, 0, 0, 0);
        FrameData frame{.overlay = &overlay_};
        if (showScene) {
            if (!thumbnails() && grass_.update(camera_.position)) renderer_.uploadGrass(grass_.data());
            WorldClock clockState = clockAtHours(scene_->hours, 0.5f);
            clockState.clouds = 0.25f; // calm light for building
            clockState.wind = 0.3f;
            const Wind wind = wind_.at(clockState, time_);
            Environment env = environmentAt(clockState);
            applyClouds(env, cloudCover(clockState, time_, scene_->seed), wind);
            env.cirrus = cirrusAmount(clockState, time_, scene_->seed);
            frame.camera = camera_;
            frame.environment = env;
            frame.time = (float)time_;
            frame.dynamicObjects = &meshes_;
            frame.models = models_;
            frame.particles = particles_;
            frame.lights = lights_;
            frame.treeMotions = treeMotions_;
        } else if (workspace_ == Workspace::Templates && previewW_ > 0 && !thumbnails()) {
            // Preview of the chosen template: only the model in front of a plain background, in the section next to the
            // values
            renderer_.setSceneRect((int)previewX_, (int)previewY_, (int)previewW_, (int)previewH_);
            frame.camera = previewCamera_;
            frame.environment = environmentAt(clockAtHours(14.5f, 0.5f));
            frame.time = (float)time_;
            frame.dynamicObjects = &previewMesh_;
            frame.models = previewModels_;
            frame.studioBackground = linearColorFromHex(0x1A1612);
        } else {
            frame.camera = camera_;
            frame.studioBackground = linearColorFromHex(0x0B0907);
        }
        renderer_.drawFrame(frame);
        if (options.maxFrames > 0 && ++frames >= options.maxFrames) break;
    }
    if (options.maxFrames > 0) {
        logUntranslatedTexts();
        logInfo("{} frames, {:.2f} ms per frame (second half)", frames,
                measuredFrames ? measured / measuredFrames * 1000.0 : 0.0);
        logProjectSummary();
        if (scene_) {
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
    savePanels(); // with the window state (maximized, monitor) for the next start
    renderer_.destroy();
    window_.destroy();
    return 0;
}
