#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/Equipment.h"
#include "rules/PlayerMovement.h" // LogCollider

class World;

// Gathering spots: where players get items from the world. What kinds there are is data of the project – a template
// of the base type "gather" (logic/Project.h) says what a spot looks like, which item it gives and how much, whether it
// is picked up by hand (the key "Use") or mined with a tool (ItemDef::mine; several blows), when it is back, and
// where a landscape from the seed has them. A map places them too (scene asset "gather"). A match without such
// templates has none. Server and client know the spots the same – generated from seed, terrain and templates –, only
// which are currently taken or damaged is transferred (ResourcesMsg, like the felled plants).
// The built-in models (models/PropModels appendResourceNode)
enum class GatherLook : uint8_t { Branches = 0, Stones = 1, Rock = 2, OreVein = 3 };
constexpr int kGatherLooks = 4;
const char* gatherLookKey(GatherLook look); // in the files: branches, stones, rock, ore_vein
// Where a landscape from the seed has them (a custom map only has what is placed)
enum class GatherSpread : uint8_t {
    None = 0,       // nowhere: only where a map places them
    Scattered = 1,  // here and there on flat ground
    UnderPlants = 2, // where crowns are above (branches)
    Rocky = 3,      // in patches, rather on slopes (rocks)
    Veins = 4,      // rare, in the middle of the rocky patches (ore)
    Shore = 5,      // along ponds, lakes and rivers
};
constexpr int kGatherSpreads = 6;

// Values of a template of the base type "gather" (Project::gatherDefsOf; index = number of the template, the same as
// for MonsterDef – a template of another base type has gather = false there)
struct GatherDef {
    std::string  name;
    bool         gather = false;
    GatherLook   look = GatherLook::Branches;
    ItemId       item = 0;             // what you get (0 = nothing)
    int          amountMin = 1, amountMax = 1; // per pick or blow (which amount: from the position, the same for everyone)
    int          hits = 1;             // a spot holds this many blows
    bool         mined = false;        // needs a tool that mines (a blow with it); otherwise picked up by hand
    float        regrow = 300.0f;      // s until it is back
    GatherSpread spread = GatherSpread::None;
    float        density = 1.0f;       // factor on how many a landscape has
    float        drawDistance = 0;     // m the client draws it from; 0 = as its look needs
    float        seenFrom() const { return drawDistance > 0 ? drawDistance : look >= GatherLook::Rock ? 140.0f : 60.0f; }
    // Custom model instead of the built-in one: .glb in the project's "models" folder (drawn in the size of the spot,
    // smaller the more has been mined; what blocks stays what the look says). modelIndex is set by the client once
    // it has loaded the file (renderer/ModelData.h; -1 = built-in)
    std::string  model;
    int          modelIndex = -1;
};

struct ResourceNode {
    Vec3       pos;  // foot point on the terrain
    float      yaw;  // rotation (look)
    float      size; // m (look; rocks ~1 m)
    uint8_t    kind = 0;       // number of its template
    // From its template (so drawing and collision need not look it up)
    GatherLook look = GatherLook::Branches;
    bool       mined = false;
    uint8_t    hits = 1;
};

// A gathering spot a map places (Scene::resources): the template by its name ("look:KEY" from an older scene: the
// first with that look)
struct PlacedGather {
    std::string templateName;
    Vec3        position;
    float       yaw = 0, scale = 1;
};

constexpr float kGatherReach = 2.4f; // m from the feet to the gathering spot (hand and tool)

// All gathering spots of the world (empty without templates). At most 65535 (IDs are uint16). placed: the hand-placed
// ones of a map – they come last; a custom map has only these
std::vector<ResourceNode> generateResources(const World& world, std::span<const GatherDef> defs,
                                            std::span<const PlacedGather> placed = {});
// The template of this number (a plain one if it does not exist)
const GatherDef& gatherDef(std::span<const GatherDef> defs, int kind);
// The spot a map places, from its template. false: the project has no such template (then, for a picture without a
// project – a scene alone, the editor –, node is still filled: with the look an older scene names, otherwise branches)
bool placedNode(std::span<const GatherDef> defs, const PlacedGather& placed, ResourceNode& node);

// State of all spots at the authority (server) or as a copy at the client
class ResourceField {
public:
    struct Damage {
        uint16_t node;
        uint8_t  hits;
    };

    void reset(size_t count);
    size_t   size() const { return availableAt_.size(); }
    uint32_t revision() const { return revision_; }
    bool     available(int node, double now) const;
    int      hits(int node) const { return hits_[(size_t)node]; }

    // Server: one blow or pickup (power blows at once). Returns how much there is (0 = nothing)
    int  harvest(const ResourceNode& node, const GatherDef& def, int index, int power, double now);
    // Saved state: the spot is only back in regrowIn s
    void restore(int node, double regrowIn, double now);
    bool update(double now); // regrowth; true if something changed

    // Network: taken spots (ascending) and damaged ones with the number of blows
    void export_(double now, std::vector<uint16_t>& taken, std::vector<Damage>& damaged) const;
    // Client: take over the state for the spots first..end-1 from the server
    void apply(uint16_t first, uint16_t end, std::span<const uint16_t> taken, std::span<const Damage> damaged,
               uint32_t revision);
    // Saved: taken spots with the remaining time
    struct Taken {
        uint16_t node;
        float    regrowIn;
    };
    std::vector<Taken> takenNodes(double now) const;

private:
    std::vector<double>  availableAt_; // 0 = there, otherwise time (s) from which it is back
    std::vector<uint8_t> hits_;        // blows the spot has already taken
    uint32_t             revision_ = 0;
};

// Spot within reach that you look at (yaw), matching the tool: hand = those picked up, otherwise those mined. -1 if
// none
int findResource(std::span<const ResourceNode> nodes, const ResourceField& field, const Vec3& feet, float yaw,
                 bool hand, double now);

// Spots that look like rocks and ore veins block (collision): each a dome like the rock in the picture (PropModels appendResourceNode) that
// shrinks while being mined; mined-out ones are missing. You can jump up and stand on them. For MoveObstacles::logs
void appendRockColliders(std::span<const ResourceNode> nodes, const ResourceField& field, double now,
                         std::vector<LogCollider>& out);
