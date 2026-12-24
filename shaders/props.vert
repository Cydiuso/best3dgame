#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "mirrorclip.glsl"

// Small things on the ground of a landscape (its details: src/world/Details.h, src/models/PropModels.cpp): one fixed mesh in
// world coordinates, material in the red channel like the figures (character.frag). Leaves and stalks swing like the grass:
// the integer part of the green channel holds how far this vertex deflects at full lean (5 cm per level; 0 = fixed,
// e.g. stones and the blade base). Subtracted here, character.frag gets the pure color – that must happen in the vertex
// shader, along a blade the value changes, interpolated it would give nonsense.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

void main() {
    float level = floor(inColor.g * 0.5);
    float reach = level * 0.05; // m deflection at full lean
    vec3 p = inPosition;
#ifndef SHADOW_CASTER // depth image of the sun: without wind (shadow casters stand still, as with the trees)
    if (reach > 0.0) {
        // Like grass.vert: lean in the wind direction by strength and gust, plus slow swinging and trembling
        float t = scene.cameraPosTime.w;
        float local = windLocal(p.xz);
        float sway = sin(t * 1.4 + p.x * 0.35 + p.z * 0.22) * 0.6 + sin(t * 2.3 + p.x * 0.9 - p.z * 0.5) * 0.4;
        float flutter = sin(t * 7.0 + dot(p.xz, vec2(3.1, 2.3)) + reach * 9.0);
        float bend = windActive() * min(local * 0.5 + sway * (0.1 + 0.3 * local) + flutter * 0.08 * local, 1.1);
        p.xz += windDir(p.xz) * bend * reach;
        p.y -= 0.4 * bend * bend * reach; // leaning, the tip reaches less high
    }
#endif
    vWorld = p;
    vNormal = inNormal;
    vColor = vec3(inColor.r, inColor.g - 2.0 * level, inColor.b);
    mirrorClip(p);
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
