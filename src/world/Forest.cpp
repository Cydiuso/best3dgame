#include "world/Forest.h"

#include <algorithm>
#include <cmath>

#include "world/World.h"

namespace {
constexpr double kRecentFallSeconds = kLogSeconds; // so lange wird die Fallrichtung mitgeschickt
constexpr size_t kMaxDamaged = 64, kMaxFalls = 48;
constexpr float  kGravity = 9.81f;
constexpr float  kFallStep = 1.0f / 240.0f; // s, fester Schritt der Fallkurve (überall gleich)
constexpr float  kLogLength = 0.75f;        // fester Stamm als Anteil der Baumhöhe (darüber die nachgiebige Krone)
constexpr float  kLogRadius = 0.85f;        // mittlerer Radius als Anteil des Stammfußes (verjüngt sich)
// Liegende Krone: Astwerk, durch das man nicht hindurchkommt. Nadelbäume tragen Äste fast ab dem Boden, Laubbäume
// erst ab der Mitte; liegend drückt sich die Krone etwas zusammen (Anteil des Kronenradius stehend)
constexpr float  kConiferCrownFrom = 0.15f, kBroadleafCrownFrom = 0.45f, kCrownTo = 0.85f;
constexpr float  kLyingCrownRadius = 0.7f;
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
    const float dx = tree.trunkX - feet.x, dz = tree.trunkZ - feet.z;
    return std::sqrt(dx * dx + dz * dz) - tree.trunkRadius;
}

float landingTilt(const World& world, const Tree& t, float yaw) {
    const float H = treeHeight(t);
    const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
    const Vec3 pivot{t.x, t.y + kStumpHeight * t.scale, t.z};
    // Erster Winkel, bei dem Stamm oder Krone den Boden berühren (die Krone stützt ihn etwas ab)
    struct Probe {
        float along, clearance;
    };
    const Probe probes[] = {{0.3f, t.trunkRadius + 0.05f}, {0.55f, t.trunkRadius}, {0.75f, t.crownRadius * 0.35f}};
    for (float tilt = 0.4f; tilt < 1.68f; tilt += 0.01f) {
        for (const Probe& p : probes) {
            const Vec3 at = pivot + (dir * std::sin(tilt) + Vec3{0, std::cos(tilt), 0}) * (p.along * H);
            if (at.y <= world.terrain().heightAt(at.x, at.z) + p.clearance) return tilt;
        }
    }
    return 1.68f;
}

