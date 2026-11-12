#version 450

layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

// Schrift-Atlas: Abdeckung 0..1 (siehe Font.h)
layout(set = 0, binding = 0) uniform sampler2D atlas;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    float coverage = texture(atlas, vUv).r;
    if (coverage <= 0.0) discard;

    vec4 col = vColor;
    if (pc.srgbTarget > 0.5) col.rgb = pow(col.rgb, vec3(2.2)); // Hardware wandelt beim Schreiben zurück
    outColor = vec4(col.rgb, col.a * coverage);
}
