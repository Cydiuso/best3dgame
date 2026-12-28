#include "scene/Scene.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

#include "core/System.h"
#include "core/Text.h"
#include "logic/Project.h"
#include "rules/Match.h"
#include "world/Terrain.h"
#include "world/World.h"

namespace fs = std::filesystem;

namespace {
// Built-in example scene (assets/scenes/sprunglauf: level of the example project "Sprunglauf"), embedded by CMake
const unsigned char kBuiltinSideLevel[] = {
#include "sprunglauf-scene.txt.inc"
};
constexpr std::string_view kBuiltinSideLevelName = "Sprunglauf";
// The map of the example project "Runen" (assets/scenes/runen): a door, a lift, a trap – live objects with runes
const unsigned char kBuiltinRunesMap[] = {
#include "runen-scene.txt.inc"
};
constexpr std::string_view kBuiltinRunesMapName = "Runen";
// The map of the example project "Rennen" (assets/scenes/rennen, tools/race_track.py): a figure-eight track
const unsigned char kBuiltinRaceMap[] = {
#include "rennen-scene.txt.inc"
};
constexpr std::string_view kBuiltinRaceMapName = "Rennen";
// The map of the example project "Pixelsprung" (assets/scenes/pixelsprung, tools/jump_level.py)
const unsigned char kBuiltinPixelMap[] = {
#include "pixelsprung-scene.txt.inc"
};
constexpr std::string_view kBuiltinPixelMapName = "Pixelsprung";
// Its second map: a ground of pixels instead of blocks - slopes, caves, a ground that can be dug away
const unsigned char kBuiltinCaveMap[] = {
#include "pixelsprung-hoehlen-scene.txt.inc"
};
constexpr std::string_view kBuiltinCaveMapName = "Pixelsprung Höhlen";
// The map of the example project "Funkstille" (assets/scenes/funkstille, tools/funkstille.py): a village of shapes and
// a radio tower in a landscape from a seed
const unsigned char kBuiltinFunkstilleMap[] = {
#include "funkstille-scene.txt.inc"
};
constexpr std::string_view kBuiltinFunkstilleMapName = "Funkstille";

constexpr AssetDef kAssets[] = {
    {"group", trKey("Group"), trKey("General"), AssetKind::Group},
    {"spawn", trKey("Spawn point"), trKey("General"), AssetKind::Spawn},
    {"enemyspawn", trKey("Enemy spawn point"), trKey("General"), AssetKind::EnemySpawn},
    // Invisible box for the logic of the project ("player enters the volume")
    {"volume", trKey("Volume##box"), trKey("General"), AssetKind::Volume},
    // A box of mist: thick at the bottom (an abyss without end, a misty hollow), colour and density in the inspector
    {"fog.volume", trKey("Fog volume"), trKey("Light"), AssetKind::Fog},
    // Enemy from a template of the project: the asset browser shows one card per template under "Templates"
    {"enemy", trKey("Enemy"), trKey("Templates"), AssetKind::Enemy},
    // Structure from a template of the project (rules/Structure.h): a card per template of that base type, as above
    {"structure", trKey("Structure"), trKey("Templates"), AssetKind::Structure},
    // Gathering spot from a template of the project (rules/Resources.h), likewise
    {"gather", trKey("Gathering spot"), trKey("Templates"), AssetKind::Resource},
    // Thing of a template of the project's own type that is placed on maps: a card per template, as above
    {"marker", trKey("Marker"), trKey("Templates"), AssetKind::Marker},
    // Plant of a species of the project (world/Plants.h): a card per template, in a category of their own
    {"plant", trKey("Plant"), trKey("Plants"), AssetKind::Tree},
    {"model.bed", trKey("Bed"), trKey("Models"), AssetKind::Model, ModelId::Bed},
    {"model.banner", trKey("Camp banner"), trKey("Models"), AssetKind::Banner},
    // (only a model: something with health that enemies attack is a structure of a template)
    {"model.crystal", trKey("Crystal on a base"), trKey("Models"), AssetKind::Crystal},
    {"light.point", trKey("Point light"), trKey("Light"), AssetKind::Light, ModelId::Bed, 1},
    {"light.torch", trKey("Torch"), trKey("Light"), AssetKind::Light},
    {"block.grass", trKey("Grass block"), trKey("Jump and run"), AssetKind::Block, ModelId::Bed, 0},
    {"block.stone", trKey("Stone block"), trKey("Jump and run"), AssetKind::Block, ModelId::Bed, 1},
    {"pickup.spring", trKey("Jump spring"), trKey("Jump and run"), AssetKind::Pickup, ModelId::Bed, 0},
    // An item box: whoever touches it takes it (any movement – on foot, a vehicle); the rules decide what it gives
    {"pickup.box", trKey("Item box"), trKey("General"), AssetKind::Pickup, ModelId::Bed, 1},
    // Shapes (ShapeKind): bodies of any size for building a level, with collision
    // A model file of the project: the asset browser has one card per file (SceneEntity::model)
    {"model.file", trKey("Model"), trKey("Models"), AssetKind::ModelFile},
    {"shape.box", trKey("Box"), trKey("Shapes"), AssetKind::Shape, ModelId::Bed, 0},
    {"shape.wedge", trKey("Wedge"), trKey("Shapes"), AssetKind::Shape, ModelId::Bed, 1},
    {"shape.stairs", trKey("Stairs"), trKey("Shapes"), AssetKind::Shape, ModelId::Bed, 2},
    {"shape.sphere", trKey("Sphere"), trKey("Shapes"), AssetKind::Shape, ModelId::Bed, 3},
    // Roads (SceneRoad): a smooth road through its points; the points are made at the road ("Add point")
    {"road", trKey("Road"), trKey("Roads"), AssetKind::Road},
    {"road.point", trKey("Road point"), trKey("Roads"), AssetKind::RoadPoint},
    {"loose.cone", trKey("Traffic cone"), trKey("Physics objects"), AssetKind::Loose, ModelId::Bed,
     (uint8_t)LooseKind::Cone},
    {"loose.crate", trKey("Crate"), trKey("Physics objects"), AssetKind::Loose, ModelId::Bed,
     (uint8_t)LooseKind::Crate},
};

fs::path pathOf(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string utf8Of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

// Rotation about the vertical axis like a view direction (yaw 0 = -z, positive to the right, see forwardFromYawPitch)
void rotateYaw(float yaw, float& x, float& z) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    const float rx = c * x - s * z, rz = s * x + c * z;
    x = rx;
    z = rz;
}
} // namespace

std::span<const AssetDef> assetCatalog() { return kAssets; }

const AssetDef* findAsset(std::string_view key) {
    if (key == "model.nexus") key = "model.crystal"; // (their names in older maps)
    if (key == "village") key = "enemyspawn";
    for (const AssetDef& a : kAssets)
        if (key == a.key) return &a;
    return nullptr;
}

bool SceneEntity::hasSize() const {
    const AssetDef* def = findAsset(asset);
    return def && (def->kind == AssetKind::Volume || def->kind == AssetKind::Shape || def->kind == AssetKind::Fog || def->kind == AssetKind::Marker);
}

Scene Scene::customMap(std::string name, float halfSize, float base) {
    Scene s;
    s.name = std::move(name);
    s.terrainMode = TerrainMode::Custom;
    s.grid = std::make_shared<HeightGrid>();
    s.grid->reset(halfSize, base);
    return s;
}

bool FlatAir::isDefault() const {
    const FlatAir basic;
    return haze == basic.haze && top == basic.top && bottom == basic.bottom && tint == basic.tint &&
           voidColor == basic.voidColor && sky == basic.sky && sun == basic.sun;
}

void FlatAir::clamp() {
    auto finite = [](float v, float fallback) { return std::isfinite(v) ? v : fallback; };
    const FlatAir basic;
    haze = std::clamp(finite(haze, basic.haze), 0.0f, 2.0f);
    top = std::clamp(finite(top, basic.top), 0.5f, 50.0f); // (not 0: the haze divides by it)
    bottom = std::clamp(finite(bottom, basic.bottom), -100.0f, top - 1.0f);
    tint &= 0xFFFFFF;
    voidColor &= 0xFFFFFF;
    sky = std::clamp(finite(sky, basic.sky), 0.0f, 3.0f);
    sun = std::clamp(finite(sun, basic.sun), 0.0f, 3.0f);
}

Scene Scene::flatMap(std::string name) {
    Scene s = customMap(std::move(name), 200.0f, 0.0f);
    s.flat = true;
    s.hours = 17.5f; // (the sky behind a 2D map follows the time of day: a warm afternoon)
    const uint32_t start = s.add("spawn", 0, {-6.0f, kBlockSize, 0.0f}, 90.0f);
    s.find(start)->grounded = false;
    for (int column = -6; column < 6; ++column) { // a floor of grass blocks to stand on, 24 m wide
        const uint32_t id = s.add("block.grass", 0, {(column + 0.5f) * kBlockSize, 0.0f, 0.0f}, 0.0f);
        s.find(id)->grounded = false;
    }
    return s;
}

