#pragma once

#include "math/Math.h"
#include "renderer/MeshData.h"

// Pose einer Spielerfigur für einen Frame
struct PlayerPose {
    Vec3  feet;
    float yaw = 0, pitch = 0; // Körper dreht mit yaw, Kopf nickt mit pitch
    float walkPhase = 0;      // Bogenmaß, läuft mit der zurückgelegten Strecke
    float walkAmount = 0;     // 0 = steht, 1 = volle Schrittweite
    bool  inAir = false;
    Vec3  shirtColor;         // linear
};

// Hängt eine Blockfigur (Beine, Körper, Arme, Kopf mit Augen) in Weltkoordinaten an mesh an
void appendPlayerModel(MeshData& mesh, const PlayerPose& pose);

// Höhe über den Füßen, auf der das Namensschild schwebt
constexpr float kNameTagHeight = 2.15f;
