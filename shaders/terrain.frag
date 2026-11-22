#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "terrain.glsl"
#include "terrainmaterials.glsl"

// Gelände (terrain.vert): Talgrund mit Wiese, Waldboden, Erde und Teichufer; Berge mit Wald, Matten, Geröll, Fels und
// Schnee.
//
// Zwei Ebenen:
// - Großräumig (hier gerechnet): welches Material wo liegt und seine Grundfarbe – Wiesenflecken, Baumgrenze,
//   Gesteinstöne, Abrinnspuren, Mulden und Grate. Das trägt das Bild aus der Ferne.
// - Nah (gebackene Texturen, src/renderer/passes/TerrainTextures.h): Kiesel, Halme, Laub, Felsplatten. Sie liefern
//   nur die Abweichung von ihrem Mittelwert, die Grundfarbe bleibt die großräumige. In der Ferne mitteln die
//   Mipmaps das Detail weg – kein Flimmern.
// Übergänge zwischen Materialien nach der Höhe in der Kachel: Gras wächst zwischen den Steinen, statt weich
// überzublenden. Die Normale kommt je Pixel aus den Normalen-Gittern (terrain.glsl) plus die der Texturen.
// centroid: mit MSAA läge die Pixelmitte an Kanten evtl. außerhalb des Dreiecks – flach angeschnitten (fernes Ufer, im
// Spiegel) reißt die hochgerechnete Lage dort weit aus und die Beleuchtung gäbe riesige Werte (bunte Lichtpunkte)
layout(location = 0) centroid in vec3 vWorld;
layout(location = 1) centroid in vec4 vColor; // r = Verdeckung unter Bäumen (1 = frei), g = Uferschlamm, b/a = Grasmaske open/light

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 7) uniform sampler2DArray uGroundAlbedo; // rgb = Farbe, a = Höhe
layout(set = 2, binding = 8) uniform sampler2DArray uGroundNormal; // rg = Normale (Kachel-x, -y) * 0,5 + 0,5

// Wie deutlich ein Muster mit Wellenlänge lambda (m) bei px m pro Pixel noch sein darf: 1 = gut aufgelöst,
// 0 = nur noch wenige Pixel groß (würde flimmern)
float visibleAt(float lambda, float px) { return 1.0 - smoothstep(lambda * 0.1, lambda * 0.3, px); }

// Wertrauschen von drei Seiten projiziert und nach der Normale gemischt ("triplanar"): an Steilwänden wäre ein
// Muster von oben senkrecht zu Streifen gezogen. w = Gewichte der Seiten (Summe 1). Seiten mit kaum Gewicht werden
// übersprungen (auf flachem Boden bleibt nur die Ansicht von oben)
float triNoise(vec3 pos, vec3 w, float scale, float offset) {
    float sum = 0.0;
    if (w.x > 0.01) sum += w.x * latticeNoise(pos.zy * scale + offset);
    if (w.y > 0.01) sum += w.y * latticeNoise(pos.xz * scale + offset);
    if (w.z > 0.01) sum += w.z * latticeNoise(pos.xy * scale + offset);
    return sum / max(w.x * step(0.01, w.x) + w.y * step(0.01, w.y) + w.z * step(0.01, w.z), 1e-4);
}

// ---------------------------------------------------------------------------------------------------------------
// Felsstruktur im Großen
// ---------------------------------------------------------------------------------------------------------------
// Ohne das sehen Berge aus der Ferne glatt modelliert aus: Schichten und Abrinnspuren färben nur, beleuchtet wird mit
// der glatten Normale des 8-m-Gitters, und die Felstextur (Kachel 5 m) verschwimmt schon nach wenigen Dutzend Metern
// zu ihrem Mittelwert. Deshalb dieselbe Felstextur zusätzlich groß gelesen ("Makrotextur"): Kacheln von 37 m und
// 11 m, von den Seiten projiziert (von oben schwächer), mit ihrer Normale – kantige Platten, Risse und Absätze, die
// auch auf einen Kilometer noch Licht und Schatten werfen. Zwei Größen mit krummem Verhältnis und versetzt, damit
// sich nichts sichtbar wiederholt. Liefert xyz = Neigung der Normale (Welt), w = Helligkeitsfaktor (um 1).
vec4 macroRock(vec3 pos, vec3 dpx, vec3 dpy, vec3 tw) {
    const float kSize[2] = float[2](37.0, 11.0);     // m je Kachel
    const float kStrength[2] = float[2](0.9, 0.5);  // Neigung
    vec3 mean = textureLod(uGroundAlbedo, vec3(0.5, 0.5, float(kMatRock)), 20.0).rgb;
    float meanLum = max(dot(mean, vec3(0.333)), 0.003);
    vec3 tilt = vec3(0.0);
    float lum = 0.0, lumWeight = 0.0;
    for (int k = 0; k < 2; ++k) {
        float s = 1.0 / kSize[k];
        vec2 shift = vec2(0.31, 0.67) * float(k + 1);
        for (int axis = 0; axis < 3; ++axis) {
            float w = axis == 0 ? tw.x : axis == 1 ? tw.y * 0.5 : tw.z;
            if (w < 0.1) continue;
            vec2 uv = axis == 0 ? pos.zy : axis == 1 ? pos.xz : pos.xy;
            vec2 dx = axis == 0 ? dpx.zy : axis == 1 ? dpx.xz : dpx.xy;
            vec2 dy = axis == 0 ? dpy.zy : axis == 1 ? dpy.xz : dpy.xy;
            vec3 coord = vec3(uv * s + shift, float(kMatRock));
            vec2 t = textureGrad(uGroundNormal, coord, dx * s, dy * s).rg * 2.0 - 1.0;
            float l = dot(textureGrad(uGroundAlbedo, coord, dx * s, dy * s).rgb, vec3(0.333));
            tilt += w * kStrength[k] * (axis == 1 ? vec3(t.x, 0.0, t.y) : axis == 0 ? vec3(0.0, t.y, t.x) : vec3(t.x, t.y, 0.0));
            lum += w * l;
            lumWeight += w;
        }
    }
    float bright = lumWeight > 0.0 ? lum / lumWeight / meanLum : 1.0;
    return vec4(tilt, mix(1.0, clamp(bright, 0.5, 1.6), 0.7));
}

// ---------------------------------------------------------------------------------------------------------------
// Bodentexturen
// ---------------------------------------------------------------------------------------------------------------
struct Ground {
    vec3  detail; // Farbe der Textur / ihr Mittelwert (1 = durchschnittlich)
    float height; // 0..1 in der Kachel
    vec3  tilt;   // Neigung der Normale in Weltkoordinaten
};

