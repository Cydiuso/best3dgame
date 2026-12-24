#pragma once

#include <cstdint>
#include <span>

#include "rules/Equipment.h"
#include "math/Math.h"

// Combat rules – shared by server and game.
//
// Health (health points) is decided by the server alone; the client only displays it. The damage of a hit depends on
// the weapon in the hand (ItemDef::damage, without one the blow of the character), the attacker's strength and the
// armor of the one hit. Dexterity shortens the time between two blows, stamina (equipment stat) raises the maximum
// health. Whoever drops to 0 is dead and comes back after a while where the server puts them. How much health and
// stamina there is, how it heals, what the bare hand does and how long one stays down is said by the character of the
// player (VitalRules: a tank and a scout differ in one match); the engine only has the standard values.

// Health, stamina and blows of a character (rules/PlayStyle.h CharacterStyle::vitals, lines "vital KEY VALUE" of its
// rune). Client and server have the same from the content, so both compute the same
struct VitalRules {
    float health = 100;             // health points at most, without equipment
    float startHealth = 0;          // health points on joining and coming back; 0 = full
    float healDelay = 8;            // s without a hit until health heals by itself
    float healPerSecond = 3;        // health points per second; 0 = it does not heal by itself
    float stamina = 100;            // points at most
    float sprintCost = 12;          // points per second of sprinting
    float jumpCost = 12;            // points per jump
    float staminaRefill = 12;       // points per second (a race with another staminaRegen than 2 scales it)
    float sprintFrom = 15;          // points from which one may start to sprint again (otherwise it flickers at 0)
    float blowDamage = 4;           // health points of a blow without a weapon; 0 = there is none
    float blowReach = 2.6f;         // m between the body centers, of every blow (the axe reaches this far in the picture)
    float blowSeconds = 0.7f;       // s of a blow without dexterity (also of felling)
    float knockback = 4.5f;         // m/s a computer-controlled figure is pushed back with by the blow
    float respawnSeconds = 10;      // s until one comes back (enemies, the rules, a fall); 0 = at once, < 0 = never
    float meleeRespawnSeconds = 5;  // the same after a blow of another player
    float protectSeconds = 5;       // s invulnerable after coming back
    // Pickups of the map (scene/Scene.h ScenePickup): so long one this character took stays away. Said by who takes it,
    // because a map only names the two kinds and every movement can take them
    float springSeconds = 20;       // s, kind 0 (jump spring)
    float boxSeconds = 5;           // s, kind 1 (item box: many players want one in a row)
    // What a point of the attributes of the worn pieces is worth
    float healthPerStamina = 10;    // health points
    float damagePerStrength = 6;    // % more damage
    float speedPerDexterity = 3;    // % faster blows
    float armorHalf = 40;           // this much armor halves the damage
    bool operator==(const VitalRules&) const = default;
};
inline const VitalRules kPlainVitals{}; // of figures without a character (enemies)

constexpr float kAttackAim = 0.7f;        // radians: the target may stand this far beside the view direction
constexpr float kMinSwingSeconds = 0.4f;  // dexterity makes no blow faster than this
constexpr uint8_t kNoAttacker = 255;      // "hit by nobody" (instead of a player ID)
constexpr uint8_t kMonsterAttacker = 254; // a match: hit by an enemy

// Life state of a figure at the authority (server or local game); the clients only see health, revivals and the last
// attacker of it (snapshot)
struct Vitality {
    int     health = 100;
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

// Apply a hit (damage after armor); returns true if the target dies from it. backAfter: s until it comes back
// (VitalRules::respawnSeconds or meleeRespawnSeconds; < 0 = never by itself)
bool applyHit(Vitality& target, int damage, uint8_t attackerId, double now, float backAfter);
// One tick (dt s): healing up to maxHealth. Returns true if a dead one should be revived now – then put the figure into
// the camp and call respawn(). resting > 0: lies in a structure one can rest in (rules/Structure.h) – heals immediately
// with this many health points per second
bool updateVitality(Vitality& v, const VitalRules& rules, int maxHealth, double now, float dt, float resting = 0.0f);
void respawn(Vitality& v, const VitalRules& rules, int maxHealth, double now);

// Strength, dexterity etc. of the worn pieces (also for other players whose equipment is known)
ItemStats equipmentStats(const EquipmentIds& equipment);

int   maxHealth(const EquipmentIds& equipment, const VitalRules& rules);
int   startHealth(const EquipmentIds& equipment, const VitalRules& rules); // on joining and coming back
// Duration of a blow (s) – applies to trees and enemies, also determines the speed of the animation
float swingSeconds(const EquipmentIds& equipment, const VitalRules& rules);
// Damage of a hit before the target's armor; 0 = no blow (nothing in the hand and the character has none)
int   attackDamage(const EquipmentIds& attacker, const VitalRules& rules);
// Damage after subtracting the armor (at least 1); rules: of the one hit
int   damageAfterArmor(int damage, int armor, const VitalRules& rules);

// Knockback after a hit (only computer-controlled figures: enemies and NPC – the client predicts players):
// initial speed VitalRules::knockback away from the attacker, decays by kKnockbackDecay per s – a good 0.5 m in total. The
// movement afterwards (simulatePlayer) pushes out of walls and figures again
constexpr float kKnockbackDecay = 9.0f; // 1/s
Vec3 knockbackFrom(const Vec3& attackerFeet, const Vec3& targetFeet,
                   float speed = kPlainVitals.knockback); // initial velocity (horizontal)
// Push one step dt further and let it decay
void applyKnockback(Vec3& feet, Vec3& velocity, float dt);

// Is the target close enough for a hit? tolerance = additional reach (m) for the authority, because the attacker sees
// its target somewhat in the past (interpolation, ping)
bool inAttackRange(const Vec3& attackerFeet, const Vec3& targetFeet, float tolerance,
                   float reach = kPlainVitals.blowReach);

// Target for a blow: the enemy within reach that stands most exactly in the view direction (yaw). candidates: positions
// (feet) of possible targets; returns the index or -1.
int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates,
                     float reach = kPlainVitals.blowReach);
