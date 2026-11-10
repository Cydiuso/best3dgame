#include "game/TreeEffects.h"

#include <algorithm>
#include <cmath>

#include "game/Forest.h"
#include "game/World.h"

namespace {
constexpr float kGravity = 9.81f;
constexpr float kShakeStiffness = 140.0f; // 1/s² – Wackeln nach einem Treffer
constexpr float kShakeDamping = 7.0f;     // 1/s
constexpr float kShakeKick = 0.14f;       // rad/s pro Treffer
constexpr float kLieSeconds = 2.5f;       // liegt so lange, bevor er ausgeblendet wird
constexpr float kFadeSeconds = 1.5f;
constexpr float kGrowSeconds = 6.0f;
constexpr float kChipLife = 1.6f;

Vec3 rotateAround(const Vec3& v, const Vec3& k, float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return v * c + cross(k, v) * s + k * (dot(k, v) * (1.0f - c));
}
} // namespace

void TreeEffects::reset(const World& world, std::vector<float> heights) {
    world_ = &world;
    heights_ = std::move(heights);
    clear();
}

void TreeEffects::clear() {
    anims_.assign(heights_.size(), {});
    active_.clear();
    motions_.clear();
    chips_.clear();
}

void TreeEffects::hit(int tree, float fromYaw) {
    if (!world_ || tree < 0 || tree >= (int)anims_.size()) return;
    Anim& a = anims_[(size_t)tree];
    if (a.phase == Phase::Standing || a.phase == Phase::Shaking) {
        if (a.phase == Phase::Standing) active_.push_back(tree);
        a.phase = Phase::Shaking;
        a.yaw = fromYaw;
        a.timer = 0;
        a.speed += kShakeKick;
    }

    // Späne fliegen von der Trefferstelle zum Spieler hin
    const Tree& t = world_->trees()[(size_t)tree];
    const Vec3 toTree{std::sin(fromYaw), 0, -std::cos(fromYaw)};
    const Vec3 at = Vec3{t.x, t.y + 1.05f, t.z} - toTree * (t.trunkRadius * 1.05f);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const Vec3 wood = linearColorFromHex(0xD9B47E), dark = linearColorFromHex(0x8A6038);
    for (int i = 0; i < 9; ++i) {
        const float k = u(rng_) * 0.5f + 0.5f;
        chips_.push_back({
            .pos = at + Vec3{u(rng_), u(rng_), u(rng_)} * 0.05f,
            .vel = toTree * (-1.2f - k * 1.5f) + Vec3{u(rng_) * 1.4f, 1.2f + k * 1.8f, u(rng_) * 1.4f},
            .axis = normalize(Vec3{u(rng_), u(rng_), u(rng_)} + Vec3{0.01f, 0, 0}),
            .angle = u(rng_) * kPi,
            .spin = u(rng_) * 18.0f,
            .life = kChipLife * (0.7f + 0.3f * k),
            .color = wood * (1.0f - 0.4f * k) + dark * (0.4f * k),
            .resting = false,
        });
    }
    if (chips_.size() > 300) chips_.erase(chips_.begin(), chips_.begin() + (ptrdiff_t)(chips_.size() - 300));
}

void TreeEffects::fell(int tree, float fallYaw, float delay) {
    if (!world_ || tree < 0 || tree >= (int)anims_.size()) return;
    Anim& a = anims_[(size_t)tree];
    if (a.phase == Phase::Waiting || a.phase == Phase::Falling || a.phase == Phase::Lying || a.phase == Phase::Felled)
        return;
    if (a.phase == Phase::Standing) active_.push_back(tree);
    a.yaw = fallYaw; // vom Spieler weg, also auch die Richtung, in die er beim Treffer wackelt
    a.target = landingTilt(tree, fallYaw);
    a.bounces = 0;
    if (delay > 0) {
        a.phase = Phase::Waiting; // wackelt weiter, bis die Axt trifft
        a.timer = -delay;
    } else {
        a.phase = Phase::Falling;
        a.tilt = std::max(a.tilt, 0.02f);
        a.speed = std::max(a.speed, 0.08f);
    }
}

float TreeEffects::landingTilt(int tree, float yaw) const {
    const Tree& t = world_->trees()[(size_t)tree];
    const float H = heights_[(size_t)tree];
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
            if (at.y <= world_->terrain().heightAt(at.x, at.z) + p.clearance) return tilt;
        }
    }
    return 1.68f;
}

void TreeEffects::sync(const Forest& forest) {
    for (size_t i = 0; i < anims_.size() && i < forest.size(); ++i) {
        Anim& a = anims_[i];
        const bool felled = !forest.standing((int)i);
        const bool shownFelled =
            a.phase == Phase::Waiting || a.phase == Phase::Falling || a.phase == Phase::Lying || a.phase == Phase::Felled;
        if (felled == shownFelled) continue;
        if (a.phase == Phase::Standing) active_.push_back((int)i);
        a = {};
        a.phase = felled ? Phase::Felled : Phase::Growing; // ohne Fall-Ereignis (z. B. vor dem Beitritt gefällt)
    }
}

