#version 450
#extension GL_GOOGLE_include_directive : require
#include "terrainmaterials.glsl"

// Backt die Bodentexturen beim Start (src/renderer/passes/TerrainTextures.h): je Material eine nahtlos kachelbare
// Kachel. mode 0 schreibt Farbe (linear, das Ziel ist sRGB) und Höhe (Alpha), mode 1 die Normale aus der Höhe
// (xy * 0,5 + 0,5; Kachel-x = Welt-x bzw. Projektionsachse u, Kachel-y = v).
//
// Stil: handgemalt wirkende, klare Formen (Kiesel, Blätter, Platten) statt fotografischer Körnung; Farben eher
// gedeckt – die großräumige Färbung kommt im Gelände-Shader dazu (er nimmt nur die Abweichung vom Mittelwert).
// Alle Muster sind periodisch (Rauschen und Zellen wiederholen sich nach "period" Zellen je Kachel).
layout(push_constant) uniform Bake {
    int layer; // Material (terrainmaterials.glsl)
    int mode;  // 0 = Farbe + Höhe, 1 = Normale
} bake;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

const float kSize = 1024.0; // Pixel je Kante (TerrainTextures::kSize)

// ---------------------------------------------------------------------------------------------------------------
// Periodisches Rauschen und Zellen
// ---------------------------------------------------------------------------------------------------------------
uint hashU(uvec2 v, uint seed) {
    v = v * 1664525u + 1013904223u + seed * 374761393u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    v.x += v.y * 1664525u;
    v.y += v.x * 1664525u;
    v ^= v >> 16u;
    return v.x ^ v.y;
}
ivec2 wrap(ivec2 c, ivec2 period) { return ((c % period) + period) % period; }
float rnd(ivec2 c, ivec2 period, uint seed) { return float(hashU(uvec2(wrap(c, period)), seed)) / 4294967295.0; }
vec2 rnd2(ivec2 c, ivec2 period, uint seed) { return vec2(rnd(c, period, seed), rnd(c, period, seed + 7919u)); }

// Wertrauschen 0..1, period Zellen je Kachel (je Achse)
float noise(vec2 uv, ivec2 period, uint seed) {
    vec2 p = uv * vec2(period);
    ivec2 i = ivec2(floor(p));
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    return mix(mix(rnd(i, period, seed), rnd(i + ivec2(1, 0), period, seed), u.x),
               mix(rnd(i + ivec2(0, 1), period, seed), rnd(i + ivec2(1, 1), period, seed), u.x), u.y);
}
float noise(vec2 uv, int period, uint seed) { return noise(uv, ivec2(period), seed); }

float fbm(vec2 uv, int period, int octaves, uint seed) {
    float sum = 0.0, amp = 0.5, norm = 0.0;
    for (int i = 0; i < octaves; ++i) {
        sum += amp * noise(uv, period, seed + uint(i) * 31u);
        norm += amp;
        period *= 2;
        amp *= 0.5;
    }
    return sum / norm;
}

// Zellen (Voronoi): f1/f2 = Abstand zum nächsten/zweitnächsten Mittelpunkt (in Zellen), id = Zufall der Zelle,
// toCenter = Weg zum nächsten Mittelpunkt
struct Cell {
    float f1, f2, id;
    vec2  toCenter;
    ivec2 cell;
};
Cell voronoi(vec2 uv, int period, uint seed, float jitter) {
    vec2 p = uv * float(period);
    ivec2 i = ivec2(floor(p));
    vec2 f = fract(p);
    Cell c = Cell(9.0, 9.0, 0.0, vec2(0.0), ivec2(0));
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            ivec2 o = ivec2(x, y);
            vec2 center = vec2(o) + 0.5 + (rnd2(i + o, ivec2(period), seed) - 0.5) * jitter;
            vec2 d = center - f;
            float dist = length(d);
            if (dist < c.f1) {
                c.f2 = c.f1;
                c.f1 = dist;
                c.toCenter = d;
                c.cell = i + o;
                c.id = rnd(i + o, ivec2(period), seed + 101u);
            } else if (dist < c.f2) {
                c.f2 = dist;
            }
        }
    return c;
}

