#pragma once

#include <cstdint>
#include <span>

#include "rules/Race.h"
#include "math/Math.h"

class World;

// Bewegung der Spielfigur als deterministische Funktion von Zustand + Eingabe.
// Client (Vorhersage) und Server (Autorität) führen exakt denselben Code mit festem Zeitschritt aus,
// dadurch stimmen beide Ergebnisse überein und der Client muss nur selten korrigiert werden.

constexpr int   kTickRate = 60;                    // Simulationsschritte pro Sekunde
constexpr float kTickDt = 1.0f / (float)kTickRate; // s
constexpr float kPlayerEyeHeight = 1.7f;           // m, Mensch; je Rasse RaceDef::eyeHeight
constexpr float kPlayerMaxPitch = 1.55f;           // knapp unter 90°

// Ausdauer in Zehntelpunkten (1000 = 100,0): ganze Zahlen, damit Server und Vorhersage bit-genau gleich rechnen.
// Sprinten und Springen kosten Ausdauer, sonst kommt sie von selbst wieder.
constexpr int kMaxStamina = 1000;
constexpr int kSprintStaminaPerTick = 2;  // 12 Punkte/s -> gut 8 s Sprint aus vollem Vorrat
constexpr int kStaminaRegenPerTick = 2;   // 12 Punkte/s (je Rasse RaceDef::staminaRegen)
constexpr int kJumpStamina = 120;         // 12 Punkte pro Sprung
constexpr int kSprintStartStamina = 150;  // erst ab 15 Punkten wieder lossprinten (sonst flackert es bei 0)

// Liegende Figur (im Bett, PlayerState::lying) fürs Bild und die Kamera: Körperachse so weit über den Füßen (m), der
// Oberkörper um so viel angehoben (Bogenmaß) – der Kopf liegt auf dem Kissen statt darin
constexpr float kLyingLift = 0.08f;
constexpr float kLyingTilt = 0.1f;

// Tasten eines Simulationsschritts
enum PlayerButton : uint8_t {
    kButtonForward = 1 << 0,
    kButtonBack    = 1 << 1,
    kButtonLeft    = 1 << 2,
    kButtonRight   = 1 << 3,
    kButtonSprint  = 1 << 4,
    kButtonJump    = 1 << 5, // beim Schweben: steigen
    kButtonFly     = 1 << 6, // Debug F4: schweben (Noclip) – frei in Blickrichtung, ohne Schwerkraft und Kollision
    kButtonDown    = 1 << 7, // beim Schweben: sinken
};

// Bewegliche Hindernisse eines Simulationsschritts (zusätzlich zu Gelände und Baumstämmen der Welt).
// Server und Vorhersage müssen dieselben übergeben, sonst weicht die Vorhersage ab: der Server nimmt die aktuellen
// Positionen, der Client die gezeigten – an anderen Figuren kann es daher kleine Korrekturen geben.
constexpr float kPlayerRadius = 0.35f; // m, Kollisionsradius einer Figur (Spieler, NPC)

struct LogCollider {        // liegender (oder schräg liegender) Baumstamm bzw. seine Krone als Kapsel
    Vec3  a, b;             // Mittellinie (m)
    float radius;           // m
    bool  walkable = true;  // Stamm: niedrige übersteigen, oben laufen. Krone (false): Astwerk, man kommt nicht durch
};
// Bauteil, das die Bewegung aufhält (Verteidigung, rules/Building.h): achsparalleler Kasten, weil nur in 90°-Schritten
// gedreht wird
struct BoxCollider {
    float    minX, minZ, maxX, maxZ; // m
    float    bottom, top;            // m
    bool     door = false;           // Spieler gehen hindurch, Gegner nicht
    uint16_t piece = 0;              // Teil, zu dem der Kasten gehört (Gegner greifen es an)
};

