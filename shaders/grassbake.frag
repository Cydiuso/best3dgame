#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#define GRASS_BAKE // compute the patterns themselves instead of reading them from the atlas
#include "grasspattern.glsl"

// Bakes the blade pattern of one variety into a layer of the grass atlas at startup
// (src/renderer/passes/PatternAtlas.h).
// Layer = tuft kind * 8 + variety; the edges are written as a ramp of width kGrassRamp, grassPattern() turns it back
// into a pixel-wide edge in the game. Layout of the channels: see uGrassAtlas.
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vKind; // layer (atlasbake.vert)

layout(location = 0) out vec4 outColor;

void main() {
    int kind = vKind / kGrassVariants, variant = vKind % kGrassVariants;
    float tuft = grassVariantTuft(variant);
    float seed = 3.7 + float(vKind) * 11.3; // its own arrangement of the blades per layer
    // In the picture uv.y = 0 is the ground; so in the texture it lies in the first row
    float blade;
    float coverage = bladeCoverage(vUV, seed, kGrassRamp, kind, tuft, blade);
    float bloom = kind == 3 ? flowerCoverage(vUV, seed, kGrassRamp) : 0.0;
    outColor = vec4(max(coverage, bloom), rand(blade + 5.1), bloom, 1.0);
}
