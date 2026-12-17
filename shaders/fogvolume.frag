#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// A box of mist: the view ray through it up to the opaque scene (the depth of SceneCopy) gathers mist whose density
// falls off upwards (exponentially: at the top a twentieth of the bottom). Its density is set so that straight down
// through the whole box the optical depth is vHalfDensity.w; a ray that leaves the box through its bottom sees nothing
// but mist - the end of a pit never shows. Output with premultiplied alpha (like the particles), the colour as chosen
// (only graded): an abyss keeps its colour at any time of day.
layout(location = 0) in vec3 vWorld;
layout(location = 1) flat in vec4 vCenterYaw;
layout(location = 2) flat in vec4 vHalfDensity;
layout(location = 3) flat in vec3 vColor;

layout(location = 0) out vec4 outColor;

// Depth of the opaque image (SceneCopy, as with the water); valid if scene.sunDir.w = 1
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;

// Value from the depth buffer -> distance along the view axis (m); as in water.frag
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n); // reversed-Z
}

void main() {
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 toFrag = vWorld - cam;
    float tFrag = length(toFrag);
    vec3 dir = toFrag / max(tFrag, 1e-4);
    // The ray in the axes of the box (turned back by its yaw), then where it enters and leaves it (slabs)
    float c = cos(vCenterYaw.w), s = sin(vCenterYaw.w);
    vec3 o = cam - vCenterYaw.xyz;
    vec3 lo = vec3(c * o.x + s * o.z, o.y, -s * o.x + c * o.z);
    vec3 ld = vec3(c * dir.x + s * dir.z, dir.y, -s * dir.x + c * dir.z);
    vec3 safe = mix(vec3(1e-6), ld, greaterThan(abs(ld), vec3(1e-6))); // (no division by 0)
    vec3 extent = vHalfDensity.xyz;
    vec3 t0 = (-extent - lo) / safe, t1 = (extent - lo) / safe;
    vec3 tNear = min(t0, t1), tFar = max(t0, t1);
    float tEnter = max(max(tNear.x, tNear.y), tNear.z);
    float tExit = min(min(tFar.x, tFar.y), tFar.z);
    // The near side of the box: nothing to do, the far side of this pixel gathers the whole way
    if (tFrag < tExit - max(0.02, tExit * 0.002)) discard;
    float tStart = max(tEnter, 0.0);
    // The opaque scene ends the ray: its depth along the view axis, as a distance along this ray (1 / w of this
    // fragment is its own depth along the view axis)
    float tScene = 1e9;
    if (scene.sunDir.w > 0.5) {
        vec2 uv = gl_FragCoord.xy / vec2(textureSize(uSceneDepth, 0));
        tScene = viewDepth(textureLod(uSceneDepth, uv, 0.0).r) * tFrag * gl_FragCoord.w;
    }
    float tEnd = min(tExit, tScene);
    if (tEnd <= tStart) discard;

    // Density k * exp(-h / f) at the height h above the bottom; f = a third of the height
    float height = 2.0 * extent.y;
    float f = max(height / 3.0, 0.01);
    float k = vHalfDensity.w / (f * (1.0 - exp(-3.0)));
    float h0 = lo.y + ld.y * tStart + extent.y, h1 = lo.y + ld.y * tEnd + extent.y;
    float tau = abs(ld.y) > 1e-3 ? k * f * abs(exp(-h0 / f) - exp(-h1 / f)) / abs(ld.y)
                                 : k * exp(-h0 / f) * (tEnd - tStart);
    float amount = 1.0 - exp(-max(tau, 0.0));
    // Out through the bottom (nothing of the scene before it): only mist
    bool bottom = ld.y < 0.0 && tFar.y <= min(tFar.x, tFar.z) && tScene >= tExit;
    if (bottom) amount = 1.0;
    outColor = vec4(grade(vColor) * amount, amount);
}
