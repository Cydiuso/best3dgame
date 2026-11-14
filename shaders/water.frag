#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // r = Wassertiefe 0 (Ufer) .. 1 (tief)

layout(location = 0) out vec4 outColor;

// Kopie des undurchsichtigen Bildes (src/renderer/SceneCopy.h): Farbe ist schon fertig (Nebel, Abstimmung),
// Tiefe ist der Wert aus dem Tiefenpuffer (0 = Nahebene, 1 = Fernebene/Himmel)
layout(set = 1, binding = 0) uniform sampler2D uSceneColor;
layout(set = 1, binding = 1) uniform sampler2D uSceneDepth;
// Reflection Probe (src/renderer/ReflectionProbe.h): Rundumbild aus einem Punkt über der Teichmitte – überall dort
// gespiegelt, wo die Spiegelung im Bildraum nichts findet (verdeckt, außerhalb des Bildes)
layout(set = 1, binding = 2) uniform samplerCube uProbe;
layout(set = 1, binding = 3) uniform ProbeData {
    vec4 centerRadius; // xyz = Aufnahmepunkt, w = Radius der Kugel für die Parallaxe (m)
} uProbeData;

// Farbe aus der Probe für einen Strahl, der bei origin startet. Die Probe sieht alles vom Aufnahmepunkt aus –
// würde man einfach in Richtung dir nachschlagen, säßen Uferbäume an der falschen Stelle. Daher: so tun, als
// läge die Umgebung auf einer Kugel um den Aufnahmepunkt, den Strahl mit ihr schneiden und vom Aufnahmepunkt
// aus zu diesem Schnittpunkt schauen ("Parallaxenkorrektur").
vec3 probeColor(vec3 origin, vec3 dir) {
    vec3 center = uProbeData.centerRadius.xyz;
    float radius = uProbeData.centerRadius.w;
    vec3 fromCenter = origin - center;
    // |fromCenter + dir * t| = radius; origin liegt innerhalb, also gilt die positive Lösung
    float b = dot(fromCenter, dir);
    float c = dot(fromCenter, fromCenter) - radius * radius;
    float t = -b + sqrt(max(b * b - c, 0.0));
    return textureLod(uProbe, fromCenter + dir * t, 0.0).rgb;
}

// Wert aus dem Tiefenpuffer -> Abstand entlang der Blickachse (m); passt zu perspectiveVk in src/math/Math.h
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (f - d * (f - n));
}

// Spiegelung im Bildraum: folgt dem gespiegelten Strahl durch die Welt, projiziert jeden Punkt ins Bild und
// prüft, ob er hinter dem dort Gezeichneten liegt. ripple verschiebt die Stelle, an der das Bild gelesen wird
// (Wellen, in Bildanteilen). Liefert die gespiegelte Farbe, in .a die Sicherheit 0..1 (0 = nichts getroffen oder
// Strahl verlässt das Bild -> Probe nehmen).
vec4 traceReflection(vec3 origin, vec3 dir, vec2 ripple) {
    const int   kSteps = 28;
    const float kFirstStep = 0.25; // m
    const float kGrowth = 1.16;    // Schritte werden länger: nah fein, fern grob (bis ~60 m)
    // Der gespiegelte Strahl läuft vom Betrachter weg: alles, was näher an der Kamera liegt als der Wasserpunkt
    // selbst (Laub, Stämme im Vordergrund), kann er nie treffen – solche Pixel zählen nicht als Treffer
    const float originDepth = (scene.viewProj * vec4(origin, 1.0)).w;
    float t = 0.0, stepLen = kFirstStep;
    float prevT = 0.0, prevDepth = originDepth;
    for (int i = 0; i < kSteps; ++i) {
        prevT = t;
        t += stepLen;
        stepLen *= kGrowth;
        vec4 clip = scene.viewProj * vec4(origin + dir * t, 1.0);
        if (clip.w <= scene.fogColor.a) break;
        vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float surface = viewDepth(textureLod(uSceneDepth, uv, 0.0).r);
        float behind = clip.w - surface;
        // Nur ein Treffer, wenn der Strahl in diesem Schritt hinter die Oberfläche gewandert ist (höchstens um
        // seinen eigenen Tiefenzuwachs) – sonst läuft er hinter einem Gegenstand vorbei, dessen Rückseite das
        // Bild nicht kennt
        float thickness = max(clip.w - prevDepth, 0.0) * 1.5 + 0.3;
        prevDepth = clip.w;
        if (behind <= 0.0 || behind > thickness || surface < originDepth - 0.5) continue;

        // Genauer eingrenzen: Halbierung zwischen letztem Punkt davor und diesem dahinter. Vordergrund zählt auch
        // hier nicht als Fläche, sonst landet die Suche an Blatträndern vor dem Wasser.
        float lo = prevT, hi = t;
        for (int k = 0; k < 5; ++k) {
            float mid = 0.5 * (lo + hi);
            vec4 c = scene.viewProj * vec4(origin + dir * mid, 1.0);
            vec2 u = c.xy / c.w * 0.5 + 0.5;
            float d = viewDepth(textureLod(uSceneDepth, u, 0.0).r);
            if (c.w > d && d >= originDepth - 0.5) hi = mid; else lo = mid;
        }
        clip = scene.viewProj * vec4(origin + dir * hi, 1.0);
        uv = clip.xy / clip.w * 0.5 + 0.5;
        if (viewDepth(textureLod(uSceneDepth, uv, 0.0).r) < originDepth - 0.5) continue; // doch Vordergrund
        // Wellen verschieben die Leseposition – aber nicht auf etwas im Vordergrund (sonst Säume aus Laub)
        vec2 rippled = clamp(uv + ripple, 0.0, 1.0);
        if (viewDepth(textureLod(uSceneDepth, rippled, 0.0).r) > originDepth) uv = rippled;
        // Zum Bildrand hin und bei den letzten (weitesten) Schritten weich in die Probe übergehen, damit keine
        // Kante sichtbar wird
        vec2 edge = min(uv, 1.0 - uv);
        float confidence = smoothstep(0.0, 0.06, min(edge.x, edge.y))
                         * (1.0 - smoothstep(0.75, 1.0, float(i) / float(kSteps)));
        return vec4(textureLod(uSceneColor, uv, 0.0).rgb, confidence);
    }
    return vec4(0.0);
}

