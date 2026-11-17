#include "world/Forest.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "math/Noise.h"
#include "world/World.h"

namespace {
constexpr double kRecentFallSeconds = kLogSeconds; // so lange wird die Fallrichtung mitgeschickt
constexpr size_t kMaxDamaged = 64, kMaxFalls = 48;
constexpr float  kGravity = 9.81f;
constexpr float  kFallStep = 1.0f / 240.0f; // s, fester Schritt der Fallkurve (überall gleich)
constexpr float  kLogLength = 0.75f;        // fester Stamm als Anteil der Baumhöhe (darüber die nachgiebige Krone)
constexpr float  kLogRadius = 0.85f;        // mittlerer Radius als Anteil des Stammfußes (verjüngt sich)

// Punkt der Strecke a..b, der waagrecht am nächsten an p liegt
Vec3 closestOnSegmentXZ(const LogCollider& s, const Vec3& p) {
    const float dx = s.b.x - s.a.x, dz = s.b.z - s.a.z;
    const float lenSq = std::max(dx * dx + dz * dz, 1e-6f);
    const float k = std::clamp(((p.x - s.a.x) * dx + (p.z - s.a.z) * dz) / lenSq, 0.0f, 1.0f);
    return s.a + (s.b - s.a) * k;
}

// Kleinster Abstand² zweier Strecken p1..q1 und p2..q2 (nach Ericson, Real-Time Collision Detection 5.1.9)
float segmentDistanceSq(const Vec3& p1, const Vec3& q1, const Vec3& p2, const Vec3& q2) {
    const Vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
    const float a = dot(d1, d1), e = dot(d2, d2), f = dot(d2, r);
    float s = 0, t = 0;
    if (a <= 1e-8f && e <= 1e-8f) return dot(r, r);
    if (a <= 1e-8f) {
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = dot(d1, r);
        if (e <= 1e-8f) {
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = dot(d1, d2), denom = a * e - b * b;
            s = denom > 1e-8f ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0) {
                t = 0;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1) {
                t = 1;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    const Vec3 d = (p1 + d1 * s) - (p2 + d2 * t);
    return dot(d, d);
}

// Zeit seit dem Fällen, bis die Fallkurve (vor dem Aufschlag) die Neigung tilt erreicht, und die Winkelgeschwindigkeit
// dort – dieselben Schritte wie fallTilt
float curveTimeAt(const Tree& tree, float tilt, float& speedOut) {
    const float L = std::max(treeHeight(tree), 2.0f);
    float at = 0.02f, speed = 0.08f, seconds = 0;
    while (at < tilt && seconds < 10.0f) {
        speed += 1.5f * kGravity / L * std::sin(std::max(at, 0.01f)) * kFallStep;
        at += speed * kFallStep;
        seconds += kFallStep;
    }
    speedOut = speed;
    return seconds;
}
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
    return std::clamp((int)std::lround(size * 6.0f - 1.0f), 4, kMaxChopBillets);
}

int crownBilletCount(const Tree& tree) { return tree.scale * (tree.type == TreeType::Broadleaf ? 1.15f : 1.0f) > 1.05f ? 2 : 1; }

Vec3 billetHalf(const Tree& t) {
    const float thick = std::clamp(t.trunkRadius * 0.5f, 0.08f, 0.14f);
    return {0.3f, thick * 0.8f, thick};
}

BilletSpot billetSpot(const World& world, int tree, float yaw, float originX, float originZ, int index) {
    const Tree& t = world.trees()[(size_t)tree];
    const int count = billetCount(t);
    // Gleichmäßig entlang des (liegenden) festen Stamms, etwas gestreut, zu beiden Seiten daneben
    const float length = kLogLength * treeHeight(t);
    const float along = length * (0.12f + 0.8f * ((float)index + 0.5f + 0.6f * (hashToUnit(tree, index, 911) - 0.5f)) /
                                              (float)count);
    const float side = (index % 2 == 0 ? 1.0f : -1.0f) * (0.5f + 0.9f * hashToUnit(tree, index, 912));
    const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)}, across{std::cos(yaw), 0, std::sin(yaw)};
    const float x = originX + dir.x * along + across.x * side, z = originZ + dir.z * along + across.z * side;
    return {{x, world.terrain().heightAt(x, z), z}, yaw + (hashToUnit(tree, index, 913) - 0.5f) * 2.4f};
}