Scene Scene::seedMap(std::string name, uint32_t seed, std::string landscape) {
    Scene s;
    s.name = std::move(name);
    s.terrainMode = TerrainMode::Seed;
    s.seed = seed;
    s.landscape = std::move(landscape);
    return s;
}

SceneEntity* Scene::find(uint32_t id) {
    for (SceneEntity& e : entities)
        if (e.id == id) return &e;
    return nullptr;
}
const SceneEntity* Scene::find(uint32_t id) const { return const_cast<Scene*>(this)->find(id); }

uint32_t Scene::nextId() const {
    uint32_t id = 0;
    for (const SceneEntity& e : entities) id = std::max(id, e.id);
    return id + 1;
}

uint32_t Scene::add(std::string_view asset, uint32_t parent, const Vec3& position, float yaw) {
    SceneEntity e;
    e.id = nextId();
    e.parent = find(parent) ? parent : 0;
    e.asset = std::string(asset);
    const AssetDef* def = findAsset(asset);
    e.name = def ? def->name : std::string(asset);
    if (const size_t context = e.name.find("##"); context != std::string::npos) e.name.resize(context); // "Volume##box"
    e.position = position;
    e.yaw = yaw;
    if (def && def->kind == AssetKind::Shape) { // sizes to start with (m): a cube of 2 m, ramp and stairs 4 m deep
        switch ((ShapeKind)def->sub) {
        case ShapeKind::Box: e.size = {2, 2, 2}; break;
        case ShapeKind::Wedge:
            e.size = {2, 2, 4};
            e.corners[0] = e.corners[1] = 0; // low at the front, high at the back
            break;
        case ShapeKind::Stairs: e.size = {2, 2, 4}; break; // 8 steps of 25 cm: walkable without jumping
        case ShapeKind::Sphere: e.size = {2, 2, 2}; break;
        }
    }
    entities.push_back(e);
    return e.id;
}

void Scene::remove(uint32_t id) {
    std::erase_if(entities, [&](const SceneEntity& e) { return e.id == id || isAncestor(id, e.id); });
}

uint32_t Scene::duplicate(uint32_t id, std::string_view copySuffix) {
    const SceneEntity* source = find(id);
    if (!source) return 0;
    // Copy all objects of the subtree in tree order, redirect parents to the copies
    std::vector<std::pair<uint32_t, uint32_t>> mapping; // old -> new
    std::vector<SceneEntity> copies;
    uint32_t next = nextId();
    for (uint32_t old : treeOrder()) {
        if (old != id && !isAncestor(id, old)) continue;
        SceneEntity c = *find(old);
        c.id = next++;
        for (const auto& [from, to] : mapping)
            if (c.parent == from) c.parent = to;
        if (old == id) {
            c.position.x += 2.0f; // a bit to the side, so you can see the copy
            c.name += copySuffix;
        }
        mapping.push_back({old, c.id});
        copies.push_back(c);
    }
    entities.insert(entities.end(), copies.begin(), copies.end());
    return mapping.empty() ? 0 : mapping.front().second;
}

bool Scene::moveInTree(uint32_t id, uint32_t parent, uint32_t before, const Terrain& terrain) {
    const SceneEntity* e = find(id);
    if (!e || before == id || (parent != 0 && (!find(parent) || parent == id || isAncestor(id, parent)))) return false;
    if (e->parent != parent && !reparent(id, parent, terrain)) return false;
    // Siblings are listed in the order of the list: take the object out and put it in front of `before` (or behind the
    // last object, where it is the last of its siblings)
    const auto at = std::find_if(entities.begin(), entities.end(), [&](const SceneEntity& o) { return o.id == id; });
    const SceneEntity moved = *at;
    entities.erase(at);
    const auto spot = std::find_if(entities.begin(), entities.end(), [&](const SceneEntity& o) { return o.id == before; });
    entities.insert(before != 0 ? spot : entities.end(), moved);
    return true;
}

bool Scene::isAncestor(uint32_t ancestor, uint32_t id) const {
    const SceneEntity* e = find(id);
    for (int guard = 0; e && e->parent != 0 && guard < 1000; ++guard) {
        if (e->parent == ancestor) return true;
        e = find(e->parent);
    }
    return false;
}

int Scene::depth(uint32_t id) const {
    int d = 0;
    const SceneEntity* e = find(id);
    while (e && e->parent != 0 && d < 64) {
        e = find(e->parent);
        ++d;
    }
    return d;
}

std::vector<uint32_t> Scene::treeOrder(std::vector<int>* depths) const {
    // Children per object in list order (missing parents count as the top level), then depth first from the top level
    // – without searching the list per object, which took time squared with the number of objects
    const size_t count = entities.size();
    std::unordered_map<uint32_t, size_t> indexOf;
    indexOf.reserve(count);
    for (size_t i = 0; i < count; ++i) indexOf.emplace(entities[i].id, i);
    constexpr size_t kNone = ~size_t(0);
    std::vector<size_t> firstChild(count + 1, kNone), lastChild(count + 1, kNone), next(count, kNone); // [count] = top level
    for (size_t i = 0; i < count; ++i) {
        const auto parent = entities[i].parent != 0 ? indexOf.find(entities[i].parent) : indexOf.end();
        const size_t p = parent == indexOf.end() || parent->second == i ? count : parent->second;
        if (firstChild[p] == kNone) firstChild[p] = i;
        else next[lastChild[p]] = i;
        lastChild[p] = i;
    }
    std::vector<uint32_t> order;
    order.reserve(count);
    if (depths) depths->clear(), depths->reserve(count);
    std::vector<std::pair<size_t, int>> open; // objects still to visit (their siblings follow through next)
    if (firstChild[count] != kNone) open.push_back({firstChild[count], 0});
    while (!open.empty()) {
        const auto [i, depth] = open.back();
        open.pop_back();
        order.push_back(entities[i].id);
        if (depths) depths->push_back(depth);
        if (next[i] != kNone) open.push_back({next[i], depth});                    // after everything below it ...
        if (firstChild[i] != kNone) open.push_back({firstChild[i], depth + 1});   // ... its children first
    }
    return order;
}

float Scene::groundAt(const Terrain& terrain, float x, float z) const {
    return noGround ? 0.0f : terrain.heightAt(x, z);
}

std::shared_ptr<HeightGrid> Scene::worldGrid() const {
    if (!noGround || !grid) return grid;
    auto none = std::make_shared<HeightGrid>();
    none->reset(grid->halfSize, kNoGroundHeight);
    return none;
}

WorldPlacement Scene::placement(const SceneEntity& e, const Terrain& terrain) const {
    WorldPlacement flat = spotOnMap(e);
    const float x = flat.position.x, z = flat.position.z;
    float y = e.position.y;
    if (e.grounded) {
        // On the ground at its own spot – plus the heights of the parents above it that stick to the ground themselves:
        // lifting a group lifts everything in it, and every object still follows the terrain below it
        y += groundAt(terrain, x, z);
        const SceneEntity* above = e.parent ? find(e.parent) : nullptr;
        for (int guard = 0; above && above->grounded && guard < 64; ++guard) {
            y += above->position.y;
            above = above->parent ? find(above->parent) : nullptr;
        }
    } else if (const SceneEntity* parent = e.parent ? find(e.parent) : nullptr) {
        y += placement(*parent, terrain).position.y;
    }
    flat.position.y = y;
    return flat;
}

WorldPlacement Scene::spotOnMap(const SceneEntity& e) const {
    // Chain up to the top level: first the own pose, then rotate, scale, translate per parent
    float x = e.position.x, z = e.position.z, yaw = radians(e.yaw), scale = e.scale;
    const SceneEntity* p = e.parent ? find(e.parent) : nullptr;
    for (int guard = 0; p && guard < 64; ++guard) {
        x *= p->scale;
        z *= p->scale;
        rotateYaw(radians(p->yaw), x, z);
        x += p->position.x;
        z += p->position.z;
        yaw += radians(p->yaw);
        scale *= p->scale;
        p = p->parent ? find(p->parent) : nullptr;
    }
    return {{x, 0, z}, yaw, scale};
}