// Eine Projektion: uv in m, Ableitungen fürs Filtern vorab (die Zugriffe stehen in Verzweigungen).
// Gegen sichtbare Wiederholung gibt es zwei Lesarten der Kachel: normal und 0,73-fach skaliert und verschoben (die
// beiden Raster liegen nie übereinander; gedreht wäre noch besser, kostet mit anisotroper Filterung aber ~0,5 ms). Großflächiges
// Rauschen (pick, 0..1) teilt die Fläche in Flecken mit der einen oder anderen; nur im schmalen Übergang werden beide
// gelesen und nach der Höhe in der Kachel gemischt (die Grenze folgt Kieseln und Halmen statt zu verwischen).
// So kostet es fast nichts extra.
void addProjection(inout Ground g, int layer, vec2 uv, vec2 dx, vec2 dy, float weight, int axis, float pick) {
    float s = 1.0 / kMatTile[layer];
    // nur von oben: an Steilwänden kostete es ~0,5 ms (dort bricht die Färbung der Felsen das Raster ohnehin)
    float sel = axis == 1 ? smoothstep(0.42, 0.58, pick) : 0.0;
    vec4 a = vec4(0.0);
    vec2 t = vec2(0.0);
    if (sel < 0.999) {
        vec3 coord = vec3(uv * s, float(layer));
        a = textureGrad(uGroundAlbedo, coord, dx * s, dy * s);
        t = textureGrad(uGroundNormal, coord, dx * s, dy * s).rg * 2.0 - 1.0;
    }
    if (sel > 0.001) {
        float s2 = s * 0.73;
        vec3 coord2 = vec3(uv * s2 + vec2(0.37, 0.71), float(layer));
        vec4 a2 = textureGrad(uGroundAlbedo, coord2, dx * s2, dy * s2);
        vec2 t2 = textureGrad(uGroundNormal, coord2, dx * s2, dy * s2).rg * 2.0 - 1.0;
        float second = sel >= 0.999 ? 1.0 : smoothstep(-0.1, 0.1, a2.a - a.a + 2.0 * sel - 1.0);
        a = mix(a, a2, second);
        t = mix(t, t2, second);
    }
    g.detail += weight * a.rgb;
    g.height += weight * a.a;
    g.tilt += weight * (axis == 1 ? vec3(t.x, 0.0, t.y) : axis == 0 ? vec3(0.0, t.y, t.x) : vec3(t.x, t.y, 0.0));
}

// Material von oben (flacher Boden) oder von drei Seiten (Fels, Geröll, Schnee, Erde an Steilwänden)
Ground sampleGround(int layer, bool sides, vec3 pos, vec3 dpx, vec3 dpy, vec3 tw, float pick) {
    Ground g = Ground(vec3(0.0), 0.0, vec3(0.0));
    if (!sides) {
        addProjection(g, layer, pos.xz, dpx.xz, dpy.xz, 1.0, 1, pick);
    } else {
        float sum = 0.0;
        if (tw.y > 0.01) { addProjection(g, layer, pos.xz, dpx.xz, dpy.xz, tw.y, 1, pick); sum += tw.y; }
        if (tw.x > 0.01) { addProjection(g, layer, pos.zy, dpx.zy, dpy.zy, tw.x, 0, pick); sum += tw.x; }
        if (tw.z > 0.01) { addProjection(g, layer, pos.xy, dpx.xy, dpy.xy, tw.z, 2, pick); sum += tw.z; }
        g.detail /= sum;
        g.height /= sum;
        g.tilt /= sum;
    }
    // Mittelwert der Kachel = kleinste Mipmap
    vec3 mean = textureLod(uGroundAlbedo, vec3(0.5, 0.5, float(layer)), 20.0).rgb;
    g.detail /= max(mean, vec3(0.003));
    return g;
}

// Anteile und Grundfarben der Materialien; over() legt ein Material mit Anteil amount über alles bisherige
float weights[kMatCount];
vec3 baseColor[kMatCount];
void over(int layer, float amount, vec3 color) {
    amount = clamp(amount, 0.0, 1.0);
    if (amount <= 0.0) return;
    for (int i = 0; i < kMatCount; ++i) weights[i] *= 1.0 - amount;
    // Liegt das Material schon darunter, mischt sich seine Grundfarbe mit der neuen
    float before = weights[layer];
    baseColor[layer] = (baseColor[layer] * before + color * amount) / (before + amount);
    weights[layer] = before + amount;
}

// Kontaktschatten der Grasbüschel (src/renderer/lighting/GrassContact.h): 0 = frei .. 1 = dicht unter Halmen.
// Nur nah (dort steht das Gras in voller Dichte), zum Rand der Karte hin ausgeblendet
layout(set = 0, binding = 3) uniform sampler2D uGrassContact;
float grassContact(vec3 p, float dist) {
    vec4 area = light.grassContact;
    if (area.w < 0.5 || dist > 15.0) return 0.0;
    vec2 uv = (p.xz - area.xy) * area.z;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return 0.0;
    return min(textureLod(uGrassContact, uv, 0.0).r, 1.0) * (1.0 - smoothstep(11.0, 15.0, dist));
}

// Variante des Shaders (GraphicsPipelineDesc::shaderVariant), Bit 0 = Talstück: der Geländeknoten liegt ganz unter 30 m
// (TerrainRenderer::kValleyTop), der Zweig für die Berge fällt beim Anlegen der Pipeline weg. Je Pixel entschieden
// rechneten ihn Handy-GPUs immer mit (Verzweigungen werden dort oft "flach": beide Seiten, dann auswählen).
// (Bit 1 liest terrain.vert: gröberes Gitter im schlanken Ablauf für Handy-GPUs)
layout(constant_id = 2) const int kTerrainVariant = 0;
const int kTerrainZone = kTerrainVariant & 1;

// ---------------------------------------------------------------------------------------------------------------
// Shaderdetail "einfach" (kSimpleShading: Handys, schwache GPUs)
// ---------------------------------------------------------------------------------------------------------------
// Dieselben Bodenzonen und Farben wie main, aber kompakt. Warum ein eigener Weg statt Abkürzungen in main: dort stehen
// Anteil und Grundfarbe je Material in Arrays, die über Schleifen geändert werden (over, sampleGround für jedes
// Material). Auf Handy-GPUs lagert der Compiler das in langsamen Speicher aus – auf einer Adreno 750 kostete das
// Gelände so ~35 ms je Frame, obwohl das Rauschen selbst nur ~1 ms braucht. Hier stehen die Anteile in zwei Vektoren,
// die Grundfarben werden gleich zu einer gemischt, gelesen werden höchstens zwei Bodentexturen (je einmal, von oben
// bzw. von den Seiten). Ohne: feine Rauschschichten, Blumen, Felsstruktur im Großen (macroRock), Glanz, nasses Ufer.
vec4 simpleMatA; // Anteile Wiese, Erde, Waldboden, Fels (Reihenfolge wie terrainmaterials.glsl)
vec3 simpleMatB; // Anteile Geröll, Schnee, Schlamm
vec3 simpleBase; // gemischte Grundfarbe

