#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "waterwaves.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // r = Wassertiefe 0 (Ufer) .. 1 (tief), gb = Ort relativ zur Teichmitte (m)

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

    // Normale aus dem Gefälle: feines Kräuseln (immer etwas, bei Wind schwächer gegen die Windwellen) und Windwellen
    const float e = 0.05;
    float h0 = waveHeight(p, t);
    float hx = waveHeight(p + vec2(e, 0.0), t);
    float hz = waveHeight(p + vec2(0.0, e), t);
    // Windwellen (waterwaves.glsl): alle Züge, auch die kurzen, die das Gitter in water.vert nicht heben kann. p ist
    // schon verschoben; die Phasen aus der Lage vor dem Verschieben, wie im Vertex-Shader
    float local = windLocal(p);
    WaterWaves waves = waterWaves(p, vColor.gb, t, 0.0);
    // Wassertiefe (m, aus dem Gitter samt Welle): 0 an der Wasserlinie, darunter das Ufer
    float depthM = vColor.r;
    float deep = smoothstep(0.0, 0.8, depthM); // 0 flach .. 1 tief
    vec2 wave = waves.grad * mix(0.35, 1.0, deep);
    // Flaute: fast glatt (Spiegel), Brise: Kräuseln wie früher, starker Wind: die Windwellen übernehmen
    float ripple = 0.25 * mix(0.35, 1.0, smoothstep(0.0, 0.3, local)) * (1.0 - 0.5 * smoothstep(0.4, 1.2, local));
    vec3 n = normalize(vec3(-(hx - h0) / e * ripple - wave.x, 1.0, -(hz - h0) / e * ripple - wave.y));

    vec3 toCamera = scene.cameraPosTime.xyz - vWorld;
    vec3 v = normalize(toCamera);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // Flach am Rand grünlich-trüb, in der Mitte dunkel
    vec3 body = mix(vec3(0.07, 0.14, 0.08), vec3(0.015, 0.05, 0.05), deep);
    // Die Eigenfarbe ist Licht aus dem Wasser: so hell wie das Licht ringsum (Mittag = 1, nachts deutlich dunkler)
    float lightLevel = dot(light.ambientSky.rgb, vec3(1.0 / 3.0)) / 0.383 * 0.7 + dot(kSunColor, vec3(1.0 / 3.0)) / 0.85 * 0.3;
    body *= lightLevel;

    // Spiegelung, stärker bei flachem Blickwinkel (Fresnel)
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(n, v), 0.0), 5.0);
    // Für SSR und Probe derselbe Strahl, gespiegelt an einer beruhigten Welle (ein Viertel) – mit der vollen
    // Welle träfen benachbarte Pixel ganz verschiedene Stellen und das Ufer zerfaserte
    // Raues Wasser (starker Wind) bricht das Spiegelbild stärker
    vec3 waveDir = reflect(-v, normalize(mix(vec3(0.0, 1.0, 0.0), n, 0.25 + 0.1 * smoothstep(0.4, 1.3, local))));
    waveDir.y = abs(waveDir.y);
    // Stufe "hoch": SSR, sonst nur Probe bzw. (aus) nur Himmel – dann ist die Szenenkopie nicht aktuell
    float level = uProbeData.nearFar.z;
    vec4 hit = level > 1.5 ? traceReflection(vWorld, waveDir) : vec4(0.0);

    // Probe und Szenenkopie sind schon fertige Farben (Nebel, Abstimmung) – wo SSR nichts findet, die Probe
    vec3 surroundings = level > 0.5 ? probeReflection(vWorld, waveDir) : grade(skyColor(waveDir));
    vec3 reflection = hit.a >= 1.0 ? hit.rgb : mix(surroundings, hit.rgb, hit.a);
    // Sonnenglitzern (nur wo der Himmel gespiegelt wird – nicht in Bäumen am Ufer)
    vec3 glint = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 400.0) * 4.0
               * sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05);
    glint = grade(glint) * (1.0 - hit.a);

    vec3 waterColor = finalColor(body, vWorld);
    // Am Ufer weich auslaufen: senkrechte Tiefe aus dem Gitter (immer da; die Wasserlinie wandert mit den Wellen)
    float shoreFade = smoothstep(0.0, 0.12, depthM);

    if (scene.sunDir.w > 0.5) {
        // Mit Szenenkopie: Lichtbrechung. Der Grund wird aus dem Bild ohne Wasser gelesen, an einer Stelle, die die
        // Wellennormale verschiebt ("Looking Through Water", Catlike Coding):
        //  - der Versatz wächst mit der Wasserdicke (am Ufer 0 – dort springt nichts) und wird in die Welt gerechnet
        //    und projiziert, damit er in jeder Entfernung gleich groß wirkt
        //  - liegt an der versetzten Stelle etwas vor dem Wasser (Stamm, Figur, Gras am Ufer), gilt die unversetzte –
        //    sonst rutschte der Vordergrund ins Wasser
        //  - auf Texelmitten lesen: bilinear gefiltert mischte sich sonst der Rand eines Vordergrunds hinein
        // Dann färbt das Wasser den Grund ein, je dicker die Schicht davor, desto mehr (Trübung).
        vec2 size = vec2(textureSize(uSceneDepth, 0));
        vec2 uv0 = gl_FragCoord.xy / size;
        float surface = (scene.viewProj * vec4(vWorld, 1.0)).w;
        float thickness0 = viewDepth(textureLod(uSceneDepth, uv0, 0.0).r) - surface;
        vec3 shifted = vWorld + vec3(n.x, 0.0, n.z) * (0.6 * clamp(thickness0, 0.0, 1.5));
        vec4 clip = scene.viewProj * vec4(shifted, 1.0);
        vec2 uv = (floor(clamp(clip.xy / clip.w * 0.5 + 0.5, 0.0, 1.0) * size) + 0.5) / size;
        float thickness = viewDepth(textureLod(uSceneDepth, uv, 0.0).r) - surface;
        if (thickness < 0.0) {
            uv = uv0;
            thickness = thickness0;
        }
        thickness = max(thickness, 0.0);
        vec3 ground = textureLod(uSceneColor, uv, 0.0).rgb;
        // Trübung: nach ~0,5 m Weg durchs Wasser halb, flach fast klar; die Tiefe senkrecht zählt mit (von oben
        // geschaut ist der Weg kurz, der Grund liegt trotzdem tief)
        float murk = 1.0 - exp2(-(thickness * 1.6 + max(depthM, 0.0) * 0.8));
        vec3 under = mix(ground, waterColor, murk);
        vec3 col = mix(under, reflection, fresnel) + glint;
        // Wasserlinie: nach der Dicke vor dem gezeichneten Gelände ausblenden (nicht nach der Tiefe aus dem Gitter –
        // das Gelände ist dort gröber aufgelöst und schneidet das Wasser an anderer Stelle ab: harte, gerade Kanten).
        // Die unversetzte Dicke, damit die Linie nicht mit den Wellen zittert; unregelmäßig, nicht als glatter Strich
        float reach = 0.12 + 0.12 * valueNoise(vColor.gb * 1.3 + vec2(t * 0.05, 0.0));
        float fade = smoothstep(0.0, reach, max(thickness0, 0.0));
        col = mix(textureLod(uSceneColor, uv0, 0.0).rgb, col, fade);
        outColor = vec4(col, 1.0);
        return;
    }

    // Ohne Szenenkopie: durchscheinend über das Bild legen. Flaches Wasser klarer, tiefes dunkel; Spiegelung bei
    // flachem Blick (Fresnel)
    vec3 col = mix(waterColor, reflection, fresnel) + glint;
    float alpha = clamp(mix(0.3, 0.92, deep) + fresnel, 0.0, 1.0) * shoreFade;
    outColor = vec4(col, alpha);
}
