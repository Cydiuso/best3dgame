#version 450

layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

layout(location = 0) in vec2 vCell;
layout(location = 1) flat in uvec4 vBits;
layout(location = 2) flat in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    ivec2 p = clamp(ivec2(floor(vCell)), ivec2(0), ivec2(7, 15));
    int bit = p.y * 8 + p.x;
    if (((vBits[bit >> 5] >> uint(bit & 31)) & 1u) == 0u) discard;

    vec4 col = vColor;
    if (pc.srgbTarget > 0.5) col.rgb = pow(col.rgb, vec3(2.2)); // Hardware wandelt beim Schreiben zurück
    outColor = col;
}
