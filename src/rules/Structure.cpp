// Structures (rules/Structure.h): what server and client compute the same way about them.
#include "rules/Structure.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "rules/Defense.h"
#include "world/World.h"

float structureRadius(const StructureView& s, std::span<const StructureDef> defs) {
    return defs.empty() ? StructureDef{}.radius : defs[std::min((size_t)s.kind, defs.size() - 1)].radius;
}

std::vector<KeepClear> keepClearOf(std::span<const StructureView> structures, std::span<const StructureDef> defs) {
    std::vector<KeepClear> out;
    out.reserve(structures.size());
    for (const StructureView& s : structures) out.push_back({s.position.x, s.position.z, structureRadius(s, defs)});
    return out;
}

std::string structureSpotProblem(const World& world, float x, float z, float radius, std::span<const KeepClear> taken) {
    if (std::string ground = groundProblem(world, x, z); !ground.empty()) return ground;
    for (const KeepClear& c : taken)
        if (std::hypot(x - c.x, z - c.z) < radius + c.radius) return trKey("something else stands there");
    return {};
}
