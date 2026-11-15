#include "effects/CombatEffects.h"

#include <algorithm>
#include <cmath>

#include "world/World.h"

namespace {
constexpr float  kGravity = 14.0f;      // m/s², Tropfen fallen etwas langsamer als frei (sieht satter aus)
constexpr float  kDropSeconds = 1.2f;   // Flugzeit höchstens
constexpr float  kSplatSeconds = 9.0f;  // so lange bleibt ein Fleck liegen
constexpr size_t kMaxDrops = 420;       // Tropfen und Flecken zusammen, die ältesten fallen weg
constexpr size_t kMaxNumbers = 24;
constexpr float  kHitHeight = 1.25f;    // m über den Füßen: Brust

// Blut: dunkles, sattes Rot statt Signalrot (Art Design: kräftig, aber nicht grell). Material "glänzend"
// (siehe character.frag: Rotkanal = Grundfarbe + 2 * Material, kGlossy = 4) – frisches Blut glänzt nass.
Vec3 bloodColor(float shade) {
    Vec3 c = linearColorFromHex(0x7A0E0C) * shade;
    c.x += 2.0f * 4.0f;
    return c;
}

// Splitter: Holz (hell gesplittert, dazwischen Moosfetzen) bzw. Stein, Material "Stein" (rau, 7)
Vec3 debrisColor(CombatEffects::Material material, float pick) {
    using M = CombatEffects::Material;
    if (material == M::Blood) return bloodColor(1.0f);
    uint32_t hex = 0x8C877E;
    if (material == M::Wood) hex = pick < 0.3f ? 0x4C6A26 : pick < 0.65f ? 0xC9A27A : 0x7A5636;
    else hex = pick < 0.5f ? 0x8C877E : 0x6E6A62;
    Vec3 c = linearColorFromHex(hex);
    c.x += 2.0f * 7.0f;
    return c;
}
constexpr size_t kMaxSparks = 200;
} // namespace

void CombatEffects::clear() {
    drops_.clear();
    sparks_.clear();
    numbers_.clear();
}

void CombatEffects::impact(const Vec3& at, const Vec3& direction, Material material, int count) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const Vec3 dir = length(direction) > 1e-3f ? normalize(direction) : Vec3{0, 0, 1};
    const Vec3 side{-dir.z, 0, dir.x};
    // Blitz: ein großer, sehr kurzer Lichtpunkt genau am Auftreffpunkt (zeigt den Moment)
    sparks_.push_back({.pos = at, .vel = {}, .life = 0.07f, .maxLife = 0.07f, .size = 0.28f,
                       .color = linearColorFromHex(0xFFE2B0)});
    // Funken: zurück zum Angreifer und zur Seite gestreut, Stein schlägt viele, Holz und Fleisch wenige
    const int sparks = material == Material::Stone ? 14 : 5;
    for (int i = 0; i < sparks; ++i) {
        const float k = u(rng_) * 0.5f + 0.5f;
        sparks_.push_back({.pos = at,
                           .vel = dir * (-1.0f - 2.0f * k) + side * (u(rng_) * 3.0f) + Vec3{0, 1.0f + 2.0f * k, 0},
                           .life = 0.18f + 0.15f * k, .maxLife = 0.33f, .size = 0.025f + 0.015f * k,
                           .color = linearColorFromHex(material == Material::Stone ? 0xFFC873 : 0xFFE8C0)});
    }
    if (sparks_.size() > kMaxSparks) sparks_.erase(sparks_.begin(), sparks_.begin() + (ptrdiff_t)(sparks_.size() - kMaxSparks));
    // Splitter in Schlagrichtung und nach oben, kleiner als Blutstropfen bleiben sie kurz liegen
    for (int i = 0; i < count; ++i) {
        const float k = u(rng_) * 0.5f + 0.5f;
        drops_.push_back({
            .pos = at + Vec3{u(rng_), u(rng_), u(rng_)} * 0.05f,
            .vel = dir * (0.8f + 2.0f * k) + side * (u(rng_) * 2.0f) + Vec3{0, 1.2f + 2.0f * k, 0},
            .size = Vec3{0.014f, 0.01f, 0.02f} * (0.7f + 0.9f * k),
            .yaw = u(rng_) * kPi,
            .life = kDropSeconds,
            .splat = false,
            .color = debrisColor(material, u(rng_) * 0.5f + 0.5f),
        });
    }
    if (drops_.size() > kMaxDrops) drops_.erase(drops_.begin(), drops_.begin() + (ptrdiff_t)(drops_.size() - kMaxDrops));
}

void CombatEffects::appendParticles(std::vector<ParticleInstance>& out) const {
    for (const Spark& s : sparks_) {
        const float t = std::clamp(s.life / s.maxLife, 0.0f, 1.0f);
        out.push_back({.position = s.pos, .size = s.size * (0.6f + 0.4f * t), .color = s.color, .alpha = t,
                       .kind = (float)ParticleKind::Firefly, .angle = 0, .phase = 0, .seed = 0.5f});
    }
}

