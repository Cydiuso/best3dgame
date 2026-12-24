#include "effects/Ambience.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

#include "math/Noise.h"
#include "rules/PlayerMovement.h"
#include "world/DayCycle.h"
#include "world/World.h"

namespace {

constexpr float kTau = 2.0f * kPi;

// Fraction 0..1 (computed in double: the server time gets large)
float fraction(double v) { return (float)(v - std::floor(v)); }

// sin(time * rate + phase) or cos(...), without a jump: the angle is computed in double and only then reduced to one
// period. (The server time gets large; in float the motion would stutter, an fmod on the time itself would make
// everything jump once per period.)
float wave(double time, float rate, float phase) {
    return (float)std::sin(std::fmod(time * (double)rate, 2.0 * std::numbers::pi) + (double)phase);
}
float waveCos(double time, float rate, float phase) {
    return (float)std::cos(std::fmod(time * (double)rate, 2.0 * std::numbers::pi) + (double)phase);
}

// Random value per cell/object; salt separates the individual properties
float rnd(int a, int b, uint32_t salt) { return hashToUnit(a, b, salt); }

// Calls f(ix, iz) for every cell (edge length cell m) in the square around center
template <class F>
void forCells(const Vec3& center, float radius, float cell, F&& f) {
    const int x0 = (int)std::floor((center.x - radius) / cell), x1 = (int)std::floor((center.x + radius) / cell);
    const int z0 = (int)std::floor((center.z - radius) / cell), z1 = (int)std::floor((center.z + radius) / cell);
    for (int iz = z0; iz <= z1; ++iz)
        for (int ix = x0; ix <= x1; ++ix) f(ix, iz);
}

float distanceXZ(float x, float z, const Vec3& p) { return std::hypot(x - p.x, z - p.z); }

} // namespace

void Ambience::reset(const World& world, std::vector<float> treeHeights, const LandscapeLife& life) {
    world_ = &world;
    treeHeights_ = std::move(treeHeights);
    life_ = life;
    leaves_ = std::ranges::any_of(world.trees(), [&](const Tree& t) { return world.plant(t).dropsLeaves; });
    particles_.clear();
}

float Ambience::groundAt(float x, float z) const {
    const Terrain& terrain = world_->terrain();
    return std::max(terrain.heightAt(x, z), terrain.pond().waterLevel);
}

float Ambience::nearPond(float x, float z, float range) const {
    const Pond& pond = world_->terrain().pond();
    return 1.0f - smoothstep(pond.radius, pond.radius + range, pond.distanceTo(x, z));
}

void Ambience::add(ParticleKind kind, const Vec3& pos, float size, const Vec3& color, float alpha, float angle,
                   float phase, float seed) {
    particles_.push_back({pos, size, color, alpha, (float)kind, angle, phase, seed});
}

void Ambience::build(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind,
                     std::span<const TreeMotion> motions, float rain, const MoveObstacles* shelter,
                     std::vector<ParticleInstance>& out) {
    out.clear();
    particles_.clear();
    if (!world_) return;

    // Time of day: day 0..1 (dawn/dusk soft), fog dense in the morning, looser at night, none at noon
    const float h = clock.sunHours();
    const float day = smoothstep(5.5f, 7.0f, h) * (1.0f - smoothstep(19.3f, 20.5f, h));
    const float morningFog = smoothstep(4.0f, 5.5f, h) * (1.0f - smoothstep(8.0f, 10.0f, h));
    const float nightFog = std::max(smoothstep(19.5f, 22.0f, h), 1.0f - smoothstep(4.0f, 5.5f, h)) * 0.5f;
    const float dark = std::max(smoothstep(20.3f, 21.5f, h), 1.0f - smoothstep(4.3f, 5.3f, h));

    // Wind: fog drifts in its direction (without the short sway, otherwise it would swing back and forth); strong wind
    // blows it away
    windDir_ = windDirection(time, wind.seed(), true);
    const float blowAway = 1.0f - 0.85f * smoothstep(0.35f, 0.75f, windStrength(clock, time, wind.seed()));
    addFog(camera, std::max(morningFog, nightFog) * blowAway * life_.fogBanks, time);
    if (leaves_) {
        addLeaves(camera, clock, time, wind, motions);
        addWhirls(camera, clock, time, wind);
    }
    // birds, fireflies and insects keep out of the rain
    const float dry = 1.0f - smoothstep(0.05f, 0.4f, rain);
    if (life_.birds > 0) addBirds(camera, day * dry, time);
    if (life_.fireflies > 0) addFireflies(camera, dark * dry, time);
    if (life_.insects() > 0) addInsects(camera, h, day * dry, dry, time);
    addRain(camera, rain, windStrength(clock, time, wind.seed()), time, shelter);

    // Back to front: translucent particles overlap correctly this way
    std::vector<float> dist(particles_.size());
    for (size_t i = 0; i < particles_.size(); ++i) {
        const Vec3 d = particles_[i].position - camera;
        dist[i] = dot(d, d);
    }
    std::vector<uint32_t> order(particles_.size());
    std::iota(order.begin(), order.end(), 0u);
    std::ranges::sort(order, [&](uint32_t a, uint32_t b) { return dist[a] > dist[b]; });
    out.reserve(order.size());
    for (uint32_t i : order) out.push_back(particles_[i]);
}

