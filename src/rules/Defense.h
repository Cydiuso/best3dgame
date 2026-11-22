#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "math/Math.h"
#include "rules/PlayerMovement.h"
#include "world/WorldSettings.h"

class World;

// Spielmodus "Verteidigung" (docs/KONZEPT.md) – Regeln, die Server und Spiel gleich kennen.
//
// Eine Partie besteht aus Runden. Vor der ersten Runde (Setup) und zwischen den Runden (Prepare) sammeln und bauen die
// Spieler; die erste Vorbereitung hat kein Zeitlimit, die übrigen dauern die eingestellte Zeit. Stimmen alle Spieler
// "bereit", beginnt der Angriff sofort. Im Angriff (Attack) ziehen Waldwesen aus einem Dorf jenseits der Grenze des
// Spielergebiets zum Nexus; die Runde endet, wenn alle besiegt sind oder kAttackSeconds vorbei sind (übrige
// verschwinden). Danach werden alle geheilt. Wer alle Runden übersteht, gewinnt (Won); fällt der Nexus, ist die Partie
// verloren (Lost).
//
// Alles entscheidet der Server (ServerDefense.cpp); er schickt den Zustand als DefenseMsg und die Gegner als
// MonstersMsg an alle. Das Einzelspiel läuft in diesem Modus über einen Server im Spiel (wie "Spiel hosten").
//
// Der Ablauf selbst (Phasen, Runden, Wellen, Belohnung, Sieg und Niederlage) steht nicht mehr hier in C++, sondern als
// Graph im Projekt (logic/Project.h, assets/projekte/verteidigung) – hier bleiben die Bausteine, die der Graph benutzt:
// Nexus, Betten, Gegnerdorf, Spielergebiet. DefensePhase ist die Art einer Phase des Projekts (ModePhase::kind).

enum class DefensePhase : uint8_t { Setup = 0, Prepare = 1, Attack = 2, Won = 3, Lost = 4 };

constexpr int   kNexusHealth = 100;
constexpr float kNexusRadius = 1.3f;            // m, Fuß des Nexus (Gegner schlagen von dort aus zu)
constexpr float kAttackSeconds = 600.0f;        // höchstens so lange dauert ein Angriff
constexpr float kCorpseSeconds = 2.5f;           // so lange liegt ein besiegter Gegner noch da (Sterbeanimation)
constexpr float kDefenseRespawnSeconds = 10.0f; // Spieler kommen nach so vielen Sekunden wieder
constexpr float kVillageBeyond = 45.0f;         // m: so weit hinter der Grenze liegt das Gegnerdorf
constexpr int   kMaxMonsters = 60;              // höchstens so viele Gegner gleichzeitig (Netz, Leistung)

int   roundCount(const WorldSettings& s);       // 5, 10, 15, 20
float prepareSeconds(const WorldSettings& s);   // 120..300 s zwischen zwei Runden
float areaRadius(const WorldSettings& s);       // Radius des Spielergebiets um die Weltmitte (m)
const char* defensePhaseName(DefensePhase phase);

float difficultyFactor(const WorldSettings& s); // 0,75 / 1 / 1,3 / 1,6: Faktor auf Anzahl, Leben, Schaden der Gegner

// Nexus zu Beginn: wo ihn die Karte vorgibt (World::places), sonst wo im freien Spiel das Lager des Hainbunds steht
Vec3 defaultNexus(const World& world);
// Gegnerdorf einer Runde: eines der Dörfer der Karte (reihum), sonst hinter der Grenze, Richtung aus Seed und Runde,
// auf trockenem Boden
Vec3 villageFor(const World& world, uint32_t seed, int round);
// Liegt (x, z) im Spielergebiet? Und der nächste Punkt darin
bool insideArea(const WorldSettings& s, float x, float z);
void clampToArea(const WorldSettings& s, float& x, float& z);

// --- Betten und Nexus versetzen ---
// Jeder Spieler stellt ein Bett auf (Spawnpunkt zu Beginn jeder Runde und nach dem Tod). Vor der ersten Runde darf die
// Fraktion den Nexus einmal versetzen. Beide Plätze prüfen Client (Hinweis sofort) und Server (entscheidet) gleich.
constexpr float kBedDistance = 2.0f;   // m vor der Figur
constexpr float kBedSpacing = 1.6f;    // m Abstand zu anderen Betten
constexpr float kNexusFromEdge = 30.0f; // m: so weit muss der Nexus von der Grenze bleiben
constexpr int   kMaxBeds = 32;

struct BedView {
    uint8_t owner = 255; // Spieler-ID, 255 = gerade nicht da
    float   x = 0, z = 0, yaw = 0;
};

