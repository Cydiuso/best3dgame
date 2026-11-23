#pragma once

#include <cstdint>
#include <span>

#include "rules/Equipment.h"
#include "math/Math.h"

// Combat rules – shared by server and game.
//
// Health (health points) is decided by the server alone; the client only displays it. The damage of a hit depends on
// the weapon in the hand (ItemDef::damage, the fist without a weapon), the attacker's strength and the armor of the one
// hit. Dexterity shortens the time between two blows, stamina (equipment stat) raises the maximum health. Whoever drops
// to 0 is dead and is revived after kRespawnSeconds in the camp of their faction. After kRegenDelay seconds without a
// hit, health slowly heals by itself.

constexpr int   kBaseHealth = 100;       // health points without equipment
constexpr int   kHealthPerStamina = 10;  // per point of "stamina" of the equipment
constexpr int   kFistDamage = 4;         // without a weapon
constexpr float kDamagePerStrength = 0.06f; // +6 % damage per point of strength
constexpr float kArmorHalf = 40.0f;      // this much armor halves the damage
constexpr float kAttackReach = 2.6f;     // m between the body centers (the axe reaches this far in the picture)
constexpr float kAttackAim = 0.7f;       // radians: the target may stand this far beside the view direction
constexpr float kMinSwingSeconds = 0.4f; // no blow is faster than this, no matter how much dexterity
constexpr float kSpeedPerAgility = 0.03f; // +3 % attack speed per point of dexterity
constexpr float kRespawnSeconds = 5.0f;
constexpr float kRegenDelay = 8.0f;      // s without a hit until health heals
constexpr float kRegenPerSecond = 3.0f;  // health points per second
constexpr float kRestRegenPerSecond = 10.0f; // in bed (defense): immediately and faster
constexpr float kSpawnProtection = 5.0f; // s invulnerable after revival (against attacks in the camp)
constexpr uint8_t kNoAttacker = 255;     // "hit by nobody" (instead of a player ID)
constexpr uint8_t kMonsterAttacker = 254; // defense: hit by an enemy (forest creature)

// Life state of a figure at the authority (server or local game); the clients only see health, revivals and the last
// attacker of it (snapshot)
struct Vitality {
    int     health = kBaseHealth;
    float   regen = 0;            // accumulated healing below one whole point
    double  lastHurtAt = -100;    // s, time of the last hit (healing pauses after it)
    double  respawnAt = 0;        // s, dead: time of revival
    uint8_t lives = 0;            // counts the revivals
    uint8_t lastAttacker = kNoAttacker;
    double  protectedUntil = 0;   // s, until then hits bounce off (freshly revived)

    bool alive() const { return health > 0; }
    // May be attacked right now (alive and no longer protected)? NPCs also only pick such targets.
    bool vulnerable(double now) const { return alive() && now >= protectedUntil; }
};

// Apply a hit (damage after armor); returns true if the target dies from it
bool applyHit(Vitality& target, int damage, uint8_t attackerId, double now);
// One tick (dt s): healing up to maxHealth. Returns true if a dead one should be revived now – then put the figure into
// the camp and call respawn(). resting: lies in bed – heals immediately with kRestRegenPerSecond
bool updateVitality(Vitality& v, int maxHealth, double now, float dt, bool resting = false);
void respawn(Vitality& v, int maxHealth, double now);

// Strength, dexterity etc. of the worn pieces (also for other players whose equipment is known)
ItemStats equipmentStats(const EquipmentIds& equipment);

int   maxHealth(const EquipmentIds& equipment);
// Duration of a blow (s) – applies to trees and enemies, also determines the speed of the animation
float swingSeconds(const EquipmentIds& equipment);
// Damage of a hit before the target's armor
int   attackDamage(const EquipmentIds& attacker);
// Damage after subtracting the armor (at least 1)
int   damageAfterArmor(int damage, int armor);

// Knockback after a hit (only computer-controlled figures: forest creatures and NPC – the client predicts players):
// initial speed kKnockbackSpeed away from the attacker, decays by kKnockbackDecay per s – a good 0.5 m in total. The
// movement afterwards (simulatePlayer) pushes out of walls and figures again
constexpr float kKnockbackSpeed = 4.5f; // m/s
constexpr float kKnockbackDecay = 9.0f; // 1/s
Vec3 knockbackFrom(const Vec3& attackerFeet, const Vec3& targetFeet); // initial velocity (horizontal)
// Push one step dt further and let it decay
void applyKnockback(Vec3& feet, Vec3& velocity, float dt);

// Is the target close enough for a hit? tolerance = additional reach (m) for the authority, because the attacker sees
// its target somewhat in the past (interpolation, ping)
bool inAttackRange(const Vec3& attackerFeet, const Vec3& targetFeet, float tolerance);

// Target for a blow: the enemy within reach that stands most exactly in the view direction (yaw). candidates: positions
// (feet) of possible targets; returns the index or -1.
int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates);
