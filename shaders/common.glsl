// Gemeinsamer Code der Welt-Shader (per #include eingebunden).
// Mit -DRAY_SHADOWS übersetzt entsteht die Variante mit Raytracing-Schatten, mit -DMAP_SHADOWS die mit Shadow Maps
// (siehe shadow.glsl). (Für Raytracing muss GL_EXT_ray_query in der Hauptdatei vor dem #include stehen.)
#if defined(RAY_SHADOWS) || defined(MAP_SHADOWS)
const bool kSunShadows = true; // sunVisibility() liefert echte Schatten
#else
const bool kSunShadows = false;
#endif

// Shaderdetail "einfach" (Renderer::setSimpleShading, TargetFormat::simpleShading): wird beim Anlegen der Pipeline
// gesetzt. Teure Feinheiten (viele Rauschschichten, zusätzliche Texturzugriffe) fallen dann weg – für schwache GPUs
// und Handys, deren Pixel-Shader sonst den Großteil der Frame-Zeit kosten
layout(constant_id = 1) const bool kSimpleShading = false;

// muss zu SceneConstants in src/renderer/SceneConstants.h passen
layout(push_constant) uniform Scene {
    mat4 viewProj;
    vec4 cameraPosTime; // xyz = Kamera, w = Zeit in s
    vec4 fogColor;      // rgb = Horizont-/Nebelfarbe (linear), a = Nahebene der Kamera (m)
    vec4 sunDir;        // xyz = Richtung zur Sonne (normiert), w = 1: Szenenkopie (Tiefe) in diesem Frame gültig,
                        // -1: Reflection Probe wird gezeichnet (ohne Wind), -2: planare Spiegelung (mirrorclip.glsl)
    vec4 zenithColor;   // rgb = Himmelsfarbe oben (linear), a = Fernebene der Kamera (m)
} scene;
// scene.sunDir ist die Hauptlichtquelle: tagsüber die Sonne, nachts der Mond (auch für die Schatten)

// Licht dieses Frames (Tageszeit), muss zu FrameLightData in src/renderer/Renderer.cpp passen
layout(set = 0, binding = 0) uniform FrameLight {
    vec4 keyColor;      // rgb = Farbe und Stärke der Hauptlichtquelle (Mittagssonne ~ 1, 0.87, 0.68)
    vec4 ambientSky;    // rgb = Himmelslicht von oben, a = Nacht 0..1 (Sterne)
    vec4 ambientGround; // rgb = vom Boden zurückgeworfenes Licht
    vec4 sunDisc;       // xyz = Richtung zur Sonne, w = Sichtbarkeit der Scheibe
    vec4 moon;          // xyz = Richtung zum Mond, w = Phase (0 Neumond, 0.5 Vollmond)
    vec4 moonVisible;   // x = Sichtbarkeit der Mondscheibe
    vec4 clouds;        // x = Bedeckung 0..1, yz = Verschiebung durch den Wind (m), w = Schleierwolken 0..1
    mat4 cloudPrevViewProj; // Kamera des letzten Frames (clouds.frag: zeitliche Glättung)
    vec4 cloudHistory;  // x = Frame-Zähler 0..63, y = 1: Wolkenbild des letzten Frames gültig, zw = Wind seither (m)
    vec4 cloudQuality;  // Detailstufe der Wolken: x = volle Proben je Strahl, y = Schritte des Lichtwegs, z = Faktor feine Schrittweite
    vec4 shafts;        // Lichtstrahlen: x = 0 aus / 1 Bildraum / 2 + volumetrisch, y = 1: Wolkenbild gültig, z = Stärke
    vec4 wind;          // xy = Richtung, wohin er weht (x, z der Welt), z = Stärke 0..1, w = Böenmuster verschoben x (m)
    vec4 windGust;      // x = Böenmuster verschoben z (m), y = Bodennebel 0..1 (morgens dicht, SkyLight.cpp)
    vec4 pond;          // xz = Mitte des Teichs, y = Wasserspiegel (m), w = Radius (0 = kein Teich)
    vec4 debug;         // x = Wasser-Ansicht: 0 normal, 1 Fresnel, 2 Normalen, 3 nur Spiegelung, 4 SSR-Sicherheit;
                        // y = Bildansicht (Renderer::setPostView): 1 = nur Umgebungsverdeckung;
                        // z = 1: ssaoapply.frag überträgt die Szenenkopie (ohne MSAA), w = 1: Verdeckung gilt
    vec4 mirror;        // planare Spiegelung: x = Höhe der Wasserfläche (m), y = 1: Spiegelbild in diesem Frame gültig
    vec4 grassBendArea; // Gras weicht aus: Rechteck um alle Punkte (min x, min z, max x, max z; m), leer = keine
    vec4 terrainShadow; // Gelände-Schattenkarte (terrainShade): xy = Ecke (m), z = 1 / Kantenlänge (1/m), w = 1: gültig
    vec4 grassContact;  // Kontaktschatten des Grases (terrain.frag): xy = Ecke (m), z = 1 / Kantenlänge (1/m), w = 1: gültig
    vec4 grassBenders[64]; // xyz Fußpunkt (m), w Stärke 0..1 (unbenutzte: 0); kMaxGrassBenders in GrassData.h
} light;

