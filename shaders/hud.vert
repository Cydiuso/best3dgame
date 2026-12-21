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
layout(location = 4) in vec2 inSquash; // x: share pressed flat along a direction (0: most of them), y: that direction
                                       // (radians, clockwise from the right)

layout(location = 5) in float inFadeX;
layout(location = 6) in float inRadius; // rounded corners of a sprite, pixels (0: most of them)

layout(location = 0) out vec2 vUv;
layout(location = 4) out vec2 vFade; // local x and the width of one faded edge
layout(location = 1) flat out vec4 vColor;
layout(location = 2) flat out vec4 vBox; // half size, radius and inset stroke, in pixels
layout(location = 5) out vec2 vLocal; // pixels from the center (a sprite with rounded corners)
layout(location = 3) flat out vec2 vArc; // end of sweep, or zero for a full shape

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    vec2 corner = kCorners[gl_VertexIndex];
    vec2 px = inRect.xy + corner * inRect.zw;
    if (inAngle != 0.0) { // (y points down on the screen: this turns clockwise)
        vec2 center = inRect.xy + 0.5 * inRect.zw, d = px - center;
        float c = cos(inAngle), s = sin(inAngle);
        px = center + vec2(d.x * c - d.y * s, d.x * s + d.y * c);
    }
    if (inSquash.x != 0.0) { // after turning: flatter along the direction, wider across it - the area stays
        vec2 center = inRect.xy + 0.5 * inRect.zw, d = px - center;
        vec2 along = vec2(cos(inSquash.y), sin(inSquash.y)), across = vec2(-along.y, along.x);
        float keep = 1.0 - clamp(inSquash.x, -0.9, 0.9);
        px = center + along * dot(d, along) * keep + across * dot(d, across) / keep;
    }
    vBox = vec4(0.0);
    vArc = vec2(0.0);
    if (inUv.x < 0.0) {
        // Extend the quad by a pixel for antialiasing at fractional positions.
        // Keep the requested bounds for the actual distance calculation.
        px += 2.0 * corner - 1.0;
        vUv = (corner - 0.5) * (inRect.zw + 2.0);
        vBox = vec4(0.5 * inRect.zw, inUv.yz);
        if (inUv.w < 1.0) {
            float angle = 6.28318530718 * inUv.w;
            vArc = vec2(sin(angle), -cos(angle));
        }
    } else {
        vUv = mix(inUv.xy, inUv.zw, corner);
        // (a sprite: half size negative, so the fragment shader tells it from a shape)
        if (inRadius > 0.0) vBox = vec4(-0.5 * inRect.zw, min(inRadius, 0.5 * min(inRect.z, inRect.w)), 0.0);
    }
    vLocal = (corner - 0.5) * inRect.zw;
    vFade = vec2(corner.x, inFadeX);
    vColor = inColor;
    gl_Position = vec4(px / pc.screen * 2.0 - 1.0, 0.0, 1.0);
}
