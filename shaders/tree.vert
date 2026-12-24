#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#define VERTEX_STAGE // no fragment functions from tree.glsl
#include "common.glsl"
#include "shadow.glsl"
#include "mirrorclip.glsl"
#include "tree.glsl"

// Tree models (Vertex from src/renderer/MeshData.h), one instance per tree (TreeInstance in src/renderer/TreeData.h)
layout(location = 0) in vec3 inPosition; // in the model, foot at the origin
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;    // meaning see TreeData.h
layout(location = 3) in vec4 inPlacement; // xyz = foot point, w = rotation
layout(location = 4) in vec4 inParams;    // size, color variation, drawn pixel share from..to
layout(location = 5) in vec4 inTurn;      // felled: rotation about the center of the cut face (quaternion), otherwise (0,0,0,1)
layout(location = 6) in vec4 inShift;     // xyz = offset of this center (m), w = height of the cut face (m at size 1)
#ifndef SHADOW_CASTER
// Colors of the plant (PlantLook in src/renderer/TreeData.h)
layout(location = 7) in uvec4 inLook;  // leaf, light through the leaf, bark, its furrows
layout(location = 8) in uvec2 inLook2; // bark farther up, wood of the cut face
#endif

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;
layout(location = 3) flat out vec3 vInstance; // color variation, drawn pixel share from..to
// Leaves only, with ray tracing: sun at this vertex (1 = free). Per vertex instead of per pixel, because the leaf cards
// overlap many times and every ray must go through the crown – per pixel that would be far too expensive.
layout(location = 4) out float vSun;
#ifndef SHADOW_CASTER
// Leaves: color, light through them. Bark: color (a: height from which vLookC takes over / 51 m), furrows (a: moss),
// color farther up. Cut face: the wood
layout(location = 5) flat out vec4 vLookA;
layout(location = 6) flat out vec4 vLookB;
layout(location = 7) flat out vec4 vLookC;
#endif

// Depth prepass and color pass (TreeRenderer) must deliver the same depth
invariant gl_Position;

const float kLeafCode = 16.0; // 2 * kLeafKindBase
const float kCutCode = 10.0;  // 2 * BarkPattern::Cut
const float kFrondCode = 24.0; // 2 * (kLeafKindBase + LeafShape::Fronds)

// Rotation with the unit quaternion q (like rotate in src/math/Math.h)
vec3 rotateBy(vec4 q, vec3 v) {
    vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

void main() {
    float c = cos(inPlacement.w), s = sin(inPlacement.w);
    vec3 p = inPosition * inParams.x;
    p = vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z);
    vec3 n = vec3(c * inNormal.x - s * inNormal.z, inNormal.y, s * inNormal.x + c * inNormal.z);
    vec3 rest = p; // without wind: there the leaves ask for shadows (otherwise it flickers with every movement)
    bool leaf = inColor.b >= kLeafCode;

#ifndef SHADOW_CASTER
    // Wind (common.glsl): the whole tree leans in the wind direction and sways, more at the top; leaves flutter
    // additionally. Local strength including gust at the trunk – when a gust moves through them, the trees bend
    // one after the other.
    // Frequencies fixed, only the amplitudes grow with the wind (otherwise the phases would jump). A falling tree does
    // not sway.
    float t = scene.cameraPosTime.w;
    float phase = dot(inPlacement.xz, vec2(0.13, 0.17));
    vec2 dir = windDir(inPlacement.xz);
    float local = windLocal(inPlacement.xz);
    float h = max(p.y, 0.0) * 0.1;
    float sway = sin(t * 0.8 + phase) * 0.7 + sin(t * 1.9 + phase * 1.7) * 0.3;
    // At strength 0.3 (breeze) about as before. In a storm (strength 1) a 20 m tree bends by ~2 m at the tip, in a gust
    // by 4-5 m (a good 10°), and sways widely on top; the lean grows with the third power, so a breeze stays calm
    float bendAmount = local * local * (0.1 + 0.3 * local) + sway * (0.04 + 0.25 * local);
    // (felled: no wind – length(inTurn.xyz) = sin(half the tilt))
    p.xz += dir * (bendAmount * h * h * (1.0 - smoothstep(0.0, 0.12, length(inTurn.xyz))) * windActive());
    if (leaf) {
        float flutter = sin(t * 4.5 + dot(p, vec3(1.7, 2.3, 1.3)) + phase) + 0.5 * sin(t * 7.3 + dot(p, vec3(-2.9, 1.1, 3.7)));
        // A frond is held at its stalk: it sways the more, the farther out, and slowly up and down as a whole
        float reach = 1.0;
        if (inColor.b >= kFrondCode) {
            reach = inColor.r * 0.5 + 0.5;
            p.y += sin(t * 1.6 + dot(inPosition.xz, vec2(1.3, 1.9)) * 0.4 + phase) * (0.02 + 0.22 * local) * reach * reach * windActive();
        }
        p += n * flutter * (0.01 + 0.07 * local) * min(h * 3.0, 1.0) * windActive() * reach;
    }
#endif
    // (Into the depth image of the sun – -DSHADOW_CASTER – without wind: like the ray-tracing scene the shadow caster
    // stays still. If it moved, the shadow edges would constantly move by single pixels and flicker.)
    // Felled: rotate about the center of the cut face and move (tipped while falling, lying as the physics has it)
    if (inTurn.w < 1.0 || any(notEqual(inShift.xyz, vec3(0.0)))) {
        vec3 pivot = vec3(0.0, inShift.w * inParams.x, 0.0);
        p = pivot + inShift.xyz + rotateBy(inTurn, p - pivot);
        rest = pivot + inShift.xyz + rotateBy(inTurn, rest - pivot);
        n = rotateBy(inTurn, n);
    }

    vWorld = inPlacement.xyz + p;
    vNormal = n;
    vColor = inColor;
    vInstance = inParams.yzw;
#ifndef SHADOW_CASTER
    vLookA = plantColor(leaf ? inLook.x : inColor.b >= kCutCode ? inLook2.y : inLook.z);
    vLookB = plantColor(leaf ? inLook.y : inLook.w);
    vLookC = leaf ? vec4(0.0) : plantColor(inLook2.x);
#endif
    // Minimum distance 0.5 m: the neighboring cards of the same cluster should not shade the leaf.
    // Softly averaged, otherwise the leaves flicker when the sun moves (shadow.glsl)
    vSun = leaf && kSunShadows ? sunVisibilitySoft(inPlacement.xyz + rest, n, 0.5) : 1.0;
    mirrorClip(vWorld);
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
