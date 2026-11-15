#pragma once

#include <cstdint>
#include <span>

#include "rules/Equipment.h"
#include "math/Math.h"

// Kampfregeln – gemeinsam für Server und Spiel.
//
// Leben (Lebenspunkte) entscheidet allein der Server; der Client zeigt sie nur an. Der Schaden eines Treffers
// hängt von der Waffe in der Hand (ItemDef::damage, ohne Waffe die Faust), der Stärke des Angreifers und der
// Rüstung des Getroffenen ab. Geschick verkürzt die Zeit zwischen zwei Hieben, Ausdauer (Wert der Ausrüstung)
// erhöht das maximale Leben. Wer auf 0 fällt, ist tot und wird nach kRespawnSeconds im Lager seiner Fraktion
// wiederbelebt. Nach kRegenDelay Sekunden ohne Treffer heilt das Leben langsam von selbst.

constexpr int   kBaseHealth = 100;       // Lebenspunkte ohne Ausrüstung
constexpr int   kHealthPerStamina = 10;  // je Punkt "Ausdauer" der Ausrüstung
constexpr int   kFistDamage = 4;         // ohne Waffe
constexpr float kDamagePerStrength = 0.06f; // +6 % Schaden je Punkt Stärke
constexpr float kArmorHalf = 40.0f;      // so viel Rüstung halbiert den Schaden
constexpr float kAttackReach = 2.6f;     // m zwischen den Körpermitten (so weit reicht die Axt im Bild)
constexpr float kAttackAim = 0.7f;       // Bogenmaß: so weit darf das Ziel neben der Blickrichtung stehen
constexpr float kMinSwingSeconds = 0.4f; // schneller geht kein Hieb, egal wie viel Geschick
constexpr float kSpeedPerAgility = 0.03f; // +3 % Angriffstempo je Punkt Geschick
constexpr float kRespawnSeconds = 5.0f;
constexpr float kRegenDelay = 8.0f;      // s ohne Treffer, bis das Leben heilt
constexpr float kRegenPerSecond = 3.0f;  // Lebenspunkte pro Sekunde
constexpr float kRestRegenPerSecond = 10.0f; // im Bett (Verteidigung): sofort und schneller
constexpr float kSpawnProtection = 5.0f; // s unverwundbar nach der Wiederbelebung (gegen Angriffe im Lager)
constexpr uint8_t kNoAttacker = 255;     // "von niemandem getroffen" (statt einer Spieler-ID)
constexpr uint8_t kMonsterAttacker = 254; // Verteidigung: von einem Gegner (Waldwesen) getroffen

// Lebenszustand einer Figur bei der Autorität (Server bzw. lokales Spiel); die Clients sehen davon nur Leben,
// Wiederbelebungen und den letzten Angreifer (Snapshot)
struct Vitality {
    int     health = kBaseHealth;
    float   regen = 0;            // angesammelte Heilung unter einem ganzen Punkt
    double  lastHurtAt = -100;    // s, Zeitpunkt des letzten Treffers (Heilung setzt danach aus)
    double  respawnAt = 0;        // s, tot: Zeitpunkt der Wiederbelebung
    uint8_t lives = 0;            // zählt die Wiederbelebungen
    uint8_t lastAttacker = kNoAttacker;
    double  protectedUntil = 0;   // s, bis dahin prallen Treffer ab (frisch wiederbelebt)

    bool alive() const { return health > 0; }
    // Darf gerade angegriffen werden (lebt und ist nicht mehr geschützt)? Auch NPCs wählen nur solche Ziele.
    bool vulnerable(double now) const { return alive() && now >= protectedUntil; }
};

// Treffer anwenden (Schaden nach Rüstung); liefert true, wenn das Ziel damit stirbt
bool applyHit(Vitality& target, int damage, uint8_t attackerId, double now);
// Ein Tick (dt s): Heilung bis maxHealth. Liefert true, wenn ein Toter jetzt wiederbelebt werden soll –
// dann die Figur ins Lager setzen und respawn() aufrufen. resting: liegt im Bett – heilt sofort mit kRestRegenPerSecond
bool updateVitality(Vitality& v, int maxHealth, double now, float dt, bool resting = false);
void respawn(Vitality& v, int maxHealth, double now);

// Stärke, Geschick usw. der angelegten Teile (auch für andere Spieler, deren Ausrüstung man kennt)
ItemStats equipmentStats(const EquipmentIds& equipment);

int   maxHealth(const EquipmentIds& equipment);
// Dauer eines Hiebs (s) – gilt für Bäume und Gegner, bestimmt auch das Tempo der Animation
float swingSeconds(const EquipmentIds& equipment);
// Schaden eines Treffers vor der Rüstung des Ziels
int   attackDamage(const EquipmentIds& attacker);
// Schaden nach Abzug der Rüstung (mindestens 1)
int   damageAfterArmor(int damage, int armor);

// Rückstoß nach einem Treffer (nur computergesteuerte Figuren: Waldwesen und NPC – Spieler sagt der Client voraus):
// Anfangstempo kKnockbackSpeed vom Angreifer weg, klingt mit kKnockbackDecay je s ab – zusammen gut 0,5 m.
// Die Bewegung danach (simulatePlayer) schiebt aus Wänden und Figuren wieder heraus
constexpr float kKnockbackSpeed = 4.5f; // m/s
constexpr float kKnockbackDecay = 9.0f; // 1/s
Vec3 knockbackFrom(const Vec3& attackerFeet, const Vec3& targetFeet); // Anfangsgeschwindigkeit (waagrecht)
// Einen Schritt dt weiterschieben und abklingen lassen
void applyKnockback(Vec3& feet, Vec3& velocity, float dt);

// Steht das Ziel nah genug für einen Treffer? tolerance = zusätzliche Reichweite (m) für die Autorität,
// weil der Angreifer sein Ziel etwas in der Vergangenheit sieht (Interpolation, Ping)
bool inAttackRange(const Vec3& attackerFeet, const Vec3& targetFeet, float tolerance);

// Ziel für einen Hieb: der Gegner, der am genauesten in Blickrichtung (yaw) in Reichweite steht.
// candidates: Positionen (Füße) möglicher Ziele; liefert den Index oder -1.
int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates);
