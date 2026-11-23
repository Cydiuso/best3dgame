#pragma once

#include <cstdint>

#include "renderer/MeshData.h"

class World;

// Small landscape details: stones, ferns, broken branches and reed at the pond. Visuals only (no collision, not in the
// game state) and only from seed and terrain – the same for all players, without network traffic.
// One fixed mesh in world coordinates (Renderer::uploadProps, props.vert + character.frag): material in the red channel
// (plant 6, stone 7), the wind deflection in the integer part of the green channel (props.vert).
// Only in the core of the valley (within kPropRadius around the start point) and around the pond; outside, from a
// distance you only see trees and meadow anyway.
constexpr float kPropRadius = 180.0f; // m

MeshData buildProps(const World& world, uint32_t seed);

// Gathering spot of the defense (rules/Resources.h) as a model into mesh, for character.frag (rebuilt every frame like
// the figures, only the near ones). hits: blows already mined – a damaged rock gets smaller. index picks the shape
struct ResourceNode;
void appendResourceNode(MeshData& mesh, const ResourceNode& node, int index, int hits);
