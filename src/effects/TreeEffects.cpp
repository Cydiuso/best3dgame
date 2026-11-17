#include "effects/TreeEffects.h"

#include <algorithm>
#include <cmath>

#include "math/Noise.h"
#include "world/Forest.h"
#include "world/World.h"

namespace {
constexpr float kGravity = 9.81f;
constexpr float kShakeStiffness = 140.0f; // 1/s² – Wackeln nach einem Treffer
constexpr float kShakeDamping = 7.0f;     // 1/s
constexpr float kShakeKick = 0.14f;       // rad/s pro Treffer
constexpr float kFadeSeconds = 1.5f;      // Ausblenden, nachdem er kLogSeconds gelegen hat
constexpr float kGrowSeconds = 6.0f;
constexpr float kChipLife = 1.6f;
constexpr uint32_t kBilletBark = 0x5A4030, kBilletWood = 0xD9B47E; // Rinde außen, helle Stirnseiten

constexpr float kClearFadeSeconds = 0.3f; // zerhackter Stamm: so schnell ausblenden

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
    spawnChips(Vec3{t.x, t.y + 1.05f, t.z} - toTree * (t.trunkRadius * 1.05f), toTree * -1.0f, 9);
}

void TreeEffects::hitLog(const Vec3& at, float fromYaw) {
    spawnChips(at, Vec3{-std::sin(fromYaw), 0, std::cos(fromYaw)}, 12);
}