// Wie over(): legt ein Material mit Anteil amount über alles bisherige
void simpleOver(int layer, float amount, vec3 color) {
    amount = clamp(amount, 0.0, 1.0);
    simpleMatA *= 1.0 - amount;
    simpleMatB *= 1.0 - amount;
    if (layer < 4) simpleMatA[layer] += amount;
    else simpleMatB[layer - 4] += amount;
    simpleBase = mix(simpleBase, color, amount);
}
float simpleWeight(int layer) { return layer < 4 ? simpleMatA[layer] : simpleMatB[layer - 4]; }

// kMatTile ohne Array-Zugriff mit veränderlichem Index (Werte wie in terrainmaterials.glsl)
float simpleTile(int layer) {
    return layer == kMatDirt ? 2.5 : layer == kMatForest ? 2.0 : layer == kMatRock ? 5.0 : layer == kMatSnow ? 3.0 : 1.6;
}

// Wie sampleGround, nur je Seite eine Lesart der Kachel
Ground simpleGround(int layer, vec3 pos, vec3 dpx, vec3 dpy, vec3 tw) {
    float s = 1.0 / simpleTile(layer);
    // Im Talstück (kTerrainZone 1) immer nur von oben: dort gibt es Fels und Geröll nicht, und die drei Lesarten
    // würden auf Handy-GPUs sonst für jedes Material alle gerechnet (Verzweigung flach); nur an sehr steilen
    // Erdböschungen ist die Kachel dann etwas gestreckt
    bool sides = kTerrainZone != 1 &&
                 (layer == kMatRock || layer == kMatScree || layer == kMatSnow || layer == kMatDirt);
    vec3 w = sides ? tw * step(vec3(0.01), tw) : vec3(0.0, 1.0, 0.0);
    w /= w.x + w.y + w.z;
    Ground g = Ground(vec3(0.0), 0.0, vec3(0.0));
    if (w.y > 0.0) {
        vec3 c = vec3(pos.xz * s, float(layer));
        vec4 a = textureGrad(uGroundAlbedo, c, dpx.xz * s, dpy.xz * s);
        vec2 t = textureGrad(uGroundNormal, c, dpx.xz * s, dpy.xz * s).rg * 2.0 - 1.0;
        g.detail += w.y * a.rgb;
        g.height += w.y * a.a;
        g.tilt += w.y * vec3(t.x, 0.0, t.y);
    }
    if (w.x > 0.0) {
        vec3 c = vec3(pos.zy * s, float(layer));
        vec4 a = textureGrad(uGroundAlbedo, c, dpx.zy * s, dpy.zy * s);
        vec2 t = textureGrad(uGroundNormal, c, dpx.zy * s, dpy.zy * s).rg * 2.0 - 1.0;
        g.detail += w.x * a.rgb;
        g.height += w.x * a.a;
        g.tilt += w.x * vec3(0.0, t.y, t.x);
    }
    if (w.z > 0.0) {
        vec3 c = vec3(pos.xy * s, float(layer));
        vec4 a = textureGrad(uGroundAlbedo, c, dpx.xy * s, dpy.xy * s);
        vec2 t = textureGrad(uGroundNormal, c, dpx.xy * s, dpy.xy * s).rg * 2.0 - 1.0;
        g.detail += w.z * a.rgb;
        g.height += w.z * a.a;
        g.tilt += w.z * vec3(t.x, t.y, 0.0);
    }
    vec3 mean = textureLod(uGroundAlbedo, vec3(0.5, 0.5, float(layer)), 20.0).rgb; // Mittelwert = kleinste Mipmap
    g.detail /= max(mean, vec3(0.003));
    if (layer == kMatMeadow) { // Wiesen-Kachel gedämpft wie in main
        g.detail = mix(vec3(1.0), g.detail, 0.45);
        g.tilt *= 0.5;
    }
    return g;
}

