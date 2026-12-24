#version 450
#extension GL_GOOGLE_include_directive : require
#define VERTEX_STAGE
#include "common.glsl"
#include "mirrorclip.glsl"
#include "tree.glsl"

// Distant trees as impostors (src/renderer/passes/TreeRenderer.h): one upright quad per tree that faces the camera.
// All trees lie fixed in memory; near ones (the real tree stands there), felled ones and ones too far away are
// discarded here.
layout(location = 0) in vec4 inPosHeight; // xyz = foot point (m), w = height (m)
layout(location = 1) in vec3 inParams;    // x = half width (m), y = outline (FarOutline + half width of the trunk 0..1), z = color variation
layout(location = 2) in uint inHidden;    // 1 = do not draw right now (felled, falling, growing back)
layout(location = 3) in uvec3 inLook;     // colors of the plant (PlantLook): leaf, light through the leaf, bark

layout(location = 0) out vec2 vUV;          // x -1..1 across, y 0..1 from the foot to the tip
layout(location = 1) flat out int vOutline;  // FarOutline in src/renderer/TreeData.h
layout(location = 2) out vec3 vLight;       // light (without base color), already prepared with side shading
layout(location = 3) flat out vec3 vAlbedo;
layout(location = 4) out float vFog;
layout(location = 5) out float vFade;       // 0..1: fade in after the real tree (dither pattern)
layout(location = 6) out float vSunSide;    // -1..1: on which side of the picture the sun stands
layout(location = 7) out vec3 vTransmit;   // backlight through the crown (already with color)
layout(location = 8) out vec3 vFogColor;   // haze in the view direction (fogColorToward)
layout(location = 9) flat out vec3 vBark;
layout(location = 10) flat out float vTrunk; // half width of the trunk (1 = that of the plant)

// Must match TreeRenderer::kFarStart/kMaxDistance or (shader detail "simple") kSimpleFarStart/kSimpleMaxDistance
// Variant (GraphicsPipelineDesc::shaderVariant): 1 = lean path for phone GPUs, impostors already from 70 m
// (TreeRenderer::kMobileFarStart)
layout(constant_id = 2) const int kTreeVariant = 0;
const float kFarStart = kTreeVariant == 1 ? 70.0 : kSimpleShading ? 120.0 : 300.0;
const float kFarBand = kTreeVariant == 1 ? 30.0 : 40.0, kFarEnd = 2600.0;

const vec2 kCorners[6] = vec2[6](vec2(-1, 0), vec2(1, 0), vec2(1, 1), vec2(-1, 0), vec2(1, 1), vec2(-1, 1));

void main() {
    vec3 foot = inPosHeight.xyz;
    float height = inPosHeight.w;
    vec3 toCam = scene.cameraPosTime.xyz - foot;
    float dist = length(toCam.xz);
    float fade = smoothstep(kFarStart, kFarStart + kFarBand, dist) * (1.0 - smoothstep(kFarEnd - 300.0, kFarEnd, dist));
    if (inHidden != 0u || fade <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // outside: gets discarded
        gl_ClipDistance[0] = 1.0;
        return;
    }
    vec2 c = kCorners[gl_VertexIndex];
    vec3 forward = normalize(vec3(-toCam.x, 0.0, -toCam.z));
    vec3 right = vec3(-forward.z, 0.0, forward.x);
    vec3 world = foot + right * (c.x * inParams.x) + vec3(0.0, c.y * height, 0.0);

    vec3 albedo = plantColor(inLook.x).rgb; // as in leaves.frag
    albedo *= mix(vec3(0.8, 0.85, 0.9), vec3(1.25, 1.12, 0.7), inParams.z);

    vUV = c * vec2(1.0, 1.0);
    vOutline = int(floor(inParams.y));
    vTrunk = fract(inParams.y);
    vBark = plantColor(inLook.z).rgb * 0.65; // (with its dark furrows)
    // Crowns are lit from above and by the sun; shadows only of the mountains (the shadow maps do not reach this far),
    // queried at half the height of the crown
    float terrainSun = terrainShade(foot + vec3(0.0, height * 0.6, 0.0));
    vLight = ambientLight(vec3(0.0, 1.0, 0.0)) * 0.9 + kSunColor * 0.75 * max(scene.sunDir.y, 0.0) * terrainSun;
    // Backlight through the leaves, as in leaves.frag (about this strong on average over the crown there); not times
    // base color
    float againstSun = pow(max(dot(normalize(world - scene.cameraPosTime.xyz), scene.sunDir.xyz), 0.0), 2.0);
    vTransmit = plantColor(inLook.y).rgb * kSunColor * againstSun * 0.55 * terrainSun;
    vAlbedo = albedo;
    vFog = fogAmount(world);
    vFogColor = fogColorToward(world - scene.cameraPosTime.xyz);
    vFade = fade;
    vSunSide = dot(right, scene.sunDir.xyz);
    mirrorClip(world);
    gl_Position = scene.viewProj * vec4(world, 1.0);
}