void TreeEffects::spawnChips(const Vec3& at, const Vec3& toward, int count) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const Vec3 wood = linearColorFromHex(0xD9B47E), dark = linearColorFromHex(0x8A6038);
    for (int i = 0; i < count; ++i) {
        const float k = u(rng_) * 0.5f + 0.5f;
        chips_.push_back({
            .pos = at + Vec3{u(rng_), u(rng_), u(rng_)} * 0.05f,
            .vel = toward * (1.2f + k * 1.5f) + Vec3{u(rng_) * 1.4f, 1.2f + k * 1.8f, u(rng_) * 1.4f},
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

void TreeEffects::fell(int tree, float fallYaw, float landing, float elapsed) {
    if (!world_ || tree < 0 || tree >= (int)anims_.size()) return;
    Anim& a = anims_[(size_t)tree];
    if (a.phase == Phase::Waiting || a.phase == Phase::Falling || a.phase == Phase::Lying || a.phase == Phase::Felled)
        return;
    if (a.phase == Phase::Standing) active_.push_back(tree);
    a.yaw = fallYaw; // vom Spieler weg, also auch die Richtung, in die er beim Treffer wackelt
    a.target = landing;
    a.timer = elapsed; // Zeit seit dem Fällen
    a.phase = elapsed < 0 ? Phase::Waiting : Phase::Falling; // wartend wackelt er weiter, bis die Axt trifft
    // Wer erst dazukommt, wenn der Baum schon (fast) liegt, hört weder Knarzen noch Aufprall
    a.audible = elapsed < 1.0f;
    if (a.phase == Phase::Falling && a.audible) emitSound(SoundEvent::Kind::Creak, tree);
}

void TreeEffects::emitSound(SoundEvent::Kind kind, int tree) {
    const Tree& t = world_->trees()[(size_t)tree];
    const Anim& a = anims_[(size_t)tree];
    const float height = (size_t)tree < heights_.size() ? heights_[(size_t)tree] : 10.0f;
    Vec3 position{t.x, t.y + 1.0f, t.z};
    // Die Krone schlägt etwa auf halber bis zwei Drittel Höhe in Fallrichtung auf (yaw 0 = Richtung -Z)
    if (kind == SoundEvent::Kind::Crash)
        position = Vec3{t.x + std::sin(a.yaw) * height * 0.6f, t.y + 0.5f, t.z - std::cos(a.yaw) * height * 0.6f};
    soundEvents_.push_back({.kind = kind, .position = position, .height = height});
}

void TreeEffects::clearLog(int tree, const Forest& forest) {
    if (!world_ || tree < 0 || tree >= (int)anims_.size()) return;
    Anim& a = anims_[(size_t)tree];
    if (a.phase != Phase::Lying) return;
    a.timer = std::max(a.timer, (float)kLogSeconds + kFadeSeconds - kClearFadeSeconds); // gleich ausblenden

    // Die Scheite selbst fallen mit der Physik (Forest::billetStart, world/LogPhysics); hier nur Späne, wo sie
    // aus dem Stamm springen
    const Tree& t = world_->trees()[(size_t)tree];
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (int i = 0; i < billetCount(t); ++i) {
        const BilletStart start = forest.billetStart(*world_, tree, i);
        spawnChips(start.pos, Vec3{u(rng_), 0, u(rng_)}, 3);
    }
    if (chips_.size() > 400) chips_.erase(chips_.begin(), chips_.begin() + (ptrdiff_t)(chips_.size() - 400));
}

void TreeEffects::sync(const Forest& forest) {
    for (size_t i = 0; i < anims_.size() && i < forest.size(); ++i) {
        Anim& a = anims_[i];
        const bool felled = !forest.standing((int)i);
        float yaw = 0, landing = 0;
        double since = 0;
        if (felled && a.phase == Phase::Lying && a.timer < (float)kLogSeconds && !forest.fallOf((int)i, 0, yaw, landing, since))
            clearLog((int)i, forest); // Stamm wurde zerhackt (gefällt, aber ohne Fall)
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
                if (a.audible) emitSound(SoundEvent::Kind::Creak, tree);
            }
            [[fallthrough]];
        case Phase::Shaking:
            if (a.phase != Phase::Falling) {
                a.speed += (-kShakeStiffness * a.tilt - kShakeDamping * a.speed) * dt;
                a.tilt += a.speed * dt;
                if (a.phase == Phase::Shaking) a.timer += dt;
                if (a.phase == Phase::Shaking && a.timer > 1.5f && std::abs(a.tilt) < 1e-4f) a.phase = Phase::Standing;
                break;
            }
            [[fallthrough]];
        case Phase::Falling: {
            // Dieselbe Kurve wie für die Kollision (Forest.h): der Stamm liegt dort, wo man an ihm hängen bleibt
            a.timer = std::max(a.timer, 0.0f) + dt;
            bool landed = false, impact = false;
            a.tilt = fallTilt(world_->trees()[(size_t)tree], a.target, a.timer, &landed, nullptr, &impact);
            if (impact && !a.crownGone) { // Aufschlag: die Krone zerfällt (Scheite daraus rechnet die Physik)
                a.crownGone = true;
                breakCrown(tree);
                if (a.audible) emitSound(SoundEvent::Kind::Crash, tree);
            }
            if (landed) a.phase = Phase::Lying;
            break;
        }
        case Phase::Lying:
            a.timer += dt;
            a.tilt = a.target;
            if (a.timer >= (float)kLogSeconds + kFadeSeconds) a.phase = Phase::Felled;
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
        c.age += dt;
        if (c.resting) continue;
        c.vel.y -= kGravity * dt;
        c.pos = c.pos + c.vel * dt;
        c.angle += c.spin * dt;
        const float ground = world_->terrain().heightAt(c.pos.x, c.pos.z) + c.half.y;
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
        m.crownGone = a.crownGone || a.phase == Phase::Lying;
        switch (a.phase) {
        case Phase::Lying:
            m.fade = 1.0f - smoothstep((float)kLogSeconds, (float)kLogSeconds + kFadeSeconds, a.timer);
            break;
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

void TreeEffects::breakCrown(int tree) {
    // Laub und Rinde stieben dort auf, wo die Krone aufschlägt (Landewinkel, obere Hälfte des Baums)
    const Anim& a = anims_[(size_t)tree];
    const Tree& t = world_->trees()[(size_t)tree];
    const float H = treeHeight(t);
    const Quat turn = tiltTurn(a.target, a.yaw);
    const Vec3 pivot = logPivot(t);
    const Vec3 leaf = t.type == TreeType::Broadleaf ? linearColorFromHex(0x5E8A2A) : linearColorFromHex(0x2F5A2E);
    const Vec3 bark = linearColorFromHex(kBilletBark);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (int i = 0; i < 46; ++i) {
        const float along = H * (0.45f + 0.5f * (u(rng_) * 0.5f + 0.5f));
        const Vec3 at = pivot + rotate(turn, {0, along, 0}) +
                        Vec3{u(rng_), u(rng_) * 0.5f + 0.4f, u(rng_)} * (t.crownRadius * 0.6f);
        const bool isLeaf = i % 4 != 0;
        chips_.push_back({
            .pos = at,
            .vel = Vec3{u(rng_) * 1.6f, 1.0f + (u(rng_) * 0.5f + 0.5f) * 2.2f, u(rng_) * 1.6f},
            .axis = normalize(Vec3{u(rng_), u(rng_), u(rng_)} + Vec3{0.01f, 0, 0}),
            .angle = u(rng_) * kPi,
            .spin = u(rng_) * 12.0f,
            .life = kChipLife * 1.6f,
            .color = (isLeaf ? leaf : bark) * (0.8f + 0.25f * u(rng_)),
            .resting = false,
            .half = isLeaf ? Vec3{0.05f, 0.004f, 0.035f} : Vec3{0.09f, 0.02f, 0.02f},
        });
    }
    if (chips_.size() > 400) chips_.erase(chips_.begin(), chips_.begin() + (ptrdiff_t)(chips_.size() - 400));
}

void TreeEffects::attachTrunks(const Forest& forest) {
    for (TreeMotion& m : motions_) {
        const Anim& a = anims_[m.tree];
        if (!m.crown || (a.phase != Phase::Falling && a.phase != Phase::Lying)) continue;
        LogPose pose;
        if (!forest.logPose((int)m.tree, pose)) continue;
        m.freeTrunk = true;
        m.trunkBase = pose.base;
        m.trunkTurn = pose.turn;
    }
}

void TreeEffects::appendChips(MeshData& mesh) const {
    // Klötzchen (Späne) und Scheite: Quader mit eigener Größe, Stirnseiten (x) ggf. heller
    static const int kFaces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    static const Vec3 kNormals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const Chip& c : chips_) {
        if (c.until >= 0 && c.age >= c.until) continue; // Scheit liegt: ab jetzt zeichnet ihn appendBillets
        const float size = c.until >= 0 ? 1.0f : std::clamp(c.life / 0.3f, 0.0f, 1.0f);
        if (size <= 0) continue;
        const Vec3& kHalf = c.half;
        for (int f = 0; f < 6; ++f) {
            const Vec3 color = f < 2 && c.endColor.x >= 0 ? c.endColor : c.color;
            const uint32_t base = (uint32_t)mesh.vertices.size();
            const Vec3 n = rotateAround(kNormals[f], c.axis, c.angle);
            for (int corner : kFaces[f]) {
                const Vec3 local{(corner & 1) ? kHalf.x : -kHalf.x, (corner & 2) ? kHalf.y : -kHalf.y,
                                 (corner & 4) ? kHalf.z : -kHalf.z};
                mesh.vertices.push_back({c.pos + rotateAround(local * size, c.axis, c.angle), n, color});
            }
            mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    }
}

void TreeEffects::appendBillets(MeshData& mesh, const Forest& forest, double now, const Vec3& around,
                                const std::function<bool(int, int)>& hidden) const {
    if (!world_) return;
    std::vector<Forest::BilletPile> piles;
    forest.piles(piles);
    static const int kFaces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    static const Vec3 kNormals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    const Vec3 bark = linearColorFromHex(kBilletBark), wood = linearColorFromHex(kBilletWood);
    for (const Forest::BilletPile& p : piles) {
        const Tree& t = world_->trees()[p.tree];
        (void)now;
        const Vec3 half = billetHalf(t);
        for (int i = 0; i < kMaxBillets; ++i) {
            if (!(p.mask & (1u << i)) || hidden(p.tree, i)) continue;
            // Wo die Physik ihn hat (auch im Flug, gedreht); sonst dort, wo er gleich entsteht
            LogPose pose;
            if (!forest.billetPose(p.tree, i, pose)) {
                const BilletStart s = forest.billetStart(*world_, p.tree, i);
                pose = {s.pos, s.turn};
            }
            if (std::hypot(pose.base.x - around.x, pose.base.z - around.z) > 60.0f) continue;
            auto turn = [&](const Vec3& v) { return rotate(pose.turn, v); };
            const Vec3 center = pose.base;
            const Vec3 tint = Vec3{1, 1, 1} * (0.85f + 0.3f * hashToUnit(p.tree, i, 914));
            for (int f = 0; f < 6; ++f) {
                const uint32_t base = (uint32_t)mesh.vertices.size();
                const Vec3 n = turn(kNormals[f]);
                const Vec3 color = f < 2 ? wood : Vec3{bark.x * tint.x, bark.y * tint.y, bark.z * tint.z};
                for (int corner : kFaces[f]) {
                    const Vec3 local{(corner & 1) ? half.x : -half.x, (corner & 2) ? half.y : -half.y,
                                     (corner & 4) ? half.z : -half.z};
                    mesh.vertices.push_back({center + turn(local), n, color});
                }
                mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
            }
        }
    }
}
