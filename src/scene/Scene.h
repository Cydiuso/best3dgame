#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "models/ModelGrid.h"
#include "math/Math.h"
#include "renderer/ModelData.h" // ModelId
#include "rules/Structure.h"
#include "rules/Resources.h"
#include "world/Grass.h"
#include "world/HeightGrid.h"
#include "world/PixelGround.h"
#include "world/PropPhysics.h" // LooseSpot
#include "world/Trees.h"
#include "world/WorldSettings.h"

class World;
struct MapPlaces;

// Scene (map) as in Unreal/Unity: the terrain and the hand-placed objects in it – shared code, so editor, game and
// server read the same file.
//
// Terrain in two modes:
// - Custom map: height grid (HeightGrid), shaped with the brush in the editor, without water and without plants from
// the seed.
// - Seed mode: made from a seed and a landscape of the project (a template of the base type "landscape": mountains,
// water, plants) – the objects come on top.
//
// Objects form a tree (scene tree): each has a parent (0 = top level). Position x/z and rotation are relative to the
// parent (moving/rotating a group takes the children along); the height is a distance above the ground at the object's
// own spot – so objects stay on the terrain even if you reshape it underneath – plus the heights of its parents that
// stick to the ground too (lifting a group lifts everything in it). Whoever does not stick to the ground
// (SceneEntity::grounded) has a fixed height above the parent (free in the air).
//
// File: one folder per scene (userDataDir()/scenes/NAME) with scene.txt (text, one line per entry, see Scene.cpp) and
// for a custom map heights.bin (heights as float, little endian).
//
// Map of a match: a project (logic/Project.h, Project::map) names a scene as its map. The server builds the world from
// it (makeWorld) and reads what the scene prescribes for the match: spawn points, enemy spawn points (places), structures
// (structures: also the walls and floors a map starts with) and gathering spots (resources). The clients get the scene from the server when
// connecting (net/Content.h) and build the same world – the order of trees and gathering spots must therefore be the
// same everywhere.
// What an object is (determines how it is drawn and used in the game)
// Resource: gathering spot of a template of the project (rules/Resources.h; templateName – older scenes had four
// kinds as assets of the engine, "gather.*": they load with the template "look:KEY" = the first of the project with
// that look); EnemySpawn: enemy spawn point of a match
// (waves set out from there; invisible in the game, a marker in the editor); Enemy: enemy from a
// template of the project (logic/Project.h, SceneEntity::templateName) – in the match the server places it as a guard
// at this spot (rules/Match.h); Tree: a plant of a template of the project (world/Plants.h); Structure: a thing with health from a template of the project of the base type
// "structure" (rules/Structure.h; templateName, and the rules know it by the name of the object) – in the match the
// server places it; one whose template stands in the grid snaps into it (older scenes had building pieces as assets
// of the engine, "piece.*": they load as structures with the template "look:KEY" = the first of the project with that
// look); Crystal: only a model (above a stone base), what enemies attack is a structure;
// Block: solid cube in the grid (sceneBlock) – ground and platforms of a level in the
// side view play style (rules/SideScroller.h), sub = look; Pickup: collectible (sub = type), disappears on touch and
// reports it to the logic
// Volume: invisible box (SceneEntity::size) the logic of the project asks about by the name of the object – "player
// enters the volume" (logic/LogicNodes.h; the server watches them, SceneVolume)
// Shape: simple solid body of any size (sub = ShapeKind; SceneEntity::size, look, corners, steps, solid) – for
// building levels without models, like the blockout brushes of other editors; collision for players
// (rules/PlayerMovement.h ShapeCollider, Scene::shapes)
// ModelFile: a model file of the project (SceneEntity::model names it, folder "models" of the project, glTF binary) –
// decorative unless configured with a grid, which supplies a solid box by default
// Fog: a box of mist (SceneEntity::size, fogColor, fogDensity), thick at its bottom and thinning upwards - an abyss
// whose end nobody sees, a misty valley; only to look at (the renderer draws it, rules and collision ignore it)
enum class AssetKind : uint8_t {
    Group, Tree, Light, Spawn, Resource, Banner, Crystal, EnemySpawn, Enemy, Block, Pickup, Volume, Shape, ModelFile,
    Road,      // a road along a spline through its points (SceneRoad)
    RoadPoint, // a point of the road it lies under in the tree (not in the asset browser: "Add point" at the road)
    Loose,     // a loose object vehicles and figures shove away (sub = LooseKind; world/PropPhysics.h)
    Structure, // a structure of a template of the project (rules/Structure.h)
    Fog,       // a box of mist (SceneFog)
    Marker,    // a thing of a template of the project's own type (BaseTypeDef::placed; SceneEntity::templateName, size):
               // the engine only keeps where it is, the rules ask for it ("Object of a scene") and do what they like
};

