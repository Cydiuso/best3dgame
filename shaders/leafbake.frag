#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#define LEAF_BAKE // compute the patterns themselves instead of reading them from the atlas
#include "leafpattern.glsl"

// Bakes the leaf pattern of one leaf kind into a layer of the leaf atlas at startup
// (src/renderer/passes/PatternAtlas.h).
// The edges are written as a ramp of width kLeafRampUv; leafPattern() turns it back into a pixel-wide edge in the game.
// Layout of the channels: see uLeafAtlas in leafpattern.glsl.
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vKind;

layout(location = 0) out vec4 outColor;

void main() {
    float outline;
    Leaf leaf = leafNear(vKind, vUV * 2.0 - 1.0, kLeafRampUv, outline);
    vec2 extra = isFeather(vKind) ? vec2(outline, 0.5) : leaf.tilt + 0.5;
    outColor = vec4(leaf.coverage, leaf.shade * 0.5, extra);
}
