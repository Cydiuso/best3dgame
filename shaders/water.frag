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

// Wert aus dem Tiefenpuffer -> Abstand entlang der Blickachse (m); passt zu perspectiveVk in src/math/Math.h
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (f - d * (f - n));
}

// Spiegelung im Bildraum: folgt dem gespiegelten Strahl durch die Welt, projiziert jeden Punkt ins Bild und
// prüft, ob er hinter dem dort Gezeichneten liegt. ripple verschiebt die Stelle, an der das Bild gelesen wird
// (Wellen, in Bildanteilen). Liefert die gespiegelte Farbe, in .a die Sicherheit 0..1 (0 = nichts getroffen oder
// Strahl verlässt das Bild -> Himmel nehmen).
vec4 traceReflection(vec3 origin, vec3 dir, vec2 ripple) {
    const int   kSteps = 28;
    const float kFirstStep = 0.25; // m
    const float kGrowth = 1.16;    // Schritte werden länger: nah fein, fern grob (bis ~60 m)
    float t = 0.0, stepLen = kFirstStep;
    float prevT = 0.0;
    for (int i = 0; i < kSteps; ++i) {
        prevT = t;
        t += stepLen;
        stepLen *= kGrowth;
        vec4 clip = scene.viewProj * vec4(origin + dir * t, 1.0);
        if (clip.w <= scene.fogColor.a) break;
        vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float behind = clip.w - viewDepth(textureLod(uSceneDepth, uv, 0.0).r);
        if (behind <= 0.0) continue; // Strahl noch vor allem, was dort zu sehen ist
        // Nur ein Treffer, wenn der Strahl knapp hinter der Oberfläche liegt – sonst läuft er hinter einem
        // Gegenstand im Vordergrund vorbei (dessen Rückseite kennt das Bild nicht)
        if (behind > max(0.4, stepLen * 1.5)) continue;

        // Genauer eingrenzen: Halbierung zwischen letztem Punkt davor und diesem dahinter
        float lo = prevT, hi = t;
        for (int k = 0; k < 5; ++k) {
            float mid = 0.5 * (lo + hi);
            vec4 c = scene.viewProj * vec4(origin + dir * mid, 1.0);
            vec2 u = c.xy / c.w * 0.5 + 0.5;
            if (c.w > viewDepth(textureLod(uSceneDepth, u, 0.0).r)) hi = mid; else lo = mid;
        }
        clip = scene.viewProj * vec4(origin + dir * hi, 1.0);
        uv = clamp(clip.xy / clip.w * 0.5 + 0.5 + ripple, 0.0, 1.0);
        // Zum Bildrand hin und bei den letzten (weitesten) Schritten weich in den Himmel übergehen, damit keine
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

    // Der Himmel wird hier noch durch Nebel und Abstimmung geschickt, die Szenenkopie hat beides schon hinter sich
    vec3 sky = finalColor(skyColor(r), vWorld);
    vec3 reflection = mix(sky, hit.rgb, hit.a);
    vec3 col = mix(finalColor(body, vWorld), reflection, fresnel);

    // Sonnenglitzern (nur wo der Himmel gespiegelt wird – nicht in Bäumen am Ufer)
    vec3 glint = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 400.0) * 4.0
               * sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05);
    col += grade(glint) * (1.0 - hit.a);

    float alpha = clamp(mix(0.45, 0.92, depth) + fresnel, 0.0, 1.0);
    outColor = vec4(col, alpha);
}