vec3 simpleTerrain() {
    vec2 p = vWorld.xz;
    float height = vWorld.y; // m über dem Tal
    float dist = length(vWorld - scene.cameraPosTime.xyz);
    vec3 dpx = dFdx(vWorld), dpy = dFdy(vWorld);
    float px = max(length(dpx), length(dpy)); // m pro Pixel
    vec3 n = normalize(terrainNormal(p));
    float slope = 1.0 - n.y;
    vec3 tw = pow(abs(n), vec3(4.0));
    tw /= tw.x + tw.y + tw.z;

    // --- Talgrund (wie main: Grasmaske, Feuchte, aufgebrochene Wald-/Wiesengrenze) ---
    float open = vColor.b, lit = vColor.a;
    float moisture = latticeNoise(p * 0.12 + 41.0); // 0 trocken .. 1 feucht
    float breakup = (latticeNoise(p * 0.25 + 13.0) - 0.5) * 0.35 - 0.15 * (moisture - 0.5);
    float cover = open * (0.08 + 0.92 * lit);
    float canopy = (1.0 - smoothstep(0.1, 0.85, lit + breakup)) * (1.0 - smoothstep(0.35, 0.65, cover + 0.2 * breakup));
    float bare = 1.0 - smoothstep(0.0, 0.12, open + breakup * 0.6);
    const vec3 kMoss = vec3(0.060, 0.105, 0.035), kOlive = vec3(0.115, 0.125, 0.050);
    const vec3 kYellowGreen = vec3(0.150, 0.165, 0.060), kGreyGreen = vec3(0.085, 0.100, 0.065);
    float tint = latticeNoise(p * 0.15 + 21.0);
    vec3 blade = grassAlbedo(p);
    vec3 meadow = mix(mix(kGreyGreen, kOlive, smoothstep(0.2, 0.6, tint)), kYellowGreen, smoothstep(0.55, 0.9, tint));
    meadow = mix(meadow, kMoss, smoothstep(0.45, 0.85, moisture) * 0.7);
    meadow = mix(mix(meadow, blade, 0.25), vec3(0.15, 0.13, 0.065), 0.15 + 0.3 * (1.0 - cover));
    simpleMatA = vec4(1.0, 0.0, 0.0, 0.0);
    simpleMatB = vec3(0.0);
    simpleBase = meadow;
    // Waldboden: Laubstreu und Humus, zum Rand hin heller und grüner
    float litter = latticeNoise(p * 0.2 + 3.0);
    vec3 forest = mix(vec3(0.045, 0.034, 0.024), vec3(0.11, 0.08, 0.048), smoothstep(0.3, 0.7, litter))
                * mix(1.1, 0.7, moisture);
    forest = mix(mix(meadow, vec3(0.12, 0.10, 0.06), 0.55), forest, smoothstep(0.55, 1.0, canopy));
    simpleOver(kMatForest, canopy, forest);
    simpleOver(kMatDirt, bare * (1.0 - canopy) * 0.6, mix(vec3(0.17, 0.14, 0.09), vec3(0.09, 0.07, 0.045), moisture));
    simpleOver(kMatDirt, smoothstep(0.30, 0.55, slope), vec3(0.20, 0.16, 0.10)); // steile Hänge
    simpleOver(kMatMud, vColor.g, vec3(0.12, 0.09, 0.055));                      // Teichufer

    // --- Berge (wie main, mit weniger Rauschen) ---
    if (kTerrainZone != 1 && height > 30.0) {
        float large = latticeNoise(p * 0.02);
        float ground = latticeNoise(p * 0.004) - 0.5;
        float cavity = terrainCavity(p);
        float hollow = smoothstep(0.03, 0.45, cavity), crest = smoothstep(0.03, 0.35, -cavity);
        float shadeHollow = (1.0 - 0.3 * hollow) * (1.0 + 0.1 * crest);
        float treeLine = 650.0 + 180.0 * ground + 80.0 * hollow;
        float woods = smoothstep(0.48, 0.58, latticeNoise(p * 0.0025 + 40.0) + 0.12 * hollow - 0.1 * crest)
                    * smoothstep(60.0, 140.0, height)
                    * (1.0 - smoothstep(treeLine - 60.0, treeLine, height)) * (1.0 - smoothstep(0.35, 0.5, slope));
        simpleOver(kMatForest, woods, vec3(0.030, 0.065, 0.035));
        vec3 alpine = mix(blade * vec3(1.1, 1.0, 0.8), vec3(0.20, 0.19, 0.09),
                          smoothstep(0.45, 0.75, large) * 0.6 * (1.0 - hollow));
        simpleOver(kMatMeadow, smoothstep(treeLine - 40.0, treeLine + 100.0, height), alpine * shadeHollow);
        float kind = latticeNoise(p * 0.004 + 7.0) * 0.6 + large * 0.4;
        vec3 rock = mix(vec3(0.22, 0.23, 0.245), vec3(0.37, 0.31, 0.23), smoothstep(0.35, 0.7, kind));
        float sideW = tw.x + tw.z; // Abrinnspuren an Steilwänden (nur die groben)
        float streak = sideW > 0.05 ? (tw.x * latticeNoise(vec2(vWorld.z * 0.065, height * 0.0065))
                                       + tw.z * latticeNoise(vec2(vWorld.x * 0.065, height * 0.0065 + 5.0))) / sideW : 0.5;
        rock *= clamp(0.75 + 0.5 * (mix(0.5, streak, visibleAt(15.0, px)) - 0.5) * sideW, 0.35, 1.4) * shadeHollow;
        float rocky = max(smoothstep(0.30, 0.50, slope + 0.15 * crest - 0.12 * hollow) * smoothstep(30.0, 150.0, height),
                          smoothstep(treeLine + 150.0, treeLine + 400.0, height + 80.0 * (large - 0.5) - 120.0 * hollow));
        float scree = max(smoothstep(0.18, 0.30, slope), hollow * smoothstep(0.12, 0.25, slope)) * (1.0 - rocky)
                    * smoothstep(treeLine - 150.0, treeLine + 50.0, height);
        simpleOver(kMatScree, scree * 0.85, vec3(0.24, 0.225, 0.195) * (0.85 + 0.3 * large) * shadeHollow);
        simpleOver(kMatRock, rocky, rock);
        float snowLine = 1150.0 + 220.0 * ground + 60.0 * (large - 0.5) - 180.0 * hollow + 60.0 * crest;
        float snow = smoothstep(snowLine, snowLine + 80.0, height)
                   * (1.0 - smoothstep(0.40 + 0.15 * hollow, 0.65 + 0.15 * hollow, slope));
        simpleOver(kMatSnow, snow, vec3(0.80, 0.82, 0.86) * (0.93 + 0.1 * large) * (1.0 - 0.15 * hollow));
    }

    // --- Bodentexturen: die zwei Materialien mit dem größten Anteil, nach ihren Anteilen gemischt ---
    int first = kMatMeadow, second = kMatMeadow;
    float w1 = -1.0, w2 = -1.0;
    for (int i = 0; i < kMatCount; ++i) {
        float w = simpleWeight(i);
        if (w > w1) {
            w2 = w1;
            second = first;
            w1 = w;
            first = i;
        } else if (w > w2) {
            w2 = w;
            second = i;
        }
    }
    Ground g = simpleGround(first, vWorld, dpx, dpy, tw);
    vec3 detail = g.detail, tilt = g.tilt;
    if (w2 > 0.05) {
        Ground g2 = simpleGround(second, vWorld, dpx, dpy, tw);
        float b = w2 / (w1 + w2);
        detail = mix(detail, g2.detail, b);
        tilt = mix(tilt, g2.tilt, b);
    }
    vec3 albedo = simpleBase * detail;

    // Grasnarbe statt der ausgedünnten Büschel (wie main, nur die größten Büschel)
    float sward = cover * (1.0 - smoothstep(0.17, 0.24, slope)) * (1.0 - smoothstep(380.0, 420.0, height));
    float thinned = 1.0 - grassKeep(dist);
    if (sward * thinned > 0.01) {
        float tufts = mix(0.5, latticeNoise(p * 0.3 + 41.0), visibleAt(3.5, px)) * 0.3 + 0.35;
        vec3 swardColor = mix(blade, vec3(dot(blade, vec3(0.3, 0.59, 0.11))), 0.25)
                        * mix(vec3(1.0, 0.97, 0.85), vec3(0.8, 0.92, 0.8), moisture) * mix(0.55, 1.3, tufts);
        albedo = mix(albedo, swardColor, sward * thinned * 0.85);
        tilt *= 1.0 - 0.5 * sward * thinned;
    }
    float vary = tint - 0.5; // großflächige Schwankung von Helligkeit und Wärme
    albedo *= vec3(1.0 + 0.16 * vary, 1.0 + 0.1 * vary, 1.0 - 0.06 * vary);
    vec3 shadeNormal = normalize(n + tilt);

    // Licht wie main (Kontakt mit dem Gras dunkelt Himmelslicht und etwas Sonne ab)
    float sunVisible = sunVisibility(vWorld, n, 0.05);
    float indirect = 1.0 - 0.3 * sward;
    sunVisible *= 1.0 - 0.15 * sward;
    float contact = grassContact(vWorld, dist);
    indirect *= 1.0 - 0.55 * contact;
    sunVisible *= 1.0 - 0.45 * contact;
    vec3 col = lighting(albedo, shadeNormal, vColor.r, sunVisible, indirect);
    col = addLocalLight(col, albedo * pointLighting(vWorld, shadeNormal, 0.0, 0.0) * mix(1.0, indirect, 0.5));
    return finalColor(col, vWorld);
}