// Kinds of shapes (AssetDef::sub). A wedge is a box whose two front corners lie at the bottom (SceneEntity::corners):
// the same body – every box can be slanted by its corners
enum class ShapeKind : uint8_t { Box, Wedge, Stairs, Sphere };
// Looks of a shape (SceneEntity::look)
enum class ShapeLook : uint8_t { Stone, Wood, Grass, Sand, Metal, Plaster, Brick, Asphalt, RedPaint, Count };
constexpr int kMinSteps = 2, kMaxSteps = 40; // stairs

// Entry in the asset browser
struct AssetDef {
    const char* key;      // in the file, e.g. "shape.box"
    const char* name;     // displayed
    const char* category; // tab in the asset browser
    AssetKind   kind;
    uint8_t     sub = 0; // type within kind (ResourceKind, ShapeKind ...)
};
std::span<const AssetDef> assetCatalog();
const AssetDef*           findAsset(std::string_view key);

struct SceneEntity {
    uint32_t    id = 0;     // fixed, > 0
    uint32_t    parent = 0; // 0 = top level
    std::string name;
    std::string asset;      // AssetDef::key
    Vec3        position;   // x, z relative to the parent; y see grounded (m)
    bool        grounded = true; // y = height above the ground (follows the terrain; grounded parents lift it by their
                                 // height); otherwise a fixed height above the parent (top level: above y = 0)
    float       yaw = 0;    // degrees about the vertical axis, relative to the parent
    float       scale = 1;
    float       variant = 0.5f; // 0..1: which of the shapes of its species a plant has, color of a light ...
    // Editor: color of its row in the list of the objects (0 = none, 1..kEntityColors) – to tell things apart at a
    // glance; means nothing in the game
    uint8_t     color = 0;
    // AssetKind::Enemy, Structure, Resource, Marker and Tree (a plant): name of the template in the project (empty or unknown = the first one of that
    // base type). The scene only names it – values and look come from the project that uses the scene as its map
    std::string templateName;
    // AssetKind::ModelFile: name of the model file in the folder "models" of the project (as the templates name theirs)
    std::string model;
    ModelGrid grid;
    bool gridModel() const { return grid.pitch > 0 && asset == "model.file"; }
    Vec3 bodySize() const { return gridModel() ? grid.size() : size; }
    // Instance of a prefab (scene/Prefabs.h): the path of the prefab in the project – what lies below this object are
    // its objects – and the stamp of the state of the prefab they are (another one: syncPrefabs fills them anew)
    std::string prefab;
    uint32_t    prefabStamp = 0;
    // AssetKind::Volume, Marker and Shape: width (x), height and depth (z) of the box in m, times scale. It stands on its foot
    // point (sphere: diameter = width, all three the same)
    Vec3        size{4.0f, 3.0f, 4.0f};
    // Shapes and blocks: collision for players (off: only to look at, you walk through). Loose objects: off = a
    // decoration (no physics, nobody touches it); on and fixed = it stands like a block (a wall from the side, you stand
    // on it, nothing moves it); on and not fixed = a physics object figures shove (and stand on, on a map in 2D)
    bool        solid = true;
    bool        collisionOnly = false; // shape: keep the collider, omit the visible surface
    bool        sky = false; // file model centered on the camera
    bool        fixed = false;
    // Shapes: look (ShapeLook), number of steps (stairs) and the height of the top face at its corners as a share of the
    // height 0..1 – corners (-x,-z), (+x,-z), (+x,+z), (-x,+z), local -z = front (a wedge: 0 0 1 1)
    uint8_t     look = 0;
    int         steps = 8;
    float       corners[4] = {1, 1, 1, 1};
    // Shapes: the material of the project it is covered with (name of a template of the base type "material",
    // logic/Project.h MaterialDef; file line "surface ID NAME") instead of its look. Empty or unknown = the look
    std::string material;
    // Road: width of the driving surface in m (curbs come on top) and whether its last point leads back to the first
    float       roadWidth = 10.0f;
    bool        roadClosed = false;
    // Live object: the logic of the match can move, turn, hide and show it (with everything below it in the tree) –
    // a door, a lift, a platform, a trap (scene/LiveObjects.h). usable: players can press "use" (E) at it. rune: path
    // of a logic rune of the project that belongs to this object alone (its own program and variables; "this object" in
    // its nodes); naming one makes the object live
    bool        live = false;
    bool        usable = false;
    std::string rune;
    // What the key "use" does at it, shown to the player who stands at it ("Inspect breaker box": "E: Inspect breaker
    // box"; file line "hint ID TEXT"). Content of the scene, not translated. Empty = "use"
    std::string hint;
    // A map in 2D (Scene::flat): the image of the project (folder "images", PNG or pixel picture .pix) it is drawn as
    // instead of its built-in look (game/FlatView.h) - its bottom middle at the foot point, mirrored when it faces left
    // (yaw). Empty = the built-in look; a kind without one (a model, a shape, a tree ...) shows only with a picture
    std::string picture;
    // A point light, a lamp model or an object in 2D: the light it gives - reach in m (0 = none) and colour 0xRRGGBB (a lantern, a glowing crystal). It
    // shines from three quarters of the height of its picture; a torch of the scene (AssetKind::Light) from its flame
    // (the editor places one with kTorchGlow). What a map in 2D draws where it stands: not pickups, enemies and crates
    // of the physics (they move or go)
    float       glow = 0;
    uint32_t    glowColor = 0xFFA850;
    // Fog: its colour 0xRRGGBB and how thick it is - the optical depth straight down through the whole box (6: 99.8 %
    // covered; at its bottom it is always solid, so the end of a pit never shows). File line "fog ID RRGGBB DENSITY"
    uint32_t    fogColor = 0x1C1A22;
    float       fogDensity = 6.0f;
    // Only while a match runs (not in the file): the object or one above it is live (LiveObjects::load) – its
    // colliders and picture are then rebuilt as it moves, the fixed parts of the scene leave it out; hidden by the logic
    bool        moves = false;
    bool        hidden = false;
    bool        hasSize() const; // volume or shape: the editor offers handles at its sides and corners
};

