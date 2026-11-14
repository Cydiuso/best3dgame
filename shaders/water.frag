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

// Kopie des undurchsichtigen Bildes (src/renderer/lighting/SceneCopy.h): Farbe ist schon fertig (Nebel, Abstimmung),
// Tiefe ist der Wert aus dem Tiefenpuffer (0 = Nahebene, 1 = Fernebene/Himmel)
layout(set = 2, binding = 0) uniform sampler2D uSceneColor;
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;
// Reflection Probe (src/renderer/lighting/ReflectionProbe.h): Rundumbild aus einem Punkt über der Teichmitte – überall dort
// gespiegelt, wo die Spiegelung im Bildraum nichts findet (verdeckt, außerhalb des Bildes). Zu jeder Richtung
// kennt sie Farbe und Tiefe des dort Gezeichneten.
layout(set = 2, binding = 2) uniform samplerCube uProbe;
layout(set = 2, binding = 3) uniform ProbeData {
    vec4 centerRadius; // xyz = Aufnahmepunkt (m), w = Radius des Bereichs um den Teich (m)
    vec4 nearFar;      // x/y = Nah-/Fernebene der Würfelseiten (m), z = Stufe: 0 aus, 1 nur Probe, 2 SSR + Probe
} uProbeData;
layout(set = 2, binding = 4) uniform samplerCube uProbeDepth;

// Abstand (m) vom Aufnahmepunkt bis zur Fläche, die die Probe in Richtung d sieht (Himmel: sehr weit)
float probeDistance(vec3 d) {
    float z = textureLod(uProbeDepth, d, 0.0).r;
    if (z <= 0.0) return 1e6; // Reversed-Z: 0 = nichts getroffen (Himmel)
    float n = uProbeData.nearFar.x, f = uProbeData.nearFar.y;
    float alongAxis = n * f / (z * (f - n) + n); // Tiefe entlang der Blickachse der Würfelseite
    // Die Seite wird über die größte Komponente gewählt; Abstand entlang d ist entsprechend länger
    return alongAxis * length(d) / max(abs(d.x), max(abs(d.y), abs(d.z)));
}

// Spiegelung aus der Probe für einen Strahl, der bei origin startet. Die Probe sieht alles vom Aufnahmepunkt aus,
// der Strahl startet aber woanders – einfach in Richtung dir nachzuschlagen, setzte Bäume an die falsche Stelle.
// Daher wie bei SSR dem Strahl folgen: jeden Punkt vom Aufnahmepunkt aus betrachten und prüfen, ob er hinter dem
// liegt, was die Probe in dieser Richtung gesehen hat. Dann ist dort die gespiegelte Fläche.
vec3 probeReflection(vec3 origin, vec3 dir) {
    const int   kSteps = 32;
    const float kFirstStep = 0.3; // m
    const float kGrowth = 1.15;   // nah fein, fern grob (bis ~175 m)
    vec3 fromCenter = origin - uProbeData.centerRadius.xyz;
    float t = 0.0, stepLen = kFirstStep, prevT = 0.0;
    bool wasBehind = false;
    for (int i = 0; i < kSteps; ++i) {
        prevT = t;
        t += stepLen;
        stepLen *= kGrowth;
        vec3 p = fromCenter + dir * t;
        bool behind = length(p) > probeDistance(p);
        // Nur der Wechsel von "davor" zu "dahinter" ist ein Kandidat (solange der Strahl hinter etwas bleibt,
        // ist es dieselbe Stelle)
        bool candidate = behind && !wasBehind;
        wasBehind = behind;
        if (!candidate) continue;
        float lo = prevT, hi = t; // genauer eingrenzen (Halbierung)
        for (int k = 0; k < 6; ++k) {
            float mid = 0.5 * (lo + hi);
            vec3 q = fromCenter + dir * mid;
            if (length(q) > probeDistance(q)) hi = mid; else lo = mid;
        }
        // Echter Treffer nur, wenn der Strahl dort wirklich auf der Fläche liegt. Hinter einem Stamm (vom
        // Aufnahmepunkt aus gesehen) liegt ein Bereich, den die Probe nicht kennt – läuft der Strahl seitlich am
        // Stamm vorbei durch diesen "Schatten", springt die Tiefe dort, und das darf kein zweiter Stamm werden.
        vec3 q = fromCenter + dir * hi;
        float gap = length(q) - probeDistance(q);
        if (gap > 0.25 + 0.01 * length(q)) continue;
        return textureLod(uProbe, q, 0.0).rgb;
    }
    // Nichts getroffen: der Strahl fliegt in den Himmel oder zu sehr Fernem. Die Probe sieht in Richtung dir aber
    // evtl. etwas Nahes (einen Stamm, an dem der Strahl vorbeigelaufen ist) – das wäre ein verschobenes Doppelbild.
    // Nur verwenden, was weiter weg ist, als der Strahl gelaufen ist; sonst Himmel.
    if (probeDistance(dir) > t) return textureLod(uProbe, dir, 0.0).rgb;
    return grade(skyColor(dir));
}

