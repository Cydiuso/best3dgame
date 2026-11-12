#version 450

// 2D-Oberfläche: ein Rechteck pro Instanz (siehe HudRenderer.cpp)
layout(push_constant) uniform PC {
    vec2  screen;     // Swapchain-Größe in Pixeln
    float srgbTarget;
    float pad;
} pc;

layout(location = 0) in vec4 inRect;  // x, y, w, h in Pixeln
layout(location = 1) in vec4 inUv;    // u0, v0, u1, v1 im Schrift-Atlas (Rechtecke: weißer Block)
layout(location = 2) in vec4 inColor; // sRGB + Alpha

layout(location = 0) out vec2 vUv;
layout(location = 1) flat out vec4 vColor;

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    vec2 corner = kCorners[gl_VertexIndex];
    vec2 px = inRect.xy + corner * inRect.zw;
    vUv = mix(inUv.xy, inUv.zw, corner);
    vColor = inColor;
    gl_Position = vec4(px / pc.screen * 2.0 - 1.0, 0.0, 1.0);
}
