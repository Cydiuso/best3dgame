#include "rules/Combat.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "world/Felling.h" // kChopInterval: base duration of a blow

ItemStats equipmentStats(const EquipmentIds& equipment) {
    ItemStats total;
    for (ItemId id : equipment)
        if (const ItemDef* def = findItem(id)) total += def->stats;
    return total;
}

namespace {
constexpr int kMostHealth = 65535; // health travels as 16 bits (snapshot, HUD)
}

int maxHealth(const EquipmentIds& equipment, const VitalRules& rules) {
    const int stamina = std::max(0, equipmentStats(equipment).stamina);
    return std::clamp((int)std::lround(rules.health + rules.healthPerStamina * (float)stamina), 1, kMostHealth);
}

int startHealth(const EquipmentIds& equipment, const VitalRules& rules) {
    const int most = maxHealth(equipment, rules);
    return rules.startHealth > 0 ? std::clamp((int)std::lround(rules.startHealth), 1, most) : most;
}

float swingSeconds(const EquipmentIds& equipment, const VitalRules& rules) {
    const int agility = std::max(0, equipmentStats(equipment).agility);
    return std::max(std::min(kMinSwingSeconds, rules.blowSeconds),
                    rules.blowSeconds / (1.0f + rules.speedPerDexterity * 0.01f * (float)agility));
}

int attackDamage(const EquipmentIds& attacker, const VitalRules& rules) {
    const ItemDef* weapon = findItem(attacker[kSlotTool]);
    const float base = weapon && weapon->damage > 0 ? (float)weapon->damage : rules.blowDamage;
    const int strength = std::max(0, equipmentStats(attacker).strength);
    return (int)std::lround(base * (1.0f + rules.damagePerStrength * 0.01f * (float)strength));
}

int damageAfterArmor(int damage, int armor, const VitalRules& rules) {
    // Armor works with diminishing returns: 40 halves, 80 thirds – never fully invulnerable
    const float half = std::max(rules.armorHalf, 1.0f);
    const float factor = half / (half + (float)std::max(0, armor));
    return std::max(1, (int)std::lround((float)damage * factor));
}

bool applyHit(Vitality& target, int damage, uint8_t attackerId, double now, float backAfter) {
    if (!target.vulnerable(now)) return false;
    target.health = std::max(0, target.health - damage);
    target.lastHurtAt = now;
    target.regen = 0;
    target.lastAttacker = attackerId;
    if (target.alive()) return false;
    target.respawnAt = backAfter < 0 ? std::numeric_limits<double>::infinity() : now + backAfter;
    return true;
}

bool updateVitality(Vitality& v, const VitalRules& rules, int maxHealth, double now, float dt, float resting) {
    if (!v.alive()) return now >= v.respawnAt;
    v.health = std::min(v.health, maxHealth); // equipment with stamina removed
    if (v.health >= maxHealth || (resting <= 0 && now - v.lastHurtAt < rules.healDelay)) return false;
    v.regen += (resting > 0 ? resting : rules.healPerSecond) * dt;
    const int whole = (int)v.regen;
    v.health = std::min(maxHealth, v.health + whole);
    v.regen -= (float)whole;
    return false;
}

void respawn(Vitality& v, const VitalRules& rules, int maxHealth, double now) {
    v.health = maxHealth;
    v.protectedUntil = now + rules.protectSeconds;
    v.regen = 0;
    v.lastAttacker = kNoAttacker;
    ++v.lives;
}

Vec3 knockbackFrom(const Vec3& attackerFeet, const Vec3& targetFeet, float speed) {
    Vec3 d{targetFeet.x - attackerFeet.x, 0, targetFeet.z - attackerFeet.z};
    const float len = length(d);
    if (len < 1e-3f) return {};
    return d * (speed / len);
}

void applyKnockback(Vec3& feet, Vec3& velocity, float dt) {
    if (velocity.x * velocity.x + velocity.z * velocity.z < 0.01f) {
        velocity = {};
        return;
    }
    feet.x += velocity.x * dt;
    feet.z += velocity.z * dt;
    velocity = velocity * std::exp(-kKnockbackDecay * dt);
}

bool inAttackRange(const Vec3& attackerFeet, const Vec3& targetFeet, float tolerance, float reach) {
    const Vec3 d = targetFeet - attackerFeet;
    return std::abs(d.y) <= 2.5f && length(Vec3{d.x, 0, d.z}) <= reach + tolerance;
}

int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates, float reach) {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestAngle = kAttackAim;
    for (size_t i = 0; i < candidates.size(); ++i) {
        Vec3 d = candidates[i] - feet;
        if (std::abs(d.y) > 2.0f) continue; // far above or below
        d.y = 0;
        const float dist = length(d);
        if (dist > reach) continue;
        // Very close, every direction in front of the player counts, otherwise the angle to the view direction
        const float angle = dist < 0.3f ? 0.0f : std::acos(std::clamp(dot(d, forward) / dist, -1.0f, 1.0f));
        if (angle <= bestAngle) {
            bestAngle = angle;
            best = (int)i;
        }
    }
    return best;
}