// Animierte Wellenhöhe aus mehreren wandernden Rauschschichten
float waveHeight(vec2 p, float t) {
    return valueNoise(p * 0.9 + vec2(t * 0.35, t * 0.22)) * 0.6
         + valueNoise(p * 2.3 - vec2(t * 0.28, -t * 0.40)) * 0.3
         + valueNoise(p * 5.1 + vec2(-t * 0.50, t * 0.30)) * 0.1;
}

void main() {
    float t = scene.cameraPosTime.w;
    vec2 p = vWorld.xz;

    // Normale aus dem Gefälle der Wellen
    const float e = 0.05;
    float h0 = waveHeight(p, t);
    float hx = waveHeight(p + vec2(e, 0.0), t);
    float hz = waveHeight(p + vec2(0.0, e), t);
    vec3 n = normalize(vec3(-(hx - h0) / e * 0.25, 1.0, -(hz - h0) / e * 0.25));

    vec3 toCamera = scene.cameraPosTime.xyz - vWorld;
    vec3 v = normalize(toCamera);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // Flach am Rand grünlich-trüb, in der Mitte dunkel
    float depth = vColor.r;
    vec3 body = mix(vec3(0.07, 0.14, 0.08), vec3(0.015, 0.05, 0.05), depth);

    // Spiegelung, stärker bei flachem Blickwinkel (Fresnel). Der Strahl wird an der glatten Fläche gespiegelt –
    // mit der Wellennormale würden benachbarte Pixel ganz verschiedene Stellen treffen und das Ufer zerfasern.
    // Die Wellen verschieben danach nur leicht, wo im Bild gelesen wird (fern weniger als nah).
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(n, v), 0.0), 5.0);
    vec3 traceDir = reflect(-v, vec3(0.0, 1.0, 0.0));
    vec2 ripple = vec2(n.x, n.z) * 0.6 / max(length(toCamera), 1.0);
    vec4 hit = traceReflection(vWorld, traceDir, ripple);

    // Probe und Szenenkopie sind schon fertige Farben (Nebel, Abstimmung) – wo SSR nichts findet, die Probe
    // Für die Probe dieselbe ruhige Spiegelung wie bei SSR (nur ein Viertel der Welle) – sonst zerfasert sie und
    // passt am Übergang nicht zum SSR-Bild
    vec3 probeDir = reflect(-v, normalize(mix(vec3(0.0, 1.0, 0.0), n, 0.25)));
    probeDir.y = abs(probeDir.y);
    vec3 reflection = mix(probeColor(vWorld, probeDir), hit.rgb, hit.a);
    vec3 col = mix(finalColor(body, vWorld), reflection, fresnel);

    // Sonnenglitzern (nur wo der Himmel gespiegelt wird – nicht in Bäumen am Ufer)
    vec3 glint = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 400.0) * 4.0
               * sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05);
    col += grade(glint) * (1.0 - hit.a);

    float alpha = clamp(mix(0.45, 0.92, depth) + fresnel, 0.0, 1.0);
    outColor = vec4(col, alpha);
}
