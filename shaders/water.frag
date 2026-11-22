#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "waterwaves.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal; // xz = Strömung (m/s, nur Flüsse), y = Höhe des Spiegels ohne Wellen (m)
layout(location = 2) in vec3 vColor; // r = Wassertiefe 0 (Ufer) .. 1 (tief), gb = Ort relativ zur Teichmitte (m)

layout(location = 3) in float vKeep; // < 0,5: hier liegt die Seefläche (Flussmündung), Pixel verwerfen; 1..2: Unruhe
// Flüsse (Flow-Map entlang des Laufs, Terrain::buildWaterMesh): x = Strecke entlang der Mitte (m), y = quer zur Mitte (m),
// z = Tempo (m/s, in der Mitte am größten), w = Weißwasser 0..1. Teich und Seen: 0
layout(location = 4) in vec4 vRiver;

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
// Planare Spiegelung (src/renderer/lighting/PlanarReflection.h): die Szene aus der an der Wasserfläche gespiegelten
// Kamera, halbe Auflösung, auf dem Kopf. Gültig, wenn light.mirror.y = 1 (sonst SSR + Probe)
layout(set = 2, binding = 5) uniform sampler2D uPlanar;

// Spiegelung aus dem planaren Bild für den Strahl dir ab origin (auf der Wasserfläche). Auf glattem Wasser liegt der
// an der Fläche gespiegelte Strahl auf der Verlängerung des Blickstrahls – das Bild an der eigenen Bildschirmstelle.
// Wellen kippen den Strahl: einen Punkt ein Stück entlang des Strahls nehmen, an der Fläche spiegeln und ins Bild
// projizieren. Der Abstand bestimmt, wie stark die Wellen das Spiegelbild verschieben (Ufer und Bäume liegen im Mittel
// so weit weg); exakt wäre der Abstand zum gespiegelten Ding, das kennt das Bild aber nicht.
vec3 planarReflection(vec3 origin, vec3 dir) {
    const float kDistance = 8.0; // m
    vec3 p = origin + dir * kDistance;
    p.y = 2.0 * light.mirror.x - p.y;
    vec4 clip = scene.viewProj * vec4(p, 1.0);
    vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
    uv.y = 1.0 - uv.y; // die Spiegelkamera steht auf dem Kopf (siehe PlanarReflection.h)
    return textureLod(uPlanar, uv, 0.0).rgb;
}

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
    // Knappster Fehlschuss: streift der Strahl flach über eine Fläche (fernes Ufer), entschied sonst je Texel der
    // Probe-Tiefe hart "getroffen" oder "Himmel" – das gab ein Muster aus Blöcken. Statt dessen weich überblenden.
    vec3 nearColor = vec3(0.0);
    float nearGap = 1e9, nearTol = 1.0;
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
        float tolerance = 0.25 + 0.01 * length(q);
        // Und nur, wenn der Strahl die Fläche von vorn trifft: kurz davor (lo) muss die Probe dieselbe Fläche knapp
        // dahinter sehen. Sieht sie dort Fernes, kam der Strahl seitlich hinter einer Silhouette hervor (läuft hinter
        // einem Stamm vorbei) – das gab eine schräge Linie neben dem echten Spiegelbild des Stamms
        vec3 qFront = fromCenter + dir * lo;
        bool fromFront = probeDistance(qFront) - length(qFront) <= 1.5 + 4.0 * tolerance;
        if (!fromFront) continue;
        if (gap <= tolerance) return textureLod(uProbe, q, 0.0).rgb;
        if (gap < nearGap) {
            nearGap = gap;
            nearTol = tolerance;
            nearColor = textureLod(uProbe, q, 0.0).rgb;
        }
    }
    // Nichts getroffen: der Strahl fliegt in den Himmel oder zu sehr Fernem. Die Probe sieht in Richtung dir aber
    // evtl. etwas Nahes (einen Stamm, an dem der Strahl vorbeigelaufen ist) – das wäre ein verschobenes Doppelbild.
    // Nur verwenden, was weiter weg ist, als der Strahl gelaufen ist; sonst Himmel.
    // Ob die Probe in Richtung dir etwas Fernes sieht, an vier um etwa einen Texel versetzten Richtungen abfragen
    // und den Anteil nehmen: die Tiefe ist ungefiltert, ein einzelner Test schaltete je Texel hart um (Blöcke an
    // durchbrochenem Laub).
    // Die Farbe nur aus den fernen dieser Richtungen nehmen, nie aus der Mitte: liegt dir am Rand eines nahen Baums
    // (vom Aufnahmepunkt aus gesehen), ist die gefilterte Farbe dort schon halb Baum – das gab blasse Umrisse naher
    // Kronen an falscher Stelle neben ihrem echten Spiegelbild (Doppelbild).
    // Auch eine ferne Richtung dicht am Rand trägt noch Baumfarbe: die Probe wird mit MSAA gezeichnet, die Farbe an
    // Kanten gemittelt, die Tiefe nicht. Daher die Farbe doppelt so weit außen lesen und dort ebenfalls "fern"
    // verlangen – Fernes (Berge, Himmel) ist so grob, dass 3 Texel Versatz nicht auffallen.
    vec3 side = normalize(cross(dir, abs(dir.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0)));
    vec3 up2 = cross(dir, side);
    const float kTexel = 3.0 / 512.0; // ReflectionProbe::kSize; 1,5 Texel: die Filterung reicht nicht zurück zum Rand
    float far = 0.0;
    vec3 farColor = vec3(0.0);
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1) * 2.0 - 1.0;
        vec3 offset = (side * o.x + up2 * o.y) * kTexel;
        vec3 outer = dir + offset * 2.0;
        if (probeDistance(dir + offset) > t && probeDistance(outer) > t) {
            far += 0.25;
            farColor += textureLod(uProbe, outer, 0.0).rgb;
        }
    }
    vec3 sky = grade(skyColor(dir));
    vec3 miss = far > 0.0 ? mix(sky, farColor / (far * 4.0), far) : sky;
    return mix(nearColor, miss, smoothstep(nearTol, nearTol * 6.0, nearGap));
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
vec4 traceReflection(vec3 origin, vec3 dir, float blur) {
    const int   kSteps = 28;
    const float kFirstStep = 0.25; // m
    const float kGrowth = 1.16;    // Schritte werden länger: nah fein, fern grob (bis ~60 m)
    // Der gespiegelte Strahl läuft vom Betrachter weg: alles, was näher an der Kamera liegt als der Wasserpunkt
    // selbst (Laub, Stämme im Vordergrund), kann er nie treffen – solche Pixel zählen nicht als Treffer
    const float originDepth = (scene.viewProj * vec4(origin, 1.0)).w;
    float t = 0.0, stepLen = kFirstStep;
    float prevT = 0.0, prevDepth = originDepth;
    bool blocked = false; // der Strahl lief hinter Vordergrund (Laub, Stamm) vorbei – dort kennt das Bild nichts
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
        if (surface < originDepth - 0.5 && behind > 0.0) blocked = true;
        if (behind <= 0.0 || behind > thickness || surface < originDepth - 0.5) continue;
        // Wie sicher der Treffer ist: knapp an der Grenze der Dicke (der Strahl könnte hinter dem Gegenstand
        // vorbeilaufen) weniger – so geht SSR dort weich in die Probe über statt hart umzuschalten
        float sureDepth = 1.0 - smoothstep(0.5, 1.0, behind / thickness);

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
        float confidence = sureDepth * smoothstep(0.0, 0.06, min(edge.x, edge.y))
                         * (1.0 - smoothstep(0.75, 1.0, float(i) / float(kSteps)));
        // In der Ferne über ein paar Pixel mitteln (blur = Pixel): flach angeschaut fallen viele Pixel des gespiegelten
        // Bildes auf ein Wasserpixel – ein einzelner Zugriff träfe mal Laub, mal eine Lücke zum Himmel (Flimmern)
        vec3 color = textureLod(uSceneColor, uv, 0.0).rgb;
        if (blur > 0.25) {
            // senkrecht weiter als waagrecht: Spiegelbilder auf bewegtem Wasser sind in die Länge gezogen
            vec2 px = blur * vec2(0.5, 1.6) / vec2(textureSize(uSceneColor, 0));
            color = 0.25 * color + 0.1875 * (textureLod(uSceneColor, uv + vec2(px.x, px.y), 0.0).rgb +
                                             textureLod(uSceneColor, uv + vec2(-px.x, px.y), 0.0).rgb +
                                             textureLod(uSceneColor, uv + vec2(px.x, -px.y), 0.0).rgb +
                                             textureLod(uSceneColor, uv + vec2(-px.x, -px.y), 0.0).rgb);
        }
        return vec4(color, confidence);
    }
    // Kein Treffer: a = -1 heißt "vom Vordergrund verdeckt" (dann ist die Probe nur eine Näherung, water main)
    return vec4(0.0, 0.0, 0.0, blocked ? -1.0 : 0.0);
}

