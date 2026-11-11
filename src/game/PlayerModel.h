#pragma once

#include <cstdint>

#include "game/Equipment.h"
#include "game/PlayerMovement.h"
#include "game/Race.h"
#include "renderer/Camera.h"
#include "math/Math.h"
#include "renderer/MeshData.h"

// Animationszustand einer Figur, wird pro Figur über die Frames mitgeführt und aus der Bewegung abgeleitet
struct PlayerAnimation {
    float phase = 0;     // Schrittzyklus (Bogenmaß), ein Zyklus = zwei Schritte
    float move = 0;      // 0 = steht, 1 = läuft (geglättet)
    float run = 0;       // 0 = laufen, 1 = sprinten
    float air = 0;       // 0 = am Boden, 1 = in der Luft
    float time = 0;      // Sekunden, für Atmen und Leerlauf
    float chop = -1;     // Sekunden seit Beginn des Axthiebs, < 0: kein Hieb

    void update(const PlayerState& state, float frameTime);
    void startChop() { chop = 0; }
    bool chopping() const { return chop >= 0; }
};

// Alles, was für das Aussehen einer Figur in einem Frame nötig ist
struct PlayerPose {
    Vec3            feet;
    float           yaw = 0, pitch = 0; // Körper dreht mit yaw, Kopf folgt dem Blick (pitch)
    PlayerAnimation animation;
    uint32_t        shirtColor = 0;     // sRGB 0xRRGGBB, Spielerfarbe (Hemd ohne Brustteil, sonst Gürtel)
    uint8_t         look = 0;           // wählt Haut-, Haar- und Augenfarbe (aus der Palette der Rasse)
    EquipmentIds    equipment{};        // angelegte Teile (Ringe sind zu klein, um sie zu sehen)
    Race            race = Race::Human; // Körperbau, Gesicht, Haare, Farben
};

// Hängt eine Figur in Weltkoordinaten an mesh an: Skelett mit runden, weich schattierten Körperteilen,
// Gesicht, Haaren, Kleidung und Ausrüstung. Für character.frag ist das Material in der Farbe kodiert.
void appendPlayerModel(MeshData& mesh, const PlayerPose& pose);

// Ich-Perspektive: rechter Unterarm mit der Axt vor der Kamera (Hieb nach pose.animation.chop, Wippen beim
// Laufen). Ärmel, Handschuh und Haut wie an der Figur. Nur wenn die Axt in der Hand liegt.
void appendFirstPersonTool(MeshData& mesh, const Camera& camera, const PlayerPose& pose);

// Höhe über den Füßen, auf der das Namensschild schwebt
constexpr float kNameTagHeight = 2.15f;
