#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Shadow of a distant tree as a simple shape (treefarshadow.vert): the ray through this point of the quad in the sun
// direction hits the tree or not. The shapes match the outline of the distant trees (treefar.frag): pointed = cone from
// 12 % height, round = ellipsoid around 62 % height; plus the trunk. Computed exactly instead of as a flat
// image: so the shadow is right at every sun position (round under the tree at noon, long in the evening).
// Writes only depth (that of the quad in the middle of the tree: leaves on the sun side stay bright).
layout(location = 0) in vec3 vLocal;
layout(location = 1) flat in vec3 vShape;

// Does the line o + t·d (both directions) hit the cone with the tip at y = height and the base at y = baseY (radius
// baseRadius)? Every line through the cone intersects its surface – the base need not be checked.
bool hitCone(vec3 o, vec3 d, float height, float baseY, float baseRadius) {
    vec3 v = o - vec3(0.0, height, 0.0); // relative to the tip
    float depth = height - baseY;
    float k = (baseRadius * baseRadius) / (depth * depth); // tan² of the half opening angle
    float a = d.x * d.x + d.z * d.z - k * d.y * d.y;
    float b = 2.0 * (v.x * d.x + v.z * d.z - k * v.y * d.y);
    float c = v.x * v.x + v.z * v.z - k * v.y * v.y;
    float disc = b * b - 4.0 * a * c;
    if (disc < 0.0 || abs(a) < 1e-6) return false;
    float root = sqrt(disc);
    // Intersection only between base and tip (otherwise the mirrored cone above)
    float y1 = v.y + d.y * (-b - root) / (2.0 * a);
    float y2 = v.y + d.y * (-b + root) / (2.0 * a);
    return (y1 >= -depth && y1 <= 0.0) || (y2 >= -depth && y2 <= 0.0);
}

// Does the line hit the ellipsoid (center center, half axes radii)?
bool hitEllipsoid(vec3 o, vec3 d, vec3 center, vec3 radii) {
    vec3 q = (o - center) / radii, e = d / radii;
    vec3 closest = q - e * (dot(q, e) / dot(e, e));
    return dot(closest, closest) < 1.0;
}

// Does the line hit the vertical trunk (radius radius, from the ground to top)? Accurate enough: height at the spot
// where the line comes closest to the trunk axis.
bool hitTrunk(vec3 o, vec3 d, float radius, float top) {
    float flat2 = dot(d.xz, d.xz);
    float t = flat2 > 1e-6 ? -dot(o.xz, d.xz) / flat2 : 0.0;
    vec3 p = o + d * t;
    return dot(p.xz, p.xz) < radius * radius && p.y >= 0.0 && p.y <= top;
}

// The shapes are smaller than the outline of the crown: its edge is patchy, a lot of light falls through there
// (calibrated against the ray-traced shadows of the real trees: the same shaded area)
const float kConeScale = 0.6;     // base radius of the cone / half width of the tree
const float kCrownScaleXZ = 0.55; // horizontal radius of the ellipsoid / half width
const float kCrownScaleY = 0.25;  // vertical radius / height

void main() {
    vec3 d = scene.sunDir.xyz;
    float height = vShape.x, halfWidth = vShape.y;
    int outline = int(floor(vShape.z)); // FarOutline in src/renderer/TreeData.h, see treefar.frag
    float trunkRadius = max(0.07 * halfWidth, 0.2);
    bool hit;
    if (outline == 2) // bare: its trunk
        hit = hitTrunk(vLocal, d, max(fract(vShape.z) * halfWidth, 0.1), 0.95 * height);
    else if (outline == 3) // fronds on a trunk
        hit = hitEllipsoid(vLocal, d, vec3(0.0, 0.8 * height, 0.0), vec3(0.55 * halfWidth, 0.1 * height, 0.55 * halfWidth)) ||
              hitTrunk(vLocal, d, max(fract(vShape.z) * halfWidth, 0.1), 0.8 * height);
    else if (outline == 4) // a bush
        hit = hitEllipsoid(vLocal, d, vec3(0.0, 0.42 * height, 0.0), vec3(0.65 * halfWidth, 0.4 * height, 0.65 * halfWidth));
    else if (outline == 1)
        hit = hitCone(vLocal, d, height, 0.12 * height, kConeScale * 0.88 * halfWidth) ||
              hitTrunk(vLocal, d, trunkRadius, 0.15 * height);
    else
        hit = hitEllipsoid(vLocal, d, vec3(0.0, 0.62 * height, 0.0),
                           vec3(kCrownScaleXZ * halfWidth, kCrownScaleY * height, kCrownScaleXZ * halfWidth)) ||
              hitTrunk(vLocal, d, trunkRadius, 0.3 * height);
    if (!hit) discard;
}
