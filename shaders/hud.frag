#version 450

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
    // u from 2: from the image atlas (Overlay::image shifts the coordinates by 2), from 4: from the sprite atlas
    // (Overlay::sprite), from 6: the sprite atlas without filtering - every pixel of a pixel picture stays a sharp
    // square (Overlay::pixelSprite, a map in 2D); color = image times tint
    vec4 col = vColor;
    float coverage;
    if (vUv.x >= 5.5) {
        vec2 size = vec2(textureSize(sprites, 0));
        vec4 tex = texelFetch(sprites, ivec2(clamp((vUv - vec2(6.0, 0.0)) * size, vec2(0.0), size - 1.0)), 0);
        col.rgb *= tex.rgb;
        coverage = tex.a;
    } else if (vUv.x >= 3.5) {
        vec4 tex = texture(sprites, vUv - vec2(4.0, 0.0));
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

    if (pc.srgbTarget > 0.5) col.rgb = pow(col.rgb, vec3(2.2)); // the hardware converts back when writing
    outColor = vec4(col.rgb, col.a * coverage);
}