int TreeEffects::fallingCount() const {
    int n = 0;
    for (int tree : active_) n += anims_[(size_t)tree].phase == Phase::Falling;
    return n;
}

void TreeEffects::update(float dt) {
    if (!world_) return;
    for (int tree : active_) {
        Anim& a = anims_[(size_t)tree];
        switch (a.phase) {
        case Phase::Waiting:
            a.timer += dt;
            if (a.timer >= 0) {
                a.phase = Phase::Falling;
                a.tilt = std::max(a.tilt, 0.02f);
                a.speed = std::max(a.speed, 0.08f);
            }
            [[fallthrough]];
        case Phase::Shaking:
            if (a.phase != Phase::Falling) {
                a.speed += (-kShakeStiffness * a.tilt - kShakeDamping * a.speed) * dt;
                a.tilt += a.speed * dt;
                a.timer += a.phase == Phase::Shaking ? dt : 0.0f;
                if (a.phase == Phase::Shaking && a.timer > 1.5f && std::abs(a.tilt) < 1e-4f) a.phase = Phase::Standing;
            }
            break;
        case Phase::Falling: {
            // Starrer Stab, der um seinen Fuß kippt: θ'' = 3g / (2L) · sin θ
            const float L = std::max(heights_[(size_t)tree], 2.0f);
            for (int step = 0; step < 4; ++step) {
                const float h = dt * 0.25f;
                a.speed += 1.5f * kGravity / L * std::sin(std::max(a.tilt, 0.01f)) * h;
                a.tilt += a.speed * h;
                if (a.tilt >= a.target) { // aufschlagen und etwas zurückfedern
                    a.tilt = a.target;
                    a.speed = -a.speed * 0.22f;
                    if (++a.bounces >= 2 || std::abs(a.speed) < 0.1f) {
                        a.phase = Phase::Lying;
                        a.timer = 0;
                        a.speed = 0;
                        break;
                    }
                }
            }
            break;
        }
        case Phase::Lying:
            a.timer += dt;
            if (a.timer >= kLieSeconds + kFadeSeconds) a.phase = Phase::Felled;
            break;
        case Phase::Growing:
            a.timer += dt;
            if (a.timer >= kGrowSeconds) a.phase = Phase::Standing;
            break;
        case Phase::Felled:
        case Phase::Standing:
            break;
        }
    }
    std::erase_if(active_, [&](int tree) {
        Anim& a = anims_[(size_t)tree];
        if (a.phase != Phase::Standing) return false;
        a = {};
        return true;
    });

    // Späne: Wurfparabel, bleiben am Boden liegen und verschwinden
    for (Chip& c : chips_) {
        c.life -= dt;
        if (c.resting) continue;
        c.vel.y -= kGravity * dt;
        c.pos = c.pos + c.vel * dt;
        c.angle += c.spin * dt;
        const float ground = world_->terrain().heightAt(c.pos.x, c.pos.z) + 0.006f;
        if (c.pos.y <= ground) {
            c.pos.y = ground;
            c.resting = true;
        }
    }
    std::erase_if(chips_, [](const Chip& c) { return c.life <= 0; });

    rebuildMotions();
}

void TreeEffects::rebuildMotions() {
    motions_.clear();
    for (int tree : active_) {
        const Anim& a = anims_[(size_t)tree];
        TreeMotion m{.tree = (uint32_t)tree, .crown = true, .stump = true, .tilt = a.tilt, .tiltYaw = a.yaw};
        switch (a.phase) {
        case Phase::Lying: m.fade = 1.0f - smoothstep(kLieSeconds, kLieSeconds + kFadeSeconds, a.timer); break;
        case Phase::Felled:
            m.crown = false;
            m.tilt = 0;
            break;
        case Phase::Growing:
            m.stump = false;
            m.tilt = 0;
            m.grow = 0.12f + 0.88f * smoothstep(0.0f, kGrowSeconds, a.timer);
            break;
        default: break;
        }
        motions_.push_back(m);
    }
}

void TreeEffects::appendChips(MeshData& mesh) const {
    // Klötzchen 3,5 x 1,2 x 2,2 cm
    static const Vec3 kHalf{0.0175f, 0.006f, 0.011f};
    static const int kFaces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    static const Vec3 kNormals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const Chip& c : chips_) {
        const float size = std::clamp(c.life / 0.3f, 0.0f, 1.0f);
        if (size <= 0) continue;
        for (int f = 0; f < 6; ++f) {
            const uint32_t base = (uint32_t)mesh.vertices.size();
            const Vec3 n = rotateAround(kNormals[f], c.axis, c.angle);
            for (int corner : kFaces[f]) {
                const Vec3 local{(corner & 1) ? kHalf.x : -kHalf.x, (corner & 2) ? kHalf.y : -kHalf.y,
                                 (corner & 4) ? kHalf.z : -kHalf.z};
                mesh.vertices.push_back({c.pos + rotateAround(local * size, c.axis, c.angle), n, c.color});
            }
            mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    }
}