// Punktlichter nach Clustern (Clustered Forward, src/renderer/lighting/LightClusters.h). Muss zu GpuPointLights
// passen. Je Cluster (Kachel des Bildes x Tiefenscheibe) eine Liste der Lichter, die ihn erreichen.
const int kLightTilesX = 16, kLightTilesY = 9, kLightSlices = 24, kMaxPointLights = 256;
const float kLightFar = 300.0; // m, LightClusters::kFar
struct PointLightData {
    vec4 posRadius;   // xyz Lage (m), w Reichweite (m)
    vec4 colorShadow; // rgb Farbe x Stärke (linear), a Schatten-Index (-1 = keiner; für später)
};
layout(set = 0, binding = 1, std430) readonly buffer PointLights {
    mat4 view;     // Kamera, für die die Cluster gelten
    vec4 frustum;  // x, y = tan(halbes Sichtfeld) waagerecht, senkrecht; z = Scheiben je ln(Tiefe); w = Nahgrenze (m)
    uvec4 counts;  // x = Anzahl Lichter
    PointLightData lights[kMaxPointLights];
    uint clusters[kLightTilesX * kLightTilesY * kLightSlices]; // Bits 0-23 erster Index, 24-31 Anzahl
    uint indices[];
} pointLights;

// Gelände-Schattenkarte (src/renderer/lighting/TerrainShadow.h): r = Höhe, ab der die Sonne über die Berge kommt (m),
// g = Entfernung des verdeckenden Bergs (m)
layout(set = 0, binding = 2) uniform sampler2D uTerrainShadow;

// ---------------------------------------------------------------------------
// Rauschen
// ---------------------------------------------------------------------------
uint hashU(uvec2 p) {
    uint h = p.x * 1597334673u ^ p.y * 3812015801u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

// Zufallswert 0..1 pro ganzzahliger Zelle
float hash12(vec2 p) {
    return float(hashU(uvec2(ivec2(floor(p))))) * (1.0 / 4294967295.0);
}

// Weiches Wertrauschen 0..1
float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i);
    float b = hash12(i + vec2(1, 0));
    float c = hash12(i + vec2(0, 1));
    float d = hash12(i + vec2(1, 1));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += amp * valueNoise(p);
        p = p * 2.03 + 17.1;
        amp *= 0.5;
    }
    return sum / 0.9375;
}

// Dasselbe Wertrauschen aus der Textur (src/renderer/passes/NoiseLattice.h): je Gitterzelle steht dort der Wert von
// hash12, die vier Ecken kommen mit einem Zugriff. Gleiches Muster wie valueNoise (auf 8 Bit gerundet), aber ohne die
// vier Integer-Hashes – für alles, was je Pixel oft rauscht (Gelände, Wasser, Wolkenschatten, Dunst). Nur in
// Pipelines mit Set 0 (FrameLight); Back-Shader und was genau zum C++-Code passen muss (Wind) nehmen valueNoise.
layout(set = 0, binding = 5) uniform sampler2D uNoiseLattice;
const float kNoiseLatticeSize = 2048.0; // NoiseLattice::kSize

float latticeNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    // Punkt zwischen den vier Texeln der Zelle: textureGather liefert (0,1), (1,1), (1,0), (0,0)
    vec4 g = textureGather(uNoiseLattice, (i + 1.0) / kNoiseLatticeSize);
    return mix(mix(g.w, g.z, u.x), mix(g.x, g.y, u.x), u.y);
}

