#version 450

// Large pictures and washes of color of the interface that lie over each other (the sky of a screen rune), worked out in one go:
// each as in hud.frag and laid over the ones before it right here, so the screen is written once instead of once for each of them.
// What a tile of the screen shows is a list (HudRenderer::join)
layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float behind; // BEHIND: the picture of the ground is as large as the screen: 1, smaller: 2
} pc;

struct Picture {
    vec4 across;    // pixel -> place in it, 0..1: x = dot(pixel, xy) + across.z, width of its faded sides in w
    vec4 down;      // the same for y; w: 1 = a picture of the sprite atlas, 0 = plain color
    vec4 uv;        // u0, v0, u1 - u0, v1 - v0 in the sprite atlas
    vec4 color;     // (linear for an sRGB target) + alpha
    vec4 footprint; // of a pixel in the atlas (xy)
    vec4 edges;     // left, top, right, bottom (px), upright; turned: right < left
};
layout(set = 0, binding = 2) uniform sampler2D sprites;
layout(std430, set = 1, binding = 0) readonly buffer Pictures { Picture pictures[]; };
layout(std430, set = 1, binding = 1) readonly buffer Lists { uint list[]; };

#ifdef BEHIND
// The finished picture of the ground in depth that will lie over all this (ReliefRenderer)
layout(set = 2, binding = 0) uniform sampler2D over;

// It hides this pixel: nothing to work out here (as in flat.frag)
bool hidden() {
    vec2 size = vec2(textureSize(over, 0));
    ivec2 at = ivec2(gl_FragCoord.xy / pc.screen * size);
    if (texelFetch(over, at, 0).a <= 0.997) return false;
    if (pc.behind < 1.5) return true;
    // Enlarged, the edge of the ground is wider: only where it is whole all around (3 x 3)
    vec4 a = min(textureGather(over, vec2(at) / size, 3), textureGather(over, vec2(at + 1) / size, 3));
    vec4 b = min(textureGather(over, vec2(at + ivec2(1, 0)) / size, 3), textureGather(over, vec2(at + ivec2(0, 1)) / size, 3));
    a = min(a, b);
    return min(min(a.x, a.y), min(a.z, a.w)) > 0.997;
}
#endif

layout(location = 0) flat in uvec2 vPictures;
layout(location = 0) out vec4 outColor;

// A sprite drawn smaller than it is: the mean of the texels under the pixel (as in hud.frag)
vec4 mean(vec2 uv, vec2 footprint, vec2 texels) {
    ivec2 taps = ivec2(clamp(ceil(texels * 0.6), 1.0, 4.0));
    vec3 colour = vec3(0.0);
    float alpha = 0.0;
    for (int y = 0; y < taps.y; ++y)
        for (int x = 0; x < taps.x; ++x) {
            vec4 one = textureLod(sprites, uv + ((vec2(x, y) + 0.5) / vec2(taps) - 0.5) * footprint, 0.0);
            colour += one.rgb * one.a;
            alpha += one.a;
        }
    return vec4(colour / max(alpha, 0.0001), alpha / float(taps.x * taps.y));
}

void main() {
#ifdef BEHIND
    if (hidden()) discard;
#endif
    vec2 size = vec2(textureSize(sprites, 0));
    vec4 sum = vec4(0.0); // premultiplied
    for (uint i = 0u; i < vPictures.y; ++i) {
        Picture p = pictures[list[vPictures.x + i]];
        vec2 at = vec2(dot(gl_FragCoord.xy, p.across.xy) + p.across.z, dot(gl_FragCoord.xy, p.down.xy) + p.down.z);
        vec2 first = p.edges.xy, last = p.edges.zw, place = gl_FragCoord.xy;
        if (last.x < first.x) first = vec2(0.0), last = vec2(1.0), place = at;
        if (any(lessThan(place, first)) || any(greaterThanEqual(place, last))) continue;
        vec4 color = p.color;
        if (p.down.w > 0.5) {
            vec2 uv = p.uv.xy + at * p.uv.zw, texels = p.footprint.xy * size;
            vec4 tex = max(texels.x, texels.y) > 1.3 ? mean(uv, p.footprint.xy, texels) : textureLod(sprites, uv, 0.0);
            color.rgb *= pc.srgbTarget > 0.5 ? pow(tex.rgb, vec3(2.2)) : tex.rgb;
            color.a *= tex.a;
            if (p.across.w > 0.0) color.a *= smoothstep(0.0, p.across.w, min(at.x, 1.0 - at.x));
        }
        sum = sum * (1.0 - color.a) + vec4(color.rgb * color.a, color.a);
    }
    if (sum.a <= 0.0) discard;
    outColor = sum;
}
