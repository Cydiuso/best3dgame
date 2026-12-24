#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in vec3 vAlbedo;
layout(location = 3) flat in float vSeed;
layout(location = 4) flat in float vOcclusion;
layout(location = 5) in float vSun; // sun (1 = free), computed per vertex with ray tracing (grass.vert)
layout(location = 6) flat in int vKind; // GrassKind: 0 short, 1 medium, 2 tall, 3 flowers
layout(location = 7) flat in float vTuft; // random value per tuft
layout(location = 8) flat in vec3 vNormal; // normal of the blade plane (grass.vert)

layout(location = 0) out vec4 outColor;

// With MSAA alpha determines how many samples of a pixel a blade covers (alpha-to-coverage), which smooths the blade
// edges. Without MSAA it is cut hard at half coverage.
layout(constant_id = 0) const bool kAlphaToCoverage = false;

#include "grasspattern.glsl"

// Flower color per tuft: yellow (buttercup), white (oxeye daisy, yarrow), violet (bellflower, knapweed).
// Muted, no garish tones (art design)
vec3 flowerColor(float pick) {
    return pick < 0.45 ? vec3(0.62, 0.48, 0.06) : pick < 0.75 ? vec3(0.62, 0.60, 0.52) : vec3(0.26, 0.15, 0.42);
}

void main() {
    // Compute derivatives before any branch (they must be in uniform control flow)
    float pixelWidth = max(length(vec2(dFdx(vUV.x), dFdy(vUV.x))), 1e-5);
    float bladeHash, bloom;
    float coverage = grassPattern(vUV, vKind, vSeed, vTuft, pixelWidth, bladeHash, bloom);
    if (coverage < (kAlphaToCoverage ? 0.02 : 0.5)) discard;

    // Every blade a bit differently bright; some with a dry, straw-yellow tip. Root dark (shaded by the tuft), but not
    // black
    vec3 albedo = vAlbedo * mix(0.8, 1.12, vUV.y) * mix(0.8, 1.15, bladeHash);
    float dryTip = step(0.7, bladeHash) * smoothstep(0.5, 0.95, vUV.y);
    albedo = mix(albedo, light.ground.grassTip.rgb, dryTip * 0.55);
    // Flower in front of the blade (the coverage decides what you see); heads stand at the top, so hardly covered
    albedo = mix(albedo, flowerColor(vTuft), step(0.5, bloom));
    float sun = vSun;

    // Two sides: the plane faces the camera. Bent halfway upwards so the light runs softly over the tuft instead of
    // switching hard from plane to plane. The crown occlusion darkens grass less than the ground (the blades reach into
    // the scattered light)
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    vec3 facing = dot(vNormal, toCamera) < 0.0 ? -vNormal : vNormal;
    vec3 n = normalize(mix(facing, vec3(0.0, 1.0, 0.0), 0.5));
    float ao = mix(0.45, 1.0, vOcclusion);
    // Contact shadow in the tuft: at the bottom the blades cover each other – less sky light and, more strongly, less
    // sun. In the shadow the foot is hence hardly darker than the tip, in the sun clearly (like real blades)
    float root = smoothstep(0.0, 0.55, vUV.y);
    vec3 col = lighting(albedo, n, ao, sun * mix(0.35, 1.0, root), mix(0.55, 1.0, root));
    // Torches: soft around the tuft, thin blades let a lot through from behind; at the bottom they cover each other
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.6, 0.6) * mix(0.4, 1.0, root));

    // Translucency: light from behind the plane penetrates the thin leaf (stronger towards the tip, where it stands
    // free), plus the bright fringe directly against the light
    float through = pow(max(dot(-facing, scene.sunDir.xyz), 0.0), 2.0) * 0.25;
    float backLight = pow(max(dot(-toCamera, scene.sunDir.xyz), 0.0), 4.0) * 0.5;
    col += albedo * kSunColor * (through + backLight) * mix(0.3, 1.0, vUV.y) * ao * sun;

    outColor = vec4(finalColor(col, vWorld), kAlphaToCoverage ? coverage : 1.0);
}