void main() {
    if (kSimpleShading) { // Spezialisierungskonstante: der Rest von main fällt dann beim Anlegen der Pipeline weg
        outColor = vec4(simpleTerrain(), 1.0);
        return;
    }
    vec2 p = vWorld.xz;
    float height = vWorld.y; // m über dem Tal
    float dist = length(vWorld - scene.cameraPosTime.xyz);
    vec3 dpx = dFdx(vWorld), dpy = dFdy(vWorld);
    float px = max(length(dpx), length(dpy)); // m pro Pixel (auf schrägen Flächen mehr)
    float near = 1.0 - smoothstep(8.0, 35.0, dist);
    vec3 n = normalize(terrainNormal(p));
    float slope = 1.0 - n.y;
    vec3 tw = pow(abs(n), vec3(4.0));
    tw /= tw.x + tw.y + tw.z;

    for (int i = 0; i < kMatCount; ++i) {
        weights[i] = 0.0;
        baseColor[i] = vec3(0.0);
    }

    // --- Talgrund ---------------------------------------------------------------------------------------------
    // Grasmaske (world/Grass.cpp grassMask): dieselbe, nach der das Gras wächst. b = offen (dichte, lückige, kahle
    // Flecken), a = Licht unter den Kronen mit ausgefranstem Rand. Unter den Kronen Waldboden, im Offenen an den
    // wenigen kahlen Stellen Erde; dazwischen Wiese. Ränder mit Rauschen (~4 m und ~1 m) aufgebrochen und von
    // Feuchte und Stämmen geschoben, die Kacheln mischen dann nach ihrer Höhe (Halme wachsen in die Fugen).
    float open = vColor.b, lit = vColor.a;
    // Großräumige Bodenzonen (2-10 m, leicht verbogen, damit die Flecken nicht rund sind): feucht/trocken und
    // moosig. Sie steuern Farbe, Material und Glanz – derselbe Boden sieht so nirgends gleich aus
    vec2 warped = p + vec2(latticeNoise(p * 0.06 + 3.0), latticeNoise(p * 0.06 + 8.0)) * 6.0;
    float moisture = latticeNoise(warped * 0.12 + 41.0) * 0.65 + latticeNoise(warped * 0.35 + 5.0) * 0.35; // 0 trocken .. 1 feucht
    float mossy = smoothstep(0.5, 0.75, latticeNoise(warped * 0.22 + 77.0) * 0.7 + moisture * 0.3);
    // Nähe zu Stämmen (Stammfuß-Raster, 1 = frei): dort Humus und Wurzeln statt Grün
    float trunkNear = dist < 80.0 ? 1.0 - trunkFootOcclusion(p) : 0.0;
    // Grenze Wald/Wiese aufbrechen: Rauschen in zwei Größen (~4 m Zungen, ~1 m Fransen), feucht und an Stämmen
    // reicht der Waldboden weiter hinaus
    float breakup = (latticeNoise(warped * 0.25 + 13.0) - 0.5) * 0.35 + (latticeNoise(p * 1.1 + 2.0) - 0.5) * 0.15
                  - 0.15 * (moisture - 0.5) - 0.5 * trunkNear;
    float cover = open * (0.08 + 0.92 * lit);
    // Waldboden nur, wo wenig Gras wächst (dieselbe Maske wie das Gras): dichtes Gras steht nie auf kahlem Laub –
    // der Rand darf ausfransen, aber nicht unter die Halme wandern
    float canopy = (1.0 - smoothstep(0.1, 0.85, lit + breakup)) * (1.0 - smoothstep(0.35, 0.65, cover + 0.2 * breakup));
    float bare = 1.0 - smoothstep(0.0, 0.12, open + breakup * 0.6);
    // Wiese: kein sattes Einheitsgrün, sondern bewachsener Boden – Moosgrün, Oliv, Gelbgrün, Graugrün, mit Erde
    // durchsetzt; trockene Zonen heller und gelblicher, feuchte dunkler und satter. Gedämpfte Sättigung (gemalt)
    const vec3 kMoss = vec3(0.060, 0.105, 0.035), kOlive = vec3(0.115, 0.125, 0.050);
    const vec3 kYellowGreen = vec3(0.150, 0.165, 0.060), kGreyGreen = vec3(0.085, 0.100, 0.065);
    float tint = latticeNoise(warped * 0.15 + 21.0);
    vec3 meadowColor = mix(mix(kGreyGreen, kOlive, smoothstep(0.2, 0.6, tint)), kYellowGreen, smoothstep(0.55, 0.9, tint));
    meadowColor = mix(meadowColor, kMoss, smoothstep(0.45, 0.85, moisture) * 0.7);
    meadowColor = mix(meadowColor, grassAlbedo(p), 0.25); // passend zu den Halmen darüber
    weights[kMatMeadow] = 1.0;
    // je lichter das Gras, desto erdiger
    baseColor[kMatMeadow] = mix(meadowColor, vec3(0.15, 0.13, 0.065), 0.15 + 0.3 * (1.0 - cover));
    // Moosiger Boden in der Wiese: Laubstreu-Kachel, grün eingefärbt (Pflanzenreste, kurzes Moos statt Halmteppich)
    over(kMatForest, mossy * 0.75 * (1.0 - canopy), mix(kMoss, kOlive, 0.4) * 1.4);
    // Trockene, lichte Stellen: erdig durchscheinend (Erd-Kachel, olivbraun)
    float dryPatch = smoothstep(0.62, 0.85, latticeNoise(warped * 0.3 + 61.0)) * (1.0 - moisture) * (1.0 - canopy);
    over(kMatDirt, dryPatch * 0.55, vec3(0.16, 0.14, 0.08));

    // Waldboden: Laubstreu (warm braun) und Humus (fast schwarz) in Flecken von ~5 m, feucht dunkler, an den
    // Stämmen Humus und Wurzelerde; dazwischen Moospolster
    float litter = latticeNoise(warped * 0.2 + 3.0);
    vec3 forestColor = mix(vec3(0.045, 0.034, 0.024), vec3(0.11, 0.08, 0.048), smoothstep(0.3, 0.7, litter));
    forestColor = mix(forestColor, vec3(0.13, 0.10, 0.06), smoothstep(0.7, 0.9, latticeNoise(warped * 0.45 + 9.0)) * 0.6); // trockenes Laub
    forestColor *= mix(1.1, 0.7, moisture);                    // feucht dunkler
    forestColor = mix(forestColor, vec3(0.035, 0.026, 0.018), trunkNear * 0.6); // Humus am Stamm
    // Zum Rand hin heller und grüner (Streu mit Gras- und Moosresten): nur der Kern unter dichten Kronen ist dunkel,
    // so läuft der Waldboden aus, statt als dunkler Fleck abzubrechen
    float core = smoothstep(0.55, 1.0, canopy);
    forestColor = mix(mix(baseColor[kMatMeadow], vec3(0.12, 0.10, 0.06), 0.55), forestColor, core);
    over(kMatForest, canopy, forestColor);
    // Kahle Kerne im Offenen: Erde, nur halb deckend (Gras wächst hinein), trocken bis dunkel-feucht
    over(kMatDirt, bare * (1.0 - canopy) * 0.6, mix(vec3(0.17, 0.14, 0.09), vec3(0.09, 0.07, 0.045), moisture));
    // Moos auf dem Waldboden: gedecktes Grün in Polstern (~3 m, nur wo es feucht ist; nicht direkt am Stamm)
    float moss = smoothstep(0.55, 0.8, latticeNoise(p * 0.33 + 77.0)) * smoothstep(0.4, 0.7, moisture) * (1.0 - trunkNear);
    over(kMatMeadow, canopy * moss * 0.8, kMoss * 0.8);
    // Steile Hänge: Erde mit Kieseln
    over(kMatDirt, smoothstep(0.30, 0.55, slope), vec3(0.20, 0.16, 0.10) * (0.85 + 0.3 * latticeNoise(p * 0.05 + 3.0)));
    // Schlammiges Ufer am Teich
    over(kMatMud, vColor.g, vec3(0.12, 0.09, 0.055));

    // --- Berge: Wald an den unteren Hängen, darüber Matten, Geröll, Fels, oben Schnee ---------------------------
    // Erst ab 30 m über dem Tal (darunter wirkt nichts davon): spart auf dem Talgrund fast alles Rauschen
    if (kTerrainZone != 1 && height > 30.0) {
        float large = triNoise(vWorld, tw, 0.02, 0.0); // ~50 m: Farbflecken
        float ground = latticeFbm(p * 0.004) - 0.5;
        // Mulden und Grate aus der Form (vorberechnet, terrain.glsl): gliedern den Hang in jeder Entfernung
        float cavity = terrainCavity(p);
        float hollow = smoothstep(0.03, 0.45, cavity), crest = smoothstep(0.03, 0.35, -cavity);
        float shadeHollow = (1.0 - 0.3 * hollow) * (1.0 + 0.1 * crest); // Mulden dunkler, Grate fangen Licht

        // Wald (dunkel, bläulich grün) in großen Flecken bis zur Baumgrenze, lieber in Mulden: aus der Ferne eine
        // Fläche dunkler Kronen
        float treeLine = 650.0 + 180.0 * ground + 80.0 * hollow;
        float forest = smoothstep(0.48, 0.58, latticeFbm(p * 0.0025 + 40.0) + 0.12 * hollow - 0.1 * crest)
                     * smoothstep(60.0, 140.0, height)
                     * (1.0 - smoothstep(treeLine - 60.0, treeLine, height)) * (1.0 - smoothstep(0.35, 0.5, slope));
        float crowns = mix(1.0, 0.6 + 0.8 * latticeNoise(p * 0.3), visibleAt(3.5, px)); // einzelne Kronen getupft
        over(kMatForest, forest, vec3(0.030, 0.065, 0.035) * (0.85 + 0.3 * latticeNoise(p * 0.03)) * crowns);

        // Bergmatten über der Baumgrenze: Flecken von saftig bis trocken, in Mulden grüner
        vec3 meadow = grassAlbedo(p) * vec3(1.1, 1.0, 0.8);
        meadow = mix(meadow, vec3(0.20, 0.19, 0.09), smoothstep(0.45, 0.75, large) * 0.6 * (1.0 - hollow));
        over(kMatMeadow, smoothstep(treeLine - 40.0, treeLine + 100.0, height), meadow * shadeHollow);

        // Fels: mehrere Gesteinstöne in großen Flecken (grau-bläulich, ocker, dunkel), darauf senkrechte
        // Abrinnspuren an Steilwänden und Schichtbänder
        float kind = latticeNoise(p * 0.004 + 7.0) * 0.6 + large * 0.4;
        vec3 rockBase = mix(vec3(0.22, 0.23, 0.245), vec3(0.37, 0.31, 0.23), smoothstep(0.35, 0.7, kind));
        rockBase = mix(rockBase, vec3(0.13, 0.125, 0.12), smoothstep(0.55, 0.8, latticeNoise(p * 0.009 + 21.0)) * 0.7);
        // Abrinnspuren: Rauschen von der Seite, senkrecht 10x gestreckt (~15 m breit, ~150 m lang; fein ~4 m)
        float sideW = tw.x + tw.z;
        float streak = sideW > 0.05 ? (tw.x * latticeNoise(vec2(vWorld.z * 0.065, height * 0.0065))
                                       + tw.z * latticeNoise(vec2(vWorld.x * 0.065, height * 0.0065 + 5.0))) / sideW : 0.5;
        float streakFine = sideW > 0.05 ? (tw.x * latticeNoise(vec2(vWorld.z * 0.25, height * 0.025 + 9.0))
                                           + tw.z * latticeNoise(vec2(vWorld.x * 0.25, height * 0.025 + 3.0))) / sideW : 0.5;
        float streaks = mix(0.5, streak, visibleAt(15.0, px)) * 0.7 + mix(0.5, streakFine, visibleAt(4.0, px)) * 0.3;
        float warp = 30.0 * large + dot(p, vec2(0.03, -0.02));
        float bandsCoarse = latticeNoise(vec2((height + warp) * 0.055, 7.0)) * visibleAt(18.0, px);
        float strata = latticeNoise(vec2((height + warp) * 0.17, 3.0)) * visibleAt(6.0, px);
        float tone = 0.75 + 0.5 * (streaks - 0.5) * sideW + 0.35 * (bandsCoarse - 0.25) + 0.25 * (strata - 0.5);
        vec3 rock = rockBase * clamp(tone, 0.35, 1.4) * shadeHollow;
        rock = mix(rock, rock * vec3(0.85, 1.0, 0.7), smoothstep(0.6, 0.85, large) * 0.5 * (1.0 - crest)); // Flechten

        // Fels auf Steilem und Graten, in Mulden halten sich Matten und Geröll
        float rocky = max(smoothstep(0.30, 0.50, slope + 0.15 * crest - 0.12 * hollow) * smoothstep(30.0, 150.0, height),
                          smoothstep(treeLine + 150.0, treeLine + 400.0, height + 80.0 * (large - 0.5) - 120.0 * hollow));

        // Geröll am Fuß der Felsen und in Rinnen
        float scree = max(smoothstep(0.18, 0.30, slope), hollow * smoothstep(0.12, 0.25, slope)) * (1.0 - rocky)
                    * smoothstep(treeLine - 150.0, treeLine + 50.0, height);
        over(kMatScree, scree * 0.85, vec3(0.24, 0.225, 0.195) * (0.85 + 0.3 * large) * shadeHollow);
        over(kMatRock, rocky, rock);
        // Schnee auf flacheren Stellen weit oben, in Mulden und Rinnen tiefer hinab, auf Graten weggeweht
        float snowLine = 1150.0 + 220.0 * ground + 60.0 * (large - 0.5) - 180.0 * hollow + 60.0 * crest;
        float snow = smoothstep(snowLine, snowLine + 80.0, height)
                   * (1.0 - smoothstep(0.40 + 0.15 * hollow, 0.65 + 0.15 * hollow, slope));
        over(kMatSnow, snow, vec3(0.80, 0.82, 0.86) * (0.93 + 0.1 * large) * (1.0 - 0.15 * hollow));
    }

    // --- Texturen lesen und nach Höhe mischen ----------------------------------------------------------------
    // Jedes Material mit nennenswertem Anteil wird gelesen; im Übergang gewinnt, was in seiner Kachel höher liegt
    // (Kiesel ragen aus dem Gras, Gras wächst in die Fugen)
    // Welche Lesart der Kacheln (addProjection): Flecken von ~20 m, Rand etwas unruhig. Größer als eine Pixelgruppe
    // der GPU auch in der Ferne – sonst rechnen benachbarte Pixel beide Zweige
    float pick = latticeNoise(p * 0.05) * 0.85 + latticeNoise(p * 0.4 + 9.0) * 0.15;
    Ground ground[kMatCount];
    float score[kMatCount];
    float best = -1.0;
    for (int i = 0; i < kMatCount; ++i) {
        score[i] = -1.0;
        if (weights[i] < 0.004) continue;
        bool sides = i == kMatRock || i == kMatScree || i == kMatSnow || i == kMatDirt;
        ground[i] = sampleGround(i, sides, vWorld, dpx, dpy, tw, pick);
        score[i] = weights[i] + 0.5 * ground[i].height;
        best = max(best, score[i]);
    }
    // In der Ferne sind die Kacheln zu ihrem Mittelwert verschwommen, die Höhe sagt dort nichts mehr: dann weich
    // nach den Anteilen mischen (sonst harte Ränder wie ausgeschnitten)
    float far = smoothstep(0.015, 0.06, px);
    // Breite des Übergangs: am Berg schmal (Gras zwischen Steinen), im Tal breiter – Wald- und Wiesenboden gehen
    // dort weich ineinander über, statt an den Kacheln hart zu wechseln
    float window = height < 30.0 ? 0.5 : 0.2;
    float sharpTotal = 0.0;
    for (int i = 0; i < kMatCount; ++i)
        if (score[i] >= 0.0) sharpTotal += max(score[i] - (best - window), 0.0);
    vec3 albedo = vec3(0.0), tilt = vec3(0.0);
    for (int i = 0; i < kMatCount; ++i) {
        if (score[i] < 0.0) continue;
        float b = mix(max(score[i] - (best - window), 0.0) / max(sharpTotal, 1e-4), weights[i], far);
        // Wiesen-Kachel (Halme, sehr feinkörnig) nur gedämpft: voll wirkte sie wie Teppich; Form und Farbe kommen von
        // den Bodenzonen und den echten Halmen darüber
        vec3 detail = i == kMatMeadow ? mix(vec3(1.0), ground[i].detail, 0.45) : ground[i].detail;
        albedo += b * baseColor[i] * detail;
        tilt += b * ground[i].tilt * (i == kMatMeadow ? 0.5 : 1.0);
    }

    // Vereinzelte Blumen (gelb und weiß) auf der Wiese im Tal
    vec2 cell = floor(p * 1.5);
    vec2 inCell = fract(p * 1.5);
    vec2 flowerPos = vec2(hash12(cell + 3.0), hash12(cell + 5.0)) * 0.6 + 0.2;
    float flower = step(0.965, hash12(cell)) * (1.0 - smoothstep(0.05, 0.09, length(inCell - flowerPos))) * near
                 * weights[kMatMeadow] * step(height, 30.0);
    vec3 flowerColor = hash12(cell + 11.0) > 0.5 ? vec3(0.85, 0.65, 0.05) : vec3(0.80, 0.80, 0.75);
    albedo = mix(albedo, flowerColor, flower);

    // Felsstruktur, die auch aus der Ferne trägt (macroRock): Licht und Farbe der Felsen
    if (weights[kMatRock] > 0.02) {
        vec4 macro = macroRock(vWorld, dpx, dpy, tw);
        float r = weights[kMatRock];
        tilt += macro.xyz * r;
        albedo *= mix(1.0, macro.w, r);
    }
    vec3 shadeNormal = normalize(n + tilt);

    // Grasnarbe statt der ausgedünnten Büschel (src/renderer/GrassData.h): wo Gras wächst, wird der Boden im selben Maß,
    // wie die Büschel mit der Entfernung weniger werden, zur Farbe und Struktur des Grases – Halmfarbe (grassAlbedo wie
    // grass.vert), dunkle Lücken und hellere Büschelköpfe (~1 m und ~0,3 m, nur solange sie mehrere Pixel groß sind).
    // Nah steht das echte Gras darüber, ab ~75 m trägt der Boden die Wiese allein – ohne Linie dazwischen.
    // sward = Anteil Gras an dieser Stelle (dieselbe Maske wie das Gras; kein Gras an steilen Hängen und hoch am Berg)
    float sward = cover * (1.0 - smoothstep(0.17, 0.24, slope)) * (1.0 - smoothstep(380.0, 420.0, height));
    float thinned = 1.0 - grassKeep(dist);
    if (sward * thinned > 0.01) {
        float tufts = mix(0.5, latticeNoise(p * 0.3 + 41.0), visibleAt(3.5, px)) * 0.3
                    + mix(0.5, latticeNoise(p * 1.1 + 17.0), visibleAt(1.0, px)) * 0.45
                    + mix(0.5, latticeNoise(p * 3.3 + 29.0), visibleAt(0.3, px)) * 0.25;
        // Halme wirken durch ihre eigene Schattierung matter als ihre Grundfarbe: etwas entsättigt
        vec3 swardColor = grassAlbedo(p);
        swardColor = mix(swardColor, vec3(dot(swardColor, vec3(0.3, 0.59, 0.11))), 0.25)
                   * mix(vec3(1.0, 0.97, 0.85), vec3(0.8, 0.92, 0.8), moisture) * mix(0.55, 1.3, tufts);
        albedo = mix(albedo, swardColor, sward * thinned * 0.85);
        tilt *= 1.0 - 0.5 * sward * thinned; // Halme verdecken das Relief der Bodenkachel
        shadeNormal = normalize(n + tilt);
    }

    // Farbvariation: leichte, großflächige Schwankung von Helligkeit und Wärme (~10 m), damit derselbe Boden nicht
    // überall gleich aussieht – gemalt, nicht gekachelt
    float vary = latticeNoise(p * 0.11 + 5.0) - 0.5;
    albedo *= vec3(1.0 + 0.16 * vary, 1.0 + 0.1 * vary, 1.0 - 0.06 * vary);

    // Glanz je Material (Anteil des gespiegelten Lichts): Wiese matt, Waldboden und Erde kaum, Fels etwas, Schlamm
    // feucht, Schnee leicht schimmernd. Fleckig verteilt (~8 m): mal eine feuchtere, mal eine trockene Stelle.
    const float kGloss[kMatCount] = float[kMatCount](0.0, 0.03, 0.02, 0.05, 0.035, 0.08, 0.12);
    float gloss = 0.0;
    for (int i = 0; i < kMatCount; ++i) gloss += weights[i] * kGloss[i];
    gloss *= mix(0.3, 1.7, latticeNoise(p * 0.13 + 21.0));
    // Feuchter Boden im Tal (Bodenzonen oben) glänzt matt: dunkle Erde und Humus mehr als Gras
    if (height < 30.0)
        gloss += smoothstep(0.55, 0.85, moisture) * 0.06 * (weights[kMatForest] + weights[kMatDirt] + 0.3 * weights[kMatMeadow]);

    // Ohne Raytracing dunkelt die vorberechnete Verdeckung unter den Kronen auch die Sonne ab, mit Raytracing
    // übernimmt das der echte Schatten. Der Schattentest nimmt die glatte Normale (sonst Streifen durch das Relief).
    // Nasser Uferstreifen: der Boden knapp über der Wasserlinie ist feucht – dunkler, satter und glänzend. Oben
    // ausgefranst; bei Wind reicht er höher (die Wellen schwappen weiter hinauf). Unter Wasser ist alles nass.
    float wet = 0.0;
    // Nur, wo das Gitter Ufer meldet (vColor.g, nahe der echten Uferlinie): sonst gälte tiefer liegender Hang um einen
    // Teich auf einer Kuppe als nass
    float nearShore = smoothstep(0.0, 0.08, vColor.g);
    if (light.pond.w > 0.0 && nearShore > 0.0 && distance(p, light.pond.xz) < light.pond.w + 3.0) {
        float above = height - light.pond.y;
        float reach = 0.05 + 0.08 * light.wind.z + 0.05 * latticeNoise(p * 1.7); // m über dem Wasser
        wet = (1.0 - smoothstep(reach * 0.5, reach, above)) * nearShore;
        albedo *= mix(vec3(1.0), vec3(0.6, 0.57, 0.52), wet); // nass: dunkler, eher wärmer
        // Darüber ein schmaler Saum feuchter Erde (bis ~0,2 m über dem nassen Rand – das Gelände um den Teich ist flach,
        // mehr träfe gleich die ganze Wiese): etwas dunkler und matt glänzend
        // (unter 0,3 m: das eingeebnete Umland liegt 0,35 m über dem Wasser und bleibt trocken)
        float damp = (1.0 - smoothstep(reach, min(reach + 0.2, 0.3), above)) * (1.0 - wet) * nearShore;
        albedo *= mix(1.0, 0.85, damp);
        gloss = max(gloss, 0.08 * damp);
    }

    float sunVisible = sunVisibility(vWorld, n, 0.05);
    // Kontakt mit Gras und Stämmen:
    // - Gras: die Halme nehmen dem Boden Himmelslicht und etwas Sonne (dünne Halme, die kein Schatten zeigt). Nah ist
    //   das der Boden zwischen den Büscheln, fern die Grasnarbe, die sich selbst verschattet – daher in jeder
    //   Entfernung gleich (sonst wird die Wiese dort, wo das Gras ausdünnt, auf einmal heller).
    // - Stammfuß: weniger Himmelslicht (trunkFootOcclusion), nur nah
    // Beides dunkelt nur das indirekte Licht ab bzw. die Sonne wenig – der Wald soll nicht dunkler werden.
    float indirect = 1.0 - 0.3 * sward;
    sunVisible *= 1.0 - 0.15 * sward;
    // - Nah zusätzlich unter jedem Büschel (GrassContact): dort stehen die Halme dicht, der Boden dazwischen bekommt
    //   kaum Himmel – so steht das Gras auf dem Boden, statt darüber zu schweben
    float contact = grassContact(vWorld, dist);
    indirect *= 1.0 - 0.55 * contact;
    sunVisible *= 1.0 - 0.45 * contact; // Gras wirft keine Schatten in Shadow Maps und RT-Szene
    if (dist < 60.0 && height < 30.0) indirect *= mix(trunkFootOcclusion(p), 1.0, smoothstep(40.0, 60.0, dist));
    vec3 col = lighting(albedo, shadeNormal, vColor.r, sunVisible, indirect);
    col = addLocalLight(col, albedo * pointLighting(vWorld, shadeNormal, 0.0, 0.0) * mix(1.0, indirect, 0.5)); // Fackeln
    if (gloss > 0.002) {
        // Schwacher Glanz (raue Oberfläche): je glänzender, desto schärfer. Nicht zu breit – flach im Gegenlicht
        // läge sonst ein milchiger Schimmer über der ganzen Fläche
        vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
        vec3 h = normalize(scene.sunDir.xyz + v);
        float shininess = mix(20.0, 60.0, clamp(gloss * 6.0, 0.0, 1.0));
        float spec = pow(max(dot(shadeNormal, h), 0.0), shininess) * (shininess + 8.0) / 25.0;
        col += kSunColor * spec * gloss * sunVisible * step(0.0, dot(n, scene.sunDir.xyz));
    }
    if (wet > 0.0) {
        // Glanz: Sonnenlicht und ein Hauch Himmel, gespiegelt an der feuchten (fast glatten) Oberfläche
        vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
        vec3 wetNormal = normalize(mix(shadeNormal, n, 0.6));
        vec3 r = reflect(-v, wetNormal);
        float fresnel = 0.04 + 0.96 * pow(1.0 - max(dot(wetNormal, v), 0.0), 5.0);
        vec3 shine = kSunColor * pow(max(dot(r, scene.sunDir.xyz), 0.0), 80.0) * 1.2
                   * sunVisible + skyColor(r) * fresnel * 0.12;
        col += shine * wet * wet;
    }
    outColor = vec4(finalColor(col, vWorld), 1.0);
}