constexpr int kEntityColors = 8; // SceneEntity::color
constexpr float kMaxGlow = 16.0f;  // m: SceneEntity::glow
constexpr float kTorchGlow = 6.0f; // m: the light of a torch the editor places on a map in 2D

// Blocks: cubes with kBlockSize edges in the grid (x in steps of kBlockSize, bottom edge in steps of 1 m), kBlockDepth
// deep across the play plane – seen from the side this gives a closed wall
constexpr float kBlockSize = 2.0f;  // m
constexpr float kBlockDepth = 4.0f; // m
constexpr int   kMaxPickups = 32;   // pickups per map (bitmask in the network, MatchState::pickupsTaken)

// Pickup on the map
struct ScenePickup {
    uint32_t entity = 0;
    uint8_t  kind = 0;  // AssetDef::sub
    Vec3     position;  // foot point (it floats a little above it)
};

// A volume of the map in the world: a box, rotated about the vertical axis
constexpr int kMaxVolumes = 64; // per map (the server keeps one bit per player and volume)
struct SceneVolume {
    uint32_t    entity = 0;
    std::string name;      // name of the object: the logic names the volume by it
    Vec3        center;    // m
    Vec3        half;      // half width, height, depth along its own axes
    float       yaw = 0;   // radians
    bool contains(const Vec3& point) const;
};

// A box of mist of the map in the world (AssetKind::Fog), rotated about the vertical axis
struct SceneFog {
    uint32_t entity = 0;
    Vec3     center;           // m
    Vec3     half;             // half width, height, depth along its own axes
    float    yaw = 0;          // radians
    uint32_t color = 0;        // 0xRRGGBB
    float    density = 6.0f;   // optical depth from top to bottom
};
constexpr float kMaxFogDensity = 50.0f;

