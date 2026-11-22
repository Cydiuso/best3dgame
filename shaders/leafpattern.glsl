// Blattmuster der Laubkarten (für leaves.frag, treeshadow.frag und den Schattenstrahl in shadow.glsl).
// Benötigt common.glsl und tree.glsl.
//
// Das Muster selbst (einzelne Blätter, Nadelzweige, Nadelbüschel) ist prozedural, wird aber nur einmal beim Start
// gerechnet: leafbake.frag (-> LEAF_BAKE) backt es je Laubart in eine Ebene des Laub-Atlas
// (src/renderer/passes/PatternAtlas.h, Set 0 Binding 4). Im Bild und in den Shadow Maps liest leafPattern() nur noch
// diese Textur – das Muster je Pixel auszurechnen (drei Blattlagen mit je zwei Zufallswerten, und das für jede der
// vielen übereinanderliegenden Karten) kostete auf integrierten GPUs fast die Hälfte der Frame-Zeit.
// Damit die Blattkanten auch aus der Nähe scharf bleiben, steht im Atlas keine fertige Kante, sondern eine Rampe von
// kLeafRampUv Breite um die Kante (wie ein Abstandsfeld); leafPattern() macht daraus die Kante in Pixelbreite.
#ifndef LEAFPATTERN_GLSL
#define LEAFPATTERN_GLSL

// Muss zu PatternAtlas::kLeafSize passen: Texel in Kartenkoordinaten (die Karte läuft von -1 bis 1)
const float kLeafTexelUv = 2.0 / 1024.0;
// Breite der Kanten-Rampe im Atlas (6 Texel): klein genug, dass beim Backen noch keine Laubart in ihr fernes Muster
// übergeht (leafFar), breit genug für glatte Kanten bei starker Vergrößerung
const float kLeafRampUv = 6.0 * kLeafTexelUv;

const int kOak = 0;
const int kBirch = 1;
const int kSpruce = 2;
const int kPine = 3;

struct Leaf {
    float coverage; // 0..1 Anteil des Pixels
    float shade;    // Helligkeit dieses Blatts
    vec2  tilt;     // Neigung dieses Blatts (verändert die Beleuchtung)
};

// Zahl -> Abdeckung, mit einer Kantenbreite von einem Pixel
float edgeCoverage(float dist, float pixel) { return clamp(dist / pixel + 0.5, 0.0, 1.0); }

// Für die Ferne, wenn Blätter oder Nadeln kleiner als ein Pixel sind: jedes Pixel wird mit Wahrscheinlichkeit
// density ganz oder gar nicht abgedeckt. Ein mittleres Alpha ginge nicht – Alpha-to-Coverage gibt gleichem
// Alpha immer dieselben Abtastpunkte, hintereinander liegende Karten würden sich dann nie aufaddieren.
// Das Raster haftet an der Karte und springt nur in Zweierpotenzen, damit es beim Bewegen ruhig bleibt.
// Im Schattenbild (LEAF_SOLID_FAR) statt Zufall die Dichte selbst: mit der Schwelle 0,5 wird das ferne Laub eine
// geschlossene Fläche. Ein Zufallsraster würde dort flackern, sobald die Sonne wandert und die Karte über die Pixel
// der Schattenkarte gleitet.
float scatter(float density, vec2 uv, float pixelUv) {
#ifdef LEAF_SOLID_FAR
    return density;
#endif
    float cell = exp2(ceil(log2(pixelUv * 1.5)));
    return step(hash12(uv / cell + 512.0), density);
}

#ifdef LEAF_BAKE
// ---- Die Muster aus der Nähe (nur beim Backen des Atlas) ----

