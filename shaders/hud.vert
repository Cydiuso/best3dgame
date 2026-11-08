#version 450

// 2D-Oberfläche: ein Rechteck pro Instanz (siehe HudRenderer.cpp)
layout(push_constant) uniform PC {
    vec2  screen;     // Swapchain-Größe in Pixeln
    float srgbTarget;
    float pad;
} pc;

layout(location = 0) in vec4  inRect;  // x, y, w, h in Pixeln
layout(location = 1) in vec4  inColor; // sRGB + Alpha
layout(location = 2) in uvec4 inBits;  // 8x16-Bitmaske des Zeichens (Rechteck: alle Bits gesetzt)

layout(location = 0) out vec2 vCell;   // Position in der Zeichenzelle, 0..8 x 0..16
layout(location = 1) flat out uvec4 vBits;
layout(location = 2) flat out vec4 vColor;

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    vec2 corner = kCorners[gl_VertexIndex];
    vec2 px = inRect.xy + corner * inRect.zw;
    vCell = corner * vec2(8.0, 16.0);
    vBits = inBits;
    vColor = inColor;
    gl_Position = vec4(px / pc.screen * 2.0 - 1.0, 0.0, 1.0);
}