void CombatEffects::hit(const Vec3& feet, const Vec3& direction, int damage, bool killed, bool mine,
                        Material material) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    const Vec3 dir = length(direction) > 1e-3f ? normalize(direction) : Vec3{0, 0, 1};
    const Vec3 side{-dir.z, 0, dir.x};
    const Vec3 at = feet + Vec3{0, kHitHeight, 0} - dir * 0.15f; // vorne an der Brust, wo die Axt trifft

    // Mehr Schaden, mehr Blut; der tödliche Treffer spritzt kräftig
    const int count = std::clamp(6 + damage, 8, 26) + (killed ? 14 : 0);
    for (int i = 0; i < count; ++i) {
        const float k = u(rng_) * 0.5f + 0.5f;
        const float speed = 1.5f + 2.5f * k;
        drops_.push_back({
            .pos = at + Vec3{u(rng_), u(rng_), u(rng_)} * 0.06f,
            // in Schlagrichtung, weit gefächert, leicht nach oben
            .vel = dir * speed + side * (u(rng_) * 1.8f) + Vec3{0, 0.8f + 1.8f * k + u(rng_) * 0.5f, 0},
            .size = Vec3{0.016f, 0.016f, 0.016f} * (0.7f + 0.8f * k), // 2–4 cm
            .yaw = u(rng_) * kPi,
            .life = kDropSeconds,
            .splat = false,
            .color = debrisColor(material, u(rng_) * 0.5f + 0.5f),
        });
    }
    if (drops_.size() > kMaxDrops) drops_.erase(drops_.begin(), drops_.begin() + (ptrdiff_t)(drops_.size() - kMaxDrops));

    if (mine) number(feet, damage, killed);
}

void CombatEffects::number(const Vec3& feet, int damage, bool killed) {
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    numbers_.push_back({.pos = feet + Vec3{u(rng_) * 0.25f, 2.05f, u(rng_) * 0.25f}, .amount = damage,
                        .killing = killed, .mine = true});
    if (numbers_.size() > kMaxNumbers) numbers_.erase(numbers_.begin());
}

void CombatEffects::update(float dt) {
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    for (Drop& d : drops_) {
        d.life -= dt;
        if (d.splat) continue;
        d.vel.y -= kGravity * dt;
        d.pos = d.pos + d.vel * dt;
        const float ground = world_ ? world_->terrain().heightAt(d.pos.x, d.pos.z) : 0.0f;
        if (d.pos.y <= ground + 0.004f) {
            // Aufprall: flacher Fleck, etwas größer als der Tropfen, zufällig gedreht
            d.splat = true;
            d.pos.y = ground + 0.004f;
            const float spread = 2.5f + 2.5f * u(rng_);
            d.size = Vec3{d.size.x * spread, 0.0015f, d.size.z * spread * (0.6f + 0.4f * u(rng_))};
            d.life = kSplatSeconds * (0.7f + 0.3f * u(rng_));
        }
    }
    std::erase_if(drops_, [](const Drop& d) { return d.life <= 0; });
    for (Spark& s : sparks_) {
        s.life -= dt;
        s.vel.y -= kGravity * 0.6f * dt;
        s.pos = s.pos + s.vel * dt;
    }
    std::erase_if(sparks_, [](const Spark& s) { return s.life <= 0; });

    for (Number& n : numbers_) n.age += dt;
    std::erase_if(numbers_, [](const Number& n) { return n.age >= kNumberSeconds; });
}

void CombatEffects::appendBlood(MeshData& mesh) const {
    static const int kFaces[6][4] = {{1, 3, 7, 5}, {0, 4, 6, 2}, {2, 6, 7, 3}, {0, 1, 5, 4}, {4, 5, 7, 6}, {0, 2, 3, 1}};
    static const Vec3 kNormals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const Drop& d : drops_) {
        // Flecken schrumpfen zum Ende hin und werden dabei dunkler (trocknen)
        const float fade = d.splat ? std::clamp(d.life / 1.5f, 0.0f, 1.0f) : 1.0f;
        if (fade <= 0) continue;
        // Blut dunkelt am Boden nach, Splitter behalten ihre Farbe
        Vec3 color = d.color;
        if (d.splat && d.color.x >= 8.0f && d.color.x < 9.0f) color = bloodColor(0.75f);
        // Fliegende Tropfen in Flugrichtung gestreckt, Flecken flach mit eigener Drehung
        const float yaw = d.splat ? d.yaw : std::atan2(d.vel.x, d.vel.z);
        const float c = std::cos(yaw), s = std::sin(yaw);
        const Vec3 size = d.splat ? d.size * Vec3{fade, 1.0f, fade} : Vec3{d.size.x, d.size.y, d.size.z * 2.2f};
        for (int f = 0; f < 6; ++f) {
            const uint32_t base = (uint32_t)mesh.vertices.size();
            const Vec3 n0 = kNormals[f];
            const Vec3 n{n0.x * c + n0.z * s, n0.y, -n0.x * s + n0.z * c};
            for (int corner : kFaces[f]) {
                const Vec3 l{(corner & 1) ? size.x : -size.x, (corner & 2) ? size.y : -size.y,
                             (corner & 4) ? size.z : -size.z};
                mesh.vertices.push_back({d.pos + Vec3{l.x * c + l.z * s, l.y, -l.x * s + l.z * c}, n, color});
            }
            mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
    }
}