// Länglicher Strich (Halm, Nadel, Zweig) in einer Zelle: Richtung aus dem Zufall der Zelle
float stroke(Cell c, float halfLength, float halfWidth) {
    float a = c.id * 6.2831853 * 3.0;
    vec2 dir = vec2(cos(a), sin(a));
    float along = dot(-c.toCenter, dir), across = dot(-c.toCenter, vec2(-dir.y, dir.x));
    float taper = 1.0 - smoothstep(0.0, halfLength, abs(along)) * 0.7;
    return smoothstep(halfWidth * taper, halfWidth * taper * 0.4, abs(across)) * smoothstep(halfLength, halfLength * 0.8, abs(along));
}

// ---------------------------------------------------------------------------------------------------------------
// Materialien: rgb = Farbe (linear), a = Höhe 0..1
// ---------------------------------------------------------------------------------------------------------------
vec4 meadow(vec2 uv) {
    float soil = fbm(uv, 8, 4, 1u);
    vec3 col = mix(vec3(0.050, 0.10, 0.028), vec3(0.075, 0.16, 0.038), soil);
    // Kahle Stellen mit Erde
    float bare = smoothstep(0.70, 0.80, fbm(uv, 8, 3, 7u)); // nur kleine Stellen (große Flecken macht das Gelände)
    col = mix(col, vec3(0.15, 0.115, 0.07) * (0.8 + 0.4 * noise(uv, 64, 9u)), bare * 0.85);
    // Halmbüschel: Striche in zwei Größen (~6 und ~4 cm)
    float blades = 0.0, shade = 1.0;
    for (int k = 0; k < 2; ++k) {
        Cell c = voronoi(uv, k == 0 ? 48 : 72, 3u + uint(k), 1.0);
        float s = stroke(c, 0.48, 0.13) * step(0.25 + 0.3 * bare, c.id);
        if (s > blades) {
            blades = s;
            shade = 0.75 + 0.5 * fract(c.id * 13.7);
        }
    }
    col = mix(col, vec3(0.085, 0.20, 0.04) * shade, blades * 0.9);
    // Kleeblättchen, dunkler
    Cell clover = voronoi(uv, 24, 5u, 0.9);
    float leaf = smoothstep(0.22, 0.16, clover.f1) * step(0.82, clover.id);
    col = mix(col, vec3(0.04, 0.12, 0.03), leaf);
    float h = 0.3 + 0.2 * soil + 0.4 * blades + 0.25 * leaf - 0.2 * bare;
    return vec4(col, clamp(h, 0.0, 1.0));
}

// Kiesel (Kuppe in einer Zelle): größe 0..0,5 Zellen; liefert Abdeckung, setzt Höhe/Farbe
vec4 pebbles(vec2 uv, int period, uint seed, float share, vec3 dark, vec3 light) {
    Cell c = voronoi(uv, period, seed, 0.8);
    float r = 0.22 + 0.2 * fract(c.id * 7.3);
    float cover = smoothstep(r, r - 0.05, c.f1) * step(1.0 - share, c.id);
    float dome = sqrt(max(1.0 - (c.f1 / r) * (c.f1 / r), 0.0));
    // Licht von oben links: Kuppe dort heller (gemalte Wirkung, auch ohne Normale)
    float lit = 0.85 + 0.25 * dot(normalize(-c.toCenter + 1e-4), normalize(vec2(-0.6, 0.8))) * (1.0 - dome);
    vec3 col = mix(dark, light, fract(c.id * 3.1)) * lit;
    return vec4(col, cover * (0.4 + 0.6 * dome));
}

vec4 dirt(vec2 uv) {
    float base = fbm(uv, 6, 4, 11u);
    vec3 col = mix(vec3(0.15, 0.11, 0.065), vec3(0.24, 0.18, 0.11), base);
    float grit = noise(uv, 160, 12u);
    col *= 0.85 + 0.3 * grit;
    // Trockenrisse
    Cell crackCell = voronoi(uv, 9, 14u, 0.9);
    float crack = 1.0 - smoothstep(0.0, 0.05, crackCell.f2 - crackCell.f1);
    col *= 1.0 - 0.35 * crack;
    float h = 0.35 + 0.25 * base + 0.08 * grit - 0.2 * crack;
    // Kiesel in zwei Größen
    for (int k = 0; k < 2; ++k) {
        vec4 p = pebbles(uv, k == 0 ? 22 : 40, 13u + uint(k), k == 0 ? 0.45 : 0.35, vec3(0.20, 0.19, 0.17), vec3(0.34, 0.29, 0.22));
        float cover = step(0.01, p.a);
        col = mix(col, p.rgb, cover);
        h = mix(h, 0.5 + 0.5 * p.a, cover);
    }
    return vec4(col, clamp(h, 0.0, 1.0));
}

