#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

// Rassen der Spielfiguren – gemeinsam für Server und Spiel.
//
// Die Rasse wird beim ersten Betreten einer Welt gewählt und im Spielstand gespeichert (wie ein Charakter);
// danach gilt sie in dieser Welt fest. Jede Rasse hat einen kleinen Vorteil. Was die Bewegung betrifft,
// rechnen Server und Vorhersage mit denselben Werten (simulatePlayer), alles andere entscheidet der Server.
// Höchstens vier: die Spielerliste packt die Rasse in 2 Bits (Protocol.cpp, PlayerListMsg)
enum class Race : uint8_t { Human = 0, Elf = 1, Orc = 2, Moosling = 3 };
constexpr int kRaceCount = 4;

struct RaceDef {
    const char* name;      // für die Oberfläche (nur Latin-1)
    const char* key;       // in Dateien und auf der Befehlszeile
    const char* advantage; // Vorteil in wenigen Worten
    float       moveSpeed; // Faktor auf Lauf- und Sprinttempo
    float       jumpSpeed; // Faktor auf die Absprunggeschwindigkeit (Sprunghöhe wächst mit dem Quadrat)
    int         chopPower; // Hiebpunkte pro Axthieb, normal kChopPowerNormal (siehe treeToughness)
    int         bonusWood; // zusätzliches Holz je gefälltem Baum
    int         staminaRegen; // Ausdauer-Erholung in Zehntelpunkten je Tick (normal kStaminaRegenPerTick = 2)
    float       eyeHeight;    // m über den Füßen: Kamera der Ich-Perspektive (passend zum Modell, PlayerModel.cpp)
};

// Ein normaler Axthieb zählt 2 Hiebpunkte – so kann ein Orc-Hieb mit 3 Punkten "anderthalb Hiebe" wert sein,
// ohne Brüche, und an einem Baum dürfen verschiedene Rassen gemeinsam hacken.
constexpr int kChopPowerNormal = 2;

const RaceDef&      raceDef(Race race);
// Unbekannte Werte (Netz, Dateien) werden zum Menschen
Race                raceFromIndex(int index);
std::optional<Race> raceFromKey(std::string_view key); // "mensch", "elf", "orc", "moosling" (Groß-/Kleinschreibung egal)
