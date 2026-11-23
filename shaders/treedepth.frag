#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#include "leafpattern.glsl"

// Depth prepass of the trees in the picture (TreeRenderer, without MSAA): writes only the depth – for leaves where the
// leaf pattern has a leaf, for bark everywhere; in both cases only the pixels of the detail level (lodKeep). Exactly
// the rules of leaves.frag or bark.frag, which afterwards only compute the color where the depth matches.
// Why: the leaf cards lie on top of each other many times, and with discard the GPU cannot reject hidden pixels early –
// every card would run through the whole lighting shader (Adreno 750: trees ~16 of 44 ms at 4.5 MPixel).
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;

const float kLeafCode = 16.0; // as in tree.vert

void main() {
    // derivatives before any branch (as in leaves.frag)
    vec2 uv = vColor.rg;
    float pixelUv = max(max(length(dFdx(uv)), length(dFdy(uv))), 1e-5);
    if (!lodKeep(vInstance)) discard;
    if (vColor.b < kLeafCode) return; // bark: full
    int kind = int(floor(vColor.b * 0.5)) - 8;
    if (leafPattern(kind, uv, pixelUv).coverage < 0.5) discard;
}