float latticeFbm(vec2 p) {
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += amp * latticeNoise(p);
        p = p * 2.03 + 17.1;
        amp *= 0.5;
    }
    return sum / 0.9375;
}

// ---------------------------------------------------------------------------
// Wind (src/world/Wind.h): Richtung und Stärke des Frames, Böen als Flecken, die mit dem Wind übers Land ziehen.
// gustNoise/windGust rechnen genau wie in Wind.cpp (gleicher Hash) – der Ton hört die Böe, die das Gras zeigt.
// ---------------------------------------------------------------------------
const float kWindGustCell = 32.0; // m, wie in Wind.h
const int   kWindGustCells = 64;

// Wertrauschen, wiederholt sich nach period Zellen (Zweierpotenz): das Muster lässt sich so nahtlos verschieben
float gustNoise(vec2 p, int period) {
    vec2 i = floor(p), f = p - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i);
    int m = period - 1;
    float a = float(hashU(uvec2(c & m))) * (1.0 / 4294967295.0);
    float b = float(hashU(uvec2((c + ivec2(1, 0)) & m))) * (1.0 / 4294967295.0);
    float d0 = float(hashU(uvec2((c + ivec2(0, 1)) & m))) * (1.0 / 4294967295.0);
    float d1 = float(hashU(uvec2((c + ivec2(1, 1)) & m))) * (1.0 / 4294967295.0);
    return mix(mix(a, b, u.x), mix(d0, d1, u.x), u.y);
}

// Böe an xz: 0 (zwischen den Böen) .. 1 (mitten in einer Böe)
float windGust(vec2 xz) {
    vec2 p = (xz - vec2(light.wind.w, light.windGust.x)) / kWindGustCell;
    float n = 0.65 * gustNoise(p, kWindGustCells) + 0.35 * gustNoise(p * 2.0 + 0.5, kWindGustCells * 2);
    return smoothstep(0.35, 0.75, n);
}

// Stärke vor Ort samt Böe (0..~1,4), wie windLocal in Wind.h
float windLocal(vec2 xz) { return light.wind.z * (0.55 + 0.9 * windGust(xz)); }

// 0, während die Reflection Probe gezeichnet wird: dort stehen Bäume und Gras still (ihre Seiten werden nur ab und zu
// neu gezeichnet – mit Wind spränge das Spiegelbild von Lage zu Lage), sonst 1
float windActive() { return scene.sunDir.w < -0.5 && scene.sunDir.w > -1.5 ? 0.0 : 1.0; } // Probe: ohne Wind

// Richtung vor Ort: die des Frames, um bis zu ±10° verdreht (Flecken von gut 100 m, wandern mit den Böen; 16
// Zellen zu 128 m = dieselbe Wiederholung wie das Böenmuster) – nicht alles neigt sich exakt parallel
vec2 windDir(vec2 xz) {
    float turn = (gustNoise((xz - vec2(light.wind.w, light.windGust.x)) / 128.0 + 7.5, 16) - 0.5) * 0.35;
    float c = cos(turn), s = sin(turn);
    return vec2(c * light.wind.x - s * light.wind.y, s * light.wind.x + c * light.wind.y);
}

// ---------------------------------------------------------------------------
// Himmel, Nebel, Licht
// ---------------------------------------------------------------------------
// Farbe der Hauptlichtquelle: warme Sonne, abends rötlich, nachts kühles Mondlicht (src/game/SkyLight.cpp).
// Umlicht bewusst schwach, damit Schatten satt bleiben (Art Design: eher Gemälde als Sommerprospekt).
#define kSunColor (light.keyColor.rgb)

// Umlicht aus der Richtung der Normale: oben Himmel (kühl), unten von der Wiese zurückgeworfen (warm, dunkel)
vec3 ambientLight(vec3 n) {
    return mix(light.ambientGround.rgb, light.ambientSky.rgb, n.y * 0.5 + 0.5);
}

#include "tonemap.glsl"