// Unregelmäßiges Kräuseln: drei Rauschschichten unterschiedlicher Größe, die in verschiedene Richtungen treiben (wie
// mehrere übereinandergelegte, bewegte Normal-Maps) – die Überlagerung ergibt keine gleichförmigen Bänder. Die
// Schichten sind gegen den Wind gedreht (wind = Windrichtung). footprint (m pro Pixel): Schichten, die feiner als
// einige Pixel sind, blenden aus (sonst flimmern sie in der Ferne)
float waveHeight(vec2 p, float t, float footprint, vec2 wind) {
    vec3 keep = smoothstep(vec3(3.0), vec3(8.0), vec3(1.0 / 0.9, 1.0 / 2.3, 1.0 / 5.1) / max(footprint, 1e-4));
    vec2 w1 = wind, w2 = vec2(0.8 * wind.x - 0.6 * wind.y, 0.6 * wind.x + 0.8 * wind.y), w3 = vec2(-wind.y, wind.x);
    // dazu eine große, langsame Schicht (~4 m, quer zum Wind treibend): sanftes Wogen unter dem Kräuseln
    return latticeNoise(p * 0.25 - w3 * (t * 0.10) + 41.0) * 0.6
         + latticeNoise(p * 0.9 - w1 * (t * 0.40)) * 0.55 * keep.x
         + latticeNoise(p * 2.3 - w2 * (t * 0.55) + 13.0) * 0.30 * keep.y
         + latticeNoise(p * 5.1 - w3 * (t * 0.45) + 29.0) * 0.15 * keep.z;
}

