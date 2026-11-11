#pragma once

#include <cstdint>

#include "game/Race.h"
#include "math/Math.h"

class World;

// Bewegung der Spielfigur als deterministische Funktion von Zustand + Eingabe.
// Client (Vorhersage) und Server (Autorität) führen exakt denselben Code mit festem Zeitschritt aus,
// dadurch stimmen beide Ergebnisse überein und der Client muss nur selten korrigiert werden.

constexpr int   kTickRate = 60;                    // Simulationsschritte pro Sekunde
constexpr float kTickDt = 1.0f / (float)kTickRate; // s
constexpr float kPlayerEyeHeight = 1.7f;           // m
constexpr float kPlayerMaxPitch = 1.55f;           // knapp unter 90°

// Tasten eines Simulationsschritts
enum PlayerButton : uint8_t {
    kButtonForward = 1 << 0,
    kButtonBack    = 1 << 1,
    kButtonLeft    = 1 << 2,
    kButtonRight   = 1 << 3,
    kButtonSprint  = 1 << 4,
    kButtonJump    = 1 << 5,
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

    Vec3  eye() const { return {feet.x, feet.y + kPlayerEyeHeight, feet.z}; }
    float horizontalSpeed() const;
};

// Steht auf dem Gelände bei (x, z)
PlayerState spawnPlayerState(const World& world, float x, float z, float yaw, float pitch = 0);

// Ein Schritt: Mausblick übernehmen, laufen/sprinten, springen, Schwerkraft, Kollision mit Bäumen.
// race bestimmt Tempo und Sprungkraft (RaceDef) – Server und Vorhersage müssen dieselbe Rasse übergeben.
void simulatePlayer(PlayerState& state, const PlayerCommand& command, const World& world, Race race,
                    float dt = kTickDt);