// A road of the map in the world: a smooth line through the points below the road object in the tree, in their order
// (centripetal Catmull-Rom spline: no overshoot where points stand unevenly far apart; fewer than two points: a
// straight piece along the road object itself). Sampled every kRoadStep; the centers lie on the terrain plus a small
// lift – a little more where the road passes over itself again at the same height (the later pass lies on top, so a
// level crossing does not flicker). A point higher above the ground lifts the road: its height follows a curve along
// the road through the heights of the points whose slope never jumps and which never overshoots them (ramps that
// begin and end gently, a crest at the top). A raised road is a dam with rails and carries what is on it, and where a
// lower road runs beneath it is a bridge with an opening (rules/PlayerMovement.h RoadSegment).
// Shared: the server and the prediction know where the road is (driving off it is slower, rules/PlayStyle.h
// DriveRules::offroad), the client draws it (game/SceneObjects), the grass leaves it out
constexpr float kRoadStep = 1.5f;     // m between two samples
constexpr float kRoadCurb = 0.9f;     // m of curb outside the driving surface on each side
struct SceneRoad {
    uint32_t           entity = 0;
    float              halfWidth = 5;  // m, half the driving surface
    bool               closed = false;
    float              length = 0;     // m along the whole road (closed: back to the first sample)
    std::vector<Vec3>  center;         // samples (closed: the first is not repeated at the end)
    std::vector<float> distance;       // m along the road at each sample
    std::vector<float> lift;           // m above the terrain at each sample (raised included)
    std::vector<float> raised;         // m the road is lifted by the heights of its points (ramp, bridge) at each sample
    std::vector<uint8_t> underpass;    // 1 = a lower road runs beneath this sample (the opening of a bridge)
};

// An enemy placed on the map (guard), position in the world
struct PlacedEnemy {
    uint32_t    entity = 0;   // number of the object in the scene (the save state remembers the defeated ones by it)
    std::string templateName;
    Vec3        position;
    float       yaw = 0;      // radians, view direction at its spot
};

// A structure placed on the map (rules/Structure.h), position in the world. The rules know it by its name
struct PlacedStructure {
    uint32_t    entity = 0; // number of the object in the scene
    std::string templateName, name;
    Vec3        position;
    float       yaw = 0;    // radians
};

// Pose of an object in the world (parents included)
struct WorldPlacement {
    Vec3  position; // m, y = ground + height above it
    float yaw = 0;  // radians
    float scale = 1;
};

// The air of a map in 2D (Scene::air, file line "air HAZE TOP BOTTOM TINT VOID SKY SUN"): the haze of its depth and
// how bright its light is. The defaults are the picture of the engine (game/FlatView, shaders/flat.frag)
struct FlatAir {
    float    haze = 1.0f;          // thickness of the mist in the depth: 0 none, 1 as built in, up to 2
    float    top = 2.5f;           // m above y = 0: there the haze and the fading of the light of the sky begin
    float    bottom = -7.0f;       // m: thickest and darkest here (at least 1 m below top)
    uint32_t tint = 0xFFFFFF;      // 0xRRGGBB on the colours of the mist (white: blue-grey, violet-dark below)
    uint32_t voidColor = 0x283048; // 0xRRGGBB below y = 0, where the level ends: what a pit fades into
    float    sky = 1.0f;           // factor on the light of the sky (ambient), 0..3
    float    sun = 1.0f;           // factor on the light of the sun and the moon, 0..3
    bool     isDefault() const;
    void     clamp();              // into the ranges above
};

// Optional art direction for the procedural sky. Linear HDR colors, drift in metres per second.
struct SceneAtmosphere {
    float cover = 0, driftX = 0, driftZ = 0;
    Vec3 horizon, zenith, scattering;
};

class Scene {
public:
    enum class TerrainMode : uint8_t { Custom, Seed };

