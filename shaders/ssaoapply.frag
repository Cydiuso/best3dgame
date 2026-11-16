#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Legt die Umgebungsverdeckung (AmbientOcclusion) auf das Undurchsichtige – im zweiten Durchgang vor Wasser, Wolken
// und Teilchen, die sie so nicht abbekommen. Gemischt wird multiplizierend (vormultipliziert: Farbe 0, Alpha =
// 1 - Verdeckung -> Ziel * Verdeckung). Das kleine Bild wird tiefenrichtig vergrößert (wie die Wolken). Wo die Sonne
// voll scheint, etwas schwächer: Verdeckung betrifft das Licht von Himmel und Umgebung, nicht die direkte Sonne.
// Set 2: 0 = geglättete Verdeckung (r, g = Abstand), 1 = Tiefe der Szenenkopie, 2 = Farbe der Szenenkopie
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 2, binding = 0) uniform sampler2D uOcclusion;
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 2) uniform sampler2D uSceneColor;

const float kStrength = 0.6; // Gras und Laub bilden überall kleine Ecken: stärker dunkelte es den ganzen Wald ab

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    if (depth <= 0.0) discard; // Himmel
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
    if (light.debug.y > 0.5 && light.debug.y < 1.5) { // Ansicht "nur Umgebungsverdeckung"
        outColor = vec4(vec3(ao), 1.0);
        return;
    }
    outColor = vec4(0.0, 0.0, 0.0, 1.0 - ao);
}