const SceneEntity* Scene::spawnNamed(std::string_view name) const {
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Spawn && e.name.size() == name.size() &&
            std::ranges::equal(e.name, name, [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
            return &e;
    return nullptr;
}

int Scene::setGrounded(SceneEntity& e, bool grounded, const Terrain& terrain) {
    int changed = 0;
    if (e.grounded != grounded) { // the object itself stays where it is in the world: convert its height
        const float worldY = placement(e, terrain).position.y;
        e.grounded = grounded;
        e.position.y = 0;
        const float base = placement(e, terrain).position.y; // reference of the new kind (ground or parent)
        e.position.y = worldY - base;
        if (grounded) e.position.y = std::max(e.position.y, 0.0f); // do not sink into the ground
        ++changed;
    }
    // Everything below it in the tree takes the kind over and keeps its height as a number: what was 2 m above the
    // ground is now 2 m above the group (and the other way round). So a group taken off the ground gets back the shape
    // it was built in, whatever the terrain below it looks like – and switching back and forth loses nothing
    for (SceneEntity& o : entities)
        if (o.grounded != grounded && isAncestor(e.id, o.id)) {
            o.grounded = grounded;
            ++changed;
        }
    return changed;
}

void Scene::setWorldXZ(SceneEntity& e, float x, float z, const Terrain& terrain) {
    if (const SceneEntity* p = e.parent ? find(e.parent) : nullptr) {
        // convert back into the parent's coordinates
        const WorldPlacement pp = placement(*p, terrain);
        x -= pp.position.x;
        z -= pp.position.z;
        rotateYaw(-pp.yaw, x, z);
        x /= std::max(pp.scale, 1e-4f);
        z /= std::max(pp.scale, 1e-4f);
    }
    e.position.x = x;
    e.position.z = z;
}

bool Scene::reparent(uint32_t id, uint32_t parent, const Terrain& terrain) {
    SceneEntity* e = find(id);
    if (!e || id == parent || (parent != 0 && isAncestor(id, parent))) return false;
    const WorldPlacement before = placement(*e, terrain);
    float parentYaw = 0, parentScale = 1;
    if (const SceneEntity* p = parent ? find(parent) : nullptr) {
        const WorldPlacement pp = placement(*p, terrain);
        parentYaw = pp.yaw;
        parentScale = pp.scale;
    }
    e->parent = find(parent) ? parent : 0;
    setWorldXZ(*e, before.position.x, before.position.z, terrain);
    e->yaw = (before.yaw - parentYaw) * 180.0f / kPi;
    e->scale = before.scale / std::max(parentScale, 1e-4f);
    // The height counts from the parent (fixed height) or includes its lift (on the ground): convert so that it stays
    // the same in the world
    e->position.y = 0;
    e->position.y = before.position.y - placement(*e, terrain).position.y;
    return true;
}

std::vector<Tree> Scene::trees(const Terrain& terrain, const PlantCatalog& plants) const {
    std::vector<Tree> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Tree) continue;
        const int species = plants.meant(e.templateName);
        if (species < 0) continue; // (the project has no plants)
        const WorldPlacement p = placement(e, terrain);
        // (size open upwards: a number field in the editor)
        Tree t = makeTree(terrain, plants, species, p.position.x, p.position.z, std::max(p.scale, 0.01f), p.yaw,
                          std::clamp(e.variant, 0.0f, 0.999f));
        t.y = p.position.y - 0.1f; // as makeTree: foot slightly in the ground (the same when free in the air)
        out.push_back(t);
    }
    return out;
}

std::vector<Vec3> Scene::spawns(const Terrain& terrain) const {
    std::vector<Vec3> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Spawn)
            out.push_back(placement(e, terrain).position);
    return out;
}

// --- Map of a match ---------------------------------------------------------------------------------------------
WorldSettings Scene::worldSettings(const WorldSettings& match) const {
    WorldSettings w = match;
    if (terrainMode == TerrainMode::Custom && grid) { // player area not larger than the map (beyond it is only flat)
        if (w.areaMeters == 0 || (float)w.areaMeters > grid->halfSize) w.areaMeters = (uint16_t)grid->halfSize;
    }
    return w;
}

std::unique_ptr<World> Scene::makeWorld(const WorldSettings& match, std::shared_ptr<const PlantCatalog> plants) const {
    const WorldSettings w = worldSettings(match);
    std::unique_ptr<World> world = terrainMode == TerrainMode::Custom && grid
                                       ? std::make_unique<World>(seed, worldGrid(), std::span<const Tree>{}, w, plants)
                                       : std::make_unique<World>(seed, w, plants);
    if (terrainMode == TerrainMode::Seed) world->clearTrees(treeClearings(world->terrain())); // room for the map's things
    world->addTrees(trees(world->terrain(), world->plants())); // the hand-placed ones (seed mode: in addition to those there)
    world->setPlaces(places(world->terrain()));
    return world;
}

MapPlaces Scene::places(const Terrain& terrain) const {
    MapPlaces out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const WorldPlacement p = placement(e, terrain);
        if (def->kind == AssetKind::Spawn) out.spawns.push_back({p.position.x, p.position.z, p.yaw, p.position.y});
        else if (def->kind == AssetKind::EnemySpawn)
            out.enemySpawns.push_back({p.position.x, groundAt(terrain, p.position.x, p.position.z), p.position.z});
    }
    return out;
}

std::vector<PlacedGather> Scene::resources(const Terrain& terrain) const {
    std::vector<PlacedGather> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Resource) {
            const WorldPlacement p = placement(e, terrain);
            out.push_back({e.templateName, p.position, p.yaw, p.scale});
        }
    return out;
}

BoxCollider sceneBlock(const WorldPlacement& p) {
    BoxCollider box{};
    box.minX = std::floor(p.position.x / kBlockSize) * kBlockSize;
    box.maxX = box.minX + kBlockSize;
    const float middle = std::round(p.position.z / kBlockSize) * kBlockSize; // around the play plane
    box.minZ = middle - kBlockDepth * 0.5f;
    box.maxZ = middle + kBlockDepth * 0.5f;
    box.bottom = std::round(p.position.y);
    box.top = box.bottom + kBlockSize;
    return box;
}

std::vector<BoxCollider> Scene::blocks(const Terrain& terrain, bool solidOnly) const {
    std::vector<BoxCollider> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset);
            def && def->kind == AssetKind::Block && (e.solid || !solidOnly) && !e.moves)
            out.push_back(sceneBlock(placement(e, terrain)));
    return out;
}

void sceneShape(const SceneEntity& e, ShapeKind kind, const WorldPlacement& p, std::vector<ShapeCollider>& out) {
    const Vec3 size = e.bodySize() * p.scale;
    ShapeCollider base;
    base.x = p.position.x;
    base.z = p.position.z;
    base.halfWidth = size.x * 0.5f;
    base.halfLength = size.z * 0.5f;
    base.yaw = p.yaw;
    base.bottom = p.position.y;
    switch (kind) {
    case ShapeKind::Sphere:
        base.radius = std::max(size.x * 0.5f, 0.05f);
        base.halfWidth = base.halfLength = base.radius;
        for (float& t : base.top) t = base.bottom + 2.0f * base.radius;
        out.push_back(base);
        break;
    case ShapeKind::Stairs: {
        // One box per step from the front (local -z, lowest) to the back (highest), each from the bottom up
        const int steps = std::clamp(e.steps, kMinSteps, kMaxSteps);
        const float depth = size.z / (float)steps;
        for (int k = 0; k < steps; ++k) {
            ShapeCollider step = base;
            float dx = 0, dz = -base.halfLength + depth * ((float)k + 0.5f);
            rotateYaw(p.yaw, dx, dz);
            step.x += dx;
            step.z += dz;
            step.halfLength = depth * 0.5f;
            for (float& t : step.top) t = base.bottom + size.y * (float)(k + 1) / (float)steps;
            out.push_back(step);
        }
        break;
    }
    case ShapeKind::Box:
    case ShapeKind::Wedge:
        for (int i = 0; i < 4; ++i) base.top[i] = base.bottom + size.y * std::clamp(e.corners[i], 0.0f, 1.0f);
        out.push_back(base);
        break;
    }
}

std::vector<ShapeCollider> Scene::shapes(const Terrain& terrain) const {
    std::vector<ShapeCollider> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && (def->kind == AssetKind::Shape || e.gridModel()) && e.solid && !e.moves)
            sceneShape(e, (ShapeKind)def->sub, placement(e, terrain), out);
    return out;
}

namespace {
// A point of the smooth line through the control points of a road, between p1 and p2 (u = 0..1); p0 and p3 are the
// neighbors that bend it. Centripetal Catmull-Rom (Barry and Goldman): the knots lie the square root of the distances
// apart, so the line never overshoots or loops where points stand unevenly far apart – the uniform kind does. Only x
// and z (the height has its own curve, roadHeights)
Vec3 roadSplinePoint(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float u) {
    auto knot = [](const Vec3& a, const Vec3& b) { return std::max(std::sqrt(std::hypot(b.x - a.x, b.z - a.z)), 1e-3f); };
    const float t0 = 0, t1 = t0 + knot(p0, p1), t2 = t1 + knot(p1, p2), t3 = t2 + knot(p2, p3);
    const float t = t1 + (t2 - t1) * u;
    auto mix = [](const Vec3& a, const Vec3& b, float ta, float tb, float at) {
        const float w = (at - ta) / (tb - ta);
        return Vec3{a.x + (b.x - a.x) * w, 0, a.z + (b.z - a.z) * w};
    };
    const Vec3 a1 = mix(p0, p1, t0, t1, t), a2 = mix(p1, p2, t1, t2, t), a3 = mix(p2, p3, t2, t3, t);
    const Vec3 b1 = mix(a1, a2, t0, t2, t), b2 = mix(a2, a3, t1, t3, t);
    return mix(b1, b2, t1, t2, t);
}

// Slopes at the control points for the height of a road (m per m along it): a cubic curve through the heights whose
// slope never jumps and which never rises above or sinks below the heights it connects (monotone cubic, Fritsch and
// Carlson) – a ramp begins and ends gently, the highest point of a bridge is a crest, and a road on the ground stays
// on it. at = m along the road at each point, height = m above the ground there (closed: both with the first point
// repeated at the end)
std::vector<float> roadSlopes(const std::vector<float>& at, const std::vector<float>& height, bool closed) {
    const size_t n = at.size();
    std::vector<float> rise(n > 0 ? n - 1 : 0), slope(n, 0.0f);
    for (size_t i = 0; i + 1 < n; ++i) rise[i] = (height[i + 1] - height[i]) / std::max(at[i + 1] - at[i], 1e-3f);
    auto between = [&](size_t before, size_t after) { // the slope where the pieces `before` and `after` meet
        const float a = rise[before], b = rise[after];
        if (a * b <= 0) return 0.0f; // a crest, a hollow or level on one side: flat
        const float la = at[before + 1] - at[before], lb = at[after + 1] - at[after];
        const float wa = 2 * lb + la, wb = lb + 2 * la; // (weighted harmonic mean: the gentler side counts more)
        return (wa + wb) / (wa / a + wb / b);
    };
    for (size_t i = 1; i + 1 < n; ++i) slope[i] = between(i - 1, i);
    if (n >= 2) {
        if (closed) slope[0] = slope[n - 1] = between(n - 2, 0);
        else slope[0] = rise[0], slope[n - 1] = rise[n - 2]; // an open road may end on its ramp
    }
    return slope;
}
} // namespace

