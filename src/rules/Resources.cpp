#include "rules/Resources.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/Text.h"
#include "math/Noise.h"
#include "rules/Defense.h"
#include "world/World.h"

namespace {
constexpr float kCell = 6.0f;          // m: at most one gathering spot per cell
constexpr double kTaken = 1e300;       // client: taken (only the server knows the exact time)
constexpr int   kMinVeins = 12;        // at least this many ore veins (otherwise there would be no iron)
} // namespace

ItemId resourceItem(ResourceKind kind) {
    switch (kind) {
    case ResourceKind::Stick: return kItemWood;
    case ResourceKind::Pebble:
    case ResourceKind::Rock: return kItemStone;
    case ResourceKind::IronVein: return kItemIronOre;
    }
    return 0;
}

int resourceHits(ResourceKind kind) {
    switch (kind) {
    case ResourceKind::Rock: return 6;
    case ResourceKind::IronVein: return 5;
    default: return 1;
    }
}

float resourceRegrow(ResourceKind kind) {
    return kind == ResourceKind::Stick || kind == ResourceKind::Pebble ? 300.0f : 900.0f; // 5 or 15 min
}

bool needsPickaxe(ResourceKind kind) { return kind == ResourceKind::Rock || kind == ResourceKind::IronVein; }

const char* resourceName(ResourceKind kind) {
    switch (kind) {
    case ResourceKind::Stick: return trKey("Branch");
    case ResourceKind::Pebble: return trKey("Stone");
    case ResourceKind::Rock: return trKey("Rock");
    case ResourceKind::IronVein: return trKey("Ore vein");
    }
    return "";
}

namespace {
// Gathering spots from seed and terrain in the player area
std::vector<ResourceNode> seedResources(const World& world) {
    std::vector<ResourceNode> nodes;
    const WorldSettings& settings = world.settings();
    const Terrain& terrain = world.terrain();
    const uint32_t seed = world.seed() ^ 0x5EED;
    const float radius = areaRadius(settings);
    const Vec3 start = defaultStart(world); // (room where the match begins)
    const int cells = (int)std::ceil(radius / kCell);
    for (int cz = -cells; cz < cells; ++cz)
        for (int cx = -cells; cx < cells; ++cx) {
            const float x = ((float)cx + 0.2f + 0.6f * hashToUnit(cx, cz, seed + 1)) * kCell;
            const float z = ((float)cz + 0.2f + 0.6f * hashToUnit(cx, cz, seed + 2)) * kCell;
            if (!insideArea(settings, x, z) || std::hypot(x - start.x, z - start.z) < 8.0f) continue;
            if (terrain.isUnderWater(x, z) || terrain.shoreDistance(x, z) < 1.5f) continue;
            const float up = terrain.normalAt(x, z, 1.0f).y;
            // Rocks clustered in patches (and rather on slopes), ore in rarer patches in their middle
            const float rockPatch = valueNoise(x * 0.02f, z * 0.02f, seed + 31) + (1.0f - up) * 1.5f;
            const float orePatch = valueNoise(x * 0.015f + 50.0f, z * 0.015f, seed + 37);
            const float forest = 1.0f - std::clamp(world.occlusion().sample(x, z), 0.0f, 1.0f); // under crowns
            const float roll = hashToUnit(cx, cz, seed + 3);
            ResourceKind kind;
            if (rockPatch > 0.7f && roll < 0.16f) kind = orePatch > 0.68f ? ResourceKind::IronVein : ResourceKind::Rock;
            else if (roll < 0.05f + 0.12f * forest) kind = ResourceKind::Stick;
            else if (roll > 0.9f) kind = ResourceKind::Pebble;
            else continue;
            if (!needsPickaxe(kind) && up < 0.8f) continue; // nothing stays lying on a steep slope
            const float size = needsPickaxe(kind) ? 0.8f + 0.6f * hashToUnit(cx, cz, seed + 4)
                                                  : 0.5f + 0.5f * hashToUnit(cx, cz, seed + 4);
            Vec3 p{x, 0, z};
            world.resolveCollision(p, needsPickaxe(kind) ? size + 0.4f : 0.3f); // not inside a tree
            if (std::abs(p.x - x) + std::abs(p.z - z) > 0.01f) continue;
            nodes.push_back({{x, terrain.heightAt(x, z), z}, hashToUnit(cx, cz, seed + 5) * 2.0f * kPi, size, kind});
            if (nodes.size() >= std::numeric_limits<uint16_t>::max()) return nodes;
        }
    // Without enough ore there would be no iron: the rocks with the highest ore noise become veins
    int veins = (int)std::ranges::count_if(nodes, [](const ResourceNode& n) { return n.kind == ResourceKind::IronVein; });
    for (ResourceNode& n : nodes) {
        if (veins >= kMinVeins) break;
        if (n.kind == ResourceKind::Rock && hashToUnit((int)n.pos.x, (int)n.pos.z, seed + 6) < 0.35f) {
            n.kind = ResourceKind::IronVein;
            ++veins;
        }
    }
    return nodes;
}
} // namespace

