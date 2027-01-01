#version 450

// 2D UI: text, rectangles and images (see HudRenderer.cpp). The picture of a map in 2D is not drawn here: flat.frag
layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

// Font atlas: coverage 0..1 (see Font.h); image atlas: color images (RGBA, sRGB-encoded, Overlay::image)
layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(set = 0, binding = 1) uniform sampler2D images;
// Sprite atlas: the images of the screen rune of a project (RGBA, sRGB-encoded, Overlay::sprite)
layout(set = 0, binding = 2) uniform sampler2D sprites;

// The picture of a film a screen rune shows (RGB, sRGB-encoded, Overlay::film)
layout(set = 0, binding = 3) uniform sampler2D film;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;
layout(location = 2) flat in vec4 vBox;
layout(location = 3) flat in vec2 vArc;
layout(location = 4) in vec2 vFade;
layout(location = 5) in vec2 vLocal;

layout(location = 0) out vec4 outColor;

void main() {
    // Overlay offsets u by 2 for images, 4 for sprites, 6 for pixel art and 8 for a film.
    vec2 footprint = fwidth(vUv);
    vec4 col = vColor;
    float coverage;
    if (vBox.x > 0.0) {
        // Signed distance to a rounded rectangle. Equal sides and a radius of
        // half the width give a disc. The transition is one screen pixel wide.
        vec2 q = abs(vUv) - vBox.xy + vBox.z;
        float d = length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - vBox.z;
        if (vBox.w > 0.0) d = max(d, -d - vBox.w);
        if (vArc != vec2(0.0)) {
            // Intersect the two radial half planes up to half a turn, then
            // take their union. Both ends get the same AA as the outer edge.
            float end = vArc.x * vUv.y - vArc.y * vUv.x;
            d = max(d, vArc.x >= 0.0 ? max(-vUv.x, end) : min(-vUv.x, end));
        }
        coverage = clamp(0.5 - d, 0.0, 1.0);
    } else if (vUv.x >= 7.5) {
        col.rgb *= texture(film, vUv - vec2(8.0, 0.0)).rgb;
        coverage = 1.0;
        if (vBox.x < 0.0) { // rounded corners
            vec2 q = abs(vLocal) + vBox.xy + vBox.z;
            coverage = clamp(0.5 - (length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - vBox.z), 0.0, 1.0);
        }
    } else if (vUv.x >= 3.5) {
        bool sharp = vUv.x >= 5.5;
        vec2 uv = vUv - vec2(sharp ? 6.0 : 4.0, 0.0);
        if (sharp) {
            // Blend adjacent texels only where a screen pixel straddles their
            // boundary. At native size or smaller this reduces to linear sampling.
            vec2 size = vec2(textureSize(sprites, 0));
            vec2 span = clamp(footprint * size, 0.0001, 1.0);
            vec2 p = uv * size;
            vec2 f = fract(p);
            uv = (floor(p) + 0.5 + (f - clamp(f, 0.5 * span, 1.0 - 0.5 * span)) / span) / size;
        }
        vec4 tex;
        vec2 texels = footprint * vec2(textureSize(sprites, 0)); // of the image under one screen pixel
        if (!sharp && max(texels.x, texels.y) > 1.3) {
            // Drawn smaller than it is: the mean of the texels under the pixel (the atlas has no mipmaps), by alpha
            // so the colour of transparent texels does not show at an edge. Up to 4 x 4 bilinear taps
            ivec2 taps = ivec2(clamp(ceil(texels * 0.6), 1.0, 4.0));
            vec3 colour = vec3(0.0);
            float alpha = 0.0;
            for (int y = 0; y < taps.y; ++y)
                for (int x = 0; x < taps.x; ++x) {
                    vec2 offset = (vec2(x, y) + 0.5) / vec2(taps) - 0.5;
                    vec4 one = textureLod(sprites, uv + offset * footprint, 0.0);
                    colour += one.rgb * one.a;
                    alpha += one.a;
                }
            tex = vec4(colour / max(alpha, 0.0001), alpha / float(taps.x * taps.y));
        } else {
            tex = texture(sprites, uv);
        }
        col.rgb *= tex.rgb;
        coverage = tex.a;
        if (vFade.y > 0.0) coverage *= smoothstep(0.0, vFade.y, min(vFade.x, 1.0 - vFade.x));
        if (vBox.x < 0.0) { // rounded corners
            vec2 q = abs(vLocal) + vBox.xy + vBox.z;
            coverage *= clamp(0.5 - (length(max(q, vec2(0.0))) + min(max(q.x, q.y), 0.0) - vBox.z), 0.0, 1.0);
        }
    } else if (vUv.x >= 1.5) {
        vec4 tex = texture(images, vUv - vec2(2.0, 0.0));
        col.rgb *= tex.rgb;
        coverage = tex.a;
    } else {
        coverage = texture(atlas, vUv).r;
    }
    if (coverage <= 0.0) discard;

    // (an sRGB target converts when writing: it wants linear colours)
    outColor = vec4(pc.srgbTarget > 0.5 ? pow(col.rgb, vec3(2.2)) : col.rgb, col.a * coverage);
}
