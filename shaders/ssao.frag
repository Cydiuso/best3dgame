#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Screen-space ambient occlusion (SSAO, AmbientOcclusion): how much of the hemisphere above a point is occluded by
// nearby geometry – darkens corners, gaps and the ground under figures and building pieces. Half resolution, only from
// the depth of the scene copy (normal from the neighboring pixels). Per pixel 12 samples in the hemisphere, rotated by
// a fixed 4x4 pattern; ssaoblur.frag averages the pattern away.
// post.a = (tan(half field of view) horizontal, vertical, near, far plane (m))
// post.b = (texel of the depth image (UV) x, y, radius (m), largest radius in the image (share of the image height))
// post.c = (distance from which the occlusion fades out (m), distance from which it is missing (m))
// Output: r = occlusion (1 = free), g = distance along the view axis (m, for the depth-aware smoothing)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uDepth;

const int kSamples = 12;
const float kThickness = 0.15; // m: the occlusion assumes every thing is this thick (from twice as far behind: free)

// Depth value (reversed-Z, perspectiveVk in src/math/Math.h) -> distance along the view axis (m)
float viewDepth(float d) {
    float n = post.a.z, f = post.a.w;
    return n * f / (d * (f - n) + n);
}

// Point in camera space (x right, y up, looking along -z) to image point uv and distance z
vec3 viewPosition(vec2 uv, float z) { return vec3((uv.x * 2.0 - 1.0) * post.a.x * z, (1.0 - 2.0 * uv.y) * post.a.y * z, -z); }
vec3 positionAt(vec2 uv) { return viewPosition(uv, viewDepth(textureLod(uDepth, uv, 0.0).r)); }

void main() {
    // Center of the depth texel that is read (the small pixel lies between four large ones): position and depth thus
    // match exactly – otherwise stripes on flat ground
    vec2 fullSize = 1.0 / post.b.xy;
    vec2 uv = (floor(vUV * fullSize) + 0.5) * post.b.xy;
    float depth = textureLod(uDepth, uv, 0.0).r;
    float z = depth > 0.0 ? viewDepth(depth) : 1e4;
    if (z >= post.c.y) { // sky and distance: nothing to do
        outColor = vec4(1.0, min(z, 6e4), 0.0, 0.0);
        return;
    }
    vec3 p = viewPosition(uv, z);

    // Normal from the neighbors; per axis the side with the smaller depth jump (otherwise slanted at edges)
    vec2 texel = post.b.xy;
    vec3 right = positionAt(uv + vec2(texel.x, 0.0)), left = positionAt(uv - vec2(texel.x, 0.0));
    vec3 down = positionAt(uv + vec2(0.0, texel.y)), up = positionAt(uv - vec2(0.0, texel.y));
    vec3 dx = abs(right.z - p.z) < abs(left.z - p.z) ? right - p : p - left;
    vec3 dy = abs(down.z - p.z) < abs(up.z - p.z) ? down - p : p - up;
    // Degenerate (both neighbors at the same depth value, no depth difference): assume it faces the camera – normalize
    // of 0 would give NaN, which spreads into 10x10 pixel spots through smoothing and enlarging
    vec3 c = cross(dx, dy);
    vec3 n = dot(c, c) > 1e-20 ? normalize(c) : normalize(-p);
    if (dot(n, -p) < 0.0) n = -n; // towards the camera

    // Fixed 4x4 pattern (Bayer) for rotation and length of the samples
    const float kBayer[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    float pattern = (kBayer[cell.y * 4 + cell.x] + 0.5) / 16.0;
    float turn = pattern * 6.2831853;
    vec3 helper = abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t = normalize(cross(helper, n)), b = cross(n, t);

    // Near surfaces are huge in the image: limit the radius there (otherwise widely scattered samples, slow and
    // blotchy)
    float radius = min(post.b.z, post.b.w * 2.0 * post.a.y * z);
    float bias = 0.03 + 0.003 * z; // against stripes on flat ground (depth precision, slanted view)
    float occlusion = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        // Cosine-weighted hemisphere along the Fibonacci spiral, length denser towards the center
        float h = (float(i) + 0.5) / float(kSamples);
        float sinTheta = sqrt(h), cosTheta = sqrt(1.0 - h);
        float phi = float(i) * 2.3999632 + turn;
        vec3 dir = (t * cos(phi) + b * sin(phi)) * sinTheta + n * cosTheta;
        float len = fract(float(i) * 0.618034 + pattern);
        len = mix(0.12, 1.0, len * len) * radius;
        vec3 s = p + dir * len;
        float sz = -s.z;
        if (sz <= post.a.z) continue;
        vec2 suv = vec2(s.x / (sz * post.a.x) * 0.5 + 0.5, 0.5 - s.y / (sz * post.a.y) * 0.5);
        if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
        float sd = textureLod(uDepth, suv, 0.0).r;
        float sceneZ = sd > 0.0 ? viewDepth(sd) : 1e6;
        // Occluded if the scene lies in front of the sample there – but only if it is close to the point (a branch far
        // in front of a wall casts no occlusion onto it)
        float inRange = smoothstep(0.0, 1.0, radius / max(abs(z - sceneZ), 1e-3));
        // Near samples count fully, far ones hardly: the contact in corners and at the foot stays, a loose counterpart
        // (leaves of a crown, blades) darkens less
        float near = 1.0 - (len / radius) * (len / radius);
        // Thickness: if the sample lies far behind the occluding surface, it is a thin thing (leaf, blade) – light gets
        // past at the side. Without this every leaf card would put a dark border onto the one behind, which moves
        // through the crown as a stripe when moving. Corners of solid bodies stay: there the samples lie close to the
        // surface
        float behind = sz - sceneZ;
        float thin = 1.0 - smoothstep(kThickness, kThickness * 2.0, behind);
        occlusion += step(bias, behind) * inRange * near * thin;
    }
    // Curve: single occluded samples hardly have an effect, corners and gaps clearly (1.3: balances the weighting by
    // nearness – a full corner should still get almost black)
    float ao = pow(max(1.0 - occlusion / float(kSamples) * 1.3, 0.0), 1.8); // pow of a (rounded) negative number would be NaN
    // Leaves and grass: the depth jumps there in both directions (curvature across and along large), with solid bodies
    // it is smooth in at least one direction (ground, trunk, wall – also at their edges). Leaves and blades already
    // have their own occlusion (position in the crown, blade roots); twice would darken the whole crown
    float bendX = abs(left.z + right.z - 2.0 * p.z), bendY = abs(up.z + down.z - 2.0 * p.z);
    float foliage = smoothstep(0.004, 0.03, min(bendX, bendY) / z);
    ao = mix(ao, 1.0, foliage * 0.8);
    ao = mix(ao, 1.0, smoothstep(post.c.x, post.c.y, z));
    outColor = vec4(ao, z, 0.0, 0.0);
}