// ---------------------------------------------------------------------------
// Fog banks: at most one per 14 m cell; drifts one cell with the wind, fading in and out on the way, then starts over.
// Denser in hollows (lower than the surroundings) and at the pond. Mostly ground fog, some banks lie higher; each rises
// and sinks slowly, its three puffs sit at uneven heights.
// ---------------------------------------------------------------------------
void Ambience::addFog(const Vec3& camera, float strength, double time) {
    if (strength < 0.02f) return;
    constexpr float kCell = 14.0f, kRadius = 85.0f;
    const Terrain& terrain = world_->terrain();
    forCells(camera, kRadius, kCell, [&](int ix, int iz) {
        const float chance = rnd(ix, iz, 13);
        if (chance > strength * 1.5f) return; // highest possible density: saves the height queries
        const float cx = ((float)ix + rnd(ix, iz, 11)) * kCell, cz = ((float)iz + rnd(ix, iz, 12)) * kCell;
        if (distanceXZ(cx, cz, camera) > kRadius + kCell) return;
        const float ground = terrain.heightAt(cx, cz);
        const float around = (terrain.heightAt(cx + 12, cz) + terrain.heightAt(cx - 12, cz) +
                              terrain.heightAt(cx, cz + 12) + terrain.heightAt(cx, cz - 12)) * 0.25f;
        const float hollow = std::clamp((around - ground) / 2.5f, 0.0f, 1.0f);
        const float density = strength * (0.3f + 0.5f * hollow + 0.7f * nearPond(cx, cz, 25.0f));
        if (chance > density) return;

        const float speed = 0.3f + 0.2f * rnd(ix, iz, 14); // m/s
        const float s = fraction(time * speed / kCell + rnd(ix, iz, 15));
        const float x = cx + windDir_.x * (s - 0.5f) * kCell, z = cz + windDir_.z * (s - 0.5f) * kCell;
        const float size = 3.5f + 2.5f * rnd(ix, iz, 16);
        // Height: mostly low-lying ground fog, now and then a higher bank (up to ~4 m above the ground); in addition
        // each bank rises and sinks slowly (a minute and more per breath)
        const float layer = rnd(ix, iz, 18);
        const float lift = layer * layer * 4.0f +
                           0.4f * wave(time, 0.08f + 0.06f * rnd(ix, iz, 19), rnd(ix, iz, 20) * kTau);
        const Vec3 pos{x, groundAt(x, z) + size * 0.3f + lift, z};
        const float dist = length(pos - camera);
        // fade out close to the camera: otherwise a bank covers the whole screen (expensive, and you stand "inside" a
        // flat picture)
        const float alpha = 0.3f * std::min(density, 1.0f) * std::sin(kPi * s) * smoothstep(4.0f, 14.0f, dist) *
                            (1.0f - smoothstep(kRadius - 25.0f, kRadius, dist));
        // Only omit what is really invisible: a threshold at 1 % made close, almost faded banks vanish abruptly – on a
        // dark background that is up to 10 brightness steps over a large area after the sRGB conversion, which looked
        // like flicker
        if (alpha < 0.0005f) return;
        // Three puffs, offset against each other (across, along, in height): seen from the side they lie one behind the
        // other and give the bank depth instead of a single flat surface
        const Vec3 across{-windDir_.z, 0.0f, windDir_.x};
        const Vec3 offsets[3] = {{0, 0, 0}, across * (0.7f * size) + windDir_ * (0.3f * size),
                                 across * (-0.6f * size) - windDir_ * (0.5f * size)};
        const float sizes[3] = {1.0f, 0.7f, 0.8f}, alphas[3] = {0.7f, 0.55f, 0.6f};
        for (int k = 0; k < 3; ++k) {
            // each puff randomly a bit higher or lower (-0.15 .. +0.45 of the size): irregular upper edge
            const float rise = (rnd(ix, iz, 21 + (uint32_t)k) * 0.6f - 0.15f) * size;
            add(ParticleKind::Fog, pos + offsets[k] + Vec3{0, rise, 0}, size * sizes[k], {1, 1, 1}, alpha * alphas[k],
                0, 0, rnd(ix, iz, 17 + (uint32_t)k));
        }
    });
}

