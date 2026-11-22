#pragma once

#include <cstdint>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "rules/Defense.h"

class Terrain;

// Modelle des Verteidigungsmodus (rein optisch, aus Zustand und Zeit – bei allen Clients gleich):
// Waldwesen, Nexus und Gegnerdorf. Material wie in character.frag kodiert (Rotkanal), Augen und Kristall leuchten
// (Material "Glühen").

// Alles, was das Aussehen eines Gegners in einem Frame bestimmt
struct MonsterPose {
    MonsterKind kind = MonsterKind::Treant;
    Vec3        feet;
    float       yaw = 0;
    float       walk = 0;    // Schrittzyklus (Bogenmaß)
    float       move = 0;    // 0 steht .. 1 geht (geglättet)
    float       attack = -1; // s seit Beginn eines Hiebs, < 0: keiner
    bool        missed = false; // Hieb ging ins Leere: der Arm schwingt nach unten durch
    float       hurt = -1;   // s seit einem Treffer, < 0: keiner
    float       death = -1;  // s seit dem Tod, < 0: lebt
    float       time = 0;    // s, Atmen und Wiegen der Zweige
    uint16_t    look = 0;    // wählt kleine Unterschiede (Größe, Moos, Augenfarbe)
    MonsterStyle style;      // Aussehen der Gegnerart (Vorlage im Projekt): Größe, Breite, Geweih, Farben
};
constexpr float kMonsterAttackSeconds = 1.45f; // Dauer der Hiebanimation (Treffer bei kMonsterStrikeAt, rules/Defense.h)

// Waldwesen: knorriger, vorgebeugter Rumpf aus Rinde, Moos auf Schultern und Kopf, glühende Augen, lange Astarme mit
// Wurzelkrallen, Beine aus Wurzelbündeln. Etwa 2,1 m groß. pose.style färbt und formt es je Gegnerart um
void appendMonsterModel(MeshData& mesh, const MonsterPose& pose);

// Gegner mit eigenem Modell aus einer Datei (pose.style.modelIndex >= 0): das Modell ist starr (ohne Skelett), bewegt
// wird es als Ganzes – es wippt beim Gehen, weicht beim Ausholen zurück und stößt zum Treffer (kMonsterStrikeAt) vor,
// zuckt bei Treffern und sinkt beim Tod in den Boden
ModelInstance monsterModelInstance(const MonsterPose& pose);

// Nexus: Sockel aus behauenen Steinen, darüber schwebt ein leuchtender Kristall; health = 0..1 (je weniger, desto
// mehr Risse und desto schwächer das Leuchten)
void appendNexus(MeshData& mesh, const Vec3& base, float health, float time);

// Bett eines Spielers (Spawnpunkt) als Ersatzmodell, falls das Bett aus Blender (models/bett, ImportedModels.h) fehlt:
// Holzrahmen, Strohsack, Decke in der Spielerfarbe, Kissen. yaw wie die Blickrichtung beim Aufstellen: das Kopfende
// liegt in dieser Richtung
void appendBed(MeshData& mesh, const Vec3& base, float yaw, uint32_t blanket);

// Gegnerdorf hinter der Grenze: Hütten aus Wurzeln und Rinde um einen Totem mit glühenden Augen
void appendVillage(MeshData& mesh, const Terrain& terrain, const Vec3& center, uint32_t seed);