std::vector<SceneRoad> Scene::roads(const Terrain& terrain) const {
    constexpr float kLift = 0.04f;      // m above the terrain (against flicker with the ground)
    constexpr float kOverLift = 0.05f;  // m more where the road passes over itself again
    std::vector<SceneRoad> out;
    for (const SceneEntity& road : entities) {
        const AssetDef* def = findAsset(road.asset);
        if (!def || def->kind != AssetKind::Road) continue;
        const WorldPlacement rp = placement(road, terrain);
        // Control points: the points below the road in the order of the list; fewer than two: a straight piece
        std::vector<Vec3> points; // (y = height above the ground)
        for (const SceneEntity& e : entities)
            if (e.parent == road.id && findAsset(e.asset) && findAsset(e.asset)->kind == AssetKind::RoadPoint) {
                Vec3 p = placement(e, terrain).position;
                p.y = std::max(0.0f, p.y - groundAt(terrain, p.x, p.z));
                points.push_back(p);
            }
        if (points.size() < 2) {
            points.clear();
            for (float along : {-6.0f, 6.0f}) {
                float x = 0, z = along * rp.scale;
                rotateYaw(rp.yaw, x, z);
                points.push_back({rp.position.x + x, 0, rp.position.z + z});
            }
        }
        SceneRoad r;
        r.entity = road.id;
        r.halfWidth = road.roadWidth * 0.5f;
        r.closed = road.roadClosed && points.size() >= 3;
        // The line through the points (horizontal): piece i from point i to point i + 1. An open road continues
        // straight beyond its ends (a mirrored neighbor), so its first and last piece do not bend
        const size_t n = points.size(), segments = r.closed ? n : n - 1;
        auto at = [&](long i) {
            if (r.closed) return points[(size_t)(((i % (long)n) + (long)n) % (long)n)];
            if (i < 0) return points[0] * 2.0f - points[1];
            if (i >= (long)n) return points[n - 1] * 2.0f - points[n - 2];
            return points[(size_t)i];
        };
        std::vector<size_t> pieceStart; // per piece: its first sample
        for (size_t i = 0; i < segments; ++i) {
            const Vec3 p0 = at((long)i - 1), p1 = at((long)i), p2 = at((long)i + 1), p3 = at((long)i + 2);
            // Samples every kRoadStep along the curve (its length from a finer walk: a bend is longer than its chord)
            float length = 0;
            Vec3  walked = p1;
            for (int k = 1; k <= 16; ++k) {
                const Vec3 next = roadSplinePoint(p0, p1, p2, p3, (float)k / 16.0f);
                length += std::hypot(next.x - walked.x, next.z - walked.z);
                walked = next;
            }
            const int steps = std::max(1, (int)std::ceil(length / kRoadStep));
            const bool last = !r.closed && i + 1 == segments;
            pieceStart.push_back(r.center.size());
            for (int k = 0; k < steps + (last ? 1 : 0); ++k) {
                const Vec3 c = roadSplinePoint(p0, p1, p2, p3, (float)k / (float)steps);
                if (!r.center.empty()) {
                    const Vec3& prev = r.center.back();
                    r.distance.push_back(r.distance.back() + std::hypot(c.x - prev.x, c.z - prev.z));
                } else {
                    r.distance.push_back(0);
                }
                r.center.push_back({c.x, groundAt(terrain, c.x, c.z), c.z});
            }
        }
        const size_t count = r.center.size();
        r.length = r.distance.back();
        if (r.closed) r.length += std::hypot(r.center[0].x - r.center[count - 1].x, r.center[0].z - r.center[count - 1].z);
        // Heights: a curve along the road through the heights of the points (roadSlopes)
        std::vector<float> knotAt, knotHeight;
        for (size_t i = 0; i < n; ++i) {
            knotAt.push_back(i < segments ? r.distance[pieceStart[i]] : r.distance.back());
            knotHeight.push_back(points[i].y);
        }
        if (r.closed) {
            knotAt.push_back(r.length);
            knotHeight.push_back(points[0].y);
        }
        const std::vector<float> slopes = roadSlopes(knotAt, knotHeight, r.closed);
        r.raised.resize(count);
        for (size_t piece = 0, k = 0; k < count; ++k) {
            while (piece + 2 < knotAt.size() && r.distance[k] >= knotAt[piece + 1]) ++piece;
            const float span = std::max(knotAt[piece + 1] - knotAt[piece], 1e-3f);
            const float t = std::clamp((r.distance[k] - knotAt[piece]) / span, 0.0f, 1.0f), t2 = t * t, t3 = t2 * t;
            const float h = (2 * t3 - 3 * t2 + 1) * knotHeight[piece] + (t3 - 2 * t2 + t) * span * slopes[piece] +
                            (-2 * t3 + 3 * t2) * knotHeight[piece + 1] + (t3 - t2) * span * slopes[piece + 1];
            r.raised[k] = std::max(0.0f, h);
        }
        // Where the road comes over a spot it passed before (not its own neighborhood), the later pass lies on top;
        // ramped in and out over one width, so the surface does not step
        const float total = r.length;
        std::vector<float> over(count, 0.0f);
        const float reach = 2.0f * (r.halfWidth + kRoadCurb);
        for (size_t i = 0; i < count; ++i)
            for (size_t j = 0; j < i; ++j) {
                float apart = r.distance[i] - r.distance[j];
                if (r.closed) apart = std::min(apart, total - apart);
                if (apart < 3.0f * reach) continue; // (its own neighborhood)
                if (std::abs(r.raised[i] - r.raised[j]) > 1.0f) continue; // one above the other: a bridge
                const float dx = r.center[i].x - r.center[j].x, dz = r.center[i].z - r.center[j].z;
                if (dx * dx + dz * dz < reach * reach) {
                    over[i] = 1;
                    break;
                }
            }
        r.lift.assign(count, kLift);
        for (size_t i = 0; i < count; ++i) r.lift[i] += r.raised[i];
        for (size_t i = 0; i < count; ++i) // ramp: the highest share of "over" within one width around it
            for (size_t j = 0; j < count; ++j)
                if (over[j] > 0) {
                    const float d = std::abs(r.distance[i] - r.distance[j]);
                    r.lift[i] = std::max(r.lift[i], r.raised[i] + kLift + kOverLift * std::clamp(1.0f - d / reach, 0.0f, 1.0f));
                }
        out.push_back(std::move(r));
    }
    // Openings of bridges: a raised sample above a sample of a road lying lower (the same rule as the collision,
    // PlayerMovement.cpp resolveRaisedRoads: within that road's width + curb + kRoadUnderpassMargin)
    for (SceneRoad& r : out) {
        r.underpass.assign(r.center.size(), 0);
        for (size_t i = 0; i < r.center.size(); ++i) {
            if (r.raised[i] < kRoadUnderpassDepth) continue;
            const float top = r.center[i].y + r.lift[i];
            for (const SceneRoad& low : out) {
                const float reach = low.halfWidth + kRoadCurb + kRoadUnderpassMargin;
                for (size_t j = 0; j < low.center.size() && !r.underpass[i]; ++j) {
                    if (low.center[j].y + low.lift[j] > top - kRoadUnderpassDepth) continue;
                    const float dx = r.center[i].x - low.center[j].x, dz = r.center[i].z - low.center[j].z;
                    if (dx * dx + dz * dz <= reach * reach) r.underpass[i] = 1;
                }
            }
        }
    }
    return out;
}

