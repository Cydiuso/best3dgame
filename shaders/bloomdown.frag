#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Bloom, Verkleinern (PostProcess): halbiert die Quelle mit 13 Abtastungen (Jimenez, "Next Generation Post Processing
// in Call of Duty: Advanced Warfare", 2014) – weich und ohne das Flimmern eines einfachen 2x2-Mittels.
// post.a.xy = Größe eines Texels der Quelle (UV), post.a.z = 1: erste Stufe aus dem HDR-Bild
// post.b.x = Schwelle (lineare Helligkeit), post.b.y = Breite des weichen Übergangs darum
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSource;

// NaN/Unendlich (ein fehlerhafter Shader) zählt als schwarz – sonst wüchse ein Pixel zu einem riesigen Leuchtfleck
vec3 tap(float x, float y) {
    vec3 c = textureLod(uSource, vUV + vec2(x, y) * post.a.xy, 0.0).rgb;
    return any(isnan(c)) || any(isinf(c)) ? vec3(0.0) : c;
}

// Karis-Mittel: helle Einzelpixel (Sonnenglitzer auf dem Wasser, Funken) zählen weniger, sonst flackert der Schein,
// wenn sie von Pixel zu Pixel springen
float karis(vec3 c) { return 1.0 / (1.0 + luminance(c)); }

void main() {
    vec3 a = tap(-2, -2), b = tap(0, -2), c = tap(2, -2);
    vec3 d = tap(-1, -1), e = tap(1, -1);
    vec3 f = tap(-2, 0), g = tap(0, 0), h = tap(2, 0);
    vec3 i = tap(-1, 1), j = tap(1, 1);
    vec3 k = tap(-2, 2), l = tap(0, 2), m = tap(2, 2);
    // Fünf überlappende 2x2-Blöcke: der mittlere zählt halb, die vier Ecken je ein Achtel
    vec3 groups[5] = vec3[5]((d + e + i + j) * 0.25, (a + b + f + g) * 0.25, (b + c + g + h) * 0.25,
                             (f + g + k + l) * 0.25, (g + h + l + m) * 0.25);
    const float kWeights[5] = float[5](0.5, 0.125, 0.125, 0.125, 0.125);
    vec3 sum = vec3(0.0);
    float weights = 0.0;
    for (int n = 0; n < 5; ++n) {
        float w = kWeights[n] * (post.a.z > 0.5 ? karis(groups[n]) : 1.0);
        sum += groups[n] * w;
        weights += w;
    }
    vec3 color = sum / weights;
    if (post.a.z > 0.5) {
        // Nur was heller als die Schwelle ist, leuchtet über; weicher Übergang (quadratisch) statt harter Kante
        color = min(color, vec3(64.0)); // Schutz vor einzelnen extremen Werten
        float peak = max(max(color.r, color.g), color.b);
        float knee = post.b.y;
        float soft = clamp(peak - post.b.x + knee, 0.0, 2.0 * knee);
        soft = soft * soft / (4.0 * knee + 1e-5);
        color *= max(soft, peak - post.b.x) / max(peak, 1e-5);
    }
    outColor = vec4(color, 1.0);
}
