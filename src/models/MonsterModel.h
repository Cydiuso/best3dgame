#pragma once

#include <cstdint>

#include "math/Math.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"
#include "rules/Match.h"

class Terrain;

// Models of a match (visuals only, from state and time – the same on all clients): the built-in looks of an enemy
// (EnemyLook, rules/Match.h), the crystal on its base (the built-in look of a structure, rules/Structure.h), the camp
// at an enemy spawn point and the editor's marker of one. Material encoded as in character.frag (red channel), eyes
// and crystal glow (material "glow").
// Everything that determines the look of an enemy in one frame
struct MonsterPose {
    MonsterKind kind = MonsterKind{};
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
constexpr float kMonsterAttackSeconds = 1.45f; // duration of the blow animation (hit at kMonsterStrikeAt, rules/Match.h)

// An enemy in the look of its style (pose.style.look), which also recolors and reshapes it:
// - Figure: an upright, human-like figure in plain clothes (the body of the players, models/PlayerModel), about 1.8 m;
//   its right arm leads the blow, defeated it falls forwards
// - Brute: gnarled, stooped torso of bark, moss on shoulders and head, glowing eyes, long branch arms with root
//   claws, legs of root bundles, about 2.1 m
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

// The camp at an enemy spawn point (node "Place enemy spawn point"): huts of roots and bark around a totem with
// glowing eyes
void appendCamp(MeshData& mesh, const Terrain& terrain, const Vec3& center, uint32_t seed);

// Where an enemy spawn point of a map is, for the editor (the game shows nothing there): a ring of stones, a post and a
// glowing red point above it
void appendSpawnMarker(MeshData& mesh, const Vec3& base);
