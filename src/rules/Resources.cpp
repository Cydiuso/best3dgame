#include "rules/Resources.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "core/Text.h"
#include "math/Noise.h"
#include "rules/Match.h"
#include "world/World.h"

namespace {
constexpr float kCell = 6.0f;          // m: at most one gathering spot per cell
constexpr double kTaken = 1e300;       // client: taken (only the server knows the exact time)
constexpr int   kMinVeins = 12;        // at least this many ore veins (otherwise there would be no iron)
} // namespace

const char* gatherLookKey(GatherLook look) {
    static const char* const keys[kGatherLooks] = {"branches", "stones", "rock", "ore_vein"};
    return keys[std::min((size_t)look, (size_t)kGatherLooks - 1)];
}

const GatherDef& gatherDef(std::span<const GatherDef> defs, int kind) {
    static const GatherDef plain;
    return kind >= 0 && (size_t)kind < defs.size() ? defs[(size_t)kind] : plain;
}

namespace {
bool rockLook(GatherLook look) { return look == GatherLook::Rock || look == GatherLook::OreVein; }

ResourceNode nodeOf(const GatherDef& def, int kind, const Vec3& pos, float yaw, float size) {
    return {pos, yaw, size, (uint8_t)kind, def.look, def.mined, (uint8_t)std::clamp(def.hits, 1, 255)};
}

// Gathering spots from seed and terrain in the player area: per cell of 6 m at most one. Which templates a landscape
// has where says their "spread"; several with the same one share its spots
std::vector<ResourceNode> seedResources(const World& world, std::span<const GatherDef> defs) {
    std::vector<ResourceNode> nodes;
    // The templates per kind of spread, and how dense each kind is (the densest of its templates)
    std::vector<int> bySpread[kGatherSpreads];
    float density[kGatherSpreads] = {};
    for (size_t k = 0; k < defs.size() && k < 256; ++k)
        if (defs[k].gather && defs[k].spread != GatherSpread::None && defs[k].density > 0) {
            bySpread[(int)defs[k].spread].push_back((int)k);
            density[(int)defs[k].spread] = std::max(density[(int)defs[k].spread], defs[k].density);
        }
    const auto& veins = bySpread[(int)GatherSpread::Veins];
    const auto& rocks = bySpread[(int)GatherSpread::Rocky];
    const auto& plants = bySpread[(int)GatherSpread::UnderPlants];
    const auto& loose = bySpread[(int)GatherSpread::Scattered];
    const auto& shore = bySpread[(int)GatherSpread::Shore];
    if (veins.empty() && rocks.empty() && plants.empty() && loose.empty() && shore.empty()) return nodes;
    const WorldSettings& settings = world.settings();
    const Terrain& terrain = world.terrain();
    const uint32_t seed = world.seed() ^ 0x5EED;
    const float radius = areaRadius(settings) > 0 ? areaRadius(settings) : 250.0f; // (no border: as far as usual)
    const Vec3 start = defaultStart(world); // (room where the match begins)
    const int cells = (int)std::ceil(radius / kCell);
    auto one = [&](const std::vector<int>& of, int cx, int cz) { // which of several templates: from the cell
        return of[std::min((size_t)(hashToUnit(cx, cz, seed + 7) * (float)of.size()), of.size() - 1)];
    };
    for (int cz = -cells; cz < cells; ++cz)
        for (int cx = -cells; cx < cells; ++cx) {
            const float x = ((float)cx + 0.2f + 0.6f * hashToUnit(cx, cz, seed + 1)) * kCell;
            const float z = ((float)cz + 0.2f + 0.6f * hashToUnit(cx, cz, seed + 2)) * kCell;
            if (!insideArea(settings, x, z) || std::hypot(x - start.x, z - start.z) < 8.0f) continue;
            const float toWater = terrain.shoreDistance(x, z);
            if (terrain.isUnderWater(x, z) || toWater < 1.5f) continue;
            const float up = terrain.normalAt(x, z, 1.0f).y;
            // Rocks clustered in patches (and rather on slopes), ore in rarer patches in their middle
            const float rockPatch = valueNoise(x * 0.02f, z * 0.02f, seed + 31) + (1.0f - up) * 1.5f;
            const float orePatch = valueNoise(x * 0.015f + 50.0f, z * 0.015f, seed + 37);
            const float shade = 1.0f - std::clamp(world.occlusion().sample(x, z), 0.0f, 1.0f); // under crowns
            const float roll = hashToUnit(cx, cz, seed + 3);
            const float rocky = std::max(density[(int)GatherSpread::Rocky], density[(int)GatherSpread::Veins]);
            int kind = -1;
            if (rockPatch > 0.7f && roll < 0.16f * rocky) {
                if (!veins.empty() && (orePatch > 0.68f || rocks.empty())) kind = one(veins, cx, cz);
                else if (!rocks.empty()) kind = one(rocks, cx, cz);
            } else if (!plants.empty() && roll < (0.05f + 0.12f * shade) * density[(int)GatherSpread::UnderPlants]) {
                kind = one(plants, cx, cz);
            } else if (!loose.empty() && roll > 1.0f - 0.1f * density[(int)GatherSpread::Scattered]) {
                kind = one(loose, cx, cz);
            } else if (!shore.empty() && toWater < 7.5f && hashToUnit(cx, cz, seed + 8) < 0.3f * density[(int)GatherSpread::Shore]) {
                kind = one(shore, cx, cz); // (in the row of cells next to the water)
            }
            if (kind < 0) continue;
            const GatherDef& def = defs[(size_t)kind];
            const bool rock = rockLook(def.look);
            if (!rock && up < 0.8f) continue; // nothing stays lying on a steep slope
            const float size = rock ? 0.8f + 0.6f * hashToUnit(cx, cz, seed + 4) : 0.5f + 0.5f * hashToUnit(cx, cz, seed + 4);
            Vec3 p{x, 0, z};
            world.resolveCollision(p, rock ? size + 0.4f : 0.3f); // not inside a tree
            if (std::abs(p.x - x) + std::abs(p.z - z) > 0.01f) continue;
            nodes.push_back(nodeOf(def, kind, {x, terrain.heightAt(x, z), z}, hashToUnit(cx, cz, seed + 5) * 2.0f * kPi, size));
            if (nodes.size() >= std::numeric_limits<uint16_t>::max()) return nodes;
        }
    // Without enough veins there would be none of what they give: the rocks with the highest noise become veins
    if (!veins.empty() && !rocks.empty()) {
        auto isVein = [&](const ResourceNode& n) { return defs[n.kind].spread == GatherSpread::Veins; };
        int count = (int)std::ranges::count_if(nodes, isVein);
        for (ResourceNode& n : nodes) {
            if (count >= kMinVeins) break;
            if (defs[n.kind].spread == GatherSpread::Rocky && hashToUnit((int)n.pos.x, (int)n.pos.z, seed + 6) < 0.35f) {
                const int kind = veins.front();
                n = nodeOf(defs[(size_t)kind], kind, n.pos, n.yaw, n.size);
                ++count;
            }
        }
    }
    return nodes;
}
} // namespace

