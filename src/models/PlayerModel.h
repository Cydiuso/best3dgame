#pragma once

#include <cstdint>

#include "rules/Equipment.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"
#include "renderer/Camera.h"
#include "math/Math.h"
#include "renderer/MeshData.h"

constexpr float kHurtSeconds = 0.3f; // Dauer des Zurückzuckens nach einem Treffer

// Animationszustand einer Figur, wird pro Figur über die Frames mitgeführt und aus der Bewegung abgeleitet
struct PlayerAnimation {
    float phase = 0;     // Schrittzyklus (Bogenmaß), ein Zyklus = zwei Schritte
    float move = 0;      // 0 = steht, 1 = läuft (geglättet)
    float run = 0;       // 0 = laufen, 1 = sprinten
    float air = 0;       // 0 = am Boden, 1 = in der Luft
    float time = 0;      // Sekunden, für Atmen und Leerlauf
    float chop = -1;     // Sekunden seit Beginn des Axthiebs (im Grundtempo kChopInterval), < 0: kein Hieb
    float chopSpeed = 1; // Tempo des laufenden Hiebs (Geschick macht schneller, siehe swingSeconds)
    float hurt = -1;     // Sekunden seit einem erlittenen Treffer (kurzes Zurückzucken), < 0: keiner
    bool  chopConnected = false; // der Hieb hat etwas getroffen: Axt prallt ab, statt durchzuschwingen

    void update(const PlayerState& state, float frameTime);
    void startChop(float speed = 1) {
        chop = 0;
        chopSpeed = speed;
    }
    bool chopping() const { return chop >= 0; }
    void startHurt() { hurt = 0; }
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
    // Liegt (im Bett, PlayerState::lying): auf dem Rücken, die Füße bei feet, der Kopf in Richtung yaw
    bool            lying = false;
};

// Hängt eine Figur in Weltkoordinaten an mesh an: Skelett mit runden, weich schattierten Körperteilen,
// Gesicht, Haaren, Kleidung und Ausrüstung. Für character.frag ist das Material in der Farbe kodiert.
// Hält sie eine Fackel, steht in torchFlame danach die Lage der Flamme (Weltkoordinaten), sonst bleibt es unverändert.
void appendPlayerModel(MeshData& mesh, const PlayerPose& pose, Vec3* torchFlame = nullptr);

// Ich-Perspektive: rechter Unterarm mit der Axt vor der Kamera (Hieb nach pose.animation.chop, Wippen beim
// Laufen). Ärmel, Handschuh und Haut wie an der Figur. Nur wenn die Axt in der Hand liegt.
void appendFirstPersonTool(MeshData& mesh, const Camera& camera, const PlayerPose& pose, Vec3* torchFlame = nullptr);

// Lager einer Fraktion: Bannerstange mit Tuch in der Fraktionsfarbe, Steinkreis am Fuß.
// base = Fußpunkt auf dem Gelände, faceYaw = Richtung, in die das Tuch zeigt
void appendCampBanner(MeshData& mesh, const Vec3& base, float faceYaw, uint32_t color);

// Höhe über den Füßen, auf der das Namensschild schwebt (knapp über dem Kopf, je nach Rasse)
inline float nameTagHeight(Race race) { return raceDef(race).eyeHeight + 0.45f; }
