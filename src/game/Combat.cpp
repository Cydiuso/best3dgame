#include "game/Combat.h"

#include <algorithm>
#include <cmath>

#include "game/Forest.h" // kChopInterval: Grunddauer eines Hiebs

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
    // Rüstung wirkt mit abnehmendem Nutzen: 40 halbiert, 80 drittelt – nie ganz unverwundbar
    const float factor = kArmorHalf / (kArmorHalf + (float)std::max(0, armor));
    return std::max(1, (int)std::lround((float)damage * factor));
}

int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates) {
    const Vec3 forward{std::sin(yaw), 0, -std::cos(yaw)};
    int best = -1;
    float bestAngle = kAttackAim;
    for (size_t i = 0; i < candidates.size(); ++i) {
        Vec3 d = candidates[i] - feet;
        if (std::abs(d.y) > 2.0f) continue; // weit darüber oder darunter
        d.y = 0;
        const float dist = length(d);
        if (dist > kAttackReach) continue;
        // Ganz nah zählt jede Richtung vor dem Spieler, sonst der Winkel zur Blickrichtung
        const float angle = dist < 0.3f ? 0.0f : std::acos(std::clamp(dot(d, forward) / dist, -1.0f, 1.0f));
        if (angle <= bestAngle) {
            bestAngle = angle;
            best = (int)i;
        }
    }
    return best;
}
