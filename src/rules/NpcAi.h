#pragma once

#include <cstdint>
#include <span>
#include <string>

#include "rules/Faction.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"
#include "math/Math.h"

// Verhalten der computergesteuerten Gegner (NPC) – gemeinsam für Server und lokales Spiel.
//
// Ein NPC ist eine Spielfigur wie jede andere: er bewegt sich mit simulatePlayer() (also mit denselben Regeln
// für Tempo, Ausdauer und Kollision) und greift mit denselben Kampfregeln an (Combat.h). Diese Datei entscheidet
// nur, welche Tasten er in einem Simulationsschritt "drückt" und wen er angreifen will. Wer die Autorität hat
// (Server bzw. lokales Spiel), ruft thinkNpc() einmal pro Tick auf und führt das Ergebnis aus.
//
// Das Verhalten ist bewusst einfach: auf den nächsten Gegner zulaufen (weit weg: sprinten), in Reichweite
// zuschlagen. Ohne Gegner geht er zurück in sein Lager. Hängt er an einem Baumstamm fest, weicht er eine Weile
// seitlich aus.

struct NpcTarget {
    uint8_t id;   // Spieler-ID
    Vec3    feet;
};

// Gedächtnis eines NPC zwischen den Ticks
struct NpcBrain {
    Vec3     lastFeet;
    float    stuckSeconds = 0; // so lange kommt er nicht voran, obwohl er laufen will
    float    detourSeconds = 0; // > 0: weicht gerade seitlich aus
    float    detourSide = 1;    // +1 rechts, -1 links herum
    float    swingCooldown = 0; // s bis zum nächsten Hieb (wie bei Spielern: ein Hieb pro Animation)
    uint32_t sequence = 0;
};

struct NpcAction {
    PlayerCommand command;
    int           attackTarget = -1; // Spieler-ID, die er in diesem Tick angreifen will (-1 = keine)
};

// Der NPC gehört zur Fraktion nach der des Spielers, ist also immer ein Gegner
Faction     npcFactionAgainst(Faction player);
// Rasse passend zur Fraktion, damit man die Gegner auch am Aussehen auseinanderhält
Race        npcRace(Faction faction);
std::string npcName(Faction faction); // z. B. "Glutklan-Krieger" (passt in kMaxNameBytes)

// Verteidigung: einfach auf target zugehen (der Weg kommt aus dem Flussfeld, rules/Pathing.h) – mit derselben
// Drehgeschwindigkeit und demselben Ausweichen wie thinkNpc. stuckFor: so lange (s) kam er schon nicht voran
NpcAction steerNpc(NpcBrain& brain, const PlayerState& self, const Vec3& target, float& stuckFor);

// Ein Tick (kTickDt). home = Lager seiner Fraktion. enemies: nur angreifbare Gegner (am Leben, nicht geschützt).
// swingSeconds = Dauer eines Hiebs mit seiner Ausrüstung (swingSeconds() in Combat.h).
// paused: Debug-Schalter "NPC anhalten" – er bleibt stehen und greift nicht an.
NpcAction thinkNpc(NpcBrain& brain, const PlayerState& self, const Vec3& home, std::span<const NpcTarget> enemies,
                   float swingSeconds, bool paused);
