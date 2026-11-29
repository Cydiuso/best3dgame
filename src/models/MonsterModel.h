#pragma once

#include <cstdint>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "rules/Defense.h"

class Terrain;

// Models of a match (visuals only, from state and time – the same on all clients): forest creature, the crystal on
// its base (the built-in look of a structure, rules/Structure.h) and enemy village. Material encoded as in character.frag (red channel), eyes and crystal glow (material "glow").
// Everything that determines the look of an enemy in one frame
struct MonsterPose {
    MonsterKind kind = MonsterKind::Treant;
    Vec3        feet;
    float       yaw = 0;
    float       walk = 0;    // step cycle (radians)
    float       move = 0;    // 0 standing .. 1 walking (smoothed)
    float       attack = -1; // s since the start of a blow, < 0: none
    bool        missed = false; // blow missed: the arm swings down through
    float       hurt = -1;   // s since a hit, < 0: none
    float       death = -1;  // s since death, < 0: alive
    float       time = 0;    // s, breathing and swaying of the twigs
    uint16_t    look = 0;    // picks small differences (size, moss, eye color)
    MonsterStyle style;      // look of the enemy kind (template in the project): size, width, antlers, colors
};
constexpr float kMonsterAttackSeconds = 1.45f; // duration of the blow animation (hit at kMonsterStrikeAt, rules/Defense.h)

// Forest creature: gnarled, stooped torso of bark, moss on shoulders and head, glowing eyes, long branch arms with root
// claws, legs of root bundles. About 2.1 m tall. pose.style recolors and reshapes it per enemy kind
void appendMonsterModel(MeshData& mesh, const MonsterPose& pose);

// Enemy with its own model from a file (pose.style.modelIndex >= 0): the model is rigid (without a skeleton), it is
// moved as a whole – it bobs when walking, leans back when winding up and lunges forward for the hit
// (kMonsterStrikeAt), flinches at hits and sinks into the ground at death
ModelInstance monsterModelInstance(const MonsterPose& pose);

// The built-in look of a structure (the nexus of the example "Verteidigung"): base of hewn stones, a glowing crystal
// floats above it; health = 0..1 (the less, the more cracks and the
// weaker the glow)
// glow: color of the crystal while it is well (sRGB 0xRRGGBB), scale: factor on the whole model
void appendNexus(MeshData& mesh, const Vec3& base, float health, float time, uint32_t glow = 0x6FD3FF, float scale = 1.0f);

// Bed of a player (spawn point) as a fallback model in case the bed from Blender (models/bed, ImportedModels.h) is
// missing: wooden frame, straw mattress, blanket in the player color, pillow. yaw like the view direction when placing:
// the head end lies in this direction
void appendBed(MeshData& mesh, const Vec3& base, float yaw, uint32_t blanket);

// Enemy village behind the border: huts of roots and bark around a totem with glowing eyes
void appendVillage(MeshData& mesh, const Terrain& terrain, const Vec3& center, uint32_t seed);