// Möbel wie das Bett (rules/Defense.h bedColliders): beliebig um die Hochachse gedrehter Kasten. Hält die Bewegung
// auf; oben kann man stehen (hinaufspringen – höher als ein Schritt)
struct TurnedBox {
    float x = 0, z = 0;                // Mitte (m)
    float halfWidth = 0, halfLength = 0; // halbe Ausdehnung quer (lokal x) und längs (lokal z), m
    float yaw = 0;                     // Drehung wie die Blickrichtung (lokal -z zeigt dorthin), Bogenmaß
    float bottom = 0, top = 0;         // m
};

struct MoveObstacles {
    std::span<const Vec3>        players; // Füße anderer Figuren (Figuren schieben sich nicht durcheinander)
    std::span<const Vec3>        crowd;   // Füße weiterer Figuren mit eigenem Abstand (Gegner untereinander, breiter)
    float crowdDistance = 0.0f;           // m zwischen den Mitten zur crowd
    std::span<const LogCollider> logs;    // gefällte Stämme: blockieren, niedrige lassen sich übersteigen,
                                          // auf allen kann man stehen
    std::span<const BoxCollider> boxes;   // Bauteile (Wände, Türen, Palisaden, Werkbänke)
    std::span<const uint8_t>     felled;  // je Baum 1 = gefällt (Forest::felledFlags): nur der Stumpf hält auf
    std::span<const TurnedBox>   furniture; // Betten (nur für Spieler; Gegner gehen hindurch, ihr Wegfinder kennt sie nicht)
    bool throughDoors = true;             // Türen lassen durch (Spieler ja, Gegner nein)
    bool roamFree = false;                // darf das Spielergebiet verlassen (Gegner im Verteidigungsmodus)
    float speedFactor = 1.0f;             // Faktor aufs Tempo (Gegner: in den ersten Runden gemächlich)
};

// Eingabe für genau einen Simulationsschritt (kTickDt)
struct PlayerCommand {
    uint32_t sequence = 0; // fortlaufend pro Verbindung, 0 = ungültig
    float    yaw = 0, pitch = 0;
    uint8_t  buttons = 0;
};

struct PlayerState {
    Vec3  feet;                // Position der Füße
    float yaw = 0, pitch = 0;  // Blickrichtung (Bogenmaß)
    float velForward = 0, velRight = 0, velY = 0;
    bool  onGround = true;
    uint16_t stamina = kMaxStamina; // Zehntelpunkte
    // Liegt im Bett (Verteidigung): legt nur der Server fest (Aktion LieDown), dann liegt die Figur still, yaw ist die
    // Richtung des Betts (Kopfende), feet der Fußpunkt auf der Matratze. Laufen oder Springen: aufstehen, neben das Bett
    bool  lying = false;

    float horizontalSpeed() const;
};

// Steht auf dem Gelände bei (x, z)
PlayerState spawnPlayerState(const World& world, float x, float z, float yaw, float pitch = 0);

// Schwimmt die Figur gerade (Wasser an dieser Stelle tiefer als Brusthöhe, Füße darunter)? Aus Lage und Welt, also
// auf jedem Client gleich (Animation, Ton) – kein eigenes Feld im Netz
bool isSwimming(const PlayerState& state, const World& world, Race race);

// Aus dem Bett aufstehen: neben das Bett (aus obstacles.furniture), auf die Seite, zu der viewYaw schaut. Macht
// simulatePlayer selbst, sobald man läuft; der Server auch, wenn man getroffen wird oder das Bett versetzt
void standUpFromBed(PlayerState& state, float viewYaw, const World& world, const MoveObstacles& obstacles);

// Ein Schritt: Mausblick übernehmen, laufen/sprinten, springen, Schwerkraft, Kollision mit Bäumen.
// race bestimmt Tempo und Sprungkraft (RaceDef) – Server und Vorhersage müssen dieselbe Rasse übergeben.
void simulatePlayer(PlayerState& state, const PlayerCommand& command, const World& world, Race race,
                    const MoveObstacles& obstacles = {}, float dt = kTickDt);
