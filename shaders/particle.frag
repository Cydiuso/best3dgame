#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "particle.glsl"

// Form der Teilchen (particle.vert). Ausgabe mit vormultipliziertem Alpha: rgb = Farbe * Deckkraft, a = Deckkraft.
// Leuchtkäfer geben a = 0 aus und addieren nur Licht.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vColor;
layout(location = 2) in float vAlpha;
layout(location = 3) flat in int vKind;
layout(location = 4) flat in float vPhase;
layout(location = 5) flat in float vSeed;
layout(location = 6) in float vFog;

layout(location = 0) out vec4 outColor;

// Tiefe des undurchsichtigen Bildes (SceneCopy, wie beim Wasser); gültig, wenn scene.sunDir.w = 1
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;

// Wert aus dem Tiefenpuffer -> Abstand entlang der Blickachse (m); wie in water.frag
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n); // Reversed-Z
}

// "Soft Particles": 0 dort, wo hinter dem Nebel direkt etwas steht (Boden, Stamm, Wasser), bis 1 ab 2,5 m Abstand.
// So schneidet die flache Schwade nicht mit harter Kante in die Welt, sondern wird dort dünner – wie echter Dunst.
float softEdge() {
    if (scene.sunDir.w < 0.5) return 1.0;
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uSceneDepth, 0));
    float behind = viewDepth(textureLod(uSceneDepth, uv, 0.0).r) - viewDepth(gl_FragCoord.z);
    return smoothstep(0.0, 2.5, behind);
}

// Abdeckung mit einem Pixel weicher Kante (dist > 0 = innen)
float cover(float dist) {
    return clamp(dist / max(fwidth(dist), 1e-4) + 0.5, 0.0, 1.0);
}

// Nebelschwade (ein Bausch): sehr weicher runder Fleck; Rauschen verändert nur die Dichte (keine Löcher, keine
// Kanten), wabert langsam. Unten ausgeblendet, dazu weich, wo er die Welt berührt (softEdge)
float fogShape(vec2 uv) {
    float t = scene.cameraPosTime.w;
    vec2 p = uv * vec2(1.8, 1.0);
    // zwei Lagen Wertrauschen statt fbm (4 Lagen): Nebel deckt viele Pixel, jede Lage kostet dort spürbar
    vec2 o = vec2(vSeed * 37.0 + t * 0.03, vSeed * 11.0 - t * 0.02);
    float n = latticeNoise(p * 1.3 + o) * 0.65 + latticeNoise(p * 2.9 - o * 1.7 + 5.0) * 0.35;
    float r2 = dot(uv, uv);
    float blob = max(1.0 - r2, 0.0);
    blob *= blob; // fällt zum Rand hin sanft ab
    return blob * mix(0.25, 1.0, smoothstep(0.2, 0.8, n)) * smoothstep(-1.0, -0.2, uv.y);
}

// Blatt: spitzes Oval längs y mit Mittelrippe; shade < 1 an der Rippe
float leafShape(vec2 uv, out float shade) {
    float t = clamp(uv.y, -1.0, 1.0);
    float w = 0.48 * sqrt(max(1.0 - t * t, 0.0)) * (1.0 - 0.25 * t);
    shade = mix(0.82, 1.0, smoothstep(0.0, 0.06, abs(uv.x)));
    shade *= uv.x > 0.0 ? 1.0 : 0.88; // zwei Blatthälften leicht unterschiedlich hell
    float stem = cover(0.03 - abs(uv.x)) * step(uv.y, -0.8) * step(-1.0, uv.y);
    return max(cover(min(w - abs(uv.x), 0.92 - abs(uv.y))), stem);
}

// Vogel von unten/der Seite: Körper längs y, Flügel quer (x), die mit der Phase auf und ab schlagen
float birdShape(vec2 uv) {
    float flap = sin(vPhase * 6.2831853);
    float ax = abs(uv.x);
    // Mittellinie des Flügels: an der Wurzel am Körper, außen je nach Schlag höher oder tiefer, leicht gebogen
    float wingY = flap * ax * 0.55 - 0.18 * ax * ax + 0.05;
    float thickness = mix(0.17, 0.03, ax);
    float wing = cover(min(thickness - abs(uv.y - wingY), 0.98 - ax));
    float body = cover(1.0 - length(vec2(uv.x / 0.12, (uv.y - 0.05) / 0.42)));
    float tail = cover(min(0.1 + (-uv.y - 0.35) * 0.3 - ax, min(-uv.y - 0.3, 0.7 + uv.y)));
    return max(max(wing, body), tail);
}