std::vector<ResourceNode> generateResources(const World& world, std::span<const GatherDef> defs,
                                            std::span<const PlacedGather> placed) {
    std::vector<ResourceNode> nodes;
    if (!world.terrain().custom()) nodes = seedResources(world, defs); // custom map: only what is placed
    for (const PlacedGather& p : placed) {
        if (nodes.size() >= std::numeric_limits<uint16_t>::max()) break;
        ResourceNode node;
        if (placedNode(defs, p, node)) nodes.push_back(node); // (one the project has no template for is left out)
    }
    return nodes;
}

bool placedNode(std::span<const GatherDef> defs, const PlacedGather& p, ResourceNode& node) {
    static constexpr float kSizes[kGatherLooks] = {0.6f, 0.45f, 1.1f, 1.0f}; // m, about like those from the seed
    // Its template by name ("look:KEY" from an older scene: the first with that look)
    const bool byLook = p.templateName.starts_with("look:");
    const std::string_view lookKey = byLook ? std::string_view(p.templateName).substr(5) : std::string_view();
    for (size_t k = 0; k < defs.size() && k < 256; ++k)
        if (defs[k].gather && (byLook ? lookKey == gatherLookKey(defs[k].look) : defs[k].name == p.templateName)) {
            node = nodeOf(defs[k], (int)k, p.position, p.yaw, kSizes[(size_t)defs[k].look] * p.scale);
            return true;
        }
    GatherDef plain;
    for (int look = 0; look < kGatherLooks; ++look)
        if (lookKey == gatherLookKey((GatherLook)look)) plain.look = (GatherLook)look;
    plain.mined = rockLook(plain.look);
    node = nodeOf(plain, 0, p.position, p.yaw, kSizes[(size_t)plain.look] * p.scale);
    return false;
}

void ResourceField::reset(size_t count) {
    availableAt_.assign(count, 0.0);
    hits_.assign(count, 0);
    ++revision_;
}

bool ResourceField::available(int node, double now) const {
    return node >= 0 && (size_t)node < availableAt_.size() && availableAt_[(size_t)node] <= now;
}

int ResourceField::harvest(const ResourceNode& node, const GatherDef& def, int index, int power, double now) {
    if (!available(index, now)) return 0;
    const int maxHits = node.hits;
    const int hits = std::min(power, maxHits - hits_[(size_t)index]);
    hits_[(size_t)index] = (uint8_t)(hits_[(size_t)index] + hits);
    if (hits_[(size_t)index] >= maxHits) { // exhausted: grows back
        availableAt_[(size_t)index] = now + std::max(1.0f, def.regrow);
        hits_[(size_t)index] = 0;
    }
    ++revision_;
    // How much per blow: between the two amounts of the template, from the position (the same for everyone) – e.g.
    // branches 1-2 wood, rocks 1 stone per blow
    const int span = std::max(0, def.amountMax - def.amountMin) + 1;
    const int each = std::max(0, def.amountMin) +
                     std::min(span - 1, (int)(hashToUnit((int)(node.pos.x * 10), (int)(node.pos.z * 10), 9) * (float)span));
    return each * hits;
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
        if (n.mined == hand || !field.available((int)i, now)) continue;
        const Vec3 d{n.pos.x - feet.x, 0, n.pos.z - feet.z};
        const float dist = length(d) - (rockLook(n.look) ? n.size * 0.6f : 0.0f); // up to the surface of the rock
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
        if (!rockLook(n.look) || !field.available((int)i, now)) continue;
        // As drawn: smaller the more has been mined (appendResourceNode); horizontally ~0.9 x size, top edge ~0.55 x
        // size above the foot point – as a sphere whose top lies there (center below the ground)
        const float size = n.size * (1.0f - 0.45f * (float)field.hits((int)i) / (float)n.hits);
        const float radius = 0.9f * size, top = n.pos.y + 0.55f * size;
        const Vec3 center{n.pos.x, top - radius, n.pos.z};
        out.push_back({.a = center, .b = center, .radius = radius, .walkable = true});
    }
}
