#pragma once

#include <cstdint>
#include <optional>

#include "math/Math.h"
#include "renderer/MeshData.h"

class World;

// Small landscape details: stones, ferns, broken branches and reed at the pond. Visuals only (no collision, not in the
// game state) and only from seed and terrain – the same for all players, without network traffic.
// One fixed mesh in world coordinates (Renderer::uploadProps, props.vert + character.frag): material in the red channel
// (plant 6, stone 7), the wind deflection in the integer part of the green channel (props.vert).
// Only in the core of the valley (within kPropRadius around the start point) and around the pond; outside, from a
// distance you only see trees and meadow anyway.
constexpr float kPropRadius = 180.0f; // m

// collectibles: the world has gathering spots of a project (stones and branches to pick up, rules/Resources) - then
// the decoration leaves out small stones and branches that could be taken for them
// look: what the landscape makes of them (models/Materials.h GroundSet::props)
struct PropLook {
    std::optional<Vec3> stone;         // color of the stones (linear), empty = grey ones
    std::optional<Vec3> onTop;         // what lies on top of some of them, empty = moss
    bool                plants = true; // ferns under the plants, reed at the pond
    bool operator==(const PropLook& o) const {
        auto same = [](const std::optional<Vec3>& a, const std::optional<Vec3>& b) {
            return a.has_value() == b.has_value() && (!a || (a->x == b->x && a->y == b->y && a->z == b->z));
        };
        return same(stone, o.stone) && same(onTop, o.onTop) && plants == o.plants;
    }
};
MeshData buildProps(const World& world, uint32_t seed, bool collectibles, const PropLook& look = {});

// Gathering spot of a match (rules/Resources.h) as a model into mesh, for character.frag (rebuilt every frame like
// the figures, only the near ones). hits: blows already mined – a damaged rock gets smaller. index picks the shape
struct ResourceNode;
void appendResourceNode(MeshData& mesh, const ResourceNode& node, int index, int hits);
