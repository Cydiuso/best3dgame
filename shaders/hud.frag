#version 450

layout(push_constant) uniform PC {
    vec2  screen;
    float srgbTarget;
    float pad;
} pc;

// Schrift-Atlas: Abdeckung 0..1 (siehe Font.h); Bild-Atlas: Farbbilder (RGBA, sRGB-kodiert, Overlay::image)
layout(set = 0, binding = 0) uniform sampler2D atlas;
layout(set = 0, binding = 1) uniform sampler2D images;

layout(location = 0) in vec2 vUv;
layout(location = 1) flat in vec4 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    // u ab 2: aus dem Bild-Atlas (Overlay::image verschiebt die Koordinaten um 2), Farbe = Bild mal Tönung
    vec4 col = vColor;
    float coverage;
    if (vUv.x >= 1.5) {
        vec4 tex = texture(images, vUv - vec2(2.0, 0.0));
        col.rgb *= tex.rgb;
        coverage = tex.a;
    } else {
        coverage = texture(atlas, vUv).r;
    }
    if (coverage <= 0.0) discard;

    if (pc.srgbTarget > 0.5) col.rgb = pow(col.rgb, vec3(2.2)); // Hardware wandelt beim Schreiben zurück
    outColor = vec4(col.rgb, col.a * coverage);
}