// Schmetterling: zwei Flügelpaare (das Klappen macht particle.vert), Körper als Strich
float butterflyShape(vec2 uv, out float pattern) {
    vec2 a = vec2(abs(uv.x), uv.y);
    float upper = 1.0 - length((a - vec2(0.5, 0.25)) / vec2(0.5, 0.55));
    float lower = 1.0 - length((a - vec2(0.38, -0.4)) / vec2(0.36, 0.4));
    float wings = max(upper, lower);
    // dunkler Rand und ein Fleck auf dem Vorderflügel
    pattern = mix(0.45, 1.0, smoothstep(0.0, 0.18, wings)) * (1.0 - 0.5 * smoothstep(0.16, 0.08, length(a - vec2(0.55, 0.35))));
    float body = 1.0 - length(vec2(uv.x / 0.07, uv.y / 0.6));
    if (body > wings) pattern = 0.25;
    return cover(max(wings, body));
}

void main() {
    vec2 uv = vUV;
    float a = 0.0;
    vec3 col = vColor;

    if (vKind == kFog) {
        a = fogShape(uv) * softEdge();
        // oben etwas heller (Licht von oben), unten im eigenen Schatten – schwach: überlappende Bäusche sollen fast
        // gleich hell sein, sonst springt das Bild, wenn ihre Zeichenreihenfolge wechselt
        col *= mix(0.92, 1.06, uv.y * 0.5 + 0.5);
        outColor = vec4(grade(mix(col, scene.fogColor.rgb, vFog)) * a * vAlpha, a * vAlpha);
        return;
    }
    if (vKind == kFirefly) {
        // heller Kern, weicher Hof; reines Licht (Alpha 0), ohne Farbabstimmung – es leuchtet ja selbst
        float r2 = dot(uv, uv);
        float glow = exp(-r2 * 40.0) * 1.6 + exp(-r2 * 5.0) * 0.28;
        glow *= smoothstep(1.0, 0.7, sqrt(r2));
        outColor = vec4(col * glow * vAlpha * (1.0 - vFog), 0.0);
        return;
    }
    if (vKind == kFlame) {
        // Flammenzunge: unten rund und breit, oben spitz; die Spitze züngelt (phase). Innen heller, gelblich weißer
        // Kern, außen tiefes Orange. Leuchtet (addiert), deckt aber etwas, damit sie auch am Tag zu sehen ist
        float t = uv.y * 0.5 + 0.5; // 0 unten .. 1 Spitze
        float x = uv.x - sin(t * 5.0 + vPhase * 6.2831853) * 0.18 * t;
        float halfWidth = 0.6 * pow(1.0 - t, 0.75) * smoothstep(0.0, 0.3, t);
        float body = clamp(1.0 - abs(x) / max(halfWidth, 1e-3), 0.0, 1.0);
        float glow = smoothstep(0.0, 0.45, body) * (1.0 - 0.5 * t);
        vec3 fire = mix(vec3(0.9, 0.18, 0.02), vec3(1.0, 0.62, 0.16), smoothstep(0.2, 0.7, body));
        fire = mix(fire, vec3(1.0, 0.9, 0.62), smoothstep(0.75, 1.0, body) * (1.0 - t));
        float a = glow * vAlpha;
        if (a < 0.003) discard;
        // Ohne Farbabstimmung (leuchtet selbst, wie die Leuchtkäfer – nachts sonst blass). Darf über 1 gehen: das
        // HDR-Bild behält es, Bloom lässt den Kern glühen, die Schulter (post.frag) begrenzt
        outColor = vec4(fire * col * glow * 1.6 * vAlpha * (1.0 - vFog), a * 0.35 * (1.0 - vFog));
        return;
    }
    if (vKind == kLeaf || vKind == kLeafGround) {
        float shade;
        a = leafShape(uv, shade);
        col *= shade;
    } else if (vKind == kBird) {
        a = birdShape(uv);
    } else if (vKind == kGnat) {
        a = smoothstep(1.0, 0.3, length(uv));
    } else if (vKind == kButterfly) {
        float pattern;
        a = butterflyShape(uv, pattern);
        col *= pattern;
    } else if (vKind == kBeetle) {
        // ovaler, glänzender Panzer mit Naht, kleiner Kopf vorn
        float shell = 1.0 - length(vec2(uv.x / 0.55, (uv.y + 0.1) / 0.8));
        float head = 1.0 - length(vec2(uv.x / 0.3, (uv.y - 0.75) / 0.22));
        a = cover(max(shell, head));
        col *= mix(0.6, 1.3, smoothstep(0.0, 0.5, shell)) * (abs(uv.x) < 0.03 && shell > 0.0 ? 0.5 : 1.0);
    }
    a *= vAlpha;
    if (a < 0.003) discard;
    // Entfernungsnebel (im Vertex-Shader berechnet) und Farbabstimmung wie bei allem anderen
    outColor = vec4(grade(mix(col, scene.fogColor.rgb, vFog)) * a, a);
}