// Gemeinsame Farbabstimmung für alles, was die Welt zeichnet (Himmel, Gelände, Bäume, Figuren):
// nimmt tagsüber nur wenig Sättigung heraus (die Farbtabellen in post.frag machen die Farben kräftig und lenken sie;
// sehr Kräftiges soll dabei nicht ins Grelle kippen). Farben linear.
// Nachts zusätzlich blasser und leicht bläulich – so sieht das Auge im Dunkeln (Farben verschwinden zuerst). Nicht im
// Schein einer Fackel: dort sieht das Auge wieder Farben, das warme Licht soll warm bleiben (gLocalLightShare).
// Linear (darf auf addiertes oder vormultipliziertes Licht).
float gLocalLightShare = 0.0; // Anteil der Punktlichter an der Helligkeit dieses Pixels (addLocalLight), 0..1
vec3 gradeLinear(vec3 col) {
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    float night = light.ambientSky.a * (1.0 - gLocalLightShare);
    vec3 grey = luma * mix(vec3(1.0), vec3(0.78, 0.88, 1.15), night);
    return max(mix(grey, col, mix(0.95, 0.45, night)), 0.0);
}

// Letzte Farbstufe jedes Welt-Shaders: nur die Abstimmung. Das Bild ist ein HDR-Zwischenbild (RGBA16F, Werte über 1
// bleiben erhalten); die Schulter (tonemap.glsl), Bloom, LUT und Vignette kommen danach in einem Durchgang über das
// ganze Bild (post.frag, PostProcess)
vec3 grade(vec3 col) { return gradeLinear(col); }

// Für vormultiplizierte Farbe (Wolken: Licht schon mal Deckung): abgestimmt wird die Farbe selbst, nicht das Produkt
vec3 gradePremultiplied(vec3 col, float coverage) {
    return coverage > 1e-4 ? grade(col / coverage) * coverage : vec3(0.0);
}

// Himmelsfarbe in Blickrichtung (ohne Sonnenscheibe)
vec3 skyColor(vec3 dir) {
    dir = normalize(dir);
    vec3 col = mix(scene.fogColor.rgb, scene.zenithColor.rgb, pow(clamp(dir.y, 0.0, 1.0), 0.45));
    // unter dem Horizont etwas dunkler (sieht man nur jenseits des Geländes, dort ist eh Nebel)
    col = mix(col, scene.fogColor.rgb * 0.85, clamp(-dir.y * 4.0, 0.0, 1.0));
    // Lichthof um die Sonne (abends größer und wärmer) und ein kleiner, kühler um den Mond
    float s = max(dot(dir, light.sunDisc.xyz), 0.0);
    col += vec3(1.0, 0.85, 0.6) * (pow(s, 8.0) * 0.20 + pow(s, 64.0) * 0.35) * light.sunDisc.w;
    float m = max(dot(dir, light.moon.xyz), 0.0);
    float lit = 0.5 - 0.5 * cos(6.2831853 * light.moon.w);
    col += vec3(0.55, 0.62, 0.8) * pow(m, 48.0) * 0.12 * lit * light.moonVisible.x;
    return col;
}

// Dichte einer Nebelschicht, die nach oben exponentiell dünner wird, über die Strecke cam -> p integriert (exakt).
// density: je m auf Höhe 0, falloff: 1 / Skalenhöhe (m). Ergebnis: optische Dicke (Dunst = 1 - exp(-Ergebnis))
float layerDepth(vec3 cam, vec3 p, float density, float falloff) {
    float d = length(p - cam);
    float camDensity = density * exp(-cam.y * falloff);
    float k = (p.y - cam.y) * falloff;
    float alongRay = abs(k) > 1e-3 ? (1.0 - exp(-k)) / k : 1.0; // mittlere Dichte entlang der Strecke
    return d * camDensity * alongRay;
}

// Luftperspektive: Anteil Dunst zwischen Kamera und worldPos (0..1). Zwei Schichten:
// - Dunst: auf km-Entfernung deutlich, in Talhöhe dichter als oben (Gipfel bleiben klarer)
// - Bodennebel: nur in den untersten Dutzend Metern (Skalenhöhe 40 m), morgens dicht, tagsüber ein Hauch
//   (light.windGust.y) – Talboden und Wiesen in einigen hundert Metern verschwimmen, Baumkronen und Hänge darüber
//   bleiben klar. Fleckig (feuchte Senken, klarere Stellen), nach dem Ort des Ziels; ersetzt einen gleichmäßigen
//   Nahdunst, der als grauer Schleier über allem lag.
float fogAmount(vec3 worldPos) {
    vec3 cam = scene.cameraPosTime.xyz;
    const float kDensity = 1.0 / 6000.0; // je m in Talhöhe: nach 4 km ~49 % Dunst, nach 8 km ~74 %
    const float kFalloff = 1.0 / 800.0;  // alle 800 m höher nur noch gut ein Drittel so dicht
    float haze = layerDepth(vec3(cam.x, max(cam.y, 0.0), cam.z), worldPos, kDensity, kFalloff);
    // Bodennebel: tagsüber ~7 % auf 500 m Talboden, morgens ~25 %; fleckig 0,3..1,7-fach
    float patches = mix(0.3, 1.7, latticeNoise(worldPos.xz / 350.0 + 17.0));
    float groundDensity = mix(1.0 / 9000.0, 1.0 / 1800.0, light.windGust.y) * patches;
    float ground = layerDepth(cam, worldPos, groundDensity, 1.0 / 40.0);
    return clamp(1.0 - exp(-haze - min(ground, 3.0)), 0.0, 1.0);
}