float fallTilt(const Tree& tree, float landing, float seconds, bool* landed) {
    // Starrer Stab, der um seinen Fuß kippt: θ'' = 3g / (2L) · sin θ. Fester Zeitschritt ab dem Fällen, damit
    // jeder, der dieselbe Zeit einsetzt, genau dieselbe Neigung bekommt.
    const float L = std::max(treeHeight(tree), 2.0f);
    float tilt = 0.02f, speed = 0.08f;
    int bounces = 0;
    for (float t = 0; t < seconds; t += kFallStep) {
        speed += 1.5f * kGravity / L * std::sin(std::max(tilt, 0.01f)) * kFallStep;
        tilt += speed * kFallStep;
        if (tilt < landing) continue;
        tilt = landing; // aufschlagen und etwas zurückfedern
        speed = -speed * 0.22f;
        if (++bounces >= 2 || std::abs(speed) < 0.1f) {
            if (landed) *landed = true;
            return landing;
        }
    }
    if (landed) *landed = false;
    return tilt;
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

bool Forest::chop(const World& world, int tree, double now, float fallYaw, Race race) {
    if (!standing(tree)) return false;
    const Tree& t = world.trees()[(size_t)tree];
    Life& life = trees_[(size_t)tree];
    life.damage += raceDef(race).chopPower;
    life.since = now;
    ++revision_;
    if (life.damage < treeToughness(t)) return false;
    life.felled = true;
    life.damage = 0;
    startFall(world, tree, fallYaw, now);
    return true;
}

void Forest::startFall(const World& world, int tree, float fallYaw, double since) {
    Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    // Wie im Netz gerundet, damit Server und Clients denselben Stamm an derselben Stelle haben
    life.fallYaw = fallYawFromByte(fallYawToByte(fallYaw));
    life.landing = landingTilt(world, t, life.fallYaw);
    life.since = since;
    life.hasFall = true;
    // Dauer bis zum Liegen: die Fallkurve so lange abtasten, bis sie "gelandet" meldet
    life.fallSeconds = 0;
    for (bool landed = false; !landed && life.fallSeconds < 6.0f;) {
        life.fallSeconds += 0.05f;
        fallTilt(t, life.landing, life.fallSeconds, &landed);
    }
}

bool Forest::fallOf(int tree, double now, float& yaw, float& landing, double& seconds) const {
    if (!valid(tree) || !trees_[(size_t)tree].felled || !trees_[(size_t)tree].hasFall) return false;
    const Life& life = trees_[(size_t)tree];
    yaw = life.fallYaw;
    landing = life.landing;
    seconds = now - life.since;
    return true;
}

void Forest::logs(const World& world, double now, std::vector<LogCollider>& out) const {
    out.clear();
    for (size_t i = 0; i < trees_.size(); ++i) {
        const Life& life = trees_[i];
        if (!life.felled || !life.hasFall) continue;
        const double age = now - life.since;
        if (age < life.fallSeconds || age >= kLogSeconds) continue; // fällt noch bzw. schon verschwunden
        const Tree& t = world.trees()[i];
        const Vec3 pivot{t.x, t.y + kStumpHeight * t.scale, t.z};
        const Vec3 dir = Vec3{std::sin(life.fallYaw), 0, -std::cos(life.fallYaw)} * std::sin(life.landing) +
                         Vec3{0, std::cos(life.landing), 0};
        const float H = treeHeight(t);
        out.push_back({pivot + dir * 0.1f, pivot + dir * (kLogLength * H), t.trunkRadius * kLogRadius});
        const float crownFrom = t.type == TreeType::Conifer ? kConiferCrownFrom : kBroadleafCrownFrom;
        // Die runde Kappe der Kapsel reicht bis zum Kronenansatz zurück (bei Fichten fast bis zum Stumpf)
        out.push_back({.a = pivot + dir * (crownFrom * H),
                       .b = pivot + dir * (kCrownTo * H),
                       .radius = t.crownRadius * kLyingCrownRadius,
                       .walkable = false});
    }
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

void Forest::exportState(double now, std::vector<uint16_t>& felled, std::vector<Damage>& damaged,
                         std::vector<Fall>& falls) const {
    felled.clear();
    damaged.clear();
    falls.clear();
    for (size_t i = 0; i < trees_.size(); ++i) {
        const Life& life = trees_[i];
        if (life.felled) {
            felled.push_back((uint16_t)i);
            const double age = now - life.since;
            if (life.hasFall && age < kRecentFallSeconds && falls.size() < kMaxFalls)
                falls.push_back({(uint16_t)i, fallYawToByte(life.fallYaw), (uint8_t)std::min(255.0, age * 4.0)});
        } else if (life.damage > 0 && damaged.size() < kMaxDamaged) {
            damaged.push_back({(uint16_t)i, (uint8_t)std::min(life.damage, 255)});
        }
    }
}

void Forest::applyRemote(const World& world, double now, size_t first, size_t end, std::span<const uint16_t> felled,
                         std::span<const Damage> damaged, std::span<const Fall> falls) {
    end = std::min(end, trees_.size());
    size_t next = 0; // felled ist aufsteigend: gemeinsam mit i durchlaufen
    for (size_t i = first; i < end; ++i) {
        while (next < felled.size() && felled[next] < i) ++next;
        const bool isFelled = next < felled.size() && felled[next] == i;
        if (!isFelled) trees_[i] = {}; // steht (wieder): Fall vergessen
        trees_[i].felled = isFelled;
        trees_[i].damage = 0;
    }
    for (const Damage& d : damaged)
        if (valid(d.tree) && !trees_[d.tree].felled) trees_[d.tree].damage = d.damage;
    // Neue Fälle übernehmen (bekannte nicht: die Zeit läuft hier schon mit, jede Nachricht hat eigene Laufzeit)
    for (const Fall& f : falls)
        if (valid(f.tree) && trees_[f.tree].felled && !trees_[f.tree].hasFall)
            startFall(world, f.tree, fallYawFromByte(f.direction), now - f.age * 0.25);
    ++revision_;
}