std::vector<RoadSegment> Scene::roadSegments(const Terrain& terrain) const {
    std::vector<RoadSegment> out;
    uint16_t number = 0;
    for (const SceneRoad& r : roads(terrain)) {
        const size_t count = r.center.size();
        for (size_t i = 0; i + 1 < count + (r.closed ? 1 : 0); ++i) {
            const Vec3 &a = r.center[i], &b = r.center[(i + 1) % count];
            const size_t j = (i + 1) % count;
            out.push_back({.ax = a.x, .az = a.z, .bx = b.x, .bz = b.z, .halfWidth = r.halfWidth + kRoadCurb, // (curbs too)
                           .ay = a.y + r.lift[i], .by = b.y + r.lift[j], .raisedA = r.raised[i], .raisedB = r.raised[j],
                           .along = r.distance[i], .roadLength = r.length, .road = number, .closed = r.closed});
        }
        ++number;
    }
    return out;
}

std::vector<GrassBare> Scene::grassBare(const Terrain& terrain) const {
    constexpr float kOnGround = 0.5f; // m: the bottom at most this far above the terrain counts as lying on it
    std::vector<GrassBare> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || e.moves || (def->kind != AssetKind::Shape && !e.gridModel() && def->kind != AssetKind::Block)) continue;
        const WorldPlacement p = placement(e, terrain);
        if (p.position.y - groundAt(terrain, p.position.x, p.position.z) > kOnGround) continue;
        const float half = def->kind == AssetKind::Block ? 1.0f : 0.0f; // a block: 2 m in the grid
        out.push_back({p.position.x, p.position.z, (half > 0 ? half : e.bodySize().x * 0.5f) * p.scale,
                       (half > 0 ? half : e.bodySize().z * 0.5f) * p.scale, p.yaw});
    }
    for (const RoadSegment& s : roadSegments(terrain)) { // roads: a rectangle along every piece
        const float dx = s.bx - s.ax, dz = s.bz - s.az, length = std::hypot(dx, dz);
        out.push_back({(s.ax + s.bx) * 0.5f, (s.az + s.bz) * 0.5f, s.halfWidth, length * 0.5f + 0.3f,
                       std::atan2(dx, -dz)});
    }
    return out;
}

std::vector<GrassBare> Scene::treeClearings(const Terrain& terrain) const {
    constexpr float kOnGround = 3.0f; // m: the bottom at most this far above the terrain stands on it (not a bridge)
    constexpr float kMargin = 2.0f;   // m beyond the edge: the crown of a tree beside it does not reach into a wall
    constexpr float kSpot = 2.5f;     // m around something without a size: a structure, a model, a spawn point ...
    std::vector<GrassBare> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def) continue;
        const WorldPlacement p = placement(e, terrain);
        if (p.position.y - groundAt(terrain, p.position.x, p.position.z) > kOnGround) continue;
        switch (def->kind) {
        case AssetKind::ModelFile:
            if (!e.gridModel()) {
                out.push_back({p.position.x, p.position.z, kSpot * std::max(p.scale, 1.0f),
                               kSpot * std::max(p.scale, 1.0f), p.yaw});
                break;
            }
            [[fallthrough]];
        case AssetKind::Shape:
            out.push_back({p.position.x, p.position.z, e.bodySize().x * 0.5f * p.scale + kMargin,
                           e.bodySize().z * 0.5f * p.scale + kMargin, p.yaw});
            break;
        case AssetKind::Block: out.push_back({p.position.x, p.position.z, 1.0f + kMargin, 1.0f + kMargin, p.yaw}); break;
        case AssetKind::Structure:
        case AssetKind::Model:
        case AssetKind::Banner:
        case AssetKind::Crystal:
        case AssetKind::Light:
        case AssetKind::Spawn:
        case AssetKind::EnemySpawn: {
            const float r = kSpot * std::max(p.scale, 1.0f);
            out.push_back({p.position.x, p.position.z, r, r, p.yaw});
            break;
        }
        default: break;
        }
    }
    for (const RoadSegment& s : roadSegments(terrain)) { // a rectangle along every piece of a road, with its curbs
        const float dx = s.bx - s.ax, dz = s.bz - s.az, length = std::hypot(dx, dz);
        out.push_back({(s.ax + s.bx) * 0.5f, (s.az + s.bz) * 0.5f, s.halfWidth + kRoadCurb + kMargin,
                       length * 0.5f + kMargin, std::atan2(dx, -dz)});
    }
    return out;
}

bool SceneVolume::contains(const Vec3& point) const {
    float x = point.x - center.x, z = point.z - center.z;
    rotateYaw(-yaw, x, z); // into the axes of the box
    return std::abs(x) <= half.x && std::abs(z) <= half.z && std::abs(point.y - center.y) <= half.y;
}

std::vector<SceneVolume> Scene::volumes(const Terrain& terrain) const {
    std::vector<SceneVolume> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Volume || out.size() >= (size_t)kMaxVolumes) continue;
        if (e.hidden) { // hidden by the logic: nobody is in it (it keeps its place in the list: one bit per volume)
            out.push_back({e.id, e.name, {0, -1e9f, 0}, {}, 0});
            continue;
        }
        const WorldPlacement p = placement(e, terrain);
        const Vec3 half = e.size * (0.5f * p.scale);
        out.push_back({e.id, e.name, p.position + Vec3{0, half.y, 0}, half, p.yaw});
    }
    return out;
}

std::vector<SceneFog> Scene::fogs(const Terrain& terrain) const {
    std::vector<SceneFog> out;
    for (const SceneEntity& e : entities) {
        const AssetDef* def = findAsset(e.asset);
        if (!def || def->kind != AssetKind::Fog || e.hidden) continue;
        const WorldPlacement p = placement(e, terrain);
        const Vec3 half = e.size * (0.5f * p.scale);
        out.push_back({e.id, p.position + Vec3{0, half.y, 0}, half, p.yaw, e.fogColor & 0xFFFFFF, e.fogDensity});
    }
    return out;
}

std::vector<ScenePickup> Scene::pickups(const Terrain& terrain) const {
    std::vector<ScenePickup> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Pickup && out.size() < (size_t)kMaxPickups)
            out.push_back({e.id, def->sub, placement(e, terrain).position});
    return out;
}

std::vector<LooseSpot> Scene::looseProps(const Terrain& terrain) const {
    std::vector<LooseSpot> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset);
            def && def->kind == AssetKind::Loose && out.size() < (size_t)PropPhysics::kMaxProps && !e.moves &&
            e.solid && !e.fixed) {
            const WorldPlacement p = placement(e, terrain);
            out.push_back({e.id, (LooseKind)def->sub, p.position, p.yaw});
        }
    return out;
}

std::vector<BoxCollider> Scene::solidBoxes(const Terrain& terrain) const {
    std::vector<BoxCollider> out = blocks(terrain, true);
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Loose && e.solid && e.fixed && !e.moves) {
            // (its box upright and along the axes - a crate of 0.8 m, a cone's foot of 0.4 m and 0.7 m high)
            const WorldPlacement p = placement(e, terrain);
            const bool crate = (LooseKind)def->sub == LooseKind::Crate;
            const float half = (crate ? 0.4f : 0.2f) * p.scale, height = (crate ? 0.8f : 0.7f) * p.scale;
            out.push_back({.minX = p.position.x - half, .minZ = p.position.z - half, .maxX = p.position.x + half,
                           .maxZ = p.position.z + half, .bottom = p.position.y, .top = p.position.y + height});
        }
    return out;
}

std::vector<PlacedStructure> Scene::structures(const Terrain& terrain) const {
    std::vector<PlacedStructure> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Structure) {
            const WorldPlacement p = placement(e, terrain);
            out.push_back({e.id, e.templateName, e.name, p.position, p.yaw});
        }
    return out;
}

std::vector<PlacedEnemy> Scene::enemies(const Terrain& terrain) const {
    std::vector<PlacedEnemy> out;
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Enemy) {
            const WorldPlacement p = placement(e, terrain);
            out.push_back({e.id, e.templateName, p.position, p.yaw});
        }
    return out;
}

