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

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    // Overlay offsets u by 2 for images, 4 for sprites and 6 for pixel art.
    vec2 footprint = fwidth(vUv);
    vec4 col = vColor;
    float coverage;
    if (vUv.x >= 3.5) {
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
        vec4 tex = texture(sprites, uv);
        col.rgb *= tex.rgb;
        coverage = tex.a;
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
