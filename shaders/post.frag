#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"
#include "tonemap.glsl"

// Final stage of the image (PostProcess::recordComposite): HDR image + bloom -> shoulder (tonemapping) -> color grading
// from the 3D table (LUT) -> very slight vignette -> dithering. Writes into the sRGB image of the swapchain; the HUD
// comes afterwards and stays untouched.
// post.a: x = strength of the bloom (0 = off), y = vignette (darkening in the corners, 0..1), z = 1: apply the LUT,
//         w = view (0 normal, 2 only bloom)
// post.b: rgb = background in the model viewer (linear), w = 1: model viewer (alpha 0 = background, stays raw)
// post.c: x = aspect ratio (width / height), y = share of golden hour, z = share of night (rest: day)
// post.d: xy = one pixel of the scene image in UV, z = sharpening (0 = off; render resolution below 100 %)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uScene; // HDR image, the same size
layout(set = 0, binding = 1) uniform sampler2D uBloom; // largest bloom level (half size)
// Color grading per mood: sRGB value -> sRGB value (ColorGrading.h)
layout(set = 0, binding = 2) uniform sampler3D uLutDay;
layout(set = 0, binding = 3) uniform sampler3D uLutGolden;
layout(set = 0, binding = 4) uniform sampler3D uLutNight;

vec3 toSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
vec3 toLinear(vec3 s) {
    s = clamp(s, 0.0, 1.0);
    return mix(s / 12.92, pow((s + 0.055) / 1.055, vec3(2.4)), step(0.04045, s));
}

// Noise evenly over 0..1, fixed per pixel ("interleaved gradient noise", Jimenez 2014) – the same images with the same
// command, no flicker
float pixelNoise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

// Hit the centers of the edge texels: 0 and 1 lie on the outermost entries of the table
vec3 lutCoord(vec3 s, sampler3D lut) {
    float size = float(textureSize(lut, 0).x);
    return s * ((size - 1.0) / size) + 0.5 / size;
}

// An image computed smaller gets soft when upscaled: raise edges against the four neighbors (unsharp mask), limited to
// their range – so no light/dark fringes appear, not even at the sun (HDR values)
vec3 sharpened(vec3 center) {
    vec2 px = post.d.xy;
    vec3 n = textureLod(uScene, vUV + vec2(0.0, -px.y), 0.0).rgb;
    vec3 s = textureLod(uScene, vUV + vec2(0.0, px.y), 0.0).rgb;
    vec3 w = textureLod(uScene, vUV + vec2(-px.x, 0.0), 0.0).rgb;
    vec3 e = textureLod(uScene, vUV + vec2(px.x, 0.0), 0.0).rgb;
    vec3 lo = min(center, min(min(n, s), min(w, e)));
    vec3 hi = max(center, max(max(n, s), max(w, e)));
    return clamp(center + (4.0 * center - n - s - w - e) * post.d.z, lo, hi);
}

void main() {
    vec4 scene = textureLod(uScene, vUV, 0.0);
    vec3 raw = post.d.z > 0.0 ? sharpened(scene.rgb) : scene.rgb;
    // Protection: a shader that returns NaN or infinity would otherwise give black or white spots
    vec3 color = any(isnan(raw)) || any(isinf(raw)) ? vec3(0.0) : max(raw, 0.0);
    if (post.a.x > 0.0) {
        vec3 bloom = textureLod(uBloom, vUV, 0.0).rgb * post.a.x;
        color = post.a.w > 1.5 ? bloom : color + bloom;
    }
    vec3 s = toSrgb(shoulder(color));
    if (post.a.z > 0.5) {
        // (every table can have its own size if it comes from a file)
        vec3 day = textureLod(uLutDay, lutCoord(s, uLutDay), 0.0).rgb;
        vec3 golden = textureLod(uLutGolden, lutCoord(s, uLutGolden), 0.0).rgb;
        vec3 night = textureLod(uLutNight, lutCoord(s, uLutNight), 0.0).rgb;
        s = day * max(1.0 - post.c.y - post.c.z, 0.0) + golden * post.c.y + night * post.c.z;
    }
    // Vignette: elliptical by the image format, 0 in the middle, 1 in the corners; only from a third of the way on
    vec2 p = (vUV - 0.5) * vec2(post.c.x, 1.0);
    float r2 = dot(p, p) / (0.25 * (post.c.x * post.c.x + 1.0));
    s *= 1.0 - post.a.y * smoothstep(0.3, 1.0, r2);
    // Dithering by half an 8-bit step: soft gradients (sky, fog) would otherwise show steps
    s += (pixelNoise(gl_FragCoord.xy) - 0.5) / 255.0;
    vec3 result = toLinear(s); // the sRGB swapchain encodes by itself
    if (post.b.w > 0.5) result = mix(post.b.rgb, result, clamp(scene.a, 0.0, 1.0));
    outColor = vec4(result, 1.0);
}