// ---------------------------------------------------------------------------
// Leaves: every plant that loses leaves (PlantDef::dropsLeaves) within 40 m has 3-4 "spots"; each lets a leaf fall from the crown every 9-20 s. The leaf
// sinks at 0.6-0.95 m/s, sways sideways and drifts with the wind, tumbles; on the ground it stays for a few more
// seconds.
// Wind: direction and strength from the start of the fall (if the wind changes, the leaf calmly flies on). From a fresh
// breeze on, more spots with a shorter cycle join in – in a storm a lot of leaves are torn off and carried far.
// Whether such a spot drops a leaf in a cycle is decided by the wind at the start of that cycle, so nothing jumps.
// ---------------------------------------------------------------------------
void Ambience::addLeaves(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind,
                         std::span<const TreeMotion> motions) {
    const auto trees = world_->trees();
    treeMoving_.assign(trees.size(), 0);
    for (const TreeMotion& m : motions)
        if (m.tree < treeMoving_.size()) treeMoving_[m.tree] = 1;

    constexpr float kRange = 40.0f, kLying = 6.0f; // m, s
    constexpr int   kWindSlots = 6;                // additional spots in strong wind
    nearTrees_.clear();
    for (size_t i = 0; i < trees.size(); ++i) {
        const Tree& tree = trees[i];
        if (treeMoving_[i] || i >= treeHeights_.size()) continue;
        if (distanceXZ(tree.x, tree.z, camera) > kRange) continue;
        const PlantDef& plant = world_->plant(tree);
        nearTrees_.push_back({tree.x, plant.dropsLeaves ? 1.0f : 0.4f, tree.z}); // for addWhirls
        if (!plant.dropsLeaves) continue;
        const float height = treeHeights_[i];
        const Vec3 leafColor = linearColorFromHex(plant.leafColor);
        const int slots = height > 9.0f ? 4 : 3;
        for (int k = 0; k < slots + kWindSlots; ++k) {
            const bool windSlot = k >= slots;
            const int id = (int)i * 16 + k;
            const float period = windSlot ? 4.0f + 5.0f * rnd(id, 0, 101) : 9.0f + 11.0f * rnd(id, 0, 101);
            const double cycle = time / period + rnd(id, 0, 102);
            const int n = (int)std::floor(cycle); // every cycle a different leaf
            const float tau = fraction(cycle) * period;

            // Wind at the start of this cycle
            const double begin = time - (double)tau;
            const float strength = windStrength(clock, begin, wind.seed());
            if (windSlot && strength < 0.3f + 0.1f * (float)(k - slots)) continue; // only from 0.3 .. 0.8
            const Vec3 dir = windDirection(begin, wind.seed());
            const Vec3 across{-dir.z, 0.0f, dir.x};
            const float drift = 0.3f + 6.0f * strength * strength; // m/s with the wind
            const float sway = 0.45f * (1.0f + strength);           // m sideways sway

            const float angle = rnd(id, n, 201) * kTau, radius = tree.crownRadius * 0.75f * std::sqrt(rnd(id, n, 202));
            const Vec3 start{tree.x + std::cos(angle) * radius, tree.y + height * (0.5f + 0.35f * rnd(id, n, 203)),
                             tree.z + std::sin(angle) * radius};
            // Wind keeps the leaf in the air longer
            const float speed = (0.6f + 0.35f * rnd(id, n, 204)) * (1.0f - 0.35f * strength);
            const float swing = rnd(id, n, 205) * kTau;
            const float fallTime = std::max(start.y - groundAt(start.x, start.z), 0.5f) / speed;
            auto at = [&](float t) {
                return start + dir * (drift * t) + across * (sway * std::sin(t * 1.9f + swing)) +
                       Vec3{0.0f, -speed * t + 0.08f * std::sin(t * 3.8f + swing), 0.0f};
            };

            // Color: like the leaves of the plant, a third already yellow or brown
            Vec3 color = leafColor;
            const float autumn = rnd(id, n, 206);
            if (autumn < 0.2f) color = {0.32f, 0.25f, 0.04f};
            else if (autumn < 0.33f) color = {0.17f, 0.08f, 0.025f};
            const float size = plant.leaf == LeafShape::Broad ? 0.065f : 0.05f;
            const float seed = rnd(id, n, 207);

            if (tau < fallTime) {
                Vec3 p = at(tau);
                // Landing spot unknown (slope): only hold at the ground once it reaches it
                p.y = std::max(p.y, groundAt(p.x, p.z) + 0.04f);
                add(ParticleKind::Leaf, p, size, color, 1.0f, 0.9f * std::sin(tau * (1.3f + 2.0f * strength) + swing),
                    fraction(tau * (0.6 + 1.2 * strength) + seed), seed);
            } else if (tau < fallTime + kLying) {
                Vec3 p = at(fallTime);
                p.y = groundAt(p.x, p.z) + 0.02f;
                const float alpha = 1.0f - smoothstep(fallTime + kLying * 0.5f, fallTime + kLying, tau);
                add(ParticleKind::LeafGround, p, size, color * 0.85f, alpha, seed * kTau, 0, seed);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// Whirled-up leaves: 7 m cells up to 30 m around the camera, each with its own cycle (8-11 s). If a strong gust blows
// at the cell at the start of a cycle (strength including gust, Wind.h), it lifts 3-8 leaves off the ground: they rise
// circling (the stronger, the higher, up to a good 3 m), drift with the wind and fall again. Frequent under
// plants that lose leaves, rarer under others, in the open only now and then (dry stalks and leaves).
// The same for everyone: cell, cycle and the wind at its start determine everything.
// ---------------------------------------------------------------------------
void Ambience::addWhirls(const Vec3& camera, const WorldClock& clock, double time, const WindModel& wind) {
    constexpr float kCell = 7.0f, kRadius = 30.0f;
    constexpr float kMinPeriod = 8.0f, kMaxPeriod = 11.0f; // s, longer than whirling + lying
    // No wind now and in the last cycle: nothing to do (saves the wind computation per cell)
    if (std::max(windStrength(clock, time, wind.seed()), windStrength(clock, time - kMaxPeriod, wind.seed())) < 0.28f)
        return;
    const Terrain& terrain = world_->terrain();
    const float water = terrain.pond().waterLevel;
    forCells(camera, kRadius, kCell, [&](int ix, int iz) {
        const float period = kMinPeriod + (kMaxPeriod - kMinPeriod) * rnd(ix, iz, 401);
        const double cycle = time / period + rnd(ix, iz, 402);
        const int n = (int)std::floor(cycle);
        const float tau = fraction(cycle) * period;
        const float cx = ((float)ix + 0.2f + 0.6f * rnd(ix * 7 + n, iz, 403)) * kCell;
        const float cz = ((float)iz + 0.2f + 0.6f * rnd(ix, iz * 7 + n, 404)) * kCell;
        if (distanceXZ(cx, cz, camera) > kRadius) return;
        if (terrain.heightAt(cx, cz) < water + 0.05f) return; // no leaves lie in the pond

        // Leaves on the ground: plants nearby (one that loses leaves counts fully, others less)
        float litter = 0.15f;
        for (const Vec3& t : nearTrees_)
            if (distanceXZ(t.x, t.z, Vec3{cx, 0, cz}) < 11.0f) litter += 0.3f * t.y;
        litter = std::min(litter, 1.0f);

        const Wind w = wind.at(clock, time - (double)tau); // wind at the start of the cycle
        const float power = windLocal(w, cx, cz);
        const float chance = smoothstep(0.4f, 1.0f, power) * litter;
        if (rnd(ix * 13 + n, iz * 5 - n, 405) > chance) return;

        const Vec3 dir = w.direction;
        const int count = 3 + (int)(5.0f * rnd(ix, iz * 3 + n, 406) * std::min(power, 1.0f));
        const float life = 2.0f + 1.0f * rnd(ix + n, iz, 407) + 0.6f * std::min(power, 1.0f); // s in the air
        const float carry = 1.2f + 3.5f * power;                         // m/s with the wind
        const float lift = 0.5f + 2.2f * power * (0.5f + 0.5f * rnd(ix, iz + n, 408)); // m at most
        const float spin = (rnd(ix - n, iz, 409) < 0.5f ? -1.0f : 1.0f) * (3.5f + 2.5f * rnd(ix, iz - n, 410));
        constexpr float kLying = 1.8f; // s
        for (int j = 0; j < count; ++j) {
            const int id = (ix * 31 + iz) * 8 + j;
            const float delay = 0.15f * (float)j + 0.2f * rnd(id, n, 411); // caught one after the other
            const float u = tau - delay;
            const float a0 = rnd(id, n, 412) * kTau, r0 = 0.3f + 1.2f * rnd(id, n, 413);
            const Vec3 start{cx + std::cos(a0) * r0, 0.0f, cz + std::sin(a0) * r0};
            // Color: dry leaves, brown to yellow, little green
            const float tone = rnd(id, n, 414);
            const Vec3 color = tone < 0.45f ? Vec3{0.16f, 0.085f, 0.03f}
                               : tone < 0.8f ? Vec3{0.28f, 0.20f, 0.05f} : Vec3{0.09f, 0.13f, 0.035f};
            const float size = 0.05f + 0.02f * rnd(id, n, 415);
            const float seed = rnd(id, n, 416);
            auto at = [&](float t) {
                const float f = std::clamp(t / life, 0.0f, 1.0f);
                const float ang = a0 + spin * t, radius = 0.25f + 0.9f * f;
                Vec3 p = start + dir * (carry * t * (1.0f - 0.4f * f)) +
                         Vec3{std::cos(ang) * radius, 0.0f, std::sin(ang) * radius};
                p.y = groundAt(p.x, p.z) + 0.03f + lift * std::pow(std::sin(kPi * f), 0.7f);
                return p;
            };
            if (u < 0.0f) { // still lying and waiting for the wind (fades in at the start of the cycle)
                Vec3 p = start;
                p.y = groundAt(p.x, p.z) + 0.02f;
                add(ParticleKind::LeafGround, p, size, color * 0.85f, smoothstep(0.0f, 0.3f, tau), seed * kTau, 0, seed);
            } else if (u < life) {
                add(ParticleKind::Leaf, at(u), size, color, 1.0f, 0.9f * std::sin(u * 4.0f + seed * kTau),
                    fraction(u * 1.6 + seed), seed);
            } else if (u < life + kLying) {
                Vec3 p = at(life);
                p.y = groundAt(p.x, p.z) + 0.02f;
                const float alpha = 1.0f - smoothstep(life + kLying * 0.4f, life + kLying, u);
                add(ParticleKind::LeafGround, p, size, color * 0.85f, alpha, seed * kTau, 0, seed);
            }
        }
    });
}

// ---------------------------------------------------------------------------
// Birds: three "flight paths"; in each 45 s section, with some luck, a flock of 3-9 birds in a loose wedge flies across
// the area on one path for 70 s, 30-55 m high. In addition now and then a bird of prey that circles high up and hardly
// flaps its wings.
// ---------------------------------------------------------------------------
void Ambience::addBirds(const Vec3& camera, float day, double time) {
    if (day < 0.05f) return;
    constexpr double kSlot = 45.0;
    constexpr float kFlight = 70.0f, kMaxDistance = 320.0f;
    const Vec3 birdColor = linearColorFromHex(life_.birdColor);
    const int current = (int)std::floor(time / kSlot);
    for (int lane = 0; lane < 3; ++lane) {
        for (int slot = current - 1; slot <= current; ++slot) {
            if (rnd(lane, slot, 301) > 0.4f * day * life_.birds) continue;
            const float tau = (float)(time - (double)slot * kSlot) - 10.0f * rnd(lane, slot, 302);
            if (tau < 0.0f || tau > kFlight) continue;
            const Vec3 pass{(rnd(lane, slot, 303) * 2.0f - 1.0f) * 130.0f, 0.0f,
                            (rnd(lane, slot, 304) * 2.0f - 1.0f) * 130.0f};
            const float yaw = rnd(lane, slot, 305) * kTau;
            const Vec3 dir{std::sin(yaw), 0.0f, std::cos(yaw)}, side{dir.z, 0.0f, -dir.x};
            const float speed = 10.0f + 3.0f * rnd(lane, slot, 306);
            const float altitude = world_->terrain().heightAt(pass.x, pass.z) + 32.0f + 23.0f * rnd(lane, slot, 307);
            const Vec3 lead = pass + dir * ((tau - kFlight * 0.5f) * speed) + Vec3{0.0f, altitude, 0.0f};
            if (length(lead - camera) > kMaxDistance + 30.0f) continue;
            const int count = 3 + (int)(rnd(lane, slot, 308) * 7.0f);
            const float fade = smoothstep(0.0f, 4.0f, tau) * smoothstep(kFlight, kFlight - 4.0f, tau) * day;
            for (int b = 0; b < count; ++b) {
                const int k = b == 0 ? 0 : (b % 2 ? 1 : -1) * ((b + 1) / 2); // 0, 1, -1, 2, -2, ...
                const float wobble = wave(time, 0.7f, (float)b * 1.3f);
                const Vec3 pos = lead - dir * (std::abs((float)k) * 2.4f + wobble * 0.5f) + side * ((float)k * 2.2f) +
                                 Vec3{0.0f, wave(time, 0.5f, (float)b) * 0.8f, 0.0f};
                // Alternately flap and glide
                const bool glide = std::sin(tau * 0.35f + (float)b * 0.7f + rnd(lane, slot, 309) * 6.0f) > 0.35f;
                const float phase = glide ? 0.06f : fraction(tau * 3.2 + b * 0.37);
                add(ParticleKind::Bird, pos, 0.42f, birdColor, fade, yaw, phase, rnd(b, slot, 310));
            }
        }
    }

    // Bird of prey: every 2 minutes with some luck, circles for 100 s (circle 25-40 m, one lap in ~30 s)
    constexpr double kRaptorSlot = 120.0;
    const int slot = (int)std::floor(time / kRaptorSlot);
    if (rnd(slot, 0, 320) < 0.5f * day * life_.birds) {
        const float tau = (float)(time - (double)slot * kRaptorSlot);
        if (tau > 5.0f && tau < 105.0f) {
            const Vec3 center{(rnd(slot, 0, 321) * 2.0f - 1.0f) * 110.0f, 0.0f, (rnd(slot, 0, 322) * 2.0f - 1.0f) * 110.0f};
            const float radius = 25.0f + 15.0f * rnd(slot, 0, 323);
            const float theta = tau * kTau / 30.0f + rnd(slot, 0, 324) * kTau;
            const float altitude = world_->terrain().heightAt(center.x, center.z) + 60.0f + 15.0f * std::sin(tau * 0.05f);
            const Vec3 pos{center.x + std::cos(theta) * radius, altitude, center.z + std::sin(theta) * radius};
            const float yaw = std::atan2(-std::sin(theta), std::cos(theta)); // flight direction = tangent
            const float fade = smoothstep(5.0f, 9.0f, tau) * smoothstep(105.0f, 101.0f, tau) * day;
            const bool flap = fraction(tau / 9.0) < 0.12f; // rarely a few flaps
            if (length(pos - camera) < kMaxDistance)
                add(ParticleKind::Bird, pos, 0.75f, birdColor * 1.4f, fade, yaw, flap ? fraction(tau * 2.5) : 0.04f, 0.5f);
        }
    }
}

// ---------------------------------------------------------------------------
// Fireflies: at night small groups of 2-4 in 7 m cells that float around slowly and light up briefly one by one.
// Clearly more at the pond.
// ---------------------------------------------------------------------------
void Ambience::addFireflies(const Vec3& camera, float amount, double time) {
    if (amount < 0.02f) return;
    constexpr float kCell = 7.0f, kRadius = 40.0f;
    const Vec3 light = linearColorFromHex(life_.fireflyColor) * 1.6f;
    forCells(camera, kRadius, kCell, [&](int ix, int iz) {
        const float bx = ((float)ix + rnd(ix, iz, 402)) * kCell, bz = ((float)iz + rnd(ix, iz, 403)) * kCell;
        const float density = amount * life_.fireflies * (0.1f + 0.45f * nearPond(bx, bz, 30.0f));
        if (rnd(ix, iz, 401) > density || world_->terrain().isUnderWater(bx, bz)) return;
        const int count = 2 + (int)(rnd(ix, iz, 404) * 3.0f);
        for (int f = 0; f < count; ++f) {
            const int id = ix * 8 + f;
            float q[6];
            for (int j = 0; j < 6; ++j) q[j] = rnd(id, iz, 410 + (uint32_t)j);
            const float x = bx + 1.6f * wave(time, 0.21f + 0.1f * q[0], q[1] * kTau) + 0.5f * wave(time, 0.67f, q[2] * kTau);
            const float z = bz + 1.6f * waveCos(time, 0.19f + 0.1f * q[3], q[4] * kTau) + 0.5f * waveCos(time, 0.59f, q[0] * kTau);
            const Vec3 pos{x, groundAt(x, z) + 0.35f + 1.1f * (0.5f + 0.5f * wave(time, 0.23f, q[5] * kTau)), z};
            const float dist = length(pos - camera);
            if (dist > kRadius) continue;
            // short flash (~0.3-0.8 s) every 2-5 s, a faint glimmer in between
            const float period = 2.2f + 2.5f * q[2];
            const float ph = fraction(time / period + q[1]);
            const float blink = smoothstep(0.0f, 0.08f, ph) * (1.0f - smoothstep(0.12f, 0.35f, ph));
            const float glow = (0.05f + blink) * amount * (1.0f - smoothstep(kRadius - 10.0f, kRadius, dist));
            add(ParticleKind::Firefly, pos, 0.08f, light, glow, 0, 0, q[3]);
        }
    });
}

// ---------------------------------------------------------------------------
// Insects (rather rare): butterflies in the open during the day, swarms of midges (mainly at the pond, into the
// evening), beetles crawling back and forth on the ground.
// ---------------------------------------------------------------------------
void Ambience::addInsects(const Vec3& camera, float hours, float day, float dry, double time) {
    const Terrain& terrain = world_->terrain();
    if (!world_->settings().grass) return; // (a desert, a land of ice)

    // Butterflies: 9 am - 6 pm, in 12 m cells with 18 % probability; flutter along a looping path just above the grass
    // tips (below them you would not see them)
    const float butterflies = smoothstep(8.0f, 9.5f, hours) * (1.0f - smoothstep(17.0f, 18.5f, hours)) * dry;
    if (butterflies > 0.02f && life_.butterflies > 0) {
        const bool mixed = life_.butterflyColor == LandscapeLife::kButterflyMix;
        const Vec3 own = linearColorFromHex(life_.butterflyColor);
        forCells(camera, 35.0f, 12.0f, [&](int ix, int iz) {
            if (rnd(ix, iz, 501) > 0.18f * butterflies * life_.butterflies) return;
            const float bx = ((float)ix + 0.5f) * 12.0f, bz = ((float)iz + 0.5f) * 12.0f;
            float q[7];
            for (int j = 0; j < 7; ++j) q[j] = rnd(ix, iz, 510 + (uint32_t)j);
            auto at = [&](double s) {
                const float x = bx + 3.0f * wave(s, 0.23f, q[0] * kTau) + 1.4f * wave(s, 0.61f, q[1] * kTau);
                const float z = bz + 3.0f * waveCos(s, 0.19f, q[3] * kTau) + 1.4f * waveCos(s, 0.53f, q[4] * kTau);
                return Vec3{x, terrain.heightAt(x, z) + 1.1f + 0.35f * wave(s, 0.8f, q[2] * kTau) + 0.12f * wave(s, 2.3f, 0.0f),
                            z};
            };
            const Vec3 pos = at(time), ahead = at(time + 0.1);
            if (terrain.isUnderWater(pos.x, pos.z) || length(pos - camera) > 35.0f) return;
            const Vec3 color = !mixed ? own * (0.75f + 0.35f * q[5])     // of one color, some darker
                             : q[5] < 0.4f ? Vec3{0.82f, 0.82f, 0.76f}   // white
                             : q[5] < 0.75f ? Vec3{0.85f, 0.72f, 0.16f}  // yellow
                                            : Vec3{0.62f, 0.24f, 0.06f}; // reddish brown
            const float yaw = std::atan2(ahead.x - pos.x, ahead.z - pos.z);
            add(ParticleKind::Butterfly, pos, 0.05f, color, butterflies, yaw, fraction(time * 6.5 + q[6]), q[6]);
        });
    }

    // Midge swarms: 7 am - 10 pm; frequent at the pond, rare elsewhere. About 20 midges dance around a point at head
    // height.
    const float midges = smoothstep(7.0f, 9.0f, hours) * (1.0f - smoothstep(21.0f, 22.5f, hours)) * dry;
    if (midges > 0.02f && life_.midges > 0) {
        forCells(camera, 30.0f, 9.0f, [&](int ix, int iz) {
            const float bx = ((float)ix + rnd(ix, iz, 602)) * 9.0f, bz = ((float)iz + rnd(ix, iz, 603)) * 9.0f;
            if (rnd(ix, iz, 601) > midges * life_.midges * (0.012f + 0.25f * nearPond(bx, bz, 12.0f))) return;
            const Vec3 center{bx, groundAt(bx, bz) + 1.4f + 0.25f * wave(time, 0.4f, rnd(ix, iz, 604) * kTau), bz};
            const float dist = length(center - camera);
            if (dist > 28.0f) return;
            const float fade = midges * (1.0f - smoothstep(18.0f, 28.0f, dist));
            for (int g = 0; g < 20; ++g) {
                float f[6];
                for (int j = 0; j < 6; ++j) f[j] = rnd(ix * 32 + g, iz, 610 + (uint32_t)j);
                const Vec3 offset{wave(time, 2.5f + 3.5f * f[0], f[1] * kTau), 0.6f * wave(time, 2.5f + 3.5f * f[2], f[3] * kTau),
                                  waveCos(time, 2.5f + 3.5f * f[4], f[5] * kTau)};
                add(ParticleKind::Gnat, center + offset * 0.5f, 0.006f, {0.02f, 0.02f, 0.02f}, 0.9f * fade);
            }
        });
    }

    // Beetles: during the day, in 4 m cells with 3 % probability, only close to the camera; crawl slowly back and forth
    // on a short stretch
    if (day > 0.02f && life_.beetles > 0) {
        forCells(camera, 10.0f, 4.0f, [&](int ix, int iz) {
            if (rnd(ix, iz, 701) > 0.03f * day * life_.beetles) return;
            const float bx = ((float)ix + rnd(ix, iz, 702)) * 4.0f, bz = ((float)iz + rnd(ix, iz, 703)) * 4.0f;
            if (terrain.isUnderWater(bx, bz)) return;
            const float heading = rnd(ix, iz, 704) * kTau, phase = rnd(ix, iz, 705) * kTau;
            const float along = 0.5f * wave(time, 0.09f, phase);
            const float yaw = waveCos(time, 0.09f, phase) >= 0.0f ? heading : heading + kPi; // faces the walking direction
            const float x = bx + std::sin(heading) * along, z = bz + std::cos(heading) * along;
            const Vec3 color = rnd(ix, iz, 706) < 0.5f ? Vec3{0.03f, 0.04f, 0.025f} : Vec3{0.09f, 0.05f, 0.02f};
            add(ParticleKind::Beetle, {x, terrain.heightAt(x, z) + 0.012f, z}, 0.018f, color, day, yaw);
        });
    }
}

// ---------------------------------------------------------------------------
// Rain: drops fixed in the world (a random spot per drop, falling at 9 m/s, drifting with the wind), wrapped into a box
// of 44 x 16 x 44 m around the camera - so everyone sees the same drops at the same place and walking does not leave
// them behind. At most 1400 streaks (one draw with the rest); the box keeps the overdraw small (thin, half transparent).
// No drop below the ground or under a roof (roofAt).
// ---------------------------------------------------------------------------
void Ambience::addRain(const Vec3& camera, float amount, float windStrength, double time, const MoveObstacles* shelter) {
    if (amount < 0.01f) return;
    constexpr int   kMaxDrops = 1400;
    constexpr float kSide = 44.0f, kHeight = 16.0f, kBelow = 5.0f; // box around the camera (m)
    constexpr float kFall = 9.0f;                                  // m/s
    const float lean = 0.08f + 0.6f * windStrength;                // horizontal per vertical m
    const Vec3  drift = windDir_ * (kFall * lean);
    const float angle = std::atan2(windDir_.x, windDir_.z);
    const int   count = (int)(kMaxDrops * std::min(amount, 1.0f));
    // the box starts at the camera minus half a side; mod puts every drop into it
    const float x0 = camera.x - kSide * 0.5f, z0 = camera.z - kSide * 0.5f, y0 = camera.y - kBelow;
    auto wrap = [](double v, float start, float size) {
        return (float)(v - (double)size * std::floor((v - start) / size));
    };
    if (time - roofsTime_ > 1.0 || time < roofsTime_) {
        roofs_.clear();
        roofsTime_ = time;
    }
    const Vec3 color{0.85f, 0.9f, 0.95f};
    for (int i = 0; i < count; ++i) {
        const double fall = time * kFall + (double)(rnd(i, 7, 0x51a1u) * kHeight);
        const float  x = wrap(rnd(i, 1, 0x51a2u) * kSide + time * drift.x, x0, kSide);
        const float  z = wrap(rnd(i, 2, 0x51a3u) * kSide + time * drift.z, z0, kSide);
        const float  y = wrap(-fall, y0, kHeight);
        if (y < groundAt(x, z)) continue;
        if (shelter && y < roofAt(x, z, y0 + kHeight, *shelter)) continue;
        // near drops paler, none right at the eye: large in the picture they would sweep across it
        const float near = smoothstep(0.8f, 5.0f, length(Vec3{x, y, z} - camera));
        if (near <= 0.0f) continue;
        add(ParticleKind::Rain, {x, y, z}, 0.45f, color, (0.3f + 0.3f * amount) * (0.15f + 0.85f * near), angle, lean,
            rnd(i, 3, 0x51a4u));
    }
}

float Ambience::roofAt(float x, float z, float top, const MoveObstacles& shelter) {
    const int ix = (int)std::floor(x), iz = (int)std::floor(z);
    const int64_t key = ((int64_t)ix << 32) ^ (int64_t)(uint32_t)iz;
    if (auto it = roofs_.find(key); it != roofs_.end()) return it->second;
    const float cx = ix + 0.5f, cz = iz + 0.5f, bottom = groundAt(cx, cz);
    float roof = -1e9f;
    if (top > bottom) {
        const float t = firstObstacleAlong(shelter, {cx, top, cz}, {cx, bottom, cz});
        if (t < 1.0f) roof = top - t * (top - bottom);
    }
    roofs_.emplace(key, roof);
    return roof;
}
