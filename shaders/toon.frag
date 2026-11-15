#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

// Cel-Shading für Figuren im Anime-Stil (src/models/SproutModel.cpp). Material im Rotkanal wie bei character.frag:
// rot = Grundfarbe + 2 * Material. Im Licht erscheint die Grundfarbe so, wie sie gemalt ist (Farben aus der Vorlage),
// im Schatten eine zweite, getönte Stufe – mit schmalem, weichem Übergang statt eines Verlaufs. Die Helligkeit folgt
// der Tageszeit nur grob (Belichtung), damit die Farben am Tag genau stimmen.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;

layout(location = 0) out vec4 outColor;

const int kToonCloth = 0;
const int kToonSkin = 1;
const int kToonHair = 2;
const int kToonFlat = 3;    // aufgemalt, unbeleuchtet: Augen, Wimpern, Mund, Wangenröte
const int kToonOutline = 4; // Umriss-Hülle (toon.vert)
const int kToonGloss = 5;   // glänzend mit hartem Lichtpunkt: Gürtelschnalle

float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }

void main() {
    int material = int(floor(vColor.r * 0.5));
    vec3 albedo = vec3(vColor.r - 2.0 * float(material), vColor.g, vColor.b);

    // Belichtung: am Tag 1 (Farben wie gemalt), abends wärmer, nachts dunkel und kühl
    vec3 sun = kSunColor;
    float sunLevel = luma(sun);
    vec3 tint = mix(vec3(1.0), sun / max(sunLevel, 1e-3), 0.25);
    float exposure = clamp(0.18 + sunLevel * 1.05 + luma(light.ambientSky.rgb) * 0.35, 0.18, 1.0);
    vec3 skyTint = mix(vec3(1.0), light.ambientSky.rgb / max(luma(light.ambientSky.rgb), 1e-3), 0.18);

    if (material == kToonOutline || material == kToonFlat) {
        outColor = vec4(applyFog(albedo * exposure * mix(vec3(1.0), tint, 0.5), vWorld), 1.0);
        return;
    }

    vec3 n = normalize(vNormal);
    vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
    if (dot(n, v) < 0.0) n = -n;
    vec3 l = scene.sunDir.xyz;
    float ndl = dot(n, l);

    // Schattengrenze: Haut etwas länger im Licht (Gesichter nicht zu dunkel), Haare etwas früher im Schatten
    float bias = material == kToonSkin ? 0.22 : material == kToonHair ? 0.0 : 0.08;
    float lit = smoothstep(-0.03, 0.03, ndl + bias);
    // Geworfene Schatten (Haare aufs Gesicht, Ärmel auf den Arm, Bäume): ebenfalls als harte Stufe
    lit *= smoothstep(0.35, 0.65, sunVisibility(vWorld, n, 0.04));

    // Schattenfarben: Haut warm-rosa, Haare und Stoff kühler und etwas satter (wie gemalte Schattentöne)
    vec3 shade = material == kToonSkin ? vec3(0.90, 0.72, 0.70)
               : material == kToonHair ? vec3(0.62, 0.56, 0.62)
                                       : vec3(0.66, 0.64, 0.74);
    vec3 color = albedo * mix(shade * skyTint, tint, lit) * exposure;

    // Haare: schmaler Glanzring (stilisiert), nur im Licht
    vec3 h = normalize(l + v);
    if (material == kToonHair) color += albedo * 0.35 * smoothstep(0.93, 0.96, dot(n, h)) * lit * exposure;
    if (material == kToonGloss) color += vec3(0.8) * smoothstep(0.96, 0.98, dot(n, h)) * lit * exposure;

    // Feines Randlicht auf der Lichtseite: trennt die Figur vom Hintergrund
    float ndv = max(dot(n, v), 0.0);
    color += albedo * 0.18 * smoothstep(0.65, 0.8, 1.0 - ndv) * lit * exposure;

    outColor = vec4(applyFog(color, vWorld), 1.0);
}