    std::string   name = "New scene";
    TerrainMode   terrainMode = TerrainMode::Custom;
    uint32_t      seed = 1337;          // seed mode: the landscape; custom map: tree models and grass
    std::string   landscape;            // seed mode: name of the template (empty = the landscape of the project)
    std::shared_ptr<HeightGrid> grid;   // custom map
    // A custom map without a ground (file: "terrain custom EDGE none"): a level only of what is placed, hanging in the
    // air. Nothing is drawn below it and nothing catches a fall - whoever falls below the map has fallen off (event
    // "Player fell off") and is defeated (Server::fallDepth_). Heights of objects on the "ground" count from y = 0,
    // the editor places on that plane. The heights of the terrain stay in the scene (switched on again, it is back);
    // the world gets none of them: its ground lies kNoGroundHeight deep, where nothing ever comes
    bool          noGround = false;
    static constexpr float kNoGroundHeight = -1000.0f; // m
    // The terrain below a spot as the objects of the scene see it (0 on a map without a ground)
    float         groundAt(const Terrain& terrain, float x, float z) const;
    // The heights the world of this map is made of (custom map): the grid, or none on a map without a ground
    std::shared_ptr<HeightGrid> worldGrid() const;
    std::optional<SceneAtmosphere> atmosphere;
    float         hours = 13.0f;        // time of day the scene starts with (editor: light)
    // Rune of the scene (logic/Project.h Rune::path in the project that uses the scene as its map; empty = none): the
    // server runs it next to the game mode
    std::string   rune;
    // Character and camera of a match on this map (runes of these kinds, rules/PlayStyle.h); empty = the project's
    std::string   character, camera;
    // Where the editor looked when the scene was saved (it opens there again; the game does not read it): in 3D the
    // camera at x, y, z (m) with yaw and pitch (radians), on a map in 2D its middle x, y and in z its zoom
    // (FlatCamera::pixels)
    struct EditorView {
        float x = 0, y = 0, z = 0, yaw = 0, pitch = 0;
    };
    std::optional<EditorView> editorView, editorFlatView;
    // A map in 2D (file line "view 2d"): a level seen flat from the side, drawn of pixel pictures instead of a world in
    // 3D (game/FlatView.h). The play plane is x (right) and y (up) at z = 0; blocks are its tiles (2 m), the height of
    // an object is its height above y = 0. Its world has no landscape (WorldSettings::empty: nothing is generated or
    // drawn of it - the flat ground at y = 0 under the level is only the bottom of the abyss), and the editor edits it
    // in a 2D view. Figures move with the side view (rules/SideScroller.h), loose objects only in the plane
    bool          flat = false;
    // A map in 2D: images of the project behind the level instead of the hills of the engine (file lines "backdrop
    // FILE", far to near, at most kMaxBackdrops), each repeated to the sides; the farther one moves slower with the
    // camera (depth) and takes more of the colour of the sky. Empty = the hills
    static constexpr size_t  kMaxBackdrops = 3;
    std::vector<std::string> backdrops;
    // A map in 2D: a ground of pixels instead of (or beside) blocks - terrain of one material per pixel that figures
    // walk on and blows carve into (world/PixelGround.h; file lines "ground", "material", "groundrow"). Empty = none
    PixelGround ground;
    // A map in 2D: its haze and light (FlatAir)
    FlatAir     air;
    std::vector<SceneEntity> entities;

    // New scene: custom map (halfSize m around the origin, flat at height base) or a landscape of the project from a seed
    static Scene customMap(std::string name, float halfSize, float base);
    static Scene seedMap(std::string name, uint32_t seed, std::string landscape);
    // New map in 2D (Scene::flat): a custom map flat at y = 0, with a floor of grass blocks and a start
    static Scene flatMap(std::string name);

    SceneEntity*       find(uint32_t id);
    const SceneEntity* find(uint32_t id) const;
    uint32_t           nextId() const;
    // New object (name from the asset), returns its number
    uint32_t add(std::string_view asset, uint32_t parent, const Vec3& position, float yaw);
    // Remove an object with all children
    void     remove(uint32_t id);
    // Copy (with children) next to it, returns the number of the copy
    // copySuffix: appended to the name of the copy (the editor passes it in the language of the user)
    uint32_t duplicate(uint32_t id, std::string_view copySuffix = " (copy)");
    // Change the parent without changing the position in the world; false if it would be one of its own children
    bool     reparent(uint32_t id, uint32_t parent, const class Terrain& terrain);
    // Move an object in the scene tree: below parent (0 = top level), in front of its sibling `before` (0 = as the
    // last one). It stays where it is in the world. False if parent is the object itself or one below it.
    // The order of the objects is the order of trees and gathering spots in a match (see above) – it is saved with the
    // scene, so server and clients agree
    bool     moveInTree(uint32_t id, uint32_t parent, uint32_t before, const class Terrain& terrain);
    bool     isAncestor(uint32_t ancestor, uint32_t id) const;
    int      depth(uint32_t id) const;
    // Order for the scene tree: parents before their children, siblings in the order of the list. depths: per entry
    // how deep it lies (0 = top level) – everything below an object follows it directly with a larger depth.
    // One pass over the objects (the editor asks every frame)
    std::vector<uint32_t> treeOrder(std::vector<int>* depths = nullptr) const;

