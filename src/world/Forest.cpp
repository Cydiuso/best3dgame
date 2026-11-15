#include "world/Forest.h"

#include <algorithm>
#include <cmath>

#include "math/Noise.h"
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

int woodFromTree(const Tree&, Race race) { return 1 + raceDef(race).bonusWood; }

int billetCount(const Tree& tree) {
    const float size = tree.scale * (tree.type == TreeType::Broadleaf ? 1.15f : 1.0f);
    return std::clamp((int)std::lround(size * 6.0f - 1.0f), 4, kMaxBillets);
}

BilletSpot billetSpot(const World& world, int tree, float fallYaw, int index) {
    const Tree& t = world.trees()[(size_t)tree];
    const int count = billetCount(t);
    // Gleichmäßig entlang des (liegenden) festen Stamms, etwas gestreut, zu beiden Seiten daneben
    const float length = kLogLength * treeHeight(t);
    const float along = length * (0.12f + 0.8f * ((float)index + 0.5f + 0.6f * (hashToUnit(tree, index, 911) - 0.5f)) /
                                              (float)count);
    const float side = (index % 2 == 0 ? 1.0f : -1.0f) * (0.5f + 0.9f * hashToUnit(tree, index, 912));
    const Vec3 dir{std::sin(fallYaw), 0, -std::cos(fallYaw)}, across{std::cos(fallYaw), 0, std::sin(fallYaw)};
    const float x = t.x + dir.x * along + across.x * side, z = t.z + dir.z * along + across.z * side;
    return {{x, world.terrain().heightAt(x, z), z}, fallYaw + (hashToUnit(tree, index, 913) - 0.5f) * 2.4f};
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

bool Forest::hasLog(int tree, double now) const {
    if (!valid(tree)) return false;
    const Life& life = trees_[(size_t)tree];
    const double age = now - life.since;
    return life.felled && life.hasFall && age >= life.fallSeconds && age < kLogSeconds;
}

bool Forest::logCapsule(const World& world, int tree, double now, LogCollider& out) const {
    if (!hasLog(tree, now)) return false;
    const Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    const Vec3 pivot{t.x, t.y + kStumpHeight * t.scale, t.z};
    const Vec3 dir = Vec3{std::sin(life.fallYaw), 0, -std::cos(life.fallYaw)} * std::sin(life.landing) +
                     Vec3{0, std::cos(life.landing), 0};
    out = {pivot + dir * 0.1f, pivot + dir * (kLogLength * treeHeight(t)), t.trunkRadius * kLogRadius};
    return true;
}

int Forest::findLog(const World& world, const Vec3& feet, float yaw, double now) const {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestAngle = 1e9f;
    for (size_t i = 0; i < trees_.size(); ++i) {
        LogCollider log;
        if (!trees_[i].felled || !logCapsule(world, (int)i, now, log)) continue;
        // Nächster Punkt der Mittellinie (waagrecht), Abstand bis zur Oberfläche wie bei stehenden Stämmen
        const float dx = log.b.x - log.a.x, dz = log.b.z - log.a.z;
        const float lenSq = std::max(dx * dx + dz * dz, 1e-6f);
        const float k = std::clamp(((feet.x - log.a.x) * dx + (feet.z - log.a.z) * dz) / lenSq, 0.0f, 1.0f);
        const Vec3 p = log.a + (log.b - log.a) * k;
        const Vec3 to{p.x - feet.x, 0, p.z - feet.z};
        const float centerDist = std::max(length(to), 1e-3f);
        if (centerDist - log.radius > kChopReach || std::abs(p.y - feet.y) > 2.0f) continue;
        const float angle = std::acos(std::clamp(dot(forward, to * (1.0f / centerDist)), -1.0f, 1.0f)) -
                            std::atan2(log.radius, centerDist);
        // Der Stamm ist lang: zählt, ob der Blick irgendwo auf ihn zeigt – grob über den Winkel zum nächsten Punkt
        // und zur Länge, die vor dem Spieler liegt
        if (angle < kChopAim + 0.5f && angle < bestAngle) {
            bestAngle = angle;
            best = (int)i;
        }
    }
    return best;
}

float Forest::logDistance(const World& world, int tree, const Vec3& feet, double now) const {
    LogCollider log;
    if (!logCapsule(world, tree, now, log)) return 1e9f;
    const float dx = log.b.x - log.a.x, dz = log.b.z - log.a.z;
    const float lenSq = std::max(dx * dx + dz * dz, 1e-6f);
    const float k = std::clamp(((feet.x - log.a.x) * dx + (feet.z - log.a.z) * dz) / lenSq, 0.0f, 1.0f);
    const Vec3 p = log.a + (log.b - log.a) * k;
    return std::hypot(p.x - feet.x, p.z - feet.z) - log.radius;
}

bool Forest::chopLog(const World& world, int tree, double now) {
    if (!hasLog(tree, now)) return false;
    Life& life = trees_[(size_t)tree];
    ++revision_;
    if (++life.logChops < kLogChops) return false;
    life.hasFall = false; // zerhackt: kein liegender Stamm mehr, der Stumpf bleibt bis zum Nachwachsen
    life.logChops = 0;
    life.billets = (uint8_t)((1u << billetCount(world.trees()[(size_t)tree])) - 1u);
    life.billetsSince = now;
    return true;
}

void Forest::piles(std::vector<BilletPile>& out) const {
    out.clear();
    for (size_t i = 0; i < trees_.size(); ++i)
        if (trees_[i].billets != 0) out.push_back({(uint16_t)i, fallYawToByte(trees_[i].fallYaw), trees_[i].billets});
}

int Forest::findBillet(const World& world, const Vec3& feet, float yaw, int& index) const {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestScore = 1e9f;
    for (size_t i = 0; i < trees_.size(); ++i) {
        const Life& life = trees_[i];
        if (life.billets == 0) continue;
        const Tree& t = world.trees()[i];
        if (std::abs(t.x - feet.x) > 20.0f || std::abs(t.z - feet.z) > 20.0f) continue; // Scheite liegen am Stamm
        for (int k = 0; k < kMaxBillets; ++k) {
            if (!(life.billets & (1u << k))) continue;
            const BilletSpot s = billetSpot(world, (int)i, life.fallYaw, k);
            const Vec3 to{s.pos.x - feet.x, 0, s.pos.z - feet.z};
            const float dist = length(to);
            if (dist > kBilletReach || std::abs(s.pos.y - feet.y) > 2.0f) continue;
            // Bevorzugt, was vor einem liegt; ganz nah zählt jede Richtung
            const float facing = dist < 0.8f ? 1.0f : dot(forward, to * (1.0f / dist));
            if (facing < 0.3f) continue;
            const float score = dist * (2.0f - facing);
            if (score < bestScore) {
                bestScore = score;
                best = (int)i;
                index = k;
            }
        }
    }
    return best;
}

bool Forest::takeBillet(int tree, int index) {
    if (!valid(tree) || index < 0 || index >= kMaxBillets) return false;
    Life& life = trees_[(size_t)tree];
    if (!(life.billets & (1u << index))) return false;
    life.billets = (uint8_t)(life.billets & ~(1u << index));
    ++revision_;
    return true;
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
        LogCollider trunk;
        if (logCapsule(world, (int)i, now, trunk)) out.push_back(trunk);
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
        if (life.billets != 0 && now - life.billetsSince >= kBilletSeconds) {
            life.billets = 0;
            changed = true;
        }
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
                         std::vector<Fall>& falls, std::vector<BilletPile>& billets) const {
    piles(billets);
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
                         std::span<const Damage> damaged, std::span<const Fall> falls,
                         std::span<const BilletPile> billets) {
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
    // Zerhackte Stämme: der Server schickt für jeden liegenden Stamm einen Fall mit – fehlt er, ist der Stamm weg
    std::vector<bool> inFalls(end > first ? end - first : 0, false);
    for (const Fall& f : falls)
        if (f.tree >= first && f.tree < end) inFalls[f.tree - first] = true;
    for (size_t i = first; i < end; ++i)
        if (trees_[i].felled && trees_[i].hasFall && !inFalls[i - first]) trees_[i].hasFall = false;
    // Scheite: Stand des Servers; neu aufgetauchte gelten ab jetzt (fliegen erst noch, siehe kBilletFlight)
    std::vector<uint8_t> masks(end > first ? end - first : 0, 0);
    for (const BilletPile& p : billets)
        if (p.tree >= first && p.tree < end) {
            masks[p.tree - first] = p.mask;
            if (trees_[p.tree].billets == 0) {
                trees_[p.tree].billetsSince = now;
                trees_[p.tree].fallYaw = fallYawFromByte(p.direction);
            }
        }
    for (size_t i = first; i < end; ++i) trees_[i].billets = masks[i - first];
    // Neue Fälle übernehmen (bekannte nicht: die Zeit läuft hier schon mit, jede Nachricht hat eigene Laufzeit)
    for (const Fall& f : falls)
        if (valid(f.tree) && trees_[f.tree].felled && !trees_[f.tree].hasFall)
            startFall(world, f.tree, fallYawFromByte(f.direction), now - f.age * 0.25);
    ++revision_;
}
