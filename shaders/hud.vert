#version 450

// 2D UI: one rectangle per instance (see HudRenderer.cpp)
layout(push_constant) uniform PC {
    vec2  screen;     // swapchain size in pixels
    float srgbTarget;
    float pad;
} pc;

layout(location = 0) in vec4 inRect;  // x, y, w, h in pixels
layout(location = 1) in vec4 inUv;    // u0, v0, u1, v1 in the font atlas (rectangles: white block)
layout(location = 2) in vec4 inColor; // sRGB + alpha
layout(location = 3) in float inAngle; // radians, clockwise about the center of the rectangle (0: most of them)
layout(location = 4) in vec4 inFx;     // a haze only: plane point at the top left (m), pixels per m, time (s)
layout(location = 5) in vec2 inLight;  // the light block that lights it (+1, 0 = not lit), 1 = mirrored

layout(location = 0) out vec2 vUv;
layout(location = 1) flat out vec4 vColor;
layout(location = 2) out vec2 vLocal;     // pixels from the top left corner of the rectangle (a haze: where on the map)
layout(location = 3) flat out vec4 vFx;
layout(location = 4) flat out vec2 vLight;
layout(location = 5) flat out float vAngle; // (a lit picture turns its normals with it)

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    vec2 corner = kCorners[gl_VertexIndex];
    if (inUv.x >= 11.5) { // data only (a light block, a shadow mask: Overlay::lighting): nothing to draw
        gl_Position = vec4(2.0, 2.0, 0.0, 1.0);
        return;
    }
    vec2 px = inRect.xy + corner * inRect.zw;
    if (inAngle != 0.0) { // (y points down on the screen: this turns clockwise)
        vec2 center = inRect.xy + 0.5 * inRect.zw, d = px - center;
        float c = cos(inAngle), s = sin(inAngle);
        px = center + vec2(d.x * c - d.y * s, d.x * s + d.y * c);
    }
    vUv = mix(inUv.xy, inUv.zw, corner);
    vColor = inColor;
    vLocal = corner * inRect.zw;
    vFx = inFx;
    vLight = inLight;
    vAngle = inAngle;
    gl_Position = vec4(px / pc.screen * 2.0 - 1.0, 0.0, 1.0);
}
