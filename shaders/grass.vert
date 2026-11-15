#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#define VERTEX_STAGE // keine Fragment-Funktionen aus tree.glsl
#include "common.glsl"
#include "shadow.glsl"
#include "mirrorclip.glsl"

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
layout(location = 6) flat out int vKind;    // GrassKind (src/renderer/GrassData.h)
layout(location = 7) flat out float vTuft;  // Zufallswert je Büschel (alle drei Sprites gleich: Blütenfarbe)
layout(location = 8) flat out vec3 vNormal; // Normale der Halmebene (eine Seite; grass.frag dreht sie zur Kamera)

// Ausdünnen mit der Entfernung (src/renderer/GrassData.h): inParams.x ist der feste Rang des Büschels. Er steht, solange
// grassKeep(Entfernung) über seinem Rang liegt, und schrumpft kurz davor auf 0 (kRankFade = kGrassRankFade) – so
// verschwinden einzelne Büschel nach und nach, nie alle an einer Linie.
const float kRankFade = 0.08;
const float kBendRadius = 0.8; // m: so weit um eine Figur weicht das Gras aus
const float kWidth = 0.9;   // m bei Größe 1
const float kHeight = 0.5;  // m bei Größe 1

// Je Art (GrassKind: kurz, mittel, hoch, Blumen): Faktor auf Höhe und Breite
const float kKindHeight[4] = float[4](0.55, 1.0, 1.8, 1.15);
const float kKindWidth[4] = float[4](1.1, 1.0, 0.75, 0.9);

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    int sprite = gl_VertexIndex / 6; // 3 Sprites pro Büschel, je 60° gedreht
    vec2 c = kCorners[gl_VertexIndex % 6];

    // Art und Farbvariation teilen sich ein Byte (GrassInstance::tint)
    int packed = int(inParams.w * 255.0 + 0.5);
    int kind = packed >> 6;
    float tint = float(packed & 63) / 63.0;

    float keep = grassKeep(distance(inPosition, scene.cameraPosTime.xyz));
    float rank = inParams.x * (1.0 - kRankFade);
    // Die übrigen etwas größer (bis 1,4fach, wo kaum noch welche stehen): die Fläche bleibt grasig, statt schütter
    float scale = mix(0.6, 1.4, inParams.y) * clamp((keep - rank) / kRankFade, 0.0, 1.0) * (1.0 + 0.4 * (1.0 - keep));
    float tuftHash = fract(sin(dot(inPosition.xz, vec2(27.17, 63.41))) * 9831.7);
    float height = kHeight * scale * kKindHeight[kind];

    // Drehung aus Rang und Ort: der Rang allein hieße, dass in der Ferne nur ähnlich gedrehte Büschel übrig bleiben
    float angle = fract(inParams.x * 17.0 + tuftHash) * 6.2831853 + float(sprite) * 1.0471976;
    vec3 across = vec3(cos(angle), 0.0, sin(angle));
    vec3 side = vec3(-across.z, 0.0, across.x); // senkrecht zur Ebene
    vec3 p = inPosition + across * ((c.x - 0.5) * kWidth * scale * kKindWidth[kind]) + vec3(0.0, c.y * height, 0.0);

    // Gegen den Pappkarten-Eindruck: jede Ebene kippt oben ein Stück zur Seite (zufällig nach vorn oder hinten), so
    // spreizt sich der Büschel zu einem Kelch statt drei senkrechter Scheiben. Etwa jeder dritte Büschel neigt sich
    // zudem als Ganzes in eine Richtung (vom Wind niedergedrückt, zur Sonne gewachsen)
    float spriteHash = fract(tuftHash * 7.13 + float(sprite) * 0.618);
    p += side * ((spriteHash - 0.5) * 0.7 * c.y * height);
    float leanAmount = smoothstep(0.62, 1.0, tuftHash) * 0.45; // Halmhöhen
    float leanAngle = fract(tuftHash * 13.7) * 6.2831853;
    p.xz += vec2(cos(leanAngle), sin(leanAngle)) * (leanAmount * c.y * c.y * height);
    vNormal = normalize(side + vec3(0.0, -(spriteHash - 0.5) * 0.7, 0.0)); // Kippung grob mitgenommen

    // Figuren drücken das Gras zur Seite (effects/GrassTrail): von jedem Punkt weg, unter den Füßen ganz flach, in
    // ihrer Spur richtet es sich nach und nach wieder auf. Nur Büschel im Rechteck um alle Punkte rechnen das.
    float press = 0.0;
    vec2 pushDir = vec2(0.0);
    vec4 area = light.grassBendArea;
    if (all(greaterThan(inPosition.xz, area.xy - kBendRadius)) && all(lessThan(inPosition.xz, area.zw + kBendRadius))) {
        for (int i = 0; i < 64; ++i) {
            vec4 b = light.grassBenders[i];
            if (b.w <= 0.0) break; // dahinter nur unbenutzte
            vec2 d = inPosition.xz - b.xz;
            float r = length(d);
            if (r > kBendRadius || abs(inPosition.y - b.y) > 1.5) continue;
            float f = b.w * (1.0 - smoothstep(0.2, kBendRadius, r));
            pushDir += (r > 0.01 ? d / r : across.xz) * f;
            press = max(press, f);
        }
    }
    if (press > 0.0) {
        // Halm kippt als Ganzes (nicht nur die Spitze) und wird dabei niedriger
        p.xz += normalize(pushDir + vec2(1e-5)) * (press * height * (0.6 * c.y + 0.5 * c.y * c.y));
        p.y -= 0.6 * press * press * c.y * height;
    }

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
    float bend = windActive() * (1.0 - press) * min(local * 0.55 + sway * (0.08 + 0.3 * local) + flutter * 0.1 * local * local, 1.1);
    float tip = c.y * c.y;
    p.xz += dir * (bend * tip * height);
    p.y -= 0.45 * bend * bend * c.y * height; // geneigt wird der Halm niedriger (etwa gleich lang)

    vWorld = p;
    vUV = c;
    // Gleiche Farbe wie der Boden darunter; kurzes Gras etwas trockener, hohe Horste graugrün (wie Schwingel und
    // Rasenschmiele, die in Wiesen als dichte, bläulich-graue Horste stehen)
    vec3 albedo = grassAlbedo(inPosition.xz) * mix(0.8, 1.2, tint);
    if (kind == 0) albedo = mix(albedo, vec3(0.20, 0.20, 0.07), 0.2);
    if (kind == 2) albedo = mix(albedo, vec3(0.085, 0.15, 0.085), 0.45);
    // Farbton je Büschel, dezent: gelblich, dunkles Waldgrün oder entsättigt (sonst eine einzige grüne Masse)
    float hue = fract(tuftHash * 31.3);
    vec3 shifted = hue < 0.33 ? vec3(0.21, 0.20, 0.07) : hue < 0.66 ? vec3(0.045, 0.10, 0.045)
                                                       : vec3(dot(albedo, vec3(0.3, 0.59, 0.11)));
    albedo = mix(albedo, shifted, 0.12 + 0.2 * fract(tuftHash * 5.7));
    // Im Schatten der Kronen wächst es dunkler und blaugrüner
    albedo = mix(albedo, albedo * vec3(0.7, 0.85, 0.8), smoothstep(0.9, 0.5, inParams.z));
    vAlbedo = albedo;
    vKind = kind;
    vTuft = fract(sin(dot(inPosition.xz, vec2(39.346, 11.135))) * 24634.6345);
    vSeed = fract(sin(dot(inPosition.xz, vec2(12.9898, 78.233))) * 43758.5453) * 100.0 + float(sprite) * 7.0;
    vOcclusion = inParams.z;
    vSun = kSunShadows && scale > 0.0 ? sunVisibility(p, vec3(0.0, 1.0, 0.0), 0.05) : 1.0;
    mirrorClip(p);
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