LogShape logShape(const Tree& t) {
    const float bottom = t.trunkRadius * 0.95f;
    return {kLogLength * treeHeight(t), bottom, std::max(bottom * 0.4f, 0.05f)};
}

Vec3 logPivot(const Tree& t) { return {t.x, t.y + kStumpHeight * t.scale, t.z}; }

Quat tiltTurn(float tilt, float yaw) {
    if (tilt == 0.0f) return {};
    const Vec3 dir{std::sin(yaw), 0, -std::cos(yaw)};
    return quatFromAxisAngle(Vec3{dir.z, 0, -dir.x}, tilt); // Achse = cross(oben, dir): oben kippt Richtung dir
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

float fallTilt(const Tree& tree, float landing, float seconds, bool* landed, float* speedOut, bool* impact) {
    // Starrer Stab, der um seinen Fuß kippt: θ'' = 3g / (2L) · sin θ. Fester Zeitschritt ab dem Fällen, damit
    // jeder, der dieselbe Zeit einsetzt, genau dieselbe Neigung bekommt.
    const float L = std::max(treeHeight(tree), 2.0f);
    float tilt = 0.02f, speed = 0.08f;
    int bounces = 0;
    if (impact) *impact = false;
    for (float t = 0; t < seconds; t += kFallStep) {
        speed += 1.5f * kGravity / L * std::sin(std::max(tilt, 0.01f)) * kFallStep;
        tilt += speed * kFallStep;
        if (tilt < landing) continue;
        tilt = landing; // aufschlagen und etwas zurückfedern
        if (impact) *impact = true;
        speed = -speed * 0.22f;
        if (++bounces >= 2 || std::abs(speed) < 0.1f) {
            if (landed) *landed = true;
            if (speedOut) *speedOut = 0.0f;
            return landing;
        }
    }
    if (landed) *landed = false;
    if (speedOut) *speedOut = speed;
    return tilt;
}

void Forest::reset(size_t treeCount) {
    trees_.assign(treeCount, {});
    syncFlags();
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
    return life.felled && life.hasFall && age >= life.impactSeconds && age < kLogSeconds;
}

void logLocalPath(const World& world, const Tree& t, std::vector<TrunkPoint>& out) {
    std::vector<TrunkPoint> path;
    world.trunkPath(t, path);
    out.clear();
    const Vec3 pivot = logPivot(t);
    for (size_t k = 0; k + 1 < path.size(); ++k) {
        const TrunkPoint& a = path[k];
        const TrunkPoint& b = path[k + 1];
        if (b.pos.y <= pivot.y) continue;
        if (out.empty()) { // erster Punkt genau auf der Schnittfläche
            const float s = std::clamp((pivot.y - a.pos.y) / std::max(b.pos.y - a.pos.y, 1e-4f), 0.0f, 1.0f);
            out.push_back({a.pos + (b.pos - a.pos) * s - pivot, a.radius + (b.radius - a.radius) * s});
        }
        out.push_back({b.pos - pivot, b.radius});
    }
    if (out.size() < 2) { // kein Modellstamm (sollte nicht vorkommen): gerade wie früher
        const LogShape s = logShape(t);
        out = {{{0, 0, 0}, s.bottomRadius}, {{0, s.length, 0}, s.topRadius}};
    }
}

LogPose Forest::poseOrCurve(const World& world, int tree) const {
    const Life& life = trees_[(size_t)tree];
    // Frei: wo die Physik ihn hat; sonst (Client, bevor die erste Lage ankommt) am Landewinkel
    return life.hasPose ? life.pose : LogPose{logPivot(world.trees()[(size_t)tree]), tiltTurn(life.landing, life.fallYaw)};
}

bool Forest::logSegments(const World& world, int tree, double now, std::vector<LogCollider>& out) const {
    if (!hasLog(tree, now)) return false;
    std::vector<TrunkPoint> path;
    logLocalPath(world, world.trees()[(size_t)tree], path);
    const LogPose pose = poseOrCurve(world, tree);
    for (size_t k = 0; k + 1 < path.size(); ++k)
        out.push_back({pose.base + rotate(pose.turn, path[k].pos), pose.base + rotate(pose.turn, path[k + 1].pos),
                       (path[k].radius + path[k + 1].radius) * 0.5f});
    return true;
}

bool Forest::logCapsule(const World& world, int tree, double now, LogCollider& out) const {
    std::vector<LogCollider> parts;
    if (!logSegments(world, tree, now, parts) || parts.empty()) return false;
    float radius = 0;
    for (const LogCollider& p : parts) radius += p.radius;
    out = {parts.front().a, parts.back().b, radius / (float)parts.size()};
    return true;
}

LogPose Forest::curvePose(const World& world, int tree, double now) const {
    if (!valid(tree)) return {};
    const Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    return {logPivot(t), tiltTurn(fallTilt(t, life.landing, (float)(now - life.since)), life.fallYaw)};
}

bool Forest::logPose(int tree, LogPose& out) const {
    if (!valid(tree) || !trees_[(size_t)tree].hasPose) return false;
    out = trees_[(size_t)tree].pose;
    return true;
}

void Forest::setLogPose(int tree, const LogPose& pose) {
    if (!valid(tree)) return;
    Life& life = trees_[(size_t)tree];
    life.pose = life.target = pose;
    life.hasPose = true;
}

void Forest::setLogPoseTarget(const World& world, int tree, const LogPose& pose, double now) {
    if (!valid(tree) || !trees_[(size_t)tree].felled || !trees_[(size_t)tree].hasFall) return;
    Life& life = trees_[(size_t)tree];
    // Erste Lage: von dort, wo die Fallkurve den Stamm gerade zeigt, hingleiten (kein Sprung)
    if (!life.hasPose) life.pose = curvePose(world, tree, now);
    life.target = pose;
    life.hasPose = true;
}

void Forest::approachLogPoses(float dt) {
    // Etwa 1/12 s hinter dem Server her: weich genug für 20 Pakete/s, ohne merklich nachzuhinken
    const float k = 1.0f - std::exp(-dt * 12.0f);
    for (Life& life : trees_) {
        if (life.hasPose) {
            life.pose.base = life.pose.base + (life.target.base - life.pose.base) * k;
            life.pose.turn = nlerp(life.pose.turn, life.target.turn, k);
        }
        for (int i = 0; life.billetPosed && i < kMaxBillets; ++i) {
            if (!(life.billetPosed & (1u << i))) continue;
            LogPose& p = life.billetPose[i];
            p.base = p.base + (life.billetTarget[i].base - p.base) * k;
            p.turn = nlerp(p.turn, life.billetTarget[i].turn, k);
        }
    }
}

void Forest::lyingLogs(double now, std::vector<uint16_t>& out) const {
    out.clear();
    for (size_t i = 0; i < trees_.size(); ++i)
        if (hasLog((int)i, now)) out.push_back((uint16_t)i);
}

Vec3 Forest::billetOrigin(const World& world, int tree) const {
    const Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    const float x = t.x + life.billetDX, z = t.z + life.billetDZ;
    return {x, world.terrain().heightAt(x, z), z};
}

BilletSpot Forest::billetSpotOf(const World& world, int tree, int index) const {
    LogPose pose;
    if (!billetPose(tree, index, pose)) { // noch keine Lage: wo er entsteht, auf dem Boden darunter
        const BilletStart s = billetStart(world, tree, index);
        pose = {{s.pos.x, world.terrain().heightAt(s.pos.x, s.pos.z), s.pos.z}, s.turn};
    } else {
        pose.base.y -= billetHalf(world.trees()[(size_t)tree]).y; // Lage = Mitte, der Platz liegt am Boden
    }
    const Vec3 along = rotate(pose.turn, {1, 0, 0});
    return {pose.base, std::atan2(along.z, along.x)};
}

BilletStart Forest::billetStart(const World& world, int tree, int index) const {
    const Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    const Vec3 half = billetHalf(t);
    const Vec3 up{0, 1, 0};
    auto aroundY = [](float yaw) { return quatFromAxisAngle({0, 1, 0}, -yaw); }; // wie die Drehung im Renderer
    if (index >= kCrownBilletFirst) {
        // Aus der Krone: wo sie beim Aufschlag liegt (Landewinkel), etwas versetzt, fallen auf den Boden
        const int k = index - kCrownBilletFirst;
        const float H = treeHeight(t);
        const Vec3 across{std::cos(life.fallYaw), 0, std::sin(life.fallYaw)};
        const float side = k == 0 ? 0.5f : -0.5f;
        const Vec3 pos = logPivot(t) + rotate(tiltTurn(life.landing, life.fallYaw), {0, H * (0.68f + 0.12f * (float)k), 0}) +
                         across * side + up * 0.6f;
        return {pos, up * 1.2f + across * (side * 1.6f), aroundY(life.fallYaw + (hashToUnit(tree, index, 913) - 0.5f) * 2.4f)};
    }
    // Vom Zerhacken: aus dem Stamm über ihm, zu beiden Seiten hinaus (dort, wo der Stamm beim Zerhacken lag)
    const BilletSpot ground = billetSpot(world, tree, life.billetYaw, t.x + life.billetDX, t.z + life.billetDZ, index);
    const Vec3 dir{std::sin(life.billetYaw), 0, -std::cos(life.billetYaw)};
    const Vec3 origin{t.x + life.billetDX, 0, t.z + life.billetDZ};
    const float along = std::max(0.0f, dot(Vec3{ground.pos.x - origin.x, 0, ground.pos.z - origin.z}, dir));
    const Vec3 onLog = origin + dir * along;
    const Vec3 pos{onLog.x, world.terrain().heightAt(onLog.x, onLog.z) + logShape(t).bottomRadius * 1.6f + half.y,
                   onLog.z};
    Vec3 out = ground.pos - pos;
    out.y = 0;
    const float dist = std::max(length(out), 0.1f);
    // Flugbahn ungefähr auf den alten Platz zu (0,6 s), danach rollen und kippen sie, wie sie fallen
    return {pos, out * (1.0f / dist) * (dist / 0.6f) + up * 2.6f, aroundY(ground.yaw)};
}

bool Forest::billetPose(int tree, int index, LogPose& out) const {
    if (!valid(tree) || index < 0 || index >= kMaxBillets) return false;
    const Life& life = trees_[(size_t)tree];
    if (!(life.billets & life.billetPosed & (1u << index))) return false;
    out = life.billetPose[index];
    return true;
}

void Forest::setBilletPose(int tree, int index, const LogPose& pose) {
    if (!valid(tree) || index < 0 || index >= kMaxBillets) return;
    Life& life = trees_[(size_t)tree];
    life.billetPose[index] = life.billetTarget[index] = pose;
    life.billetPosed = (uint16_t)(life.billetPosed | (1u << index));
}

void Forest::setBilletPoseTarget(int tree, int index, const LogPose& pose) {
    if (!valid(tree) || index < 0 || index >= kMaxBillets) return;
    Life& life = trees_[(size_t)tree];
    if (!(life.billetPosed & (1u << index))) life.billetPose[index] = pose; // erste Lage: gleich dort
    life.billetTarget[index] = pose;
    life.billetPosed = (uint16_t)(life.billetPosed | (1u << index));
}

void Forest::spawnCrownBillets(const World& world, int tree, double now) {
    if (!valid(tree)) return;
    Life& life = trees_[(size_t)tree];
    if (life.billets == 0) {
        life.billetsSince = now;
        life.billetYaw = fallYawFromByte(fallYawToByte(life.fallYaw));
    }
    for (int k = 0; k < crownBilletCount(world.trees()[(size_t)tree]); ++k)
        life.billets = (uint16_t)(life.billets | (1u << (kCrownBilletFirst + k)));
    ++revision_;
}

int Forest::findLog(const World& world, const Vec3& feet, float yaw, double now) const {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestAngle = 1e9f;
    std::vector<LogCollider> parts;
    for (size_t i = 0; i < trees_.size(); ++i) {
        parts.clear();
        if (!trees_[i].felled || !logSegments(world, (int)i, now, parts)) continue;
        // Nächster Punkt der (krummen) Mittellinie, waagrecht; Abstand bis zur Oberfläche wie bei stehenden Stämmen
        LogCollider log{};
        Vec3 p{};
        float bestDist = 1e9f;
        for (const LogCollider& part : parts) {
            const Vec3 q = closestOnSegmentXZ(part, feet);
            const float d = std::hypot(q.x - feet.x, q.z - feet.z) - part.radius;
            if (d < bestDist) {
                bestDist = d;
                p = q;
                log = part;
            }
        }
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
    std::vector<LogCollider> parts;
    if (!logSegments(world, tree, now, parts)) return 1e9f;
    float best = 1e9f;
    for (const LogCollider& part : parts) {
        const Vec3 p = closestOnSegmentXZ(part, feet);
        best = std::min(best, std::hypot(p.x - feet.x, p.z - feet.z) - part.radius);
    }
    return best;
}

bool Forest::chopLog(const World& world, int tree, double now) {
    if (!hasLog(tree, now)) return false;
    Life& life = trees_[(size_t)tree];
    ++revision_;
    if (++life.logChops < kLogChops) return false;
    // Scheite dort, wo der Stamm jetzt liegt (er kann weggerollt sein): unteres Ende und waagrechte Richtung
    LogCollider log;
    logCapsule(world, tree, now, log);
    const Tree& t = world.trees()[(size_t)tree];
    life.billetYaw = fallYawFromByte(fallYawToByte(std::atan2(log.b.x - log.a.x, -(log.b.z - log.a.z))));
    // Wie im Netz gerundet (BilletPile::dx, dz), damit Server und Clients die Scheite an derselben Stelle haben
    life.billetDX = std::round((log.a.x - t.x) / kBilletOriginStep) * kBilletOriginStep;
    life.billetDZ = std::round((log.a.z - t.z) / kBilletOriginStep) * kBilletOriginStep;
    life.hasFall = false; // zerhackt: kein liegender Stamm mehr, der Stumpf bleibt bis zum Nachwachsen
    life.hasPose = false;
    life.logChops = 0;
    life.billets = (uint16_t)(life.billets | ((1u << billetCount(world.trees()[(size_t)tree])) - 1u)); // Krone bleibt
    life.billetsSince = now;
    return true;
}

void Forest::piles(std::vector<BilletPile>& out) const {
    out.clear();
    for (size_t i = 0; i < trees_.size(); ++i) {
        const Life& life = trees_[i];
        if (life.billets == 0) continue;
        // Ursprung gegenüber dem Fußpunkt des Baums (ohne World: aus dem gespeicherten Abstand)
        out.push_back({(uint16_t)i, fallYawToByte(life.billetYaw), life.billets,
                       (int16_t)std::lround(life.billetDX / kBilletOriginStep),
                       (int16_t)std::lround(life.billetDZ / kBilletOriginStep)});
    }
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
            const BilletSpot s = billetSpotOf(world, (int)i, k);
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
    life.billets = (uint16_t)(life.billets & ~(1u << index));
    life.billetPosed = (uint16_t)(life.billetPosed & ~(1u << index));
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
    fell(world, tree, fallYaw, now);
    return true;
}

void Forest::fell(const World& world, int tree, float fallYaw, double since) {
    Life& life = trees_[(size_t)tree];
    life.felled = true;
    life.damage = 0;
    felledFlags_[(size_t)tree] = 1;
    startFall(world, tree, fallYaw, since);
    planFallHits(world, tree);
}

bool Forest::hitTree(const World& world, int tree, int damage, float pushYaw, double now) {
    if (!standing(tree) || damage <= 0) return false;
    Life& life = trees_[(size_t)tree];
    life.damage = std::min(life.damage + damage, 255);
    life.since = now;
    ++revision_;
    if (life.damage < treeToughness(world.trees()[(size_t)tree])) return false;
    // Umgestoßen: beginnt mit etwas Schwung (ein Stück in seiner Fallkurve), nicht aus dem Stand
    fell(world, tree, pushYaw, now - kKnockHeadStart);
    knocked_.push_back((uint16_t)tree);
    return true;
}

bool Forest::applyFallHits(const World& world, double now) {
    bool changed = false;
    for (size_t k = 0; k < falling_.size();) {
        Life& life = trees_[falling_[k]];
        while (life.felled && life.hasFall && life.hitsApplied < life.hitCount &&
               now - life.since >= life.hits[life.hitsApplied].at) {
            const Life::FallHit hit = life.hits[life.hitsApplied++];
            hitTree(world, hit.tree, hit.damage, hit.yaw, now); // kann falling_ verlängern (Domino)
            changed = true;
        }
        if (!life.felled || !life.hasFall || life.hitsApplied >= life.hitCount)
            falling_.erase(falling_.begin() + (ptrdiff_t)k);
        else
            ++k;
    }
    return changed;
}

bool Forest::fallHits(int faller, int tree) const {
    if (!valid(faller)) return false;
    const Life& life = trees_[(size_t)faller];
    for (int k = 0; k < life.hitCount; ++k)
        if (life.hits[k].tree == tree) return true;
    return false;
}

void Forest::planFallHits(const World& world, int tree) {
    Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    const Vec3 pivot = logPivot(t);
    const Vec3 dir{std::sin(life.fallYaw), 0, -std::cos(life.fallYaw)};
    const Vec3 across{std::cos(life.fallYaw), 0, std::sin(life.fallYaw)};
    std::vector<TrunkPoint> local;
    logLocalPath(world, t, local);
    // Trägheitsmoment um die Schnittfläche (kg m²) – Energie des Stoßes = ½ I ω²
    float inertia = 0, reach = 0;
    for (size_t k = 0; k + 1 < local.size(); ++k) {
        const float len = length(local[k + 1].pos - local[k].pos);
        const float r = (local[k].radius + local[k + 1].radius) * 0.5f;
        const Vec3 mid = (local[k].pos + local[k + 1].pos) * 0.5f;
        inertia += 650.0f * kPi * r * r * len * dot(mid, mid); // 650 kg/m³ wie in der Physik
        reach = std::max(reach, length(local[k + 1].pos));
    }

    struct Contact {
        float tilt;
        int   tree;
        float along, side;
    };
    std::vector<Contact> contacts;
    std::vector<TrunkPoint> other;
    std::vector<Vec3> moved(local.size());
    const std::span<const Tree> trees = world.trees();
    for (size_t i = 0; i < trees.size() && i < trees_.size(); ++i) {
        const Tree& n = trees[i];
        if ((int)i == tree || trees_[i].felled) continue;
        const float ox = n.trunkX - pivot.x, oz = n.trunkZ - pivot.z;
        const float along = ox * dir.x + oz * dir.z, side = ox * across.x + oz * across.z;
        if (along < -1.0f || along > reach + 1.0f || std::abs(side) > 3.0f) continue;
        // Sein Stamm bis kTrunkColliderHeight (wie der Körper in der Physik)
        world.trunkPath(n, other);
        size_t count = 0;
        float spread = 0;
        while (count + 1 < other.size() && other[count].pos.y - n.y <= kTrunkColliderHeight) ++count;
        if (count == 0) continue;
        for (size_t k = 0; k <= count; ++k)
            spread = std::max(spread, std::hypot(other[k].pos.x - n.trunkX, other[k].pos.z - n.trunkZ) + other[k].radius);
        const Vec3 center{n.trunkX, 0, n.trunkZ};
        auto touches = [&](float tilt) {
            const Quat q = tiltTurn(tilt, life.fallYaw);
            for (size_t k = 0; k < local.size(); ++k) moved[k] = pivot + rotate(q, local[k].pos);
            for (size_t j = 0; j + 1 < local.size(); ++j) {
                const float rj = std::max(local[j].radius, local[j + 1].radius);
                const Vec3 near = closestOnSegmentXZ({moved[j], moved[j + 1], 0}, center);
                if (std::hypot(near.x - center.x, near.z - center.z) > spread + rj) continue; // weit daneben
                for (size_t k = 0; k < count; ++k) {
                    const float r = rj + std::max(other[k].radius, other[k + 1].radius);
                    if (segmentDistanceSq(moved[j], moved[j + 1], other[k].pos, other[k + 1].pos) < r * r) return true;
                }
            }
            return false;
        };
        if (touches(0.03f)) continue; // zusammengewachsen: berühren sich schon im Stehen
        for (float tilt = 0.03f; tilt <= life.landing; tilt += 0.005f)
            if (touches(tilt)) {
                contacts.push_back({tilt, (int)i, along, side});
                break;
            }
    }
    std::sort(contacts.begin(), contacts.end(), [](const Contact& a, const Contact& b) { return a.tilt < b.tilt; });

    // Der Reihe nach: wer davon fällt, gibt den Weg frei; am ersten, der stehen bleibt, bleibt der Stamm hängen
    for (const Contact& c : contacts) {
        if (life.hitCount >= kMaxFallHits) break;
        float speed = 0;
        const float at = curveTimeAt(t, c.tilt, speed);
        const int damage = (int)std::lround(0.5f * inertia * speed * speed / kJoulesPerChopPoint);
        const bool fells = trees_[(size_t)c.tree].damage + damage >= treeToughness(trees[(size_t)c.tree]);
        // Seitlich getroffen: etwas zur Seite gestoßen
        const float push = std::clamp(0.8f * std::atan2(c.side, std::max(c.along, 0.5f)), -0.5f, 0.5f);
        life.hits[life.hitCount++] = {(uint16_t)c.tree, at, damage, life.fallYaw + push};
        logInfo("Baum {} trifft beim Fallen Baum {} nach {:.2f} s ({:.0f} J, {} Hiebpunkte): {}", tree, c.tree, at,
                0.5f * inertia * speed * speed, damage, fells ? "fällt mit" : "bleibt hängen");
        if (!fells) {
            life.hang = (uint8_t)std::clamp((int)(c.tilt / kHangStep), 1, 255);
            life.landing = (float)life.hang * kHangStep;
            fallTimes(world, tree);
            break;
        }
    }
    if (life.hitCount > 0) falling_.push_back((uint16_t)tree);
}

void Forest::startFall(const World& world, int tree, float fallYaw, double since, uint8_t hang) {
    Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    // Wie im Netz gerundet, damit Server und Clients denselben Stamm an derselben Stelle haben
    life.fallYaw = fallYawFromByte(fallYawToByte(fallYaw));
    life.hang = hang;
    life.landing = hang > 0 ? (float)hang * kHangStep : landingTilt(world, t, life.fallYaw);
    life.since = since;
    life.hasFall = true;
    life.hasPose = false;
    life.hitCount = life.hitsApplied = 0;
    fallTimes(world, tree);
}

void Forest::fallTimes(const World& world, int tree) {
    Life& life = trees_[(size_t)tree];
    const Tree& t = world.trees()[(size_t)tree];
    // Dauer bis zum ersten Aufschlag (ab da ist der Stamm frei) und bis die Krone liegt: die Fallkurve abtasten
    life.fallSeconds = 0;
    life.impactSeconds = 0;
    for (bool landed = false; !landed && life.fallSeconds < 6.0f;) {
        life.fallSeconds += 0.05f;
        bool impact = false;
        fallTilt(t, life.landing, life.fallSeconds, &landed, nullptr, &impact);
        if (impact && life.impactSeconds == 0) {
            // genauer: in 1/240 s zurück bis vor den Aufschlag
            float s = life.fallSeconds;
            while (s > 0 && (fallTilt(t, life.landing, s - 1.0f / 240.0f, nullptr, nullptr, &impact), impact)) s -= 1.0f / 240.0f;
            life.impactSeconds = s;
        }
    }
    if (life.impactSeconds == 0) life.impactSeconds = life.fallSeconds;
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
    // Nur der feste Stamm, als Kette von Kapseln entlang seiner krummen Mittellinie (die Krone ist zerfallen)
    for (size_t i = 0; i < trees_.size(); ++i)
        if (trees_[i].felled) logSegments(world, (int)i, now, out);
}

bool Forest::update(double now) {
    bool changed = false;
    for (Life& life : trees_) {
        if (life.billets != 0 && now - life.billetsSince >= kBilletSeconds) {
            life.billets = 0;
            life.billetPosed = 0;
            changed = true;
        }
        if (life.felled ? now - life.since >= kRegrowSeconds : life.damage > 0 && now - life.since >= kHitMemorySeconds) {
            life = {};
            changed = true;
        }
    }
    if (changed) {
        ++revision_;
        syncFlags();
    }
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
    felledFlags_[(size_t)tree] = 1;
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
                falls.push_back({(uint16_t)i, fallYawToByte(life.fallYaw), (uint8_t)std::min(255.0, age * 4.0), life.hang});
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
        if (trees_[i].felled && trees_[i].hasFall && !inFalls[i - first]) {
            trees_[i].hasFall = false;
            trees_[i].hasPose = false;
        }
    // Scheite: Stand des Servers; neu aufgetauchte gelten ab jetzt (fliegen erst noch, siehe kBilletFlight)
    std::vector<uint16_t> masks(end > first ? end - first : 0, 0);
    for (const BilletPile& p : billets)
        if (p.tree >= first && p.tree < end) {
            masks[p.tree - first] = p.mask;
            Life& life = trees_[p.tree];
            if (life.billets == 0) life.billetsSince = now;
            life.billetYaw = fallYawFromByte(p.direction);
            life.billetDX = p.dx * kBilletOriginStep;
            life.billetDZ = p.dz * kBilletOriginStep;
        }
    for (size_t i = first; i < end; ++i) {
        trees_[i].billets = masks[i - first];
        trees_[i].billetPosed = (uint16_t)(trees_[i].billetPosed & trees_[i].billets); // aufgehobene vergessen
    }
    // Neue Fälle übernehmen (bekannte nicht: die Zeit läuft hier schon mit, jede Nachricht hat eigene Laufzeit)
    for (const Fall& f : falls)
        if (valid(f.tree) && trees_[f.tree].felled && !trees_[f.tree].hasFall)
            startFall(world, f.tree, fallYawFromByte(f.direction), now - f.age * 0.25, f.hang);
    syncFlags();
    ++revision_;
}
