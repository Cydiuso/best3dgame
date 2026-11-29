#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "math/Math.h"

class World;

// Structures: things with health that stand in a match – what enemies can be sent to attack. A structure comes from a
// template of the project with the base type "structure" (logic/Project.h: health, foot, look) and gets into the match
// by a rule ("Place structure") or by the map (scene asset "structure", scene/Scene.h). The rules know it by its name.
// Nothing follows from a hit by itself: the rules hear "Structure is hit" and "Structure is destroyed" and decide.
// The nexus of the example "Verteidigung" is one; the buildings of a strategy game would be too.
//
// The server decides (ServerStructures.cpp) and sends all of them as StructuresMsg on every change; the clients draw
// them from the template, which they have from the content of the server (net/Content.h).
constexpr int kMaxStructures = 64; // per match (one network message, one flow field per structure under attack)

// Values of a template of the base type "structure" (Project::structureDefs; index = number of the template, the
// same as for MonsterDef – a template of another base type has structure = false there)
struct StructureDef {
    std::string name;
    bool        structure = false;  // the template is one of the base type "structure"
    int         health = 100;       // 0 = cannot be hurt (enemies with the order to attack it only gather at it)
    float       radius = 1.3f;      // m, its foot: enemies strike from its edge, nothing else is placed inside
    float       height = 3.2f;      // m, where its health bar floats
    float       scale = 1.0f;       // look: factor on the model
    uint32_t    glow = 0x6FD3FF;    // look: color of the crystal of the built-in model (sRGB 0xRRGGBB)
    // Custom model instead of the built-in one (a crystal above a stone base): .glb in the project's "models" folder.
    // modelIndex is set by the client once it has loaded the file (renderer/ModelData.h; -1 = built-in)
    std::string model;
    int         modelIndex = -1;
};

// What every client knows about a structure (StructuresMsg)
struct StructureView {
    uint16_t id = 0;
    uint8_t  kind = 0;          // number of its template
    Vec3     position;          // foot point (m; y as the server has it: terrain, or what it stands on)
    float    yaw = 0;           // radians
    uint16_t health = 0, maxHealth = 0; // maxHealth 0 = cannot be hurt
};

// A circle on the ground that is taken (a structure, a bed): nothing else is placed inside
struct KeepClear {
    float x = 0, z = 0, radius = 0; // m
};
// The structures as such circles (radius by their template)
std::vector<KeepClear> keepClearOf(std::span<const StructureView> structures, std::span<const StructureDef> defs);
// Radius of the foot of this structure
float structureRadius(const StructureView& s, std::span<const StructureDef> defs);

// May a structure with this foot stand here? Empty = yes, otherwise the reason (English, core/Text.h trKey): solid, dry,
// not too steep ground inside the player area, no tree, nothing else that is taken
std::string structureSpotProblem(const World& world, float x, float z, float radius, std::span<const KeepClear> taken);