// --- File ---------------------------------------------------------------------------------------------------------
// scene.txt, one line per entry:
//   scene 1
//   name TEXT
//   terrain custom HALF_EDGE          (heights in heights.bin)
//   terrain seed SEED [NAME...]       (made from the seed and this landscape of the project: Scene::landscape)
//   terrain custom HALF_EDGE flat H   (without heights.bin: height H everywhere – for hand-written or generated
//                                     scenes)
//   terrain custom HALF_EDGE ... none (at the end of a custom terrain line: no ground at all, Scene::noGround)
//   seed SEED                         (custom map: tree models, grass)
//   time HOURS
//   rune PATH                         (rune of the scene in the project: folder/name, logic/Project.h)
//   character PATH, camera PATH       (character and camera of a match on this map: runes of these kinds)
//   view 2d                           (a map in 2D, Scene::flat)
//   editor-view X Y Z YAW PITCH       (where the editor looked when it saved; yaw and pitch in degrees)
//   editor-view-2d X Y PIXELS         (the same on a map in 2D: middle of the view, zoom)
//   backdrop FILE                     (a map in 2D: an image behind the level, up to three lines far to near,
//                                      Scene::backdrops)
//   ground, material, materialtop, groundrow (a map in 2D: its ground of pixels, Scene::ground - world/PixelGround.cpp)
//   object ID PARENT ASSET X Y Z YAW SIZE VARIANT NAME...
//   floating ID                       (object does not stick to the ground: Y is a fixed height,
//                                     SceneEntity::grounded)
//   template ID NAME...               (enemy, structure, marker, plant: name of its template in the project, SceneEntity::templateName)
//   box ID WIDTH HEIGHT DEPTH         (volume and shape: its size in m, SceneEntity::size)
//   shape ID LOOK STEPS C0 C1 C2 C3   (shape: look, steps of stairs, heights of the top face at the corners 0..1)
//   collision-only ID                 (shape without a rendered surface)
//   sky ID                            (camera-relative file model without shadows)
//   ghost ID                          (shape, block or loose object without collision, SceneEntity::solid)
//   fixed ID                          (loose object that stands like a block, SceneEntity::fixed)
//   road ID WIDTH CLOSED              (road: width of its surface in m, 1 = its last point leads back to the first;
//                                     its points are the objects "road.point" below it in the tree, in their order)
//   live ID, usable ID, logic ID PATH (live object: the logic moves it; players can use it; its own rune)
//   hint ID TEXT...                   (what using it does, shown at it: SceneEntity::hint)
//   color ID N                        (editor: color of its row in the list of the objects, SceneEntity::color)
//   grid ID X Y Z PITCH              (model cell counts and cell size in metres)
//   model ID FILE...                  (a model file of the project, SceneEntity::model)
//   picture ID FILE...                (a map in 2D: an image of the project it is drawn as, SceneEntity::picture)
std::string Scene::text() const {
    std::ostringstream out;
    out << "scene 1\n";
    out << "name " << name << "\n";
    if (terrainMode == TerrainMode::Custom && grid) {
        out << std::format("terrain custom {}{}\n", grid->halfSize, noGround ? " none" : "");
        out << std::format("seed {}\n", seed);
    } else {
        out << std::format("terrain seed {}{}{}\n", seed, landscape.empty() ? "" : " ", landscape);
    }
    out << std::format("time {}\n", hours);
    if (atmosphere) {
        const auto& a = *atmosphere;
        out << std::format("atmosphere {} {} {} {} {} {} {} {} {} {} {} {}\n", a.cover, a.driftX, a.driftZ,
                           a.horizon.x, a.horizon.y, a.horizon.z, a.zenith.x, a.zenith.y, a.zenith.z,
                           a.scattering.x, a.scattering.y, a.scattering.z);
    }
    if (!rune.empty()) out << "rune " << rune << "\n";
    if (!character.empty()) out << "character " << character << "\n";
    if (!camera.empty()) out << "camera " << camera << "\n";
    if (flat) out << "view 2d\n";
    if (editorView)
        out << std::format("editor-view {:.2f} {:.2f} {:.2f} {:.1f} {:.1f}\n", editorView->x, editorView->y, editorView->z,
                           editorView->yaw * 180.0f / kPi, editorView->pitch * 180.0f / kPi);
    if (editorFlatView)
        out << std::format("editor-view-2d {:.2f} {:.2f} {:.2f}\n", editorFlatView->x, editorFlatView->y, editorFlatView->z);
    for (const std::string& backdrop : backdrops)
        if (!backdrop.empty()) out << "backdrop " << backdrop << "\n";
    if (!air.isDefault())
        out << std::format("air {} {} {} {:06X} {:06X} {} {}\n", air.haze, air.top, air.bottom, air.tint, air.voidColor,
                           air.sky, air.sun);
    ground.write(out);
    for (const SceneEntity& e : entities)
        out << std::format("object {} {} {} {} {} {} {} {} {} {}\n", e.id, e.parent, e.asset, e.position.x,
                           e.position.y, e.position.z, e.yaw, e.scale, e.variant, e.name);
    for (const SceneEntity& e : entities)
        if (!e.grounded) out << std::format("floating {}\n", e.id);
    for (const SceneEntity& e : entities)
        if (e.hasSize()) out << std::format("box {} {} {} {}\n", e.id, e.size.x, e.size.y, e.size.z);
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Shape)
            out << std::format("shape {} {} {} {} {} {} {}\n", e.id, (int)e.look, e.steps, e.corners[0], e.corners[1],
                               e.corners[2], e.corners[3]);
    for (const SceneEntity& e : entities)
        if (!e.material.empty()) out << std::format("surface {} {}\n", e.id, e.material);
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Road)
            out << std::format("road {} {} {}\n", e.id, e.roadWidth, e.roadClosed ? 1 : 0);
    for (const SceneEntity& e : entities) {
        if (e.collisionOnly) out << std::format("collision-only {}\n", e.id);
        if (e.sky) out << std::format("sky {}\n", e.id);
        if (!e.solid) out << std::format("ghost {}\n", e.id);
    }
    for (const SceneEntity& e : entities)
        if (e.fixed) out << std::format("fixed {}\n", e.id);
    for (const SceneEntity& e : entities) {
        if (e.live || !e.rune.empty()) out << std::format("live {}\n", e.id);
        if (e.usable) out << std::format("usable {}\n", e.id);
        if (!e.rune.empty()) out << std::format("logic {} {}\n", e.id, e.rune);
        if (e.usable && !e.hint.empty()) out << std::format("hint {} {}\n", e.id, e.hint);
    }
    for (const SceneEntity& e : entities)
        if (!e.templateName.empty()) out << std::format("template {} {}\n", e.id, e.templateName);
    for (const SceneEntity& e : entities)
        if (e.color != 0) out << std::format("color {} {}\n", e.id, (int)e.color);
    for (const SceneEntity& e : entities)
        if (!e.model.empty()) out << std::format("model {} {}\n", e.id, e.model);
    for (const SceneEntity& e : entities)
        if (e.gridModel()) out << std::format("grid {} {} {} {} {}\n", e.id, e.grid.cells[0], e.grid.cells[1],
                                             e.grid.cells[2], e.grid.pitch);
    for (const SceneEntity& e : entities)
        if (!e.picture.empty()) out << std::format("picture {} {}\n", e.id, e.picture);
    for (const SceneEntity& e : entities)
        if (e.glow > 0 || e.glowColor != 0xFFA850) out << std::format("glow {} {} {:06X}\n", e.id, e.glow, e.glowColor & 0xFFFFFF);
    for (const SceneEntity& e : entities)
        if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Fog)
            out << std::format("fog {} {:06X} {}\n", e.id, e.fogColor & 0xFFFFFF, e.fogDensity);
    for (const SceneEntity& e : entities)
        if (!e.prefab.empty()) out << std::format("prefab {} {} {}\n", e.id, e.prefabStamp, e.prefab);
    return out.str();
}

std::string Scene::textWithoutHeights() const {
    Scene copy = *this;
    copy.noGround = true;
    return copy.text();
}

std::vector<std::string> Scene::modelFiles() const {
    std::vector<std::string> files;
    for (const SceneEntity& e : entities)
        if (!e.model.empty() && std::find(files.begin(), files.end(), e.model) == files.end()) files.push_back(e.model);
    return files;
}

std::vector<std::string> Scene::materialNames() const {
    std::vector<std::string> names;
    for (const SceneEntity& e : entities)
        if (!e.material.empty() && !e.collisionOnly && std::find(names.begin(), names.end(), e.material) == names.end())
            names.push_back(e.material);
    return names;
}

std::span<const uint8_t> Scene::heightBytes() const {
    if (terrainMode != TerrainMode::Custom || !grid) return {};
    return {reinterpret_cast<const uint8_t*>(grid->heights.data()), grid->heights.size() * sizeof(float)};
}

bool Scene::save(const fs::path& dir, std::string& error) const {
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto writeAtomic = [&](const fs::path& path, const char* data, size_t size) {
        fs::path tmp = path;
        tmp += ".tmp";
        {
            std::ofstream file(tmp, std::ios::binary | std::ios::trunc);
            file.write(data, (std::streamsize)size);
            if (!file) {
                error = std::format("Cannot write {}", utf8Of(tmp));
                return false;
            }
        }
        fs::rename(tmp, path, ec); // replaces the old file in one step
        if (ec) error = std::format("Cannot replace {}: {}", utf8Of(path), ec.message());
        return !ec;
    };
    const std::span<const uint8_t> heights = heightBytes();
    if (!heights.empty() && !writeAtomic(dir / "heights.bin", reinterpret_cast<const char*>(heights.data()), heights.size()))
        return false;
    const std::string content = text();
    return writeAtomic(dir / "scene.txt", content.data(), content.size());
}

std::optional<Scene> Scene::load(const fs::path& dir, std::string& error) {
    auto readAll = [](const fs::path& path, std::string& out) {
        std::ifstream in(path, std::ios::binary);
        if (!in) return false;
        std::ostringstream bytes;
        bytes << in.rdbuf();
        out = bytes.str();
        return true;
    };
    std::string content, heights;
    if (!readAll(dir / "scene.txt", content)) {
        error = std::format("{} is missing", utf8Of(dir / "scene.txt"));
        return std::nullopt;
    }
    readAll(dir / "heights.bin", heights); // missing in seed mode
    std::optional<Scene> scene =
        parse(content, {reinterpret_cast<const uint8_t*>(heights.data()), heights.size()}, error);
    if (!scene && !error.empty()) error = std::format("{}: {}", utf8Of(dir), error);
    return scene;
}

