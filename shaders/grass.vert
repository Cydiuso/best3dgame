#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#define VERTEX_STAGE // keine Fragment-Funktionen aus tree.glsl
#include "common.glsl"
#include "shadow.glsl"

// Pro Instanz (GrassInstance in src/renderer/passes/GrassRenderer.h)
layout(location = 0) in vec3 inPosition; // Fußpunkt
layout(location = 1) in vec4 inParams;   // Drehung, Größe, Verdeckung, Farbvariation (je 0..1)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec2 vUV;          // x quer über das Sprite, y = Höhe (0 Boden .. 1 oben)
layout(location = 2) flat out vec3 vAlbedo;
layout(location = 3) flat out float vSeed;
layout(location = 4) flat out float vOcclusion;
// Mit Raytracing: Sonne an dieser Ecke (1 = frei). Je Ecke statt je Pixel: Gras überdeckt sich vielfach.
layout(location = 5) out float vSun;

// Büschel schrumpfen zum Rand des Zeichenbereichs hin, statt plötzlich zu verschwinden.
// kFadeEnd muss kleiner sein als GrassRenderer::kDrawDistance.
const float kFadeStart = 38.0;
const float kFadeEnd = 52.0;
const float kWidth = 0.9;   // m bei Größe 1
const float kHeight = 0.5;  // m bei Größe 1

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    int sprite = gl_VertexIndex / 6; // 3 Sprites pro Büschel, je 60° gedreht
    vec2 c = kCorners[gl_VertexIndex % 6];

    float dist = distance(inPosition.xz, scene.cameraPosTime.xz);
    float scale = mix(0.6, 1.4, inParams.y) * (1.0 - smoothstep(kFadeStart, kFadeEnd, dist));

    float angle = inParams.x * 6.2831853 + float(sprite) * 1.0471976;
    vec3 across = vec3(cos(angle), 0.0, sin(angle));
    vec3 p = inPosition + across * ((c.x - 0.5) * kWidth * scale) + vec3(0.0, c.y * kHeight * scale, 0.0);

    // Wind (common.glsl): Spitzen neigen sich in Windrichtung und schwingen, die Basis bleibt stehen. Je stärker es
    // weht, desto tiefer die Neigung und weiter das Schwingen; im starken Wind zittern die Halme zusätzlich schnell.
    // Böen ziehen als hellere, flach gedrückte Flecken über die Wiese. Frequenzen fest (sonst sprängen die Phasen,
    // wenn sich die Stärke ändert), nur die Ausschläge wachsen.
    float t = scene.cameraPosTime.w;
    vec2 dir = windDir(inPosition.xz);
    float local = windLocal(inPosition.xz);
    float sway = sin(t * 1.6 + inPosition.x * 0.35 + inPosition.z * 0.22) * 0.6
               + sin(t * 2.7 + inPosition.x * 0.9 - inPosition.z * 0.5) * 0.4;
    float flutter = sin(t * 8.5 + inParams.x * 40.0 + float(sprite) * 2.1 + dot(inPosition.xz, vec2(1.3, 0.7)));
    // Auslenkung der Spitze in Halmhöhen
    float bend = windActive() * min(local * 0.55 + sway * (0.08 + 0.3 * local) + flutter * 0.1 * local * local, 1.1);
    float tip = c.y * c.y;
    p.xz += dir * (bend * tip * kHeight * scale);
    p.y -= 0.45 * bend * bend * c.y * kHeight * scale; // geneigt wird der Halm niedriger (etwa gleich lang)

    vWorld = p;
    vUV = c;
    vAlbedo = grassAlbedo(inPosition.xz) * mix(0.8, 1.2, inParams.w); // gleiche Farbe wie der Boden darunter
    vSeed = fract(sin(dot(inPosition.xz, vec2(12.9898, 78.233))) * 43758.5453) * 100.0 + float(sprite) * 7.0;
    vOcclusion = inParams.z;
    vSun = kSunShadows && scale > 0.0 ? sunVisibility(p, vec3(0.0, 1.0, 0.0), 0.05) : 1.0;
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
