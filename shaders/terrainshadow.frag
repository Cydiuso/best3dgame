#version 450
#extension GL_GOOGLE_include_directive : require

// Terrain shadow map (src/renderer/lighting/TerrainShadow.h): per pixel of the map the height from which the sun (or
// moon) comes over the mountains there, and how far away the occluding mountain is (for the soft edge).
// A point at height y is lit if for every horizontal distance t towards the sun:
//   y + t * slope > terrain(t)      i.e.     y > max over t (terrain(t) - t * slope) = shadow height
// Sampled in growing steps (fine near, coarse far) up to where the ray lies above every peak.
// Short distances (< kStart) do not count: there shadow maps or ray tracing and the normal of the terrain provide the
// self-shadow – otherwise every point on the ground would already lie half in the shadow of its own surface.

layout(push_constant) uniform Params {
    vec4 area; // xy = corner of the map (m, smallest x/z), z = edge length of a pixel (m), w = highest peak (m)
    vec4 sun;  // xyz = direction to the light source (normalized)
} params;

#include "terrain.glsl"

layout(location = 0) out vec4 outColor; // r = shadow height (m), g = distance of the occluding mountain (m)

const int   kSteps = 96;
const float kStart = 12.0;    // m
const float kMaxDistance = 16000.0; // m, across the whole map of the terrain

void main() {
    vec2 p = params.area.xy + gl_FragCoord.xy * params.area.z; // center of the pixel
    vec3 l = params.sun.xyz;
    float horizontal = length(l.xz);
    if (l.y <= 0.0) { // light source below the horizon: everything in shadow (it hardly shines then anyway)
        outColor = vec4(6e4, 0.0, 0.0, 0.0);
        return;
    }
    if (horizontal < 1e-4) { // vertically from above: no mountain casts a shadow
        outColor = vec4(-6e4, 0.0, 0.0, 0.0);
        return;
    }
    vec2 dir = l.xz / horizontal;
    float slope = l.y / horizontal; // height gain of the ray per m horizontally
    float ground = terrainHeight(p);
    // Nothing can occlude beyond where the ray from the ground lies above the highest peak
    float reach = clamp((params.area.w - ground) / slope, kStart * 2.0, kMaxDistance);
    float shadowHeight = -6e4, occluder = 0.0;
    float growth = pow(reach / kStart, 1.0 / float(kSteps - 1));
    float t = kStart;
    for (int i = 0; i < kSteps; ++i) {
        float h = terrainHeight(p + dir * t) - t * slope;
        if (h > shadowHeight) {
            shadowHeight = h;
            occluder = t;
        }
        t *= growth;
    }
    outColor = vec4(shadowHeight, occluder, 0.0, 0.0);
}
