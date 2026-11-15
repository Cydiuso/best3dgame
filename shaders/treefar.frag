#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Umriss eines fernen Baums (treefar.vert): Nadelbaum spitz und gezackt, Laubbaum mit runder Krone. Nur wenige
// Pixel groß – einfache, ruhige Formen, die Seite zur Sonne heller.
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vSpecies;
layout(location = 2) in vec3 vLight;
layout(location = 3) flat in vec3 vAlbedo;
layout(location = 4) in float vFog;
layout(location = 5) in float vFade;
layout(location = 6) in float vSunSide;
layout(location = 7) in vec3 vTransmit;
layout(location = 8) in vec3 vFogColor;

layout(location = 0) out vec4 outColor;

void main() {
    // Einblenden mit festem Rastermuster (wie die Detailstufen der echten Bäume): kein Durchscheinen nötig
    if (hash12(gl_FragCoord.xy) > vFade) discard;

    float x = vUV.x, y = vUV.y;
    bool trunk = abs(x) < 0.07 && y < 0.3;
    bool crown;
    if (vSpecies >= 2) {
        // Nadelbaum: Kegel ab 15 % Höhe, Rand leicht gezackt (Astetagen)
        float w = (1.0 - y) * 0.95 * (0.86 + 0.14 * abs(sin(y * 31.0)));
        crown = y > 0.12 && abs(x) < w;
    } else {
        // Laubbaum: runde Krone über einem kurzen Stamm, Rand etwas wolkig
        vec2 q = vec2(x, (y - 0.62) / 0.4);
        float bump = 0.08 * sin(atan(q.y, q.x) * 5.0);
        crown = length(q) < 0.95 + bump;
    }
    if (!crown && !trunk) discard;

    vec3 albedo = crown ? vAlbedo : vec3(0.09, 0.07, 0.05);
    // Seite zur Sonne heller, unten dunkler (Eigenschatten der Krone)
    float shade = (0.75 + 0.25 * x * sign(vSunSide) * min(abs(vSunSide) * 2.0, 1.0)) * mix(0.75, 1.1, y);
    vec3 col = albedo * vLight * shade + (crown ? vTransmit : vec3(0.0));
    outColor = vec4(grade(mix(col, vFogColor, vFog)), 1.0);
}
