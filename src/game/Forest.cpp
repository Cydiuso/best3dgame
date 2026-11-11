#include "game/Forest.h"

#include <algorithm>
#include <cmath>

#include "game/World.h"

namespace {
constexpr double kRecentFallSeconds = 8.0; // so lange wird die Fallrichtung mitgeschickt
constexpr size_t kMaxDamaged = 64, kMaxFalls = 32;
} // namespace

int hitsToFell(const Tree& tree) {
    // Laubbäume haben dickere Stämme (siehe trunkRadius in Trees.cpp)
    const float size = tree.scale * (tree.type == TreeType::Broadleaf ? 1.15f : 1.0f);
    return std::clamp((int)std::lround(size * 6.0f - 1.0f), 4, 9);
}

int treeToughness(const Tree& tree) { return hitsToFell(tree) * kChopPowerNormal; }

int hitsLeft(const Tree& tree, int damage, Race race) {
    const int power = raceDef(race).chopPower;
    return std::max(0, (treeToughness(tree) - damage + power - 1) / power); // aufgerundet
}

int woodFromTree(const Tree& tree, Race race) {
    const float size = tree.scale * (tree.type == TreeType::Broadleaf ? 1.15f : 1.0f);
    return std::clamp((int)std::lround(size * 6.0f - 2.0f), 3, 8) + raceDef(race).bonusWood;
}

float chopDistance(const Tree& tree, const Vec3& feet) {
    const float dx = tree.x - feet.x, dz = tree.z - feet.z;
    return std::sqrt(dx * dx + dz * dz) - tree.trunkRadius;
}

void Forest::reset(size_t treeCount) {
    trees_.assign(treeCount, {});
    ++revision_;
}

int Forest::findTarget(const World& world, const Vec3& feet, float yaw) const {
    const std::span<const Tree> trees = world.trees();
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestAngle = 1e9f;
    for (size_t i = 0; i < trees.size() && i < trees_.size(); ++i) {
        const Tree& t = trees[i];
        if (trees_[i].felled || std::abs(t.x - feet.x) > 3.0f || std::abs(t.z - feet.z) > 3.0f) continue;
        const float dist = chopDistance(t, feet);
        if (dist > kChopReach) continue;
        const Vec3 to{t.x - feet.x, 0, t.z - feet.z};
        const float centerDist = std::max(length(to), 1e-3f);
        // Winkel zwischen Blick und Stamm, abzüglich der halben Stammbreite (dicke Stämme trifft man leichter)
        const float angle = std::acos(std::clamp(dot(forward, to * (1.0f / centerDist)), -1.0f, 1.0f)) -
                            std::atan2(t.trunkRadius, centerDist);
        if (angle < kChopAim && angle < bestAngle) {
            bestAngle = angle;
            best = (int)i;
        }
    }
    return best;
}

bool Forest::chop(int tree, const Tree& t, double now, float fallYaw, Race race) {
    if (!standing(tree)) return false;
    Life& life = trees_[(size_t)tree];
    life.damage += raceDef(race).chopPower;
    life.since = now;
    ++revision_;
    if (life.damage < treeToughness(t)) return false;
    life.felled = true;
    life.damage = 0;
    life.fallYaw = fallYaw;
    return true;
}

bool Forest::update(double now) {
    bool changed = false;
    for (Life& life : trees_) {
        if (life.felled ? now - life.since >= kRegrowSeconds : life.damage > 0 && now - life.since >= kHitMemorySeconds) {
            life = {};
            changed = true;
        }
    }
    if (changed) ++revision_;
    return changed;
}

std::vector<Forest::FelledTree> Forest::felledTrees(double now) const {
    std::vector<FelledTree> out;
    for (size_t i = 0; i < trees_.size(); ++i)
        if (trees_[i].felled) out.push_back({(int)i, std::max(0.0, kRegrowSeconds - (now - trees_[i].since))});
    return out;
}

void Forest::restoreFelled(int tree, double regrowIn, double now) {
    if (!valid(tree)) return;
    Life& life = trees_[(size_t)tree];
    life = {};
    life.felled = true;
    // vor so langer Zeit gefällt, dass er in regrowIn nachwächst; lange genug her, dass er nicht mehr umfällt
    life.since = now - (kRegrowSeconds - std::clamp(regrowIn, 0.0, kRegrowSeconds)) - kRecentFallSeconds;
    ++revision_;
}

uint8_t Forest::fallYawToByte(float yaw) {
    float t = std::fmod(yaw, 2.0f * kPi);
    if (t < 0) t += 2.0f * kPi;
    return (uint8_t)((int)std::lround(t * 256.0f / (2.0f * kPi)) & 0xFF);
}

void Forest::exportState(double now, std::vector<uint8_t>& felled, std::vector<Damage>& damaged,
                         std::vector<Fall>& falls) const {
    felled.assign((trees_.size() + 7) / 8, 0);
    damaged.clear();
    falls.clear();
    for (size_t i = 0; i < trees_.size(); ++i) {
        const Life& life = trees_[i];
        if (life.felled) {
            felled[i / 8] |= (uint8_t)(1u << (i % 8));
            if (now - life.since < kRecentFallSeconds && falls.size() < kMaxFalls)
                falls.push_back({(uint16_t)i, fallYawToByte(life.fallYaw)});
        } else if (life.damage > 0 && damaged.size() < kMaxDamaged) {
            damaged.push_back({(uint16_t)i, (uint8_t)std::min(life.damage, 255)});
        }
    }
}

void Forest::applyRemote(std::span<const uint8_t> felled, std::span<const Damage> damaged) {
    for (size_t i = 0; i < trees_.size(); ++i) {
        const bool isFelled = i / 8 < felled.size() && (felled[i / 8] >> (i % 8)) & 1u;
        trees_[i].felled = isFelled;
        trees_[i].damage = 0;
    }
    for (const Damage& d : damaged)
        if (valid(d.tree) && !trees_[d.tree].felled) trees_[d.tree].damage = d.damage;
    ++revision_;
}