// Darf hier ein Bett stehen bzw. der Nexus hin? Leer = ja, sonst der Grund (für die Oberfläche)
std::string bedSpotProblem(const World& world, float x, float z, float nexusX, float nexusZ,
                           const std::vector<BedView>& beds, uint8_t self);
std::string nexusSpotProblem(const World& world, float x, float z, const std::vector<BedView>& beds);

// Richtung eines Betts, wie sie im Netz ankommt (1/256 Umdrehung). Der Server rechnet Kollision und Liegeplatz mit
// diesem Wert – sonst wichen Vorhersage und Server an Betten leicht voneinander ab
float bedYawStep(float yaw);

// --- Im Bett liegen ---
// Maße des Betts (assets/models/bett, Ursprung Mitte unten, Kopfende -z): Rahmen 1,2 x 2,3 m mit Strohmatratze, darauf
// kann man stehen, am Kopfende ein höheres Brett (das Fußbrett ist nur 0,1 m höher als die Matratze und zählt nicht
// extra). Das Ersatzmodell (appendBed) hat andere Maße, aber dieselbe Kollision
constexpr float kBedHalfWidth = 0.6f, kBedHalfLength = 1.15f; // m
constexpr float kBedTop = 0.55f;          // m über dem tiefsten Bein: Oberkante der Matratze
constexpr float kHeadboardTop = 1.0f;     // m, Kopfteil
constexpr float kHeadboardDepth = 0.16f;  // m, Dicke des Kopfteils (am Ende -kBedHalfLength)
constexpr float kBedLegX = 0.52f, kBedLegZ = 1.07f; // m, Mitte der Beine quer und längs
constexpr float kBedReach = 2.5f;         // m von der Bettmitte: so nah muss man sein, um sich hineinzulegen
constexpr float kRestFootEnd = 0.88f;     // m vor der Mitte (Richtung Fußende): dort liegen die Füße des Liegenden

// Boden unter dem Bett: die tiefste Stelle unter Mitte und Beinen (kBedLegX, kBedLegZ) – so schwebt am Hang kein
// Bein. Gilt für Bild, Kollision und Liegeplatz
float bedGroundHeight(const World& world, float x, float z, float yaw);
// Kollision eines Betts für simulatePlayer (Rahmen, Kopfteil)
void appendBedColliders(const World& world, const BedView& bed, std::vector<TurnedBox>& out);
// Zustand der Figur, die in diesem Bett liegt (Füße am Fußende auf der Matratze, Blick wie das Bett)
PlayerState restingState(const World& world, const BedView& bed, const PlayerState& before);

// Zustand der Partie, wie ihn der Server an alle schickt (DefenseMsg)
struct DefenseState {
    DefensePhase phase = DefensePhase::Setup;
    uint8_t      round = 1;         // laufende bzw. nächste Runde (ab 1)
    uint8_t      rounds = 10;       // Runden der Partie
    float        secondsLeft = -1;  // bis zum Ende der Phase, < 0 = ohne Zeitlimit
    uint16_t     nexusHealth = kNexusHealth;
    float        nexusX = 0, nexusZ = 0;
    float        villageX = 0, villageZ = 0; // Dorf der laufenden Runde (nur im Angriff)
    uint8_t      enemiesLeft = 0;   // lebende und noch kommende Gegner
    uint8_t      ready = 0, voters = 0; // Bereit-Stimmen / Spieler
    uint8_t      changes = 0;       // zählt Phasenwechsel (der Client meldet sie)
    bool         nexusMovable = true; // vor der ersten Runde und noch nicht versetzt
    uint32_t     pickupsTaken = 0;    // Aufsammelbares der Karte (scene/Scene.h): Bit i = Nummer i ist gerade weg
};

// --- Spielart Seitenansicht (rules/SideScroller.h): was der Server dort zusätzlich regelt ---
// Gegner laufen Streife (hin und her, kehren an Kanten und Wänden um). Berührt ein Spieler einen Gegner von oben
// (fallend, Füße über dessen Mitte), ist der Gegner besiegt und der Spieler federt ab; sonst trifft der Gegner ihn
// (Schaden der Vorlage, Rückstoß, danach kurz unverwundbar). Aufsammelbares verschwindet bei Berührung und kommt
// nach kPickupSeconds wieder. Der Nexus ist das Ziel des Levels
constexpr float kPickupSeconds = 20.0f;   // s, bis Aufsammelbares wieder da ist
constexpr float kPickupReach = 0.9f;      // m waagrecht zur Mitte
constexpr float kStompBounce = 0.8f;      // Anteil der Sprunggeschwindigkeit nach dem Sprung auf einen Gegner
constexpr float kTouchProtectSeconds = 1.2f; // s unverwundbar nach einem Treffer durch Berührung
constexpr float kGoalReach = 2.0f;        // m waagrecht zum Nexus: Ziel erreicht