    WorldPlacement placement(const SceneEntity& e, const class Terrain& terrain) const;
    WorldPlacement spotOnMap(const SceneEntity& e) const; // x, z, turn and size on the map, without the height (y = 0)
    // The spawn point of this name (case does not matter): e.g. the camp of a faction of the same name
    const SceneEntity* spawnNamed(std::string_view name) const;
    // Convert a world position x/z (and rotation) into values relative to the parent
    void setWorldXZ(SceneEntity& e, float x, float z, const class Terrain& terrain);
    // Toggle sticking to the ground: the object stays where it is in the world (converts y); everything below it in
    // the tree takes the kind over and keeps its height as a number (above the ground <-> above the group) – a group
    // off the ground has the shape it was built in, independent of the terrain. Returns how many objects changed
    int  setGrounded(SceneEntity& e, bool grounded, const class Terrain& terrain);

    // Plants from the objects (for World in custom map mode or additionally in seed mode), of the species of the project
    std::vector<Tree> trees(const class Terrain& terrain, const PlantCatalog& plants) const;
    // Spawn points (position in the world) – empty: the game uses the origin
    std::vector<Vec3> spawns(const class Terrain& terrain) const;

    // --- Map of a match ---
    // World settings: what the project says of a world on this map (Project::worldSettings: levels of its landscape,
    // weather, area). Custom map: the player area at most as large as the map
    WorldSettings worldSettings(const WorldSettings& match) const;
    // World of this scene: terrain, plants (in object order; the species: Project::plantCatalogOf) and places
    std::unique_ptr<World> makeWorld(const WorldSettings& match = {}, std::shared_ptr<const PlantCatalog> plants = nullptr) const;
    MapPlaces                 places(const class Terrain& terrain) const;
    std::vector<PlacedGather> resources(const class Terrain& terrain) const; // placed gathering spots
    std::vector<PlacedEnemy>  enemies(const class Terrain& terrain) const;   // placed enemies (guards)
    std::vector<PlacedStructure> structures(const class Terrain& terrain) const; // placed structures
    // Blocks as boxes; solidOnly: only those with collision (SceneEntity::solid)
    // (blocks and shapes of live objects are left out while a match runs: scene/LiveObjects.h has them)
    std::vector<BoxCollider>  blocks(const class Terrain& terrain, bool solidOnly = false) const;
    std::vector<ShapeCollider> shapes(const class Terrain& terrain) const;   // shapes with collision
    std::vector<SceneRoad>   roads(const class Terrain& terrain) const;
    std::vector<RoadSegment> roadSegments(const class Terrain& terrain) const; // the roads as pieces (driving)
    // Ground covered by shapes and blocks that stand on it (also those without collision: a road slab): no grass
    // grows there (world/Grass.h). Not what the logic moves
    std::vector<GrassBare> grassBare(const class Terrain& terrain) const;
    // Where the plants from the seed leave room (seed mode, World::clearTrees): what stands on the ground of the map -
    // shapes and blocks, structures, models, banners, lights, spawn points, enemy spawn points and roads. A house of boxes
    // stands on a clearing instead of among trunks. Trees placed by hand stay where they are
    std::vector<GrassBare> treeClearings(const class Terrain& terrain) const;
    std::vector<ScenePickup>  pickups(const class Terrain& terrain) const;   // pickups (at most kMaxPickups)
    // Loose objects the physics moves (at most PropPhysics::kMaxProps; not the fixed ones and the decorations)
    std::vector<LooseSpot>    looseProps(const class Terrain& terrain) const;
    // What stands like a block for the movement: the solid blocks and the fixed loose objects (their box, upright)
    std::vector<BoxCollider>  solidBoxes(const class Terrain& terrain) const;
    std::vector<SceneVolume>  volumes(const class Terrain& terrain) const;   // volumes (at most kMaxVolumes)
    std::vector<SceneFog>     fogs(const class Terrain& terrain) const;      // boxes of mist that are not hidden
    // Model files the objects name (each once, in the order of the objects) – whoever draws the scene loads them
    std::vector<std::string>  modelFiles() const;
    // Materials of the project its shapes are covered with (each once) – the server sends their images
    std::vector<std::string>  materialNames() const;