// Laubblätter: Raster aus Zellen mit je einem zufällig gedrehten Blatt, drei gegeneinander versetzte Lagen.
// cells = Zellen über die Karte, aspect = Breite/Länge des Blatts
Leaf broadLeaves(vec2 uv, float cells, float aspect, float pixelUv) {
    Leaf best = Leaf(0.0, 1.0, vec2(0.0));
    float pixel = pixelUv * cells * 0.5; // Pixelgröße in Zellen
    for (int layer = 0; layer < 3; ++layer) {
        vec2 offset = layer == 1 ? vec2(0.5) : layer == 2 ? vec2(0.25, 0.75) : vec2(0.0);
        vec2 q = uv * (cells * 0.5) + offset + 64.0;
        vec2 id = floor(q);
        vec4 r = hash4(ivec2(id), uint(layer) + 1u);
        vec4 r2 = hash4(ivec2(id), uint(layer) + 11u);
        vec2 center = (id + 0.5 - 64.0 - offset) / (cells * 0.5);
        // zum Kartenrand hin weniger Blätter: die Karte hat keinen sichtbaren Umriss
        if (r.w > smoothstep(1.05, 0.45, length(center)) * 0.95) continue;

        vec2 d = fract(q) - 0.5 - (r.xy - 0.5) * 0.16;
        float ang = r.z * 6.2831853;
        float ca = cos(ang), sa = sin(ang);
        d = vec2(ca * d.x + sa * d.y, -sa * d.x + ca * d.y);
        float halfLen = mix(0.32, 0.42, r2.x);
        float t = clamp(d.x / halfLen, -1.0, 1.0);
        float w = halfLen * aspect * sqrt(max(1.0 - t * t, 0.0)) * (1.0 - 0.3 * t); // spitz zulaufend
        float dist = min(w - abs(d.y), halfLen - abs(d.x));
        float cov = edgeCoverage(dist, pixel);
        if (cov > best.coverage) {
            float rib = 1.0 - 0.12 * (1.0 - smoothstep(0.0, 0.035, abs(d.y))); // Mittelrippe
            best = Leaf(cov, mix(0.72, 1.18, r2.y) * rib, r2.zw - 0.5);
        }
    }
    return best;
}

// Fichtenzweig: x läuft vom Ast (-1) zur Spitze (1), Nadeln schräg nach vorn (Fischgrätmuster)
// outline = Umriss des ganzen Zweigs (für das ferne Muster, leafFar)
Leaf spruceTwig(vec2 uv, float pixelUv, out float outline) {
    float along = uv.x * 0.5 + 0.5;
    float halfWidth = 0.95 * smoothstep(0.0, 0.25, along) * (1.0 - 0.55 * smoothstep(0.55, 1.0, along));
    halfWidth *= 0.8 + 0.25 * valueNoise(vec2(along * 14.0, uv.y > 0.0 ? 3.0 : 9.0));
    outline = edgeCoverage(halfWidth - abs(uv.y), pixelUv);

    const float rows = 22.0, slant = 6.0;
    float s = along * rows - abs(uv.y) * slant;
    float stripe = abs(fract(s) - 0.5);
    float gradient = length(vec2(rows * 0.5, slant));
    float needle = edgeCoverage((0.36 - stripe) / gradient, pixelUv);
    float twig = edgeCoverage(0.035 - abs(uv.y), pixelUv);
    float shade = mix(0.8, 1.15, hash12(vec2(floor(s), uv.y > 0.0 ? 1.0 : 2.0)));
    return Leaf(outline * max(needle, twig), shade, vec2(0.0));
}

// Kiefernbüschel: lange Nadeln strahlen von der Mitte aus
Leaf pineTuft(vec2 uv, float pixelUv) {
    float r = length(uv);
    float a = atan(uv.y, uv.x) / 6.2831853 + 0.5;
    float cov = edgeCoverage(0.25 - r, pixelUv);
    float shade = 0.85;
    for (int layer = 0; layer < 2; ++layer) {
        float count = layer == 0 ? 40.0 : 31.0;
        float x = a * count + float(layer) * 0.37;
        float id = floor(x);
        vec4 h = hash4(ivec2(int(mod(id, count)), layer), 21u);
        float len = mix(0.55, 1.0, h.x);
        float across = abs(fract(x) - 0.5) * (6.2831853 / count) * r; // Abstand zur Nadelmitte
        float c = edgeCoverage(0.03 - across, pixelUv) * edgeCoverage(len - r, pixelUv);
        if (c > cov) {
            cov = c;
            shade = mix(0.8, 1.2, h.y);
        }
    }
    return Leaf(cov, shade, vec2(0.0));
}