// Kräuseln auf fließendem Wasser: das Muster treibt mit der Strömung (flow, m/s). Nur verschieben ginge nicht – wo
// die Strömung sich ändert (Biegungen), zöge sich das Muster mit der Zeit immer länger. Daher zwei Phasen, die je
// 4 s mitschwimmen und abwechselnd unsichtbar zurückspringen (Flow-Map, wie bei Valve/Vlachos)
float flowHeight(vec2 p, float t, float footprint, vec2 wind, vec2 flow) {
    if (dot(flow, flow) < 1e-4) return waveHeight(p, t, footprint, wind);
    const float kPeriod = 4.0; // s
    float a = fract(t / kPeriod), b = fract(t / kPeriod + 0.5);
    float blend = abs(a * 2.0 - 1.0); // 1, wenn a gerade zurückspringt: dann zählt b
    return mix(waveHeight(p - flow * (a * kPeriod), t, footprint, wind),
               waveHeight(p - flow * (b * kPeriod) + 17.0, t, footprint, wind), blend);
}

// Strömungsmuster eines Flusses in Flusskoordinaten s (x entlang, y quer, m): längs gestreckte Rillen und Schlieren,
// dazu große, langsam aufquellende Wirbel. footprint: zu feine Schichten blenden aus (Flimmern)
float riverPattern(vec2 s, float footprint) {
    float fine = smoothstep(3.0, 8.0, 0.3 / max(footprint, 1e-4));
    float mid = smoothstep(3.0, 8.0, 0.55 / max(footprint, 1e-4));
    return latticeNoise(vec2(s.x / 2.4, s.y / 0.55)) * 0.5 * mid
         + latticeNoise(vec2(s.x / 0.9, s.y / 0.3) + 9.0) * 0.3 * fine
         + latticeNoise(s / 3.5 + 21.0) * 0.35;
}

// Gefälle (d/d entlang, d/d quer) des Musters, das mit der Strömung treibt: zwei Phasen, die je kPeriod mitschwimmen
// und abwechselnd unsichtbar zurückspringen (Flow-Map nach Vlachos/Valve). In Flusskoordinaten heißt Treiben nur:
// entlang verschieben – das folgt jeder Biegung, ohne sich zu verzerren
vec2 riverGradient(vec2 s, float speed, float t, float footprint) {
    const float kPeriod = 3.0; // s
    const float e = 0.05;      // m
    float a = fract(t / kPeriod), b = fract(t / kPeriod + 0.5);
    float blend = abs(a * 2.0 - 1.0);
    vec2 sa = s - vec2(speed * a * kPeriod, 0.0), sb = s - vec2(speed * b * kPeriod, 0.0) + vec2(37.0, 11.0);
    float ha = riverPattern(sa, footprint), hb = riverPattern(sb, footprint);
    vec2 ga = vec2(riverPattern(sa + vec2(e, 0.0), footprint) - ha, riverPattern(sa + vec2(0.0, e), footprint) - ha);
    vec2 gb = vec2(riverPattern(sb + vec2(e, 0.0), footprint) - hb, riverPattern(sb + vec2(0.0, e), footprint) - hb);
    return mix(ga, gb, blend) / e;
}

