#version 450

// Contact shadows of the grass tufts (src/renderer/lighting/GrassContact.h): one soft patch per tuft in the map from
// above. Size and kind as in grass.vert (kWidth, kHeight, kKindWidth/kKindHeight, size 0.6..1.4).

layout(push_constant) uniform Params {
    vec4 area; // xy = corner of the map (m, smallest x/z), z = 1 / edge length (1/m)
} params;

// Per instance (GrassInstance in src/renderer/GrassData.h)
layout(location = 0) in vec3 inPosition; // foot point
layout(location = 1) in vec4 inParams;   // rank, size, occlusion, kind + color variation (each 0..1)

layout(location = 0) out vec2 vLocal;     // -1..1 over the patch
layout(location = 1) flat out float vStrength;

const float kWidth = 0.9;  // m at size 1 (grass.vert)
const float kHeight = 0.5; // m at size 1
const float kKindHeight[4] = float[4](0.55, 1.0, 1.8, 1.15);
const float kKindWidth[4] = float[4](1.1, 1.0, 0.75, 0.9);
// How much light a tuft takes from below it: short grass little, tall dense tussocks a lot
const float kKindStrength[4] = float[4](0.55, 0.8, 1.0, 0.7);

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void main() {
    int kind = int(inParams.w * 255.0 + 0.5) >> 6;
    float scale = mix(0.6, 1.4, inParams.y);
    // The patch reaches a bit beyond the blade base: taller tufts shade a larger circle
    float radius = 0.5 * kWidth * scale * kKindWidth[kind] * 0.75 + 0.25 * kHeight * scale * kKindHeight[kind];
    vec2 c = kCorners[gl_VertexIndex];
    vec2 p = inPosition.xz + c * radius;
    vLocal = c;
    vStrength = kKindStrength[kind];
    vec2 uv = (p - params.area.xy) * params.area.z;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