std::optional<Scene> Scene::parse(std::string_view text, std::span<const uint8_t> heights, std::string& error) {
    std::istringstream in{std::string(text)};
    Scene s;
    float halfSize = -1, flatHeight = 0;
    bool flat = false; // "flat": the map gets by without height data
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        if (key == "name") {
            std::getline(ls >> std::ws, s.name);
        } else if (key == "terrain") {
            std::string mode;
            ls >> mode;
            if (mode == "custom") {
                s.terrainMode = TerrainMode::Custom;
                ls >> halfSize;
                for (std::string word; ls >> word;) {
                    if (word == "flat") {
                        flat = true;
                        ls >> flatHeight;
                    } else if (word == "none" || word == "hidden") { // ("hidden": its first name, a few hours old)
                        s.noGround = true;
                    }
                }
            } else {
                s.terrainMode = TerrainMode::Seed;
                ls >> s.seed;
                std::getline(ls >> std::ws, s.landscape);
                // (older files: numbers of the mountains, lakes ... - the landscape of the project says them now)
                if (s.landscape.find_first_not_of("0123456789 .-\r") == std::string::npos) s.landscape.clear();
            }
        } else if (key == "seed") {
            ls >> s.seed;
        } else if (key == "time") {
            ls >> s.hours;
        } else if (key == "atmosphere") {
            SceneAtmosphere a;
            auto color = [&](Vec3& c) {
                return (ls >> c.x >> c.y >> c.z) && std::isfinite(c.x + c.y + c.z) &&
                       std::min({c.x, c.y, c.z}) >= 0 && std::max({c.x, c.y, c.z}) <= 64;
            };
            if ((ls >> a.cover >> a.driftX >> a.driftZ) && a.cover >= 0 && a.cover <= 1 &&
                std::abs(a.driftX) <= 200 && std::abs(a.driftZ) <= 200 &&
                color(a.horizon) && color(a.zenith) && color(a.scattering))
                s.atmosphere = a;
        } else if (key == "rune") {
            std::getline(ls >> std::ws, s.rune);
        } else if (key == "character") {
            std::getline(ls >> std::ws, s.character);
        } else if (key == "camera") {
            std::getline(ls >> std::ws, s.camera);
        } else if (key == "editor-view") {
            EditorView v;
            if (ls >> v.x >> v.y >> v.z >> v.yaw >> v.pitch && std::isfinite(v.x + v.y + v.z + v.yaw + v.pitch)) {
                v.yaw *= kPi / 180.0f;
                v.pitch = std::clamp(v.pitch * kPi / 180.0f, -1.55f, 1.55f);
                s.editorView = v;
            }
        } else if (key == "editor-view-2d") {
            EditorView v;
            if (ls >> v.x >> v.y >> v.z && std::isfinite(v.x + v.y + v.z) && v.z > 0) s.editorFlatView = v;
        } else if (key == "view") {
            std::string view;
            ls >> view;
            s.flat = view == "2d";
        } else if (key == "object") {
            SceneEntity e;
            ls >> e.id >> e.parent >> e.asset >> e.position.x >> e.position.y >> e.position.z >> e.yaw >> e.scale >>
                e.variant;
            std::getline(ls >> std::ws, e.name);
            if (ls.fail() && e.name.empty()) e.name = e.asset;
            // An older scene: building pieces were assets of the engine. They are structures of templates of the
            // project now – the first one with that look
            static const std::pair<const char*, const char*> kOldPieces[] = {
                {"piece.floor", "floor"},       {"piece.woodwall", "wood_wall"}, {"piece.stonewall", "stone_wall"},
                {"piece.door", "door"},         {"piece.palisade", "palisade"},  {"piece.workbench", "workbench"}};
            for (const auto& [asset, look] : kOldPieces)
                if (e.asset == asset) {
                    e.asset = "structure";
                    e.templateName = std::string("look:") + look;
                }
            // ... and so were four kinds of gathering spots
            static const std::pair<const char*, const char*> kOldSpots[] = {
                {"gather.branch", "branches"}, {"gather.stone", "stones"}, {"gather.rock", "rock"}, {"gather.ore", "ore_vein"}};
            for (const auto& [asset, look] : kOldSpots)
                if (e.asset == asset) {
                    e.asset = "gather";
                    e.templateName = std::string("look:") + look;
                }
            // ... and four species of trees ("tree.NAME"): plants of the template of that name
            if (e.asset.starts_with("tree.")) {
                e.templateName = e.asset.substr(5);
                e.asset = "plant";
            }
            if (e.id != 0 && !s.find(e.id)) s.entities.push_back(e);
        } else if (key == "floating") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) e->grounded = false;
        } else if (key == "template") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) std::getline(ls >> std::ws, e->templateName);
        } else if (key == "shape") {
            uint32_t id = 0;
            int look = 0, steps = 8;
            float c[4] = {1, 1, 1, 1};
            ls >> id >> look >> steps >> c[0] >> c[1] >> c[2] >> c[3];
            if (SceneEntity* e = s.find(id); e && !ls.fail()) {
                e->look = (uint8_t)std::clamp(look, 0, (int)ShapeLook::Count - 1);
                e->steps = std::clamp(steps, kMinSteps, kMaxSteps);
                for (int i = 0; i < 4; ++i) e->corners[i] = std::isfinite(c[i]) ? std::clamp(c[i], 0.0f, 1.0f) : 1.0f;
            }
        } else if (key == "surface") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) std::getline(ls >> std::ws, e->material);
        } else if (key == "grid") {
            uint32_t id = 0;
            ModelGrid grid;
            auto& [x, y, z] = grid.cells;
            if (ls >> id >> x >> y >> z >> grid.pitch && grid.pitch > 0 && grid.pitch <= 100 &&
                std::min({x, y, z}) >= 1 && std::max({x, y, z}) <= 32)
                if (SceneEntity* e = s.find(id)) e->grid = grid;
        } else if (key == "model") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) std::getline(ls >> std::ws, e->model);
        } else if (key == "picture") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) std::getline(ls >> std::ws, e->picture);
        } else if (key == "glow") { // glow ID REACH RRGGBB: the light an object of a map in 2D gives
            uint32_t id = 0;
            float reach = 0;
            std::string color;
            ls >> id >> reach >> color;
            if (SceneEntity* e = s.find(id); e && std::isfinite(reach)) {
                e->glow = std::clamp(reach, 0.0f, kMaxGlow);
                if (color.size() == 6) e->glowColor = (uint32_t)std::strtoul(color.c_str(), nullptr, 16);
            }
        } else if (key == "fog") { // fog ID RRGGBB DENSITY: colour and thickness of a box of mist
            uint32_t id = 0;
            std::string color;
            float density = 6.0f;
            ls >> id >> color >> density;
            if (SceneEntity* e = s.find(id); e && color.size() == 6) {
                e->fogColor = (uint32_t)std::strtoul(color.c_str(), nullptr, 16);
                if (std::isfinite(density)) e->fogDensity = std::clamp(density, 0.0f, kMaxFogDensity);
            }
        } else if (key == "air") {
            std::string tint, voidColor;
            FlatAir a;
            if (ls >> a.haze >> a.top >> a.bottom >> tint >> voidColor >> a.sky >> a.sun) {
                a.tint = (uint32_t)std::strtoul(tint.c_str(), nullptr, 16);
                a.voidColor = (uint32_t)std::strtoul(voidColor.c_str(), nullptr, 16);
                a.clamp();
                s.air = a;
            }
        } else if (key == "backdrop") {
            std::string file;
            std::getline(ls >> std::ws, file);
            if (!file.empty() && s.backdrops.size() < kMaxBackdrops) s.backdrops.push_back(file);
        } else if (s.ground.readLine(key, ls)) {
            // (the ground of pixels: ground, material, groundrow)
        } else if (key == "prefab") { // prefab ID STAMP PATH: the object is an instance of this prefab of the project
            uint32_t id = 0, stamp = 0;
            ls >> id >> stamp;
            if (SceneEntity* e = s.find(id); e && !ls.fail()) {
                std::getline(ls >> std::ws, e->prefab);
                e->prefabStamp = stamp;
            }
        } else if (key == "color") {
            uint32_t id = 0;
            int color = 0;
            ls >> id >> color;
            if (SceneEntity* e = s.find(id)) e->color = (uint8_t)std::clamp(color, 0, kEntityColors);
        } else if (key == "road") {
            uint32_t id = 0;
            float width = 10;
            int closed = 0;
            ls >> id >> width >> closed;
            if (SceneEntity* e = s.find(id); e && !ls.fail()) {
                e->roadWidth = std::isfinite(width) ? std::clamp(width, 1.0f, 60.0f) : 10.0f;
                e->roadClosed = closed != 0;
            }
        } else if (key == "collision-only" || key == "sky") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) {
                if (key == "sky") e->sky = true;
                else e->collisionOnly = true;
            }
        } else if (key == "ghost") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) e->solid = false;
        } else if (key == "fixed") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) e->fixed = true;
        } else if (key == "live" || key == "usable") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) (key == "live" ? e->live : e->usable) = true;
        } else if (key == "hint") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) std::getline(ls >> std::ws, e->hint);
        } else if (key == "logic") {
            uint32_t id = 0;
            ls >> id;
            if (SceneEntity* e = s.find(id)) {
                std::getline(ls >> std::ws, e->rune);
                e->live = true;
            }
        } else if (key == "box") {
            uint32_t id = 0;
            Vec3 size;
            ls >> id >> size.x >> size.y >> size.z;
            if (SceneEntity* e = s.find(id); e && !ls.fail())
                e->size = {std::clamp(size.x, 0.1f, 4000.0f), std::clamp(size.y, 0.1f, 4000.0f),
                           std::clamp(size.z, 0.1f, 4000.0f)};
        }
    }
    if (s.terrainMode == TerrainMode::Custom) {
        s.grid = std::make_shared<HeightGrid>();
        s.grid->reset(halfSize > 0 ? halfSize : 256.0f, flat && std::isfinite(flatHeight) ? flatHeight : 0.0f);
        const size_t bytes = s.grid->heights.size() * sizeof(float);
        if (heights.size() < bytes && !flat && !s.noGround) { // (without a ground no heights are needed)
            error = "heights.bin is missing or too short (does not fit the map size)";
            return std::nullopt;
        }
        if (heights.size() >= bytes) std::memcpy(s.grid->heights.data(), heights.data(), bytes);
        for (float& h : s.grid->heights) // broken file or transfer: no NaN into the terrain
            if (!std::isfinite(h)) h = 0.0f;
    }
    return s;
}