// Farbe des Dunsts in Blickrichtung: zur Sonne hin heller und wärmer (Licht wird im Dunst nach vorn gestreut) – mit
// demselben Lichthof wie der Himmel (skyColor), sonst sähe man am Horizont eine Kante zwischen Gelände und Himmel
vec3 fogColorToward(vec3 dir) {
    float s = max(dot(normalize(dir), light.sunDisc.xyz), 0.0);
    return scene.fogColor.rgb + vec3(1.0, 0.85, 0.6) * pow(s, 8.0) * 0.20 * light.sunDisc.w;
}

vec3 applyFog(vec3 col, vec3 worldPos) {
    return mix(col, fogColorToward(worldPos - scene.cameraPosTime.xyz), fogAmount(worldPos));
}

// ---------------------------------------------------------------------------
// Wolken (Schicht kCloudBottom..kCloudTop m; gezeichnet in clouds.frag)
// ---------------------------------------------------------------------------
// Unterseite tief genug, dass Berge in die Wolken ragen; oben Platz für aufgetürmte Haufenwolken
const float kCloudBottom = 900.0, kCloudTop = 3800.0;

// Welches der vier Pixel eines 2x2-Blocks im feinen Wolkenbild in diesem Frame neu gerechnet wird (0/1 je Achse);
// Reihenfolge diagonal, damit sich Lücken schnell füllen (clouds.frag, cloudresolve.frag)
vec2 cloudSubPixel() {
    int k = int(light.cloudHistory.x) & 3;
    return vec2(k == 1 || k == 2 ? 1.0 : 0.0, k == 1 || k == 3 ? 1.0 : 0.0);
}

// Wo Wolken sind (0..1), großräumig: wandert mit dem Wind, Menge nach der Bedeckung (light.clouds.x). Gemeinsam für
// die Wolken selbst und ihre Schatten am Boden, damit beide zusammenpassen.
// Über den Bergen (ab ~1,5 km vom Talkern, Heightmap) bilden sich etwas mehr Wolken: dort steigt die Luft an den Hängen auf.
// Die Berge ziehen nicht mit dem Wind – daher ohne Windverschiebung.
float cloudWeather(vec2 xz) {
    // Feste Verschiebung: legt das Tal zu Beginn in eine Gegend mit durchschnittlicher Bedeckung (ohne sie läge es in
    // einem tiefen Loch des Rauschens und bliebe die ersten Minuten frei, bis der Wind es weiterschiebt)
    vec2 p = (xz + light.clouds.yz + vec2(18000.0, 12000.0)) / 7000.0;
    // Großräumig (~7 km) dichtere und lockere Gegenden, darin einzelne Wolken (~1,5 km), die über alles ziehen – auch
    // über das Tal, nicht nur an den Bergen
    float n = latticeNoise(p) * 0.4 + latticeNoise(p * 2.3 + 7.0) * 0.25 + latticeNoise(p * 4.7 + 3.0) * 0.35;
    float cover = light.clouds.x;
    float mountains = smoothstep(1200.0, 3500.0, length(xz)) * 0.05 * smoothstep(0.05, 0.4, cover);
    // Schwelle nach der Verteilung von n (Median ~0,49, 10 %/90 % bei ~0,32/0,66): so bekommt bei Bedeckung c etwa der
    // Anteil c des Himmels Wolken; bei 1 geschlossen
    float lo = 0.68 - 0.4 * cover - 0.2 * smoothstep(0.7, 1.0, cover);
    return smoothstep(lo, lo + 0.12 + 0.2 * cover, n + mountains) * smoothstep(0.0, 0.08, cover);
}

