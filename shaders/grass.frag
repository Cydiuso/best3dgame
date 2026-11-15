#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in vec3 vAlbedo;
layout(location = 3) flat in float vSeed;
layout(location = 4) flat in float vOcclusion;
layout(location = 5) in float vSun; // Sonne (1 = frei), mit Raytracing je Ecke berechnet (grass.vert)
layout(location = 6) flat in int vKind; // GrassKind: 0 kurz, 1 mittel, 2 hoch, 3 Blumen
layout(location = 7) flat in float vTuft; // Zufallswert je Büschel
layout(location = 8) flat in vec3 vNormal; // Normale der Halmebene (grass.vert)

layout(location = 0) out vec4 outColor;

// Bei MSAA bestimmt Alpha, wie viele Abtastpunkte eines Pixels ein Halm abdeckt (Alpha-to-Coverage),
// dadurch werden die Halmkanten geglättet. Ohne MSAA wird hart bei halber Abdeckung abgeschnitten.
layout(constant_id = 0) const bool kAlphaToCoverage = false;

float rand(float n) { return fract(sin(n) * 43758.5453); }

// Anteil des Pixels, der auf einem Halm liegt (0..1): mehrere spitz zulaufende, leicht gebogene Halme pro
// Sprite. pixelWidth = Breite eines Pixels in uv.x. blade = Nummer des vordersten getroffenen Halms (für seine Farbe)
// Hohe Horste: mehr und schmalere Halme, die von der Mitte aus nach außen fallen (Horst statt Bürste).
// Je Büschel schwanken Zahl und Breite der Halme: dichte Bürsten mit feinen Halmen neben lockeren mit breiten
float bladeCoverage(vec2 uv, float seed, float pixelWidth, out float blade) {
    bool tall = vKind == 2;
    int blades = (tall ? 8 : vKind == 0 ? 6 : 4) + int(vTuft * 4.0);
    float widthScale = mix(0.6, 1.1, fract(vTuft * 17.3)) * (vKind == 0 ? 0.8 : 1.0);
    float coverage = 0.0;
    blade = 0.0;
    for (int i = 0; i < blades; ++i) {
        float s = seed + float(i) * 13.17;
        float baseX  = tall ? 0.35 + 0.3 * rand(s) : 0.1 + 0.8 * rand(s);
        float height = 0.45 + 0.55 * rand(s + 1.3);
        float lean   = tall ? (baseX - 0.5) * 2.2 + (rand(s + 2.7) - 0.5) * 0.4 : (rand(s + 2.7) - 0.5) * 0.7;
        float y = uv.y / height; // 0..1 entlang des Halms
        if (y >= 1.0) continue;
        float center = baseX + lean * y * y;
        float halfWidth = (tall ? 0.035 : 0.055) * widthScale * (1.0 - y);
        float inside = halfWidth - abs(uv.x - center); // > 0 innerhalb des Halms
        float c = clamp(inside / pixelWidth + 0.5, 0.0, 1.0);
        if (c > coverage) {
            coverage = c;
            blade = s;
        }
    }
    return coverage;
}

// Blüten: bei Blumenbüscheln trägt jeder der ersten drei Halme oben ein kleines Köpfchen (Kreis, im Sprite-Maß
// entzerrt: das Sprite ist knapp doppelt so breit wie hoch). Liefert Abdeckung, die Farbe kommt aus flowerColor
float flowerCoverage(vec2 uv, float seed, float pixelWidth) {
    float coverage = 0.0;
    for (int i = 0; i < 3; ++i) {
        float s = seed + float(i) * 13.17;
        float baseX  = 0.1 + 0.8 * rand(s);
        float height = 0.55 + 0.45 * rand(s + 1.3);
        float lean   = (rand(s + 2.7) - 0.5) * 0.6;
        vec2 head = vec2(baseX + lean, height * 0.97);
        float r = length((uv - head) * vec2(1.0, 0.55)) / 0.035; // < 1 in der Blüte
        coverage = max(coverage, clamp((1.0 - r) * 0.035 / pixelWidth + 0.5, 0.0, 1.0));
    }
    return coverage;
}

