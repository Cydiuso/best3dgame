#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Lays the ambient occlusion (AmbientOcclusion) onto the opaque things – in the second pass before water, clouds and
// particles, which thus do not get it. With MSAA it is blended multiplicatively (premultiplied: color 0, alpha = 1 -
// occlusion -> target * occlusion). Without MSAA (light.debug.z) the opaque things are in the scene copy and the target
// is still empty: then this pass writes the color of the copy times occlusion into every pixel (without blending; if
// the occlusion is off – light.debug.w = 0 – only the color). The small image is enlarged depth-aware (like the
// clouds). Somewhat weaker where the sun shines fully: occlusion concerns the light from sky and surroundings, not the
// direct sun.
// Set 2: 0 = smoothed occlusion (r, g = distance), 1 = depth of the scene copy, 2 = color of the scene copy
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform sampler2D uOcclusion;
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 2) uniform sampler2D uSceneColor;

const float kStrength = 0.6; // grass and leaves form small corners everywhere: stronger, it would darken the whole forest

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    bool transfer = light.debug.z > 0.5;
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    if (depth <= 0.0 || light.debug.w < 0.5) { // sky or no occlusion
        if (!transfer) discard;
        outColor = vec4(textureLod(uSceneColor, vUV, 0.0).rgb, 1.0);
        return;
    }
    float here = viewDepth(depth);
    vec2 lowSize = vec2(textureSize(uOcclusion, 0));
    vec2 g = vUV * lowSize - 0.5;
    vec2 base = floor(g), f = g - base;
    float sum = 0.0, weights = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1);
        vec2 s = textureLod(uOcclusion, (base + o + 0.5) / lowSize, 0.0).rg;
        float bilinear = (o.x > 0.5 ? f.x : 1.0 - f.x) * (o.y > 0.5 ? f.y : 1.0 - f.y);
        float w = bilinear / (0.02 + abs(here - s.g) / here) + 1e-4;
        sum += s.r * w;
        weights += w;
    }
    float ao = sum / weights;
    vec3 color = textureLod(uSceneColor, vUV, 0.0).rgb;
    float lit = smoothstep(0.3, 1.0, dot(color, vec3(0.2126, 0.7152, 0.0722)));
    ao = mix(1.0, ao, kStrength * (1.0 - 0.35 * lit));
    if (light.debug.y > 0.5 && light.debug.y < 1.5) { // view "only ambient occlusion"
        outColor = vec4(vec3(ao), 1.0);
        return;
    }
    outColor = transfer ? vec4(color * ao, 1.0) : vec4(0.0, 0.0, 0.0, 1.0 - ao);
}