// Schatten der Berge am Punkt p: 1 = frei, 0 = ein Berg steht zwischen p und Sonne (bzw. Mond). Für große Entfernungen
// (Gebirge, Hügel ab ~12 m), die Shadow Maps und Raytracing-Szene nicht erfassen. Der Rand wird mit der Entfernung des
// Bergs weicher (Halbschatten: die Sonnenscheibe ist ~0,5° groß, dazu die Auflösung der Karte); zum Rand der Karte hin
// blendet er aus. sunVisibility (shadow.glsl) rechnet ihn ein.
float terrainShade(vec3 p) {
    vec4 area = light.terrainShadow;
    if (area.w < 0.5) return 1.0;
    vec2 uv = (p.xz - area.xy) * area.z;
    float inside = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y)); // Abstand zum Rand (Anteil der Karte)
    if (inside <= 0.0) return 1.0;
    vec2 s = textureLod(uTerrainShadow, uv, 0.0).rg;
    float width = 2.0 + s.y * 0.012; // m: halbe Breite des Halbschattens
    float lit = smoothstep(-width, width, p.y - s.x + 0.5);
    return mix(1.0, lit, smoothstep(0.0, 0.04, inside));
}

// Wolkenschatten am Punkt p: 1 = frei, kleiner = eine Wolke steht zwischen p und Sonne (bzw. Mond). Weich und
// großflächig – nur aus der Bedeckungskarte, nicht aus jeder Wolkenfaser.
float cloudShade(vec3 p) {
    if (light.clouds.x <= 0.01) return 1.0;
    vec3 l = scene.sunDir.xyz;
    float t = (0.5 * (kCloudBottom + kCloudTop) - p.y) / max(l.y, 0.08);
    vec2 xz = p.xz + l.xz * t;
    if (kSimpleShading) {
        // Einfach: nur die größte Schicht von cloudWeather (Flecken ~7 km) – die Schatten wandern weiter mit dem Wind
        // und folgen der Bedeckung, nur ohne die einzelnen Wolken darin
        float n = latticeNoise((xz + light.clouds.yz + vec2(18000.0, 12000.0)) / 7000.0);
        float lo = 0.68 - 0.4 * light.clouds.x;
        return 1.0 - 0.7 * smoothstep(0.15, 0.7, smoothstep(lo - 0.15, lo + 0.1, n) * smoothstep(0.0, 0.08, light.clouds.x));
    }
    float w = cloudWeather(xz);
    return 1.0 - 0.7 * smoothstep(0.15, 0.7, w);
}

// Letzter Schritt jedes Welt-Shaders: Nebel, dann Farbabstimmung
vec3 finalColor(vec3 col, vec3 worldPos) {
    return grade(applyFog(col, worldPos));
}

// Anteil der Grasbüschel, der in der Entfernung d (m, zur Kamera) noch steht – wie grassKeep in
// src/renderer/GrassData.h (kGrassThinStart/kGrassThinEnd). Gras dünnt aus, der Boden übernimmt (terrain.frag).
float grassKeep(float d) { return 1.0 - smoothstep(15.0, 75.0, d); }

// Grundfarbe der Wiese: große Flecken aus saftigem, trockenem und dunklem Gras.
// Boden und Gras-Sprites nutzen dieselbe Funktion, damit sie zusammenpassen.
vec3 grassAlbedo(vec2 p) {
    const vec3 lush = vec3(0.088, 0.190, 0.045); // nicht zu reines Grün: etwas Gelb und Grau darin
    const vec3 dry  = vec3(0.270, 0.250, 0.085);
    const vec3 dark = vec3(0.042, 0.115, 0.032);
    // einfach: je eine Rauschschicht statt vier (gleiche Fleckengröße, nur glattere Ränder)
    float a = kSimpleShading ? latticeNoise(p * 0.015) : latticeFbm(p * 0.015);
    float b = kSimpleShading ? latticeNoise(p * 0.09 + 31.0) : latticeFbm(p * 0.09 + 31.0);
    vec3 albedo = mix(lush, dry, smoothstep(0.50, 0.72, a));
    return mix(albedo, dark, smoothstep(0.45, 0.75, b) * 0.55);
}

