#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

#include "math/Math.h"

class World;

// Fraktionen der Spielfiguren – gemeinsam für Server und Spiel.
//
// Die Fraktion wählt der Spieler im Hauptmenü (Charakter); sie gilt bei jedem Betreten einer Welt neu.
// Spieler derselben Fraktion können sich nicht verletzen, alle anderen schon (canDamage).
// Jede Fraktion hat ein Lager mit Banner, an dem ihre Mitglieder neu ins Spiel kommen und nach dem Tod
// wiederbelebt werden. Die Lager ergeben sich aus der Welt (Seed), Server und Spiel berechnen sie gleich.
enum class Faction : uint8_t { Grove = 0, Iron = 1, Ember = 2 };
constexpr int kFactionCount = 3;

struct FactionDef {
    const char* name;        // für die Oberfläche (nur Latin-1)
    const char* key;         // in Dateien und auf der Befehlszeile
    const char* description; // wo das Lager liegt (für die Auswahl im Menü)
    uint32_t    color;       // sRGB 0xRRGGBB: Banner, Namensschilder
    float       campAngle;   // Richtung des Lagers vom Weltmittelpunkt (Bogenmaß, 0 = -z, im Uhrzeigersinn)
};

const FactionDef&      factionDef(Faction faction);
// Unbekannte Werte (Netz, Dateien) werden zur ersten Fraktion
Faction                factionFromIndex(int index);
std::optional<Faction> factionFromKey(std::string_view key); // "hainbund", "eisenwacht", "glutklan"

// Wer wem Schaden zufügen kann: nur Spieler verschiedener Fraktionen
inline bool canDamage(Faction attacker, Faction target) { return attacker != target; }

// Mittelpunkt des Lagers (Banner) auf dem Gelände: auf trockenem Boden, nicht im Teich
Vec3 factionCamp(const World& world, Faction faction);
