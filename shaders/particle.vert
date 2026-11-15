#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#define VERTEX_STAGE
#include "common.glsl"
#include "shadow.glsl"
#include "particle.glsl"

// Teilchen der Atmosphäre: ein Viereck je Instanz (ParticleInstance in src/renderer/ParticleData.h)
layout(location = 0) in vec4 inPosSize;    // xyz = Mitte (m), w = halbe Kantenlänge (m)
layout(location = 1) in vec4 inColorAlpha; // rgb = Grundfarbe, a = Deckkraft
layout(location = 2) in vec4 inParams;     // x = Art, y = Winkel, z = Phase, w = Zufall

layout(location = 0) out vec2 vUV;          // -1..1 über das Viereck (x quer, y längs bzw. oben)
layout(location = 1) out vec3 vColor;       // beleuchtete Farbe
layout(location = 2) out float vAlpha;
layout(location = 3) flat out int vKind;
layout(location = 4) flat out float vPhase;
layout(location = 5) flat out float vSeed;
layout(location = 6) out float vFog;        // Anteil Entfernungsnebel

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void main() {
    int kind = int(inParams.x + 0.5);
    float angle = inParams.y, phase = inParams.z;
    vec3 center = inPosSize.xyz;
    float size = inPosSize.w;
    float alpha = inColorAlpha.a;
    vec2 c = kCorners[gl_VertexIndex];

    vec3 toCam = scene.cameraPosTime.xyz - center;
    float dist = length(toCam);
    vec3 forward = -toCam / max(dist, 1e-4);

    // Winzige Teilchen (Mücken, ferne Vögel, Leuchtkäfer) nie kleiner als etwa 1,5 Pixel: sonst flimmern sie oder
    // verschwinden. Statt dessen größer und entsprechend blasser (gleiche "Menge" Farbe).
    if (kind == kGnat || kind == kBird || kind == kFirefly) {
        float minSize = dist * 0.0011;
        if (size < minSize) {
            alpha *= (size / minSize) * (size / minSize);
            size = minSize;
        }
    }

    vec3 axisX, axisY;
    if (kind == kLeafGround || kind == kBeetle) {
        // flach am Boden, Längsachse in Richtung angle
        axisY = vec3(sin(angle), 0.0, cos(angle));
        axisX = vec3(axisY.z, 0.0, -axisY.x);
    } else {
        // zur Kamera gedreht
        vec3 right = abs(forward.y) > 0.98 ? vec3(1.0, 0.0, 0.0) : normalize(cross(forward, vec3(0.0, 1.0, 0.0)));
        vec3 up = cross(right, forward);
        if (kind == kBird || kind == kButterfly) {
            // Längsachse = Flugrichtung, wie sie im Bild erscheint (Flügel stehen quer dazu)
            vec3 dir = vec3(sin(angle), 0.0, cos(angle));
            vec2 d = vec2(dot(dir, right), dot(dir, up));
            d = length(d) > 0.05 ? normalize(d) : vec2(0.0, 1.0);
            axisY = right * d.x + up * d.y;
            axisX = right * d.y - up * d.x;
        } else {
            float ca = cos(angle), sa = sin(angle);
            axisX = right * ca + up * sa;
            axisY = -right * sa + up * ca;
        }
    }

    vec2 q = c;
    if (kind == kFog) q.x *= 1.8;                                  // Schwaden sind breit und flach
    if (kind == kLeaf) q.x *= max(abs(cos(phase * 6.2831853)), 0.15); // taumelt: kippt um die Längsachse
    if (kind == kButterfly) q.x *= mix(0.2, 1.0, abs(cos(phase * 6.2831853))); // Flügel klappen
    vec3 world = center + (axisX * q.x + axisY * q.y) * size;

    // Licht einmal je Teilchen (an der Mitte): Sonne mit Schatten, Himmel, bei Nebel etwas mehr Umlicht
    float sun = 1.0;
    if (kSunShadows && kind == kFog) {
        // Nebel: Mittel aus fünf weichen Abfragen über die Fläche des Bauschs (feste Weltrichtungen, damit es sich
        // beim Umsehen nicht ändert). Ein einzelner Punkt kippte den ganzen Bausch auf einmal hell/dunkel, sobald er
        // beim Treiben über eine Schattenkante kam – so wird er allmählich heller, wie Dunst, der in die Sonne zieht.
        float r = size * 0.5;
        sun = (sunVisibilitySoft(center, vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center + vec3(r, 0.0, 0.0), vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center - vec3(r, 0.0, 0.0), vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center + vec3(0.0, 0.0, r), vec3(0.0, 1.0, 0.0), 0.15)
             + sunVisibilitySoft(center - vec3(0.0, 0.0, r), vec3(0.0, 1.0, 0.0), 0.15)) * 0.2;
    } else if (kSunShadows) {
        sun = sunVisibility(center, vec3(0.0, 1.0, 0.0), 0.15);
    }
    vec3 base = inColorAlpha.rgb;
    vec3 lit;
    if (kind == kFog) {
        // Nebel streut: Farbe des Dunstes am Horizont, aufgehellt von Sonne und Himmel
        lit = scene.fogColor.rgb * 0.55 + light.ambientSky.rgb * 0.5 + kSunColor * 0.35 * sun;
        // Gegenlicht: blickt man Richtung Sonne, leuchtet der Dunst auf (Licht streut nach vorn)
        float towardSun = max(dot(forward, scene.sunDir.xyz), 0.0);
        lit += kSunColor * (pow(towardSun, 6.0) * 0.7) * sun;
        lit *= base;
    } else if (kind == kFirefly || kind == kFlame) {
        lit = base; // leuchtet selbst
    } else {
        lit = base * (ambientLight(vec3(0.0, 1.0, 0.0)) + kSunColor * 0.9 * sun);
    }
    // Fackeln beleuchten Nebel, Laub und Insekten von allen Seiten (dünn, streuen) – einmal je Teilchen
    if (kind != kFirefly && kind != kFlame) lit += base * pointLighting(center, vec3(0.0, 1.0, 0.0), 1.0, 1.0);

    vUV = c;
    vColor = lit;
    vAlpha = alpha;
    vKind = kind;
    vPhase = phase;
    vSeed = inParams.w;
    vFog = fogAmount(center); // wie applyFog in common.glsl
    gl_Position = scene.viewProj * vec4(world, 1.0);
}
