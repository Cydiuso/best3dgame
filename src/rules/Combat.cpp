#include "rules/Combat.h"

#include <algorithm>
#include <cmath>

#include "world/Forest.h" // kChopInterval: base duration of a blow

ItemStats equipmentStats(const EquipmentIds& equipment) {
    ItemStats total;
    for (ItemId id : equipment)
        if (const ItemDef* def = findItem(id)) total += def->stats;
    return total;
}

int maxHealth(const EquipmentIds& equipment) {
    return kBaseHealth + kHealthPerStamina * std::max(0, equipmentStats(equipment).stamina);
}

float swingSeconds(const EquipmentIds& equipment) {
    const int agility = std::max(0, equipmentStats(equipment).agility);
    return std::max(kMinSwingSeconds, kChopInterval / (1.0f + kSpeedPerAgility * (float)agility));
}

int attackDamage(const EquipmentIds& attacker) {
    const ItemDef* weapon = findItem(attacker[kSlotTool]);
    const int base = weapon && weapon->damage > 0 ? weapon->damage : kFistDamage;
    const int strength = std::max(0, equipmentStats(attacker).strength);
    return (int)std::lround((float)base * (1.0f + kDamagePerStrength * (float)strength));
}

int damageAfterArmor(int damage, int armor) {
    // Armor works with diminishing returns: 40 halves, 80 thirds – never fully invulnerable
    const float factor = kArmorHalf / (kArmorHalf + (float)std::max(0, armor));
    return std::max(1, (int)std::lround((float)damage * factor));
}

bool applyHit(Vitality& target, int damage, uint8_t attackerId, double now) {
    if (!target.vulnerable(now)) return false;
    target.health = std::max(0, target.health - damage);
    target.lastHurtAt = now;
    target.regen = 0;
    target.lastAttacker = attackerId;
    if (target.alive()) return false;
    target.respawnAt = now + kRespawnSeconds;
    return true;
}

bool updateVitality(Vitality& v, int maxHealth, double now, float dt, bool resting) {
    if (!v.alive()) return now >= v.respawnAt;
    v.health = std::min(v.health, maxHealth); // equipment with stamina removed
    if (v.health >= maxHealth || (!resting && now - v.lastHurtAt < kRegenDelay)) return false;
    v.regen += (resting ? kRestRegenPerSecond : kRegenPerSecond) * dt;
    const int whole = (int)v.regen;
    v.health = std::min(maxHealth, v.health + whole);
    v.regen -= (float)whole;
    return false;
}

void respawn(Vitality& v, int maxHealth, double now) {
    v.health = maxHealth;
    v.protectedUntil = now + kSpawnProtection;
    v.regen = 0;
    v.lastAttacker = kNoAttacker;
    ++v.lives;
}

Vec3 knockbackFrom(const Vec3& attackerFeet, const Vec3& targetFeet) {
    Vec3 d{targetFeet.x - attackerFeet.x, 0, targetFeet.z - attackerFeet.z};
    const float len = length(d);
    if (len < 1e-3f) return {};
    return d * (kKnockbackSpeed / len);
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

bool inAttackRange(const Vec3& attackerFeet, const Vec3& targetFeet, float tolerance) {
    const Vec3 d = targetFeet - attackerFeet;
    return std::abs(d.y) <= 2.5f && length(Vec3{d.x, 0, d.z}) <= kAttackReach + tolerance;
}

int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates) {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestAngle = kAttackAim;
    for (size_t i = 0; i < candidates.size(); ++i) {
        Vec3 d = candidates[i] - feet;
        if (std::abs(d.y) > 2.0f) continue; // far above or below
        d.y = 0;
        const float dist = length(d);
        if (dist > kAttackReach) continue;
        // Very close, every direction in front of the player counts, otherwise the angle to the view direction
        const float angle = dist < 0.3f ? 0.0f : std::acos(std::clamp(dot(d, forward) / dist, -1.0f, 1.0f));
        if (angle <= bestAngle) {
            bestAngle = angle;
            best = (int)i;
        }
    }
    return best;
}