void main() {
    if (vKeep < 0.5) discard;
    float t = scene.cameraPosTime.w;
    vec2 p = vWorld.xz;
    vec2 flow = vNormal.xz;

    // Normale aus dem Gefälle: feines Kräuseln (immer etwas, bei Wind schwächer gegen die Windwellen) und Windwellen
    // Breite eines Pixels auf dem Wasser (m), die gröbere Richtung: flach angeschaut ist sie in der Tiefe lang
    float footprint = max(length(dFdx(vWorld)), length(dFdy(vWorld)));
    const float e = 0.05;
    vec2 windHere = windDir(p);
    float h0 = flowHeight(p, t, footprint, windHere, flow);
    float hx = flowHeight(p + vec2(e, 0.0), t, footprint, windHere, flow);
    float hz = flowHeight(p + vec2(0.0, e), t, footprint, windHere, flow);
    // Windwellen (waterwaves.glsl): alle Züge, auch die kurzen, die das Gitter in water.vert nicht heben kann. p ist
    // schon verschoben; die Phasen aus der Lage vor dem Verschieben, wie im Vertex-Shader
    float local = windLocal(p);
    WaterWaves waves = waterWaves(p, vColor.gb, t, 0.0, footprint);
    // Wassertiefe (m, aus dem Gitter samt Welle): 0 an der Wasserlinie, darunter das Ufer
    float depthM = vColor.r;
    float deep = smoothstep(0.0, 0.8, depthM); // 0 flach .. 1 tief
    vec2 wave = waves.grad * mix(0.35, 1.0, deep) * 0.3; // gerichtete Züge nur noch leicht (sonst Bänder) // gerichtete Züge zurückhaltend, das Kräuseln führt
    // Flaute: fast glatt (Spiegel), Brise: Kräuseln wie früher, starker Wind: die Windwellen übernehmen
    // (insgesamt ein Viertel schwächer als zuvor: ruhiger Teich)
    float ripple = 0.225 * mix(0.3, 1.0, smoothstep(0.0, 0.3, local)) * (1.0 + 0.4 * smoothstep(0.3, 1.2, local));
    ripple *= 1.0 + 0.5 * length(flow); // fließendes Wasser ist unruhiger, auch ohne Wind
    // In der Ferne die Normale etwas glätten: ein Pixel deckt dort viele Wellen ab. Ganz ohne zeigen bei flachem Blick
    // einzelne zur Kamera geneigte Wellenflanken dunkles Wasser statt Spiegelung (Flecken); zu viel macht einen Spiegel
    float distant = smoothstep(0.01, 0.08, footprint);
    float calm = 1.0 - 0.25 * distant;
    // Fluss: Strömungsmuster in Flusskoordinaten, ins Weltgefälle gedreht (entlang = Strömungsrichtung, quer = links
    // davon, wie im Wassernetz). Stärker in Biegungen und an Gefälle (vKeep - 1), am Ufer und an Mündungen schwach
    float riverSpeed = vRiver.z;
    float unrest = clamp(vKeep - 1.0, 0.0, 1.0);
    float riverAmount = smoothstep(0.05, 0.6, riverSpeed) * (0.32 + 0.3 * unrest);
    vec2 riverGrad = vec2(0.0), riverGradCoarse = vec2(0.0);
    vec2 flowDir = length(flow) > 1e-4 ? normalize(flow) : vec2(1.0, 0.0), flowSide = vec2(-flowDir.y, flowDir.x);
    if (riverAmount > 0.0) {
        vec2 g = riverGradient(vRiver.xy, riverSpeed, t, footprint);
        riverGrad = (flowDir * g.x + flowSide * g.y) * riverAmount;
        // Für die Richtung der Spiegelung nur die groben Schichten und schwächer: sonst zerfaserte das Spiegelbild
        vec2 gc = riverGradient(vRiver.xy, riverSpeed, t, max(footprint, 0.15));
        riverGradCoarse = (flowDir * gc.x + flowSide * gc.y) * riverAmount * 0.35;
        ripple *= 1.0 - 0.4 * smoothstep(0.05, 0.6, riverSpeed); // das Strömungsmuster führt, Wind nur dazu
    }
    vec3 n = normalize(vec3((-(hx - h0) / e * ripple - wave.x - riverGrad.x) * calm, 1.0,
                            (-(hz - h0) / e * ripple - wave.y - riverGrad.y) * calm));

    vec3 toCamera = scene.cameraPosTime.xyz - vWorld;
    vec3 v = normalize(toCamera);
    vec3 r = reflect(-v, n);
    r.y = abs(r.y);

    // Licht, das das Wasser selbst zurückstreut (Schwebstoffe): Farbe, die eine sehr dicke Schicht annimmt. Klarer
    // Waldteich: grün bis türkis. Wie viel davon man sieht, sagt die Lichtschwächung unten (Beer-Lambert)
    // Trüber Waldteich: Schwebteilchen streuen das Licht zurück – grün-bräunlich, etwas heller als klares Wasser
    vec3 body = vec3(0.042, 0.068, 0.048);
    // Die Eigenfarbe ist Licht aus dem Wasser: so hell wie das Licht ringsum (Mittag = 1, nachts deutlich dunkler)
    float lightLevel = dot(light.ambientSky.rgb, vec3(1.0 / 3.0)) / 0.383 * 0.7 + dot(kSunColor, vec3(1.0 / 3.0)) / 0.85 * 0.3;
    body *= lightLevel;

    // Spiegelung, stärker bei flachem Blickwinkel (Fresnel, Schlick, F0 = 0,02: Wasser ist ein Dielektrikum). Aus einer
    // halb geglätteten Normale: bei flachem Blick reagiert Fresnel extrem auf kleine Neigungen – jede zur Kamera
    // gekippte Welle sprang auf fast volle Spiegelung des hellen Horizonts (silbrig wie Quecksilber). Ein Pixel sieht
    // im Mittel viele kleine Wellen, also eher den Wert der mittleren Fläche (Debug-Ansicht "Fresnel")
    vec3 nFresnel = normalize(mix(vec3(0.0, 1.0, 0.0), n, 0.5));
    float fresnel = 0.02 + 0.98 * pow(1.0 - max(dot(nFresnel, v), 0.0), 5.0);
    // In der Ferne kein glatter Spiegel: Streifen unterschiedlicher Rauheit, längs zum Wind gestreckt und mit ihm
    // ziehend (wie auf Seen). Rauere Streifen spiegeln matter. Mehrere Meter groß – flimmert nicht
    {
        vec2 along = windDir(p), across = vec2(-along.y, along.x);
        vec2 s = vec2(dot(vColor.gb, along) / 9.0, dot(vColor.gb, across) / 3.0) - vec2(t * 0.12, 0.0);
        float lanes = latticeNoise(s) * 0.65 + latticeNoise(s * 2.3 + 5.0) * 0.35;
        float rough = distant * smoothstep(0.05, 0.5, local) * smoothstep(0.3, 0.75, lanes);
        fresnel *= 1.0 - 0.45 * rough;
    }
    // Für SSR und Probe derselbe Strahl, gespiegelt an einer beruhigten Welle (ein Viertel) – mit der vollen
    // Welle träfen benachbarte Pixel ganz verschiedene Stellen und das Ufer zerfaserte
    // Raues Wasser (starker Wind) bricht das Spiegelbild stärker
    // In der Ferne weniger: dort springt der Strahl sonst von Pixel zu Pixel zwischen "trifft Baum" und "trifft
    // Himmel", und das Spiegelbild bekommt zackige, flimmernde Ränder
    float tilt = (0.065 + 0.03 * smoothstep(0.4, 1.3, local)) * (1.0 - 0.4 * smoothstep(0.015, 0.1, footprint));
    // Eigene, glattere Normale für die Richtung der Spiegelung: nur die großen Schichten (so, als wäre ein Pixel 15 cm
    // breit – die feinen fallen dann heraus). Die feinen Details zeigen sich im Licht und im Fresnel, verbiegen aber das
    // Spiegelbild nicht: sonst schlängelten sich Stämme im Wasser statt ruhig verzerrt zu werden
    float coarse = max(footprint, 0.15);
    float g0 = flowHeight(p, t, coarse, windHere, flow);
    float gx = flowHeight(p + vec2(0.1, 0.0), t, coarse, windHere, flow);
    float gz = flowHeight(p + vec2(0.0, 0.1), t, coarse, windHere, flow);
    vec2 coarseWave = waterWaves(p, vColor.gb, t, 0.0, coarse).grad * mix(0.35, 1.0, deep) * 0.3;
    vec3 nMirror = normalize(vec3(-(gx - g0) / 0.1 * ripple - coarseWave.x - riverGradCoarse.x, 1.0,
                                  -(gz - g0) / 0.1 * ripple - coarseWave.y - riverGradCoarse.y));
    vec3 tilted = mix(vec3(0.0, 1.0, 0.0), nMirror, tilt * 1.5);
    // Fern: waagrechte Bänder, die das Spiegelbild seitlich hin und her schieben – so erkennt man Wasser aus der
    // Entfernung. Quer zum Blick lang (~6 m), längs kurz (~1,5 m), wandern mit dem Wind; groß genug, um nicht zu
    // flimmern. Nur die Richtung des Spiegelstrahls, nicht das Licht
    {
        vec2 fwd = normalize(-v.xz + vec2(1e-4, 0.0)), side = vec2(-fwd.y, fwd.x);
        vec2 b = vec2(dot(vColor.gb, fwd) / 1.5, dot(vColor.gb, side) / 6.0) + vec2(t * 0.6, t * 0.1);
        float wobble = (latticeNoise(b) - 0.5) + 0.5 * (latticeNoise(b * 1.9 + 11.0) - 0.5);
        float amount = distant * (0.03 + 0.06 * smoothstep(0.0, 0.8, local));
        tilted.xz += side * wobble * amount;
    }
    vec3 waveDir = reflect(-v, normalize(tilted));
    waveDir.y = abs(waveDir.y);
    // Stufe "hoch": SSR, sonst nur Probe bzw. (aus) nur Himmel – dann ist die Szenenkopie nicht aktuell
    float level = uProbeData.nearFar.z;
    // Mittelung des Spiegelbilds: nah keine, fern bis ~3 Pixel (das gespiegelte Bild ist flach angeschaut gestaucht)
    float blur = 3.0 * smoothstep(0.02, 0.12, footprint);
    // Planare Spiegelung, wenn in diesem Frame gezeichnet: exakt, keine Lücken (zählt als sicherer Treffer)
    // Nur das Gewässer, auf dessen Höhe die Spiegelebene liegt (andere Seen, Flüsse: SSR und Probe)
    // Weich statt hart: an einer Flussmündung legt sich das Wasser allmählich auf den See (Strömung -> 0, Spiegel ->
    // Höhe des Sees), dort geht die Spiegelung stufenlos von SSR/Probe in die planare über – sonst eine Naht
    float planar = level > 1.5 && light.mirror.y > 0.5
                 ? (1.0 - smoothstep(0.02, 0.1, abs(vNormal.y - light.mirror.x))) * (1.0 - smoothstep(0.0, 0.3, length(flow)))
                 : 0.0;
    vec4 hit = vec4(0.0);
    vec3 surroundings = vec3(0.0);
    if (planar < 1.0) {
        hit = level > 1.5 ? traceReflection(vWorld, waveDir, blur) : vec4(0.0);

        // Probe und Szenenkopie sind schon fertige Farben (Nebel, Abstimmung) – wo SSR nichts findet, die Probe
        surroundings = level > 0.5 ? probeReflection(vWorld, waveDir) : grade(skyColor(waveDir));
        // In der Ferne zwei weitere, leicht gefächerte Strahlen mitteln: ein einzelner trifft im durchbrochenen Laub mal
        // Blatt, mal Himmel – verstreute helle Punkte, die mit den Wellen flimmern. Nur fern (wenige Pixel: der Teich ist
        // dort klein im Bild)
        // Ebenso, wo SSR vom Vordergrund verdeckt war: dort springt die Spiegelung zwischen SSR und Probe, sobald sich das
        // Laub bewegt – ein weicheres Probe-Bild macht die Ränder unauffälliger
        bool blocked = hit.a < 0.0;
        hit.a = max(hit.a, 0.0);
        if (level > 0.5 && (blur > 0.5 || blocked)) {
            vec3 side = normalize(vec3(-waveDir.z, 0.0, waveDir.x));
            float spread = max(0.012 * blur, blocked ? 0.035 : 0.0);
            surroundings = (surroundings + probeReflection(vWorld, normalize(waveDir + side * spread + vec3(0.0, spread, 0.0)))
                            + probeReflection(vWorld, normalize(waveDir - side * spread - vec3(0.0, spread * 0.5, 0.0)))) / 3.0;
        }
    }
    if (planar > 0.0) { // exakt, keine Lücken (zählt als sicherer Treffer)
        vec3 mirrored = planarReflection(vWorld, waveDir);
        hit = mix(hit, vec4(mirrored, 1.0), planar);
        surroundings = mix(surroundings, mirrored, planar);
    }
    // Weich überblenden (smoothstep statt linear: wenig sichere Treffer zählen kaum, sichere fast ganz). Danach
    // insgesamt etwas dunkler (8 %, gegen das Silbrige) – SSR und Probe gleich, sonst fielen ihre Grenzen auf
    vec3 reflection = mix(surroundings, hit.rgb, smoothstep(0.0, 1.0, hit.a)) * 0.92;
    // Debug-Ansichten (Debug-Leiste "Wasser", --water-view): 1 Fresnel als Grau (geschrieben ohne Abstimmung, die
    // Ausgabe ist sRGB – 0,5 erscheint hell), 2 Normale (x, y, z -> r, g, b; flach = grünlich), 3 nur die Spiegelung
    // 4 SSR-Sicherheit: grün = Spiegelung aus dem Bild (SSR), rot = aus der Probe bzw. dem Himmel, dazwischen gemischt
    if (light.debug.x > 0.5) {
        vec3 view = light.debug.x < 1.5 ? vec3(fresnel)
                  : light.debug.x < 2.5 ? n * 0.5 + 0.5
                  : light.debug.x < 3.5 ? reflection
                                        : mix(vec3(0.8, 0.1, 0.05), vec3(0.1, 0.8, 0.1), hit.a);
        outColor = vec4(view, 1.0);
        return;
    }

    // Sonnenglitzern (nur wo der Himmel gespiegelt wird – nicht in Bäumen am Ufer)
    // In der Ferne breiter und schwächer (gleiche Lichtmenge): ein scharfer Reflex träfe dort nur einzelne Pixel
    float sunHere = sunVisibility(vWorld, vec3(0.0, 1.0, 0.0), 0.05); // Schatten der Bäume und Wolken
    float sharpness = mix(400.0, 60.0, smoothstep(0.01, 0.12, footprint));
    vec3 glint = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), sharpness) * 4.0 * (sharpness / 400.0) * sunHere;
    glint = grade(glint) * (1.0 - hit.a);

    // Sonnenlicht, das im Wasser an Schwebteilchen gestreut wird (wie "Single Layer Water" in Unreal): wie viel davon
    // zum Auge kommt, sagt die Phasenfunktion nach Henyey-Greenstein, g > 0 = vorwärts gerichtet. Gegen die Sonne
    // geschaut leuchtet das Wasser so von innen auf, mit der Sonne im Rücken bleibt es dunkler. Die Richtungen im
    // Wasser sind nach Snellius gebrochen (Luft -> Wasser: 1/1,33) und dort steiler – Licht und Blick laufen beide nach
    // unten, der Unterschied bleibt daher weich (gegen die Sonne etwa dreimal so hell). Nur wo die Sonne das Wasser
    // erreicht; Eintritt nach Fresnel (flach einfallendes Licht wird größtenteils gespiegelt).
    {
        const float kG = 0.55;
        const float kEta = 1.0 / 1.33;
        const vec3 kScatter = vec3(0.45, 0.75, 0.5) * 1.2; // Farbe der Schwebteilchen (grünlich, Waldteich) x Stärke
        float above = smoothstep(0.0, 0.1, scene.sunDir.y);
        vec3 lightIn = refract(-scene.sunDir.xyz, nFresnel, kEta); // Richtung des Sonnenlichts im Wasser
        vec3 toEyeIn = -refract(-v, nFresnel, kEta);               // im Wasser zum Auge hin
        float cosTheta = dot(lightIn, toEyeIn);
        float phase = (1.0 - kG * kG) / (4.0 * 3.14159265 * pow(1.0 + kG * kG - 2.0 * kG * cosTheta, 1.5));
        float enter = 1.0 - (0.02 + 0.98 * pow(1.0 - max(scene.sunDir.y, 0.0), 5.0));
        body += kSunColor * kScatter * (phase * enter * sunHere * above);
    }

    vec3 waterColor = finalColor(body, vWorld);

    // Weißwasser an Stromschnellen (Gefälle des Flusses, aus dem Wassernetz): Schaumstreifen, längs der Strömung
    // gestreckt und mit ihr ziehend, dazwischen aufgewühltes, trübes Wasser. In der Ferne zum Mittelwert hin
    // geglättet (sonst flimmern die feinen Streifen)
    float rapid = vRiver.w;
    float foam = 0.0;
    vec3 foamColor = vec3(0.0);
    if (rapid > 0.0) {
        // In Flusskoordinaten, zwei Phasen wie das Strömungsmuster (das Weißwasser zieht mit, ohne sich zu verzerren)
        const float kPeriod = 3.0;
        float a = fract(t / kPeriod), b = fract(t / kPeriod + 0.5), blend = abs(a * 2.0 - 1.0);
        float speed = max(riverSpeed, 0.8) * 1.4;
        vec2 sa = vRiver.xy - vec2(speed * a * kPeriod, 0.0), sb = vRiver.xy - vec2(speed * b * kPeriod, 0.0) + 23.0;
        float na = latticeNoise(vec2(sa.x / 2.4, sa.y / 0.3)) * 0.65 + latticeNoise(vec2(sa.x / 0.8, sa.y / 0.15) + 7.0) * 0.35;
        float nb = latticeNoise(vec2(sb.x / 2.4, sb.y / 0.3)) * 0.65 + latticeNoise(vec2(sb.x / 0.8, sb.y / 0.15) + 7.0) * 0.35;
        float streaks = mix(na, nb, blend);
        streaks = mix(streaks, 0.45, smoothstep(0.04, 0.25, footprint));
        // Höchstens gut die Hälfte bedeckt: Weißwasser ist Schaum auf dunklem, bewegtem Wasser, keine weiße Fläche
        foam = rapid * (0.08 + 0.5 * smoothstep(0.5, 0.78, streaks));
        // Schaum ist hell und matt: Himmels- und Sonnenlicht wie eine weiße Fläche
        float lit = max(dot(n, scene.sunDir.xyz), 0.0) * sunHere * smoothstep(0.0, 0.1, scene.sunDir.y);
        foamColor = finalColor(vec3(0.66, 0.72, 0.7) * (light.ambientSky.rgb * 1.2 + kSunColor * lit * 0.8), vWorld);
    }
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
        // Lichtschwächung nach Beer-Lambert, T = exp(-σ·d), je Farbkanal: d = Weg des Blickstrahls durchs Wasser
        // (Tiefen entlang der Blickachse, auf den Strahl umgerechnet). Klares Teichwasser: Rot wird am stärksten
        // geschluckt, Grün am wenigsten – der Grund bleibt sichtbar und wird mit der Tiefe grün-türkis. Was fehlt,
        // ersetzt das Streulicht des Wassers. Der Teich ist nur ~1 m tief: flach glasklar, in der Mitte getönt.
        float path = thickness * length(toCamera) / max(surface, 1e-3);
        // Dazu Trübung: Schwebteilchen streuen (für alle Farben gleich). Sie nehmen dem Grund schneller die Sicht als
        // das Schlucken – nach ~0,6 m ist er kaum noch zu erkennen – und geben dem Wasser seine eigene Farbe (body)
        const vec3 kAbsorb = vec3(1.8, 0.7, 1.0);  // je m
        const float kTurbidity = 2.2;              // je m
        vec3 transmit = exp(-(kAbsorb + kTurbidity) * (path + rapid * 0.8)); // aufgewühlt: trüber
        vec3 under = ground * transmit + waterColor * (1.0 - transmit);
        vec3 col = mix(under, reflection, fresnel) + glint;
        col = mix(col, foamColor, foam);
        // Wasserlinie: nach der Dicke vor dem gezeichneten Gelände ausblenden (nicht nach der Tiefe aus dem Gitter –
        // das Gelände ist dort gröber aufgelöst und schneidet das Wasser an anderer Stelle ab: harte, gerade Kanten).
        // Die unversetzte Dicke, damit die Linie nicht mit den Wellen zittert; unregelmäßig, nicht als glatter Strich
        float reach = 0.12 + 0.12 * latticeNoise(vColor.gb * 1.3 + vec2(t * 0.05, 0.0));
        float fade = smoothstep(0.0, reach, max(thickness0, 0.0));
        col = mix(textureLod(uSceneColor, uv0, 0.0).rgb, col, fade);
        outColor = vec4(col, 1.0);
        return;
    }

    // Ohne Szenenkopie: durchscheinend über das Bild legen. Flaches Wasser klarer, tiefes dunkel; Spiegelung bei
    // flachem Blick (Fresnel)
    // Weg durchs Wasser aus der Tiefe und dem Blickwinkel geschätzt (Beer-Lambert wie oben, als Deckkraft)
    float pathEstimate = max(depthM, 0.0) / max(v.y, 0.15);
    float cover = 1.0 - dot(exp(-(vec3(1.8, 0.7, 1.0) + 2.2) * pathEstimate), vec3(1.0 / 3.0));
    vec3 col = mix(mix(waterColor, reflection, fresnel) + glint, foamColor, foam);
    float alpha = clamp(cover + fresnel + rapid * 0.5 + foam, 0.0, 1.0) * shoreFade;
    outColor = vec4(col, alpha);
}
