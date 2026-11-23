#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "math/Math.h"
#include "rules/Equipment.h"
#include "rules/PlayerMovement.h" // LogCollider

class World;

// Resources in defense mode (docs/CONCEPT.md): gathering spots in the player area, generated from seed and terrain –
// server and client know them the same, only which are currently taken or damaged is transferred (ResourcesMsg, like
// the forest). Branches and loose stones are taken by hand (E), rocks and ore veins are mined with the pickaxe (several
// blows). What is gone grows back after a while.
enum class ResourceKind : uint8_t { Stick = 0, Pebble = 1, Rock = 2, IronVein = 3 };

struct ResourceNode {
    Vec3         pos;  // foot point on the terrain
    float        yaw;  // rotation (look)
    float        size; // m (look; rocks ~1 m)
    ResourceKind kind;
};

constexpr float kGatherReach = 2.4f; // m from the feet to the gathering spot (hand and pickaxe)

// All gathering spots of the world (empty outside the defense). At most 65535 (IDs are uint16). placed: the hand-placed
// ones of a map (Scene::resources) – they come last; a custom map has only these
std::vector<ResourceNode> generateResources(const World& world, std::span<const ResourceNode> placed = {});

ItemId      resourceItem(ResourceKind kind);    // what you get
int         resourceHits(ResourceKind kind);    // a spot holds this many blows (hand: 1)
float       resourceRegrow(ResourceKind kind);  // s until it is back
bool        needsPickaxe(ResourceKind kind);
const char* resourceName(ResourceKind kind);    // "Ast", "Stein", "Fels", "Erzader"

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
    int  harvest(const ResourceNode& node, int index, int power, double now);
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

// Spot within reach that you look at (yaw), matching the tool: hand = branches and stones, otherwise rocks and ore
// (pickaxe). -1 if none
int findResource(std::span<const ResourceNode> nodes, const ResourceField& field, const Vec3& feet, float yaw,
                 bool hand, double now);

// Rocks and ore veins block (collision): each a dome like the rock in the picture (PropModels appendResourceNode) that
// shrinks while being mined; mined-out ones are missing. You can jump up and stand on them. For MoveObstacles::logs
void appendRockColliders(std::span<const ResourceNode> nodes, const ResourceField& field, double now,
                         std::vector<LogCollider>& out);