// Sonne + Himmelslicht von oben / Bodenlicht von unten; ao = Verdeckung (1 = frei),
// sunVisible = Anteil des Sonnenlichts, der ankommt (Schatten, 1 = volle Sonne)
// indirect = Verdeckung nur des Umgebungslichts (Kontakt: Stammfuß, Boden zwischen Gras, Wurzeln der Halme), lässt die
// Sonne unberührt
vec3 lighting(vec3 albedo, vec3 n, float ao, float sunVisible, float indirect) {
    float sun = max(dot(n, scene.sunDir.xyz), 0.0) * sunVisible;
    vec3 ambient = ambientLight(n);
    // ohne Schatten ersetzt ao auch den fehlenden Schatten (unter Baumkronen), mit nur die feinen Ritzen
    return albedo * (ambient * ao * indirect + kSunColor * 1.3 * sun * mix(kSunShadows ? 0.85 : 0.5, 1.0, ao));
}
vec3 lighting(vec3 albedo, vec3 n, float ao, float sunVisible) { return lighting(albedo, n, ao, sunVisible, 1.0); }

// Ein Punktlicht an world mit Normale n. Abfall nach dem Abstandsquadrat (+1 m², damit es dicht an der Flamme nicht
// unendlich hell wird), zur Reichweite hin weich auf 0 (wie in UE4: (1 - (d/r)^4)^2).
// wrap > 0: Licht läuft weicher um die Form (Laub, Gras, Haut); through: Anteil, der von hinten durchscheint
vec3 pointLightAt(PointLightData p, vec3 world, vec3 n, float wrap, float through) {
    vec3 toLight = p.posRadius.xyz - world;
    float d2 = dot(toLight, toLight), r2 = p.posRadius.w * p.posRadius.w;
    if (d2 >= r2) return vec3(0.0);
    float fade = clamp(1.0 - (d2 * d2) / (r2 * r2), 0.0, 1.0);
    float attenuation = fade * fade / (d2 + 1.0);
    float ndl = dot(n, toLight * inversesqrt(max(d2, 1e-6)));
    float facing = max((ndl + wrap) / (1.0 + wrap), 0.0) + through * max(-ndl, 0.0);
    return p.colorShadow.rgb * (attenuation * facing);
}

// Addiert das Licht der Punktlichter (schon mit der Grundfarbe multipliziert) und merkt sich seinen Anteil an der
// Helligkeit – davon hängt ab, wie stark die nächtliche Entfärbung greift (gradeLinear)
vec3 addLocalLight(vec3 col, vec3 added) {
    float a = dot(added, vec3(0.2126, 0.7152, 0.0722)), b = dot(col, vec3(0.2126, 0.7152, 0.0722));
    gLocalLightShare = clamp(a / max(a + b, 1e-5), 0.0, 1.0);
    return col + added;
}

// Summe der Punktlichter an world (zum Multiplizieren mit der Grundfarbe). Liegt der Punkt im Bild der Kamera, nur die
// Lichter seines Clusters; sonst (Spiegel-Probe, andere Kamera) alle – selten und dann eben langsamer.
vec3 pointLighting(vec3 world, vec3 n, float wrap, float through) {
    uint count = pointLights.counts.x;
    if (count == 0u) return vec3(0.0);
    vec3 v = (pointLights.view * vec4(world, 1.0)).xyz;
    float depth = -v.z; // Abstand vor der Kamera (m)
    vec2 ndc = v.xy / (max(depth, 1e-4) * pointLights.frustum.xy);
    vec3 sum = vec3(0.0);
    if (depth > 0.0 && abs(ndc.x) <= 1.0 && abs(ndc.y) <= 1.0) {
        if (depth > kLightFar) return sum;
        int slice = depth <= pointLights.frustum.w ? 0
                  : min(int(log(depth / pointLights.frustum.w) * pointLights.frustum.z), kLightSlices - 1);
        ivec2 tile = clamp(ivec2(floor((ndc * 0.5 + 0.5) * vec2(kLightTilesX, kLightTilesY))), ivec2(0),
                           ivec2(kLightTilesX - 1, kLightTilesY - 1));
        uint cell = pointLights.clusters[(slice * kLightTilesY + tile.y) * kLightTilesX + tile.x];
        uint first = cell & 0xFFFFFFu, inCell = cell >> 24;
        for (uint i = 0u; i < inCell; ++i)
            sum += pointLightAt(pointLights.lights[pointLights.indices[first + i]], world, n, wrap, through);
    } else {
        for (uint i = 0u; i < count; ++i) sum += pointLightAt(pointLights.lights[i], world, n, wrap, through);
    }
    return sum;
}
