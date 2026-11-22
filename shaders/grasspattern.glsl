// Halmmuster der Grasbüschel (für grass.frag und grassbake.frag). Benötigt common.glsl.
//
// Das Muster (mehrere spitz zulaufende, gebogene Halme je Sprite, bei Blumen dazu Köpfchen) ist prozedural, wird aber
// nur einmal beim Start gerechnet: grassbake.frag (-> GRASS_BAKE) backt je Büschelart acht Spielarten in den Gras-Atlas
// (src/renderer/passes/PatternAtlas.h, Set 0 Binding 6), grass.frag liest nur noch diese Textur. Die Schleife über bis
// zu zwölf Halme lief sonst für jedes Pixel jedes Sprites, auch für die vielen leeren – auf Handy-GPUs der größte
// Posten des Grases. Spielarten statt eines eigenen Musters je Büschel: vier Halmzahlen (wie bisher nach dem
// Zufallswert des Büschels) mal zwei Anordnungen, dazu gespiegelt – in einer Wiese fällt das nicht auf.
// Die Kanten stehen als Rampe von kGrassRamp Breite im Atlas (wie beim Laub, leafpattern.glsl).
#ifndef GRASSPATTERN_GLSL
#define GRASSPATTERN_GLSL

const float kGrassTexel = 1.0 / 256.0;        // PatternAtlas::kGrassSize: Texel in Sprite-Koordinaten (uv.x 0..1)
const float kGrassRamp = 4.0 * kGrassTexel;   // Breite der Kanten-Rampe im Atlas
const int   kGrassVariants = 8;               // Spielarten je Büschelart: 4 Halmzahlen x 2 Anordnungen

// Zufallswert des Büschels (0..1), für den die Spielart v (0..7) gebacken ist: bestimmt Halmzahl und -breite
float grassVariantTuft(int v) { return (float(v / 2) + 0.25 + 0.5 * float(v % 2)) / 4.0; }

#ifdef GRASS_BAKE
// ---- Die Muster selbst (nur beim Backen des Atlas) ----

float rand(float n) { return fract(sin(n) * 43758.5453); }

// Anteil des Pixels, der auf einem Halm liegt (0..1): mehrere spitz zulaufende, leicht gebogene Halme pro
// Sprite. pixelWidth = Breite eines Pixels in uv.x. blade = Nummer des vordersten getroffenen Halms (für seine Farbe)
// Hohe Horste: mehr und schmalere Halme, die von der Mitte aus nach außen fallen (Horst statt Bürste).
// Je Büschel schwanken Zahl und Breite der Halme: dichte Bürsten mit feinen Halmen neben lockeren mit breiten
float bladeCoverage(vec2 uv, float seed, float pixelWidth, int kind, float tuft, out float blade) {
    bool tall = kind == 2;
    int blades = (tall ? 8 : kind == 0 ? 6 : 4) + int(tuft * 4.0);
    float widthScale = mix(0.6, 1.1, fract(tuft * 17.3)) * (kind == 0 ? 0.8 : 1.0);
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

#else
// ---- Im Spiel: das gebackene Muster aus dem Atlas ----

// Je Büschelart (GrassKind) acht Ebenen: r = Abdeckung als Rampe um die Kante (0,5 = Kante; Halme und Blüten),
// g = Zufallswert des vordersten Halms (für seine Farbe), b = Abdeckung nur der Blüten (ebenfalls Rampe)
layout(set = 0, binding = 6) uniform sampler2DArray uGrassAtlas;

// Abdeckung (0..1) an uv des Sprites; bladeHash = Zufallswert des Halms, bloom = Abdeckung einer Blüte.
// seed/tuft: Zufallswerte des Sprites bzw. Büschels (grass.vert) – wählen Spielart und Spiegelung
float grassPattern(vec2 uv, int kind, float seed, float tuft, float pixelWidth, out float bladeHash, out float bloom) {
    int cell = int(floor(seed));
    int variant = min(int(tuft * 4.0), 3) * 2 + (cell & 1);
    if ((cell & 2) != 0) uv.x = 1.0 - uv.x;
    // Mipmap nach der Pixelgröße, aber höchstens bis etwa Halmbreite: gröber gemittelt verschwänden die dünnen Halme
    // in der Ferne ganz, statt mindestens ein Pixel breit zu bleiben
    float lod = min(log2(max(pixelWidth / kGrassTexel, 1.0)), 2.5);
    vec4 t = textureLod(uGrassAtlas, vec3(uv, float(kind * kGrassVariants + variant)), lod);
    float gain = max(kGrassRamp / pixelWidth, 1.0); // Rampe -> Kante von einem Pixel Breite
    bladeHash = t.g;
    bloom = clamp((t.b - 0.5) * gain + 0.5, 0.0, 1.0);
    return clamp((t.r - 0.5) * gain + 0.5, 0.0, 1.0);
}
#endif

#endif
