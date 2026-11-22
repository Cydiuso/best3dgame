#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "math/Math.h"
#include "rules/Race.h"

class Terrain;
struct BoxCollider;

// Spielart "Seitenansicht" (Jump-and-Run wie in alten 2D-Spielen): die Figuren bewegen sich nur in einer senkrechten
// Ebene (x nach rechts, y nach oben, z fest = laneZ), die Kamera schaut von der Seite. Ein Projekt wählt die Spielart
// (logic/Project.h, projekt.txt "spielart seite"); Server und Clients rechnen mit denselben Regeln (simulatePlayer
// bekommt sie über MoveObstacles::side), die Clients laden sie mit den Inhalten vom Server (net/Content.h).
//
// Die Bewegung folgt dem, was sich bei guten 2D-Plattformern bewährt hat (u. a. Maddy Thorson, "Celeste &
// Forgiveness"; GMTK "Platformer Toolkit"):
// - Tempo: sehr kurze Beschleunigung am Boden (fast sofort volles Tempo, schnelles Bremsen und Wenden), in der Luft
//   etwas träger – man steuert auch im Sprung.
// - Sprung aus Höhe und Dauer bis zum Scheitel (daraus Schwerkraft und Startgeschwindigkeit), nicht umgekehrt: so
//   stellt man ein, was man im Level braucht.
// - Variable Sprunghöhe: Taste loslassen kappt den Aufstieg (kurzer Tipp = kleiner Hüpfer).
// - Am Scheitel halbe Schwerkraft, solange die Taste gehalten ist (mehr Zeit zum Zielen), danach fällt man schneller,
//   als man gestiegen ist (fallGravity) – der Sprung wirkt knackig statt schwebend. Fallgrenze gegen Durchtunneln.
// - Nachsicht: "Kojotenzeit" (kurz nach der Kante darf man noch springen), Sprungpuffer (kurz vor der Landung
//   gedrückt = Sprung beim Aufkommen), Ecken-Korrektur (wer mit dem Kopf knapp eine Ecke streift, wird vorbeigeschoben;
//   wer eine Kante knapp verfehlt, wird hinaufgehoben).
struct SideRules {
    float laneZ = 0.0f;           // m: Ebene, in der gespielt wird
    float runSpeed = 7.5f;        // m/s
    float groundAccel = 70.0f;    // m/s² am Boden (volles Tempo nach ~0,1 s)
    float groundBrake = 90.0f;    // m/s² beim Loslassen bzw. Wenden
    float airControl = 0.65f;     // Anteil davon in der Luft
    float jumpHeight = 3.1f;      // m bei gehaltener Taste (ein 2-m-Block mit Luft, zwei nicht)
    float jumpSeconds = 0.36f;    // s bis zum Scheitel
    float fallGravity = 1.6f;     // Faktor auf die Schwerkraft beim Fallen
    float jumpCut = 0.45f;        // Rest der Steiggeschwindigkeit, wenn man die Taste loslässt
    float maxFall = 24.0f;        // m/s
    float coyoteSeconds = 0.1f;   // so lange nach der Kante geht der Sprung noch
    float bufferSeconds = 0.12f;  // so lange vor der Landung zählt der Tastendruck
    float abyss = 1.5f;           // m: wer tiefer fällt, ist abgestürzt (Ereignis der Logik)

    float gravity() const { return 2.0f * jumpHeight / (jumpSeconds * jumpSeconds); } // m/s² im Aufstieg
    float jumpSpeed() const { return 2.0f * jumpHeight / jumpSeconds; }               // m/s beim Absprung
};

// Einstellbare Regeln (Editor: Zahlenfelder; Datei: "regel NAME WERT")
struct SideField {
    const char*       name;
    float SideRules::* member;
    float             min, max;
    const char*       unit;
    const char*       help;
};
std::span<const SideField> sideFields();

// Spielart eines Projekts
struct PlayRules {
    bool      sideView = false;
    SideRules side;
};
// Als Text (Zeilen in projekt.txt, so auch an die Clients): "spielart seite|standard", "regel NAME WERT"
std::string playRulesText(const PlayRules& rules);
// Eine Zeile (schon in Wörter zerlegt) übernehmen; false = gehört nicht zu den Regeln
bool      parsePlayRulesLine(const std::vector<std::string>& words, PlayRules& rules);
PlayRules parsePlayRules(std::string_view text);

// Figuren der Seitenansicht: wählbar wie in klassischen Jump-and-Runs, jede spielt sich anders (Faktoren auf die
// Regeln des Projekts). 0..3 sehen aus wie die Rassen (rules/Race.h, PlayerModel), 4 ist der Sprößling aus dem
// Modellbetrachter (models/SproutModel, Cel-Shading, starr). Die Figur steht im Spielerzustand (PlayerState::figure),
// so rechnen Vorhersage und Server mit derselben; mit der Rasse der Welt (Spielstand) hat sie nichts zu tun.
// Bewusst so, dass das Beispiel-Level mit jeder zu schaffen ist: keine springt ohne Doppelsprung 4 m hoch (zwei
// Blöcke), keine kommt ohne ihn über vier Blöcke Lücke
constexpr int     kSideFigures = 5;
constexpr uint8_t kFigureSprout = 4;
constexpr uint8_t kNoFigure = 255; // noch keine gewählt: wie die Rasse
struct SideCharacter {
    const char* name;      // Figurenwahl (nur Latin-1)
    const char* strength;  // in wenigen Worten
    float       speed;     // Faktor auf Lauftempo
    float       height;    // Faktor auf die Sprunghöhe (die Sprungdauer wächst mit der Wurzel daraus)
    float       fall;      // Faktor auf die Fallschwere (< 1: sinkt langsamer, gleitet weiter)
    float       control;   // Faktor auf Beschleunigung und Bremsen
};
const SideCharacter& sideCharacter(uint8_t figure);
// Figur, mit der jemand spielt: die gewählte, sonst die seiner Rasse
uint8_t figureOf(uint8_t figure, Race race);

// Fähigkeiten einer Figur in der Seitenansicht (PlayerState::powers, vergibt die Logik – z. B. beim Aufsammeln)
enum SidePower : uint8_t {
    kPowerDoubleJump = 1 << 0, // ein zweiter Sprung in der Luft
};

// Höhe, auf der eine Figur bei x steht: Oberkante des höchsten Kastens unter (x, z), der nicht höher als maxY liegt,
// sonst das Gelände. Für Startpunkte, Gegner und Ziel einer Karte aus Blöcken
float standHeight(std::span<const BoxCollider> boxes, const Terrain& terrain, float x, float z, float maxY);