    // Load/save in the scene folder; error text on failure
    bool save(const std::filesystem::path& dir, std::string& error) const;
    static std::optional<Scene> load(const std::filesystem::path& dir, std::string& error);
    // The same without files (transfer to the clients): content of scene.txt and the heights as in heights.bin
    // groundPixels false: without the pixels of the ground (the editor's undo keeps those apart, world/PixelEdit.h)
    std::string              text(bool groundPixels = true) const;
    std::span<const uint8_t> heightBytes() const; // empty in seed mode
    static std::optional<Scene> parse(std::string_view text, std::span<const uint8_t> heights, std::string& error);
    // The text for who only reads the 2D side of the scene (net/Content.h kSceneFile): it says the map has no terrain, so that
    // parse() asks for no heights
    std::string textWithoutHeights() const;
};

// Block at an object pose: snaps to the grid (see kBlockSize)
BoxCollider sceneBlock(const WorldPlacement& placement);
// Parts of a shape in the world: one box (sloping top) or sphere; stairs one box per step. Drawn (game/SceneObjects)
// and collided with (Scene::shapes) from the same numbers
void sceneShape(const SceneEntity& e, ShapeKind kind, const WorldPlacement& placement, std::vector<ShapeCollider>& out);
// Gathering spot at an object pose (size by type and scale)

// Where scenes lie. A scene belongs to a project: projects/PROJECT/scenes/NAME (the editor saves there). Scenes from
// before that lie in the shared folder userDataDir()/scenes and are still found; the maps of the examples (logic/Project.h
// exampleProjects) apply as long as no scene of their name lies in a folder.
std::filesystem::path scenesDir();                                // the shared folder
std::filesystem::path scenesDirOf(std::string_view project);      // the folder of a project's scenes
// Names to choose from (alphabetical, each once): the scenes of the project, the shared ones, and the maps of the
// example it is, or one of whose maps it plays (map: the project's line "map")
std::vector<std::string> listScenes(std::string_view project = {}, std::string_view map = {});
// Where the scene of this name lies: in the project if it has one, otherwise the shared one, that of an example, or – so
// that a name alone finds it (best3dgame --scene NAME) – the one of any other project; empty = nowhere
std::filesystem::path findSceneDir(std::string_view name, std::string_view project = {});
bool isFlatScene(std::string_view name, std::string_view project = {}); // a map in 2D (Scene::flat), without loading it
std::optional<Scene> loadSceneNamed(std::string_view name, std::string& error, std::string_view project = {});
// Playing in the editor: the scene as the editor has it right now, unsaved – loadSceneNamed hands out a copy of it
// under its name for the time it is set (its own height grid: the editor may shape its own again afterwards).
// nullopt clears it. Thread-safe (the server thread reads it)
void setSceneInMemory(std::optional<Scene> scene);
// What the rules ask of any scene of the project (nodes "Objects of a scene"): its objects of a template, or with this
// name, in the order of the list of the editor. A scene is so a plan the rules build something from: a level, a wave
struct SceneThing {
    bool  found = false;
    Vec3  position;            // m, its foot point
    float width = 0, height = 0; // m, of a thing with a size (scale included), otherwise 0
    bool  left = false;        // it faces left (mirrored)
};
int        countSceneThings(const Scene& scene, std::string_view what);
SceneThing sceneThing(const Scene& scene, const class Terrain& terrain, std::string_view what, int place); // place: 1 ..
// ... as the answer of these nodes (LogicFn SceneCount, SceneObject, SceneGround), for the rules and for a screen rune.
// scene null: there is none of that name
enum class LogicFn : uint16_t;
void askScene(LogicFn fn, const Scene* scene, const class Terrain& terrain, std::string_view what, const double* in, double* out);
// The node "Loose piece of the ground" for the rules and the screen: in[0] its number -> found, middle, box, area
void askGroundPiece(const PixelGround& ground, const double* in, double* out);
// Folder for a scene with this name (characters that disturb in file names are replaced): in the project if one is
// named, otherwise the shared folder
std::filesystem::path sceneDirFor(std::string_view name, std::string_view project = {});
