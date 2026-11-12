#pragma once

#include <cstdint>
#include <span>

#include "game/Equipment.h"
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
constexpr float kAttackReach = 2.2f;     // m zwischen den Körpermitten
constexpr float kAttackAim = 0.7f;       // Bogenmaß: so weit darf das Ziel neben der Blickrichtung stehen
constexpr float kMinSwingSeconds = 0.4f; // schneller geht kein Hieb, egal wie viel Geschick
constexpr float kSpeedPerAgility = 0.03f; // +3 % Angriffstempo je Punkt Geschick
constexpr float kRespawnSeconds = 5.0f;
constexpr float kRegenDelay = 8.0f;      // s ohne Treffer, bis das Leben heilt
constexpr float kRegenPerSecond = 3.0f;  // Lebenspunkte pro Sekunde

// Stärke, Geschick usw. der angelegten Teile (auch für andere Spieler, deren Ausrüstung man kennt)
ItemStats equipmentStats(const EquipmentIds& equipment);

int   maxHealth(const EquipmentIds& equipment);
// Dauer eines Hiebs (s) – gilt für Bäume und Gegner, bestimmt auch das Tempo der Animation
float swingSeconds(const EquipmentIds& equipment);
// Schaden eines Treffers vor der Rüstung des Ziels
int   attackDamage(const EquipmentIds& attacker);
// Schaden nach Abzug der Rüstung (mindestens 1)
int   damageAfterArmor(int damage, int armor);

// Ziel für einen Hieb: der Gegner, der am genauesten in Blickrichtung (yaw) in Reichweite steht.
// candidates: Positionen (Füße) möglicher Ziele; liefert den Index oder -1.
int findAttackTarget(const Vec3& feet, float yaw, std::span<const Vec3> candidates);