// Muster einer Laubart aus der Nähe, mit Kanten der Breite pixelUv
Leaf leafNear(int kind, vec2 uv, float pixelUv, out float outline) {
    outline = 0.0;
    if (kind == kSpruce) return spruceTwig(uv, pixelUv, outline);
    if (kind == kPine) return pineTuft(uv, pixelUv);
    if (kind == kBirch) return broadLeaves(uv, 9.0, 0.6, pixelUv);
    return broadLeaves(uv, 7.0, 0.55, pixelUv);
}
#else
// ---- Im Spiel: das gebackene Muster aus dem Atlas ----

// Je Laubart eine Ebene: r = Abdeckung als Rampe um die Kante (0,5 = Kante), g = Helligkeit / 2,
// ba = Neigung des Blatts + 0,5 – bei der Fichte steht in b stattdessen der Umriss des Zweigs (Neigung dort 0)
layout(set = 0, binding = 4) uniform sampler2DArray uLeafAtlas;

Leaf leafNear(int kind, vec2 uv, float pixelUv, out float outline) {
    // Mipmap nach der Pixelgröße (ohne Ableitungen: gilt so auch für den Schattenstrahl und im Vertex-Shader)
    vec4 t = textureLod(uLeafAtlas, vec3(uv * 0.5 + 0.5, float(kind)), log2(max(pixelUv / kLeafTexelUv, 1.0)));
    // Rampe -> Kante von einem Pixel Breite. Ist ein Pixel breiter als die Rampe, bleibt die (von den Mipmaps
    // gemittelte) Abdeckung, wie sie ist
    float coverage = clamp((t.r - 0.5) * max(kLeafRampUv / pixelUv, 1.0) + 0.5, 0.0, 1.0);
    outline = t.b;
    return Leaf(coverage, t.g * 2.0, kind == kSpruce ? vec2(0.0) : t.ba - 0.5);
}
#endif

// Aus der Ferne sind Blätter und Nadeln kleiner als ein Pixel: dann mittlere Dichte statt Flimmern (scatter).
// outline: Umriss des Fichtenzweigs (leafNear)
Leaf leafFar(Leaf leaf, int kind, vec2 uv, float pixelUv, float outline) {
    float far, density;
    if (kind == kSpruce) {
        far = smoothstep(0.25, 0.6, length(vec2(11.0, 6.0)) * pixelUv); // Nadelreihen je Pixel (spruceTwig)
        density = outline * 0.85;
    } else if (kind == kPine) {
        far = smoothstep(0.03, 0.08, pixelUv);
        density = 0.8 * smoothstep(1.0, 0.3, length(uv));
    } else {
        far = smoothstep(0.3, 0.7, pixelUv * (kind == kBirch ? 4.5 : 3.5)); // Pixelgröße in Zellen (broadLeaves)
        density = 0.8 * smoothstep(1.05, 0.5, length(uv));
    }
    leaf.coverage = mix(leaf.coverage, scatter(density, uv, pixelUv), far);
    leaf.shade = mix(leaf.shade, 0.95, far);
    return leaf;
}

// Muster für eine Laubart; pixelUv = Größe eines Pixels in Kartenkoordinaten
Leaf leafPattern(int kind, vec2 uv, float pixelUv) {
    float outline;
    Leaf leaf = leafNear(kind, uv, pixelUv, outline);
    return leafFar(leaf, kind, uv, pixelUv, outline);
}

#endif