// --- Gegner ---
// Gegnerart = Nummer der Vorlage im Projekt (logic/Project.h, höchstens 64: 6 Bits im Netz). Das Modell ist vorerst
// für alle das Waldwesen aus Wurzeln, Rinde und Moos
enum class MonsterKind : uint8_t { Treant = 0 };

// Aussehen einer Gegnerart (Eigenschaften der Vorlage; models/MonsterModel baut daraus das Modell). Farben sRGB
// 0xRRGGBB. Die Vorgaben ergeben das Waldwesen
struct MonsterStyle {
    float    scale = 1.0f;   // Größe: Faktor auf das ganze Modell (und auf Körperradius und Höhe)
    float    width = 1.0f;   // Breite: < 1 schmal und drahtig, > 1 massig
    float    antlers = 1.0f; // Geweih: 0 = keins, 1 = normal, 2 = ausladend
    uint32_t body = 0x4A3626;   // Körper (Rinde)
    uint32_t growth = 0x4E6A2A; // Bewuchs (Moos auf Schultern und Kopf, Bart)
    uint32_t eyes = 0xF2B83E;   // Augen und Glut in der Brust (leuchtet)
    // Eigenes Modell statt des Waldwesens: .glb-Datei im Ordner "modelle" des Projekts (leer = keins). modelIndex
    // setzt der Client, wenn er die Datei geladen hat (Index fürs Zeichnen, renderer/ModelData.h; -1 = eingebautes)
    std::string model;
    int         modelIndex = -1;
};

// Werte einer Gegnerart, aus den Eigenschaften ihrer Vorlage (Project::monsterDefs). Der Server packt die Vorlagen
// für die Clients (net/Content.h) – alle rechnen mit denselben Werten
struct MonsterDef {
    std::string name = "Waldwesen";
    float       radius = 0.45f;      // m, Körper (Kollision, Treffer)
    float       height = 2.1f;       // m, für Lebensbalken und Namensschild
    float       swingSeconds = 2.0f; // s zwischen zwei Hieben
    float       reach = 2.0f;        // m zwischen den Körpermitten, ab der er trifft
    float       aggroRange = 9.0f;   // m: Spieler so nah lenken ihn vom Nexus ab
    MonsterStyle style;              // Aussehen (nur der Client zeichnet)
};
// Hieb eines Gegners: er holt sichtbar über den Kopf aus und schlägt von oben nach vorn; getroffen wird erst, wenn die
// Hand ganz vorn ist (wie bei der Axt). Bis dahin kann man zurück- oder zur Seite ausweichen – die Richtung des Hiebs
// steht beim Ausholen fest. Server (Treffer) und Modell (Animation) nutzen dieselbe Zeit
constexpr float kMonsterStrikeAt = 0.95f; // s vom Beginn des Ausholens bis zum Treffer

// --- Wachen ---
// Gegner, die die Karte an einen Platz stellt (scene/Scene.h, AssetKind::Enemy): sie ziehen nicht zum Nexus, sondern
// bewachen ihren Platz. Kommt ein Spieler näher als die Aufmerksamkeit der Vorlage, greifen sie an und verfolgen ihn,
// solange er im Umkreis kGuardLeash um ihren Platz bleibt; danach gehen sie zurück und erholen sich dort. Wer sie
// schlägt, wird doppelt so weit verfolgt (kein gefahrloses Hin und Her an der Grenze). Sie zählen nicht zur Welle
// (DefenseState::enemiesLeft) und bleiben über die Runden stehen; Besiegte merkt sich der Spielstand (defense.txt),
// eine neue Partie stellt alle wieder auf
constexpr int   kMaxGuards = 30;              // höchstens so viele je Karte (Platz für die Welle: kMaxMonsters)
constexpr float kGuardLeash = 30.0f;          // m um ihren Platz
constexpr float kGuardRegenPerSecond = 0.1f;  // zurück am Platz: Anteil des vollen Lebens je s

// Was jeder Client von einem Gegner weiß (MonstersMsg)
struct MonsterView {
    uint16_t    id = 0;
    MonsterKind kind = MonsterKind::Treant;
    Vec3        feet;
    float       yaw = 0;
    uint16_t    health = 0, maxHealth = 1;
    uint8_t     swings = 0;  // zählt die Hiebe (Animation)
    bool        moving = false;
    bool        missed = false; // letzter Hieb ging ins Leere (der Arm schwingt dann weiter durch)
};
