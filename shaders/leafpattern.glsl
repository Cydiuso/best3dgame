// Blattmuster der Laubkarten (für leaves.frag und den Schattenstrahl in shadow.glsl).
// Benötigt common.glsl und tree.glsl.
#ifndef LEAFPATTERN_GLSL
#define LEAFPATTERN_GLSL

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
    // Aus der Ferne sind die Blätter kleiner als ein Pixel: dann mittlere Dichte statt Flimmern
    float far = smoothstep(0.3, 0.7, pixel);
    best.coverage = mix(best.coverage, scatter(0.8 * smoothstep(1.05, 0.5, length(uv)), uv, pixelUv), far);
    best.shade = mix(best.shade, 0.95, far);
    return best;
}

// Fichtenzweig: x läuft vom Ast (-1) zur Spitze (1), Nadeln schräg nach vorn (Fischgrätmuster)
Leaf spruceTwig(vec2 uv, float pixelUv) {
    float along = uv.x * 0.5 + 0.5;
    float halfWidth = 0.95 * smoothstep(0.0, 0.25, along) * (1.0 - 0.55 * smoothstep(0.55, 1.0, along));
    halfWidth *= 0.8 + 0.25 * valueNoise(vec2(along * 14.0, uv.y > 0.0 ? 3.0 : 9.0));
    float outline = edgeCoverage(halfWidth - abs(uv.y), pixelUv);

    const float rows = 22.0, slant = 6.0;
    float s = along * rows - abs(uv.y) * slant;
    float stripe = abs(fract(s) - 0.5);
    float gradient = length(vec2(rows * 0.5, slant));
    float needle = edgeCoverage((0.36 - stripe) / gradient, pixelUv);
    float twig = edgeCoverage(0.035 - abs(uv.y), pixelUv);
    float cov = outline * max(needle, twig);

    float far = smoothstep(0.25, 0.6, gradient * pixelUv);
    float shade = mix(0.8, 1.15, hash12(vec2(floor(s), uv.y > 0.0 ? 1.0 : 2.0)));
    return Leaf(mix(cov, scatter(outline * 0.85, uv, pixelUv), far), mix(shade, 0.95, far), vec2(0.0));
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
    float far = smoothstep(0.03, 0.08, pixelUv);
    return Leaf(mix(cov, scatter(0.8 * smoothstep(1.0, 0.3, r), uv, pixelUv), far), mix(shade, 0.95, far), vec2(0.0));
}

// Muster für eine Laubart; pixelUv = Größe eines Pixels in Kartenkoordinaten
Leaf leafPattern(int kind, vec2 uv, float pixelUv) {
    if (kind == kSpruce) return spruceTwig(uv, pixelUv);
    if (kind == kPine) return pineTuft(uv, pixelUv);
    if (kind == kBirch) return broadLeaves(uv, 9.0, 0.6, pixelUv);
    return broadLeaves(uv, 7.0, 0.55, pixelUv);
}

#endif