vec4 forestFloor(vec2 uv) {
    float base = fbm(uv, 8, 4, 21u);
    vec3 col = mix(vec3(0.055, 0.04, 0.025), vec3(0.10, 0.075, 0.045), base);
    float h = 0.2 + 0.2 * base;
    // Nadeln: dünne Striche
    Cell n = voronoi(uv, 90, 22u, 1.0);
    float needle = stroke(n, 0.5, 0.06) * step(0.45, n.id);
    col = mix(col, vec3(0.16, 0.08, 0.04), needle * 0.8);
    h += 0.1 * needle;
    // Laub in drei Lagen (spätere liegen oben): ovale Blätter mit Mittelrippe, braun bis ocker und oliv
    const vec3 kLeafColors[4] = vec3[4](vec3(0.22, 0.12, 0.05), vec3(0.30, 0.19, 0.06), vec3(0.16, 0.14, 0.05),
                                        vec3(0.12, 0.07, 0.035));
    for (int k = 0; k < 3; ++k) {
        Cell c = voronoi(uv, 26 + 10 * k, 23u + uint(k), 1.0);
        float a = c.id * 6.2831853 * 5.0;
        vec2 d = -c.toCenter;
        vec2 q = vec2(dot(d, vec2(cos(a), sin(a))), dot(d, vec2(-sin(a), cos(a))));
        float size = 0.32 + 0.14 * fract(c.id * 9.1);
        float e = length(q / vec2(size, size * 0.55));
        float leaf = smoothstep(1.0, 0.9, e) * step(0.3, fract(c.id * 4.7));
        if (leaf > 0.0) {
            vec3 lc = kLeafColors[int(fract(c.id * 17.3) * 4.0)] * (0.85 + 0.3 * fract(c.id * 29.1));
            lc *= 1.0 - 0.25 * smoothstep(0.03, 0.0, abs(q.y)) * step(abs(q.x), size * 0.8); // Mittelrippe
            col = mix(col, lc, leaf);
            h = mix(h, 0.45 + 0.12 * float(k) + 0.1 * (1.0 - e), leaf);
        }
    }
    // Ein paar Zweige
    Cell t = voronoi(uv, 7, 27u, 1.0);
    float twig = stroke(t, 0.45, 0.025) * step(0.6, t.id);
    col = mix(col, vec3(0.09, 0.06, 0.04), twig);
    h = max(h, 0.75 * twig);
    return vec4(col, clamp(h, 0.0, 1.0));
}

vec4 rock(vec2 uv) {
    // Platten (~1,1 m) mit tiefen Fugen, darin feinere Risse; jede Platte leicht anders getönt und geneigt
    Cell plate = voronoi(uv, 7, 31u, 0.9);
    float joint = 1.0 - smoothstep(0.0, 0.07, plate.f2 - plate.f1);
    Cell sub = voronoi(uv, 23, 35u, 0.9);
    float fineCrack = (1.0 - smoothstep(0.0, 0.05, sub.f2 - sub.f1)) * step(0.35, sub.id);
    float grain = fbm(uv, 32, 4, 33u);
    float tone = plate.id;
    vec3 col = mix(vec3(0.24, 0.235, 0.225), vec3(0.37, 0.35, 0.31), tone);
    col *= 0.8 + 0.4 * grain;
    // Kanten der Platten etwas heller (abgerundet, Licht fängt sich), Fugen dunkel
    float edge = smoothstep(0.18, 0.07, plate.f2 - plate.f1) * (1.0 - joint);
    col *= (1.0 + 0.15 * edge) * (1.0 - 0.6 * joint) * (1.0 - 0.3 * fineCrack);
    // Flechten: grünlich-graue, selten orange Flecken
    float lichen = smoothstep(0.66, 0.74, fbm(uv, 10, 3, 37u)) * (1.0 - joint);
    col = mix(col, fract(plate.id * 5.3) > 0.8 ? vec3(0.42, 0.26, 0.08) : vec3(0.30, 0.32, 0.19), lichen * 0.6);
    vec2 tilt = rnd2(plate.cell, ivec2(7), 39u) - 0.5;
    float h = 0.55 + 0.2 * (plate.id - 0.5) + dot(-plate.toCenter, tilt) * 0.25 + 0.12 * grain - 0.5 * joint
            - 0.15 * fineCrack;
    return vec4(col, clamp(h, 0.0, 1.0));
}