// Blütenfarbe je Büschel: Gelb (Hahnenfuß), Weiß (Margerite, Schafgarbe), Violett (Glockenblume, Flockenblume).
// Gedämpft, keine grellen Töne (Art Design)
vec3 flowerColor(float pick) {
    return pick < 0.45 ? vec3(0.62, 0.48, 0.06) : pick < 0.75 ? vec3(0.62, 0.60, 0.52) : vec3(0.26, 0.15, 0.42);
}

void main() {
    // Ableitungen vor jeder Verzweigung bilden (müssen in einheitlichem Kontrollfluss stehen)
    float pixelWidth = max(length(vec2(dFdx(vUV.x), dFdy(vUV.x))), 1e-5);
    float blade;
    float coverage = bladeCoverage(vUV, vSeed, pixelWidth, blade);
    float bloom = vKind == 3 ? flowerCoverage(vUV, vSeed, pixelWidth) : 0.0;
    coverage = max(coverage, bloom);
    if (coverage < (kAlphaToCoverage ? 0.02 : 0.5)) discard;

    // Jeder Halm etwas anders hell; manche mit trockener, strohgelber Spitze. Wurzel dunkel (vom Büschel verschattet),
    // aber nicht schwarz
    float bladeHash = rand(blade + 5.1);
    vec3 albedo = vAlbedo * mix(0.8, 1.12, vUV.y) * mix(0.8, 1.15, bladeHash);
    float dryTip = step(0.7, bladeHash) * smoothstep(0.5, 0.95, vUV.y);
    albedo = mix(albedo, vec3(0.30, 0.26, 0.10), dryTip * 0.55);
    // Blüte vor dem Halm (die Abdeckung entscheidet, was man sieht); Köpfchen stehen oben, also kaum verdeckt
    albedo = mix(albedo, flowerColor(vTuft), step(0.5, bloom));
    float sun = vSun;

    // Zwei Seiten: die Ebene zeigt zur Kamera hin. Halb nach oben gebogen, damit das Licht weich über den Büschel
    // läuft statt hart von Ebene zu Ebene zu wechseln. Die Kronen-Verdeckung dunkelt Gras weniger ab als den Boden
    // (die Halme ragen ins Streulicht)
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    vec3 facing = dot(vNormal, toCamera) < 0.0 ? -vNormal : vNormal;
    vec3 n = normalize(mix(facing, vec3(0.0, 1.0, 0.0), 0.5));
    float ao = mix(0.45, 1.0, vOcclusion);
    // Kontaktschatten im Büschel: unten verdecken die Halme einander – weniger Himmelslicht und, stärker, weniger
    // Sonne. Im Schatten ist der Fuß daher kaum dunkler als die Spitze, in der Sonne deutlich (wie echte Halme)
    float root = smoothstep(0.0, 0.55, vUV.y);
    vec3 col = lighting(albedo, n, ao, sun * mix(0.35, 1.0, root), mix(0.55, 1.0, root));
    // Fackeln: weich um den Büschel, dünne Halme lassen von hinten viel durch; unten verdecken sie sich gegenseitig
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.6, 0.6) * mix(0.4, 1.0, root));

    // Durchscheinen: Licht von hinter der Ebene dringt durch das dünne Blatt (stärker zur Spitze hin, wo es frei
    // steht), zusätzlich der helle Saum direkt im Gegenlicht
    float through = pow(max(dot(-facing, scene.sunDir.xyz), 0.0), 2.0) * 0.25;
    float backLight = pow(max(dot(-toCamera, scene.sunDir.xyz), 0.0), 4.0) * 0.5;
    col += albedo * kSunColor * (through + backLight) * mix(0.3, 1.0, vUV.y) * ao * sun;

    outColor = vec4(finalColor(col, vWorld), kAlphaToCoverage ? coverage : 1.0);
}
