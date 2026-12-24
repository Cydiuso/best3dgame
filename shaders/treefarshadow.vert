#version 450
#extension GL_GOOGLE_include_directive : require
#define VERTEX_STAGE
#include "common.glsl"

// Trees as simple shapes into the depth image of the far-view cascade (src/renderer/lighting/ShadowMaps.h): per tree
// one quad across the sun through the middle of the tree, as large as its outline from the sun's point of view. Whether
// a point on it really casts a shadow is decided by treefarshadow.frag with the shape of the tree (cone or ellipsoid).
// Inputs as in treefar.vert (the same data, TreeRenderer::FarTree).
layout(location = 0) in vec4 inPosHeight; // xyz = foot point (m), w = height (m)
layout(location = 1) in vec3 inParams;    // x = half width (m), y = outline (FarOutline + half width of the trunk 0..1)
layout(location = 2) in uint inHidden;    // 1 = do not draw right now (felled, falling, growing back)

layout(location = 0) out vec3 vLocal;      // point on the quad relative to the foot point (m)
layout(location = 1) flat out vec3 vShape; // x = height (m), y = half width (m), z = outline (as in inParams)

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void main() {
    if (inHidden != 0u) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // outside: gets discarded
        return;
    }
    float height = inPosHeight.w, halfWidth = inParams.x;
    vec3 l = scene.sunDir.xyz;
    // Axes of the quad across the sun (if it stands almost at the zenith, another helper axis)
    vec3 helper = abs(l.y) > 0.99 ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
    vec3 right = normalize(cross(helper, l));
    vec3 up = cross(l, right);
    // Outline of the tree (cylinder: height x width) from the sun's point of view, some margin
    float extentRight = halfWidth * 1.05;
    float extentUp = (0.5 * height * abs(up.y) + halfWidth * sqrt(max(1.0 - up.y * up.y, 0.0))) * 1.05;

    vec2 c = kCorners[gl_VertexIndex];
    vec3 local = vec3(0.0, 0.5 * height, 0.0) + right * (c.x * extentRight) + up * (c.y * extentUp);
    vLocal = local;
    vShape = vec3(height, halfWidth, inParams.y);
    gl_Position = scene.viewProj * vec4(inPosHeight.xyz + local, 1.0);
}