vec4 scree(vec2 uv) {
    vec3 col = vec3(0.07, 0.065, 0.055) * (0.8 + 0.4 * noise(uv, 64, 41u)); // Lücken
    float h = 0.15;
    // Steine in drei Größen, größere oben
    for (int k = 2; k >= 0; --k) {
        int period = k == 0 ? 12 : k == 1 ? 22 : 40;
        vec4 p = pebbles(uv, period, 43u + uint(k), 0.9, vec3(0.20, 0.19, 0.18), vec3(0.38, 0.35, 0.31));
        float cover = step(0.01, p.a);
        col = mix(col, p.rgb, cover);
        h = mix(h, 0.3 + 0.2 * float(2 - k) + 0.5 * p.a, cover);
    }
    return vec4(col, clamp(h, 0.0, 1.0));
}

vec4 snow(vec2 uv) {
    // Weiche Wellen (Windgangeln): Rauschen quer gestreckt, dazu große Buckel
    float drift = fbm(uv, 3, 3, 51u);
    float ripple = noise(uv + vec2(0.0, 0.1 * drift), ivec2(3, 18), 52u);
    float grain = noise(uv, 128, 53u);
    float h = 0.4 + 0.35 * drift + 0.2 * ripple + 0.03 * grain;
    vec3 col = mix(vec3(0.70, 0.75, 0.84), vec3(0.86, 0.88, 0.91), smoothstep(0.3, 0.8, h));
    return vec4(col, clamp(h, 0.0, 1.0));
}

vec4 mud(vec2 uv) {
    float base = fbm(uv, 6, 4, 61u);
    vec3 col = mix(vec3(0.075, 0.055, 0.032), vec3(0.14, 0.10, 0.06), base);
    float wet = smoothstep(0.55, 0.65, fbm(uv, 4, 3, 63u));
    col *= 1.0 - 0.35 * wet;
    float h = 0.4 + 0.2 * base - 0.25 * wet;
    vec4 p = pebbles(uv, 30, 65u, 0.2, vec3(0.14, 0.12, 0.10), vec3(0.24, 0.21, 0.17));
    float cover = step(0.01, p.a) * (1.0 - wet);
    col = mix(col, p.rgb, cover);
    h = mix(h, 0.5 + 0.4 * p.a, cover);
    return vec4(col, clamp(h, 0.0, 1.0));
}

vec4 material(int layer, vec2 uv) {
    uv = fract(uv);
    if (layer == kMatMeadow) return meadow(uv);
    if (layer == kMatDirt) return dirt(uv);
    if (layer == kMatForest) return forestFloor(uv);
    if (layer == kMatRock) return rock(uv);
    if (layer == kMatScree) return scree(uv);
    if (layer == kMatSnow) return snow(uv);
    return mud(uv);
}

void main() {
    vec2 uv = (floor(vUV * kSize) + 0.5) / kSize; // Pixelmitte
    if (bake.mode == 0) {
        outColor = material(bake.layer, uv);
        return;
    }
    // Normale aus der Höhe der Nachbarpixel (über die Kachelkante hinweg: Muster sind periodisch)
    float texel = kMatTile[bake.layer] / kSize; // m je Pixel
    float depth = kMatDepth[bake.layer];
    float du = 1.0 / kSize;
    float hl = material(bake.layer, uv - vec2(du, 0.0)).a, hr = material(bake.layer, uv + vec2(du, 0.0)).a;
    float hd = material(bake.layer, uv - vec2(0.0, du)).a, hu = material(bake.layer, uv + vec2(0.0, du)).a;
    vec3 n = normalize(vec3((hl - hr) * depth / (2.0 * texel), (hd - hu) * depth / (2.0 * texel), 1.0));
    outColor = vec4(n.xy * 0.5 + 0.5, 0.0, 1.0);
}