// Wert aus dem Tiefenpuffer -> Abstand entlang der Blickachse (m); passt zu perspectiveVk in src/math/Math.h
// (Reversed-Z: 1 = Nahebene, 0 = Fernebene)
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

// Spiegelung im Bildraum: folgt dem gespiegelten Strahl durch die Welt, projiziert jeden Punkt ins Bild und
// prüft, ob er hinter dem dort Gezeichneten liegt. dir ist schon von den Wellen gekippt – derselbe Strahl wie für die
// Probe, damit beide Spiegelungen sich gleich bewegen. Liefert die gespiegelte Farbe, in .a die Sicherheit 0..1
// (0 = nichts getroffen oder Strahl verlässt das Bild -> Probe nehmen).
vec4 traceReflection(vec3 origin, vec3 dir) {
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
    // Die Eigenfarbe ist Licht aus dem Wasser: so hell wie das Licht ringsum (Mittag = 1, nachts deutlich dunkler)
    float lightLevel = dot(light.ambientSky.rgb, vec3(1.0 / 3.0)) / 0.383 * 0.7 + dot(kSunColor, vec3(1.0 / 3.0)) / 0.85 * 0.3;
    body *= lightLevel;

    // Spiegelung, stärker bei flachem Blickwinkel (Fresnel)
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(n, v), 0.0), 5.0);
    // Für SSR und Probe derselbe Strahl, gespiegelt an einer beruhigten Welle (ein Viertel) – mit der vollen
    // Welle träfen benachbarte Pixel ganz verschiedene Stellen und das Ufer zerfaserte
    vec3 waveDir = reflect(-v, normalize(mix(vec3(0.0, 1.0, 0.0), n, 0.25)));
    waveDir.y = abs(waveDir.y);
    // Stufe "hoch": SSR, sonst nur Probe bzw. (aus) nur Himmel – dann ist die Szenenkopie nicht aktuell
    float level = uProbeData.nearFar.z;
    vec4 hit = level > 1.5 ? traceReflection(vWorld, waveDir) : vec4(0.0);

    // Probe und Szenenkopie sind schon fertige Farben (Nebel, Abstimmung) – wo SSR nichts findet, die Probe
    vec3 surroundings = level > 0.5 ? probeReflection(vWorld, waveDir) : grade(skyColor(waveDir));
    vec3 reflection = hit.a >= 1.0 ? hit.rgb : mix(surroundings, hit.rgb, hit.a);
    vec3 col = mix(finalColor(body, vWorld), reflection, fresnel);

    // Sonnenglitzern (nur wo der Himmel gespiegelt wird – nicht in Bäumen am Ufer)
    vec3 glint = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 400.0) * 4.0
               * sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05);
    col += grade(glint) * (1.0 - hit.a);

    float alpha = clamp(mix(0.45, 0.92, depth) + fresnel, 0.0, 1.0);
    outColor = vec4(col, alpha);
}