std::vector<ResourceNode> generateResources(const World& world, std::span<const ResourceNode> placed) {
    std::vector<ResourceNode> nodes;
    if (!world.settings().defense()) return nodes;
    if (!world.terrain().custom()) nodes = seedResources(world); // custom map: only what is placed
    const size_t room = std::numeric_limits<uint16_t>::max() - std::min<size_t>(nodes.size(), 65535);
    nodes.insert(nodes.end(), placed.begin(), placed.begin() + (ptrdiff_t)std::min(placed.size(), room));
    return nodes;
}

void ResourceField::reset(size_t count) {
    availableAt_.assign(count, 0.0);
    hits_.assign(count, 0);
    ++revision_;
}

bool ResourceField::available(int node, double now) const {
    return node >= 0 && (size_t)node < availableAt_.size() && availableAt_[(size_t)node] <= now;
}

int ResourceField::harvest(const ResourceNode& node, int index, int power, double now) {
    if (!available(index, now)) return 0;
    const int maxHits = resourceHits(node.kind);
    const int hits = std::min(power, maxHits - hits_[(size_t)index]);
    hits_[(size_t)index] = (uint8_t)(hits_[(size_t)index] + hits);
    if (hits_[(size_t)index] >= maxHits) { // exhausted: grows back
        availableAt_[(size_t)index] = now + resourceRegrow(node.kind);
        hits_[(size_t)index] = 0;
    }
    ++revision_;
    // Branches give 1-2 wood, loose stones 1-2 stone (from the position, the same for everyone), rocks and ore 1 per
    // blow
    if (!needsPickaxe(node.kind)) return 1 + (int)(hashToUnit((int)(node.pos.x * 10), (int)(node.pos.z * 10), 9) * 2.0f);
    return hits;
}

void ResourceField::restore(int node, double regrowIn, double now) {
    if (node < 0 || (size_t)node >= availableAt_.size()) return;
    availableAt_[(size_t)node] = now + std::max(1.0, regrowIn);
    ++revision_;
}

bool ResourceField::update(double now) {
    bool changed = false;
    for (double& at : availableAt_)
        if (at > 0 && at < kTaken && at <= now) {
            at = 0;
            changed = true;
        }
    if (changed) ++revision_;
    return changed;
}

void ResourceField::export_(double now, std::vector<uint16_t>& taken, std::vector<Damage>& damaged) const {
    taken.clear();
    damaged.clear();
    for (size_t i = 0; i < availableAt_.size(); ++i) {
        if (availableAt_[i] > now) taken.push_back((uint16_t)i);
        else if (hits_[i] > 0) damaged.push_back({(uint16_t)i, hits_[i]});
    }
}

void ResourceField::apply(uint16_t first, uint16_t end, std::span<const uint16_t> taken,
                          std::span<const Damage> damaged, uint32_t revision) {
    end = (uint16_t)std::min<size_t>(end, availableAt_.size());
    for (size_t i = first; i < end; ++i) {
        availableAt_[i] = 0;
        hits_[i] = 0;
    }
    for (uint16_t n : taken)
        if (n >= first && n < end) availableAt_[n] = kTaken;
    for (const Damage& d : damaged)
        if (d.node >= first && d.node < end) hits_[d.node] = d.hits;
    revision_ = revision;
}

std::vector<ResourceField::Taken> ResourceField::takenNodes(double now) const {
    std::vector<Taken> out;
    for (size_t i = 0; i < availableAt_.size(); ++i)
        if (availableAt_[i] > now) out.push_back({(uint16_t)i, (float)(availableAt_[i] - now)});
    return out;
}

int findResource(std::span<const ResourceNode> nodes, const ResourceField& field, const Vec3& feet, float yaw, bool hand,
                 double now) {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestScore = 1e9f;
    for (size_t i = 0; i < nodes.size(); ++i) {
        const ResourceNode& n = nodes[i];
        if (needsPickaxe(n.kind) == hand || !field.available((int)i, now)) continue;
        const Vec3 d{n.pos.x - feet.x, 0, n.pos.z - feet.z};
        const float dist = length(d) - (needsPickaxe(n.kind) ? n.size * 0.6f : 0.0f); // up to the surface of the rock
        if (dist > kGatherReach || std::abs(n.pos.y - feet.y) > 2.0f) continue;
        // Lying in front of you (as with the tree): in a cone of a good 60° on either side
        const float facing = dist > 0.3f ? dot(d, forward) / std::max(length(d), 1e-3f) : 1.0f;
        if (facing < 0.45f) continue;
        const float score = dist - facing; // close and right in front of you
        if (score < bestScore) {
            bestScore = score;
            best = (int)i;
        }
    }
    return best;
}

void appendRockColliders(std::span<const ResourceNode> nodes, const ResourceField& field, double now,
                         std::vector<LogCollider>& out) {
    for (size_t i = 0; i < nodes.size(); ++i) {
        const ResourceNode& n = nodes[i];
        if (!needsPickaxe(n.kind) || !field.available((int)i, now)) continue;
        // As drawn: smaller the more has been mined (appendResourceNode); horizontally ~0.9 x size, top edge ~0.55 x
        // size above the foot point – as a sphere whose top lies there (center below the ground)
        const float size = n.size * (1.0f - 0.45f * (float)field.hits((int)i) / (float)resourceHits(n.kind));
        const float radius = 0.9f * size, top = n.pos.y + 0.55f * size;
        const Vec3 center{n.pos.x, top - radius, n.pos.z};
        out.push_back({.a = center, .b = center, .radius = radius, .walkable = true});
    }
}