fs::path scenesDir() { return userDataDir() / "scenes"; }
fs::path scenesDirOf(std::string_view project) { return projectDirFor(project) / "scenes"; }

namespace {
void addScenesIn(const fs::path& dir, std::vector<std::string>& names) {
    std::error_code ec;
    for (const fs::directory_entry& d : fs::directory_iterator(dir, ec)) {
        const std::string name = utf8Of(d.path().filename());
        if (d.is_directory() && fs::exists(d.path() / "scene.txt") && std::find(names.begin(), names.end(), name) == names.end())
            names.push_back(name);
    }
}

std::string safeSceneName(std::string_view name) {
    std::string safe;
    for (char c : name) safe += std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20 ? '_' : c;
    if (safe.empty() || safe == "." || safe == "..") safe = "Scene";
    return safe;
}
} // namespace

std::vector<std::string> listScenes(std::string_view project, std::string_view map) {
    std::vector<std::string> names;
    if (!project.empty()) addScenesIn(scenesDirOf(project), names);
    addScenesIn(scenesDir(), names);
    // The built-in examples belong to their projects: only the maps of the example whose map the project plays
    // (Pixelsprung has two levels), none for any other project - an empty one is offered no scene of an example
    const std::vector<std::vector<std::string_view>> examples = {
        {kBuiltinSideLevelName}, {kBuiltinRunesMapName}, {kBuiltinRaceMapName}, {kBuiltinPixelMapName, kBuiltinCaveMapName},
        {kBuiltinFunkstilleMapName}};
    for (const std::vector<std::string_view>& maps : examples) {
        if (map.empty() || std::find(maps.begin(), maps.end(), map) == maps.end()) continue;
        for (std::string_view builtin : maps)
            if (std::find(names.begin(), names.end(), builtin) == names.end()) names.emplace_back(builtin);
    }
    std::sort(names.begin(), names.end());
    return names;
}

namespace {
std::mutex           sceneInMemoryMutex;
std::optional<Scene> sceneInMemory; // setSceneInMemory
} // namespace

void setSceneInMemory(std::optional<Scene> scene) {
    if (scene && scene->grid) scene->grid = std::make_shared<HeightGrid>(*scene->grid); // (a copy of the heights)
    const std::lock_guard lock(sceneInMemoryMutex);
    sceneInMemory = std::move(scene);
}

namespace {
bool isThing(const SceneEntity& e, std::string_view what) {
    return !e.hidden && !what.empty() && (e.templateName.empty() ? e.name == what : e.templateName == what || e.name == what);
}
} // namespace

int countSceneThings(const Scene& scene, std::string_view what) {
    return (int)std::ranges::count_if(scene.entities, [&](const SceneEntity& e) { return isThing(e, what); });
}

SceneThing sceneThing(const Scene& scene, const Terrain& terrain, std::string_view what, int place) {
    if (place < 1) return {};
    for (const uint32_t id : scene.treeOrder()) {
        const SceneEntity* e = scene.find(id);
        if (!e || !isThing(*e, what) || --place > 0) continue;
        const WorldPlacement p = scene.placement(*e, terrain);
        SceneThing           thing{.found = true, .position = p.position, .left = std::sin(p.yaw) < 0};
        if (e->hasSize()) thing.width = e->size.x * p.scale, thing.height = e->size.y * p.scale;
        return thing;
    }
    return {};
}

void askScene(LogicFn fn, const Scene* scene, const Terrain& terrain, std::string_view what, const double* in, double* out) {
    if (fn == LogicFn::SceneCount) {
        out[0] = scene ? countSceneThings(*scene, what) : 0;
    } else if (fn == LogicFn::SceneObject) {
        const SceneThing thing = scene && in[2] >= 1 && in[2] < 1e6 ? sceneThing(*scene, terrain, what, (int)in[2]) : SceneThing{};
        out[0] = thing.found;
        out[1] = thing.position.x, out[2] = thing.position.y, out[3] = thing.position.z;
        out[4] = thing.width, out[5] = thing.height, out[6] = thing.left;
    } else if (fn == LogicFn::SceneGround) {
        out[0] = scene && !scene->ground.empty();
        for (int i = 1; i < 5; ++i) out[i] = 0;
        if (out[0] == 0) return;
        out[1] = scene->ground.left, out[2] = scene->ground.bottom;
        out[3] = scene->ground.right() - scene->ground.left, out[4] = scene->ground.top() - scene->ground.bottom;
    }
}

std::optional<Scene> loadSceneNamed(std::string_view name, std::string& error, std::string_view project) {
    {
        const std::lock_guard lock(sceneInMemoryMutex);
        if (sceneInMemory && sceneInMemory->name == name) return sceneInMemory;
    }
    std::error_code ec;
    const std::string safe = safeSceneName(name);
    // The project's own, then the shared one
    if (!project.empty() && fs::exists(scenesDirOf(project) / pathOf(safe) / "scene.txt", ec))
        return Scene::load(scenesDirOf(project) / pathOf(safe), error);
    if (fs::exists(scenesDir() / pathOf(safe) / "scene.txt", ec)) return Scene::load(scenesDir() / pathOf(safe), error);
    // The built-in examples (without the terminating null; a flat map needs no height data)
    if (name == kBuiltinSideLevelName) return Scene::parse({(const char*)kBuiltinSideLevel, sizeof(kBuiltinSideLevel) - 1}, {}, error);
    if (name == kBuiltinRunesMapName) return Scene::parse({(const char*)kBuiltinRunesMap, sizeof(kBuiltinRunesMap) - 1}, {}, error);
    if (name == kBuiltinRaceMapName) return Scene::parse({(const char*)kBuiltinRaceMap, sizeof(kBuiltinRaceMap) - 1}, {}, error);
    if (name == kBuiltinPixelMapName) return Scene::parse({(const char*)kBuiltinPixelMap, sizeof(kBuiltinPixelMap) - 1}, {}, error);
    if (name == kBuiltinCaveMapName) return Scene::parse({(const char*)kBuiltinCaveMap, sizeof(kBuiltinCaveMap) - 1}, {}, error);
    if (name == kBuiltinFunkstilleMapName)
        return Scene::parse({(const char*)kBuiltinFunkstilleMap, sizeof(kBuiltinFunkstilleMap) - 1}, {}, error);
    // Named without its project: the first project folder that has a scene of this name (also one whose project
    // itself was never saved – the editor saves the scene of a built-in example there)
    std::vector<fs::path> folders;
    for (const fs::directory_entry& d : fs::directory_iterator(projectsDir(), ec))
        if (d.is_directory()) folders.push_back(d.path());
    std::sort(folders.begin(), folders.end());
    for (const AddedProject& added : addedProjects()) folders.push_back(added.dir);
    for (const fs::path& folder : folders)
        if (fs::exists(folder / "scenes" / pathOf(safe) / "scene.txt", ec)) return Scene::load(folder / "scenes" / pathOf(safe), error);
    return Scene::load(scenesDir() / pathOf(safe), error); // (says that it is missing)
}

fs::path sceneDirFor(std::string_view name, std::string_view project) {
    return (project.empty() ? scenesDir() : scenesDirOf(project)) / pathOf(safeSceneName(name));
}
