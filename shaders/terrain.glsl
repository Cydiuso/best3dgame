// Geländegitter im GPU-Speicher (src/renderer/TerrainData.h, Set 2 von TerrainRenderer) und ihr Auslesen –
// gemeinsam für terrain.vert (Höhe) und terrain.frag (Normale je Pixel). Nach common.glsl einzubinden.
// Konstanten müssen zu Terrain.h / Heightmap.h passen.
#ifndef TERRAIN_GLSL
#define TERRAIN_GLSL

layout(set = 2, binding = 0) readonly buffer DetailHeights { float detailHeights[]; };
layout(set = 2, binding = 1) readonly buffer DetailInfo { uint detailInfo[]; };
layout(set = 2, binding = 2) readonly buffer CoarseHeights { float coarseHeights[]; };
layout(set = 2, binding = 3) readonly buffer DetailNormals { uint detailNormals[]; };
layout(set = 2, binding = 4) readonly buffer CoarseNormals { uint coarseNormals[]; };
layout(set = 2, binding = 5) readonly buffer CoarseCavity { uint coarseCavity[]; }; // 4 Bytes je uint
layout(set = 2, binding = 6) readonly buffer TrunkCells { uvec2 trunkCells[]; };     // TerrainData::trunkCells

const float kDetailHalf = 1280.0, kDetailSpacing = 2.5;
const int kDetailStride = 1025;
const float kCoarseHalf = 8192.0, kCoarseSpacing = 8.0;
const int kCoarseCells = 2048;
const float kTrunkCell = 4.0; // TerrainData::kTrunkCell
const int kTrunkSide = 640;   // 2 * kDetailHalf / kTrunkCell

// Verdeckung des Umgebungslichts durch nahe Stämme (1 = frei): direkt am Fuß fällt kaum Himmelslicht hin, das
// verankert den Stamm im Boden. Klingt auf etwa 1 m ab (dicke Stämme etwas weiter). Liest die 3 x 3 Zellen um p.
float trunkFootOcclusion(vec2 p) {
    ivec2 c = ivec2(floor((p + kDetailHalf) / kTrunkCell));
    float visible = 1.0;
    for (int dz = -1; dz <= 1; ++dz)
        for (int dx = -1; dx <= 1; ++dx) {
            ivec2 q = c + ivec2(dx, dz);
            if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, ivec2(kTrunkSide)))) continue;
            uvec2 cell = trunkCells[q.y * kTrunkSide + q.x];
            for (int slot = 0; slot < 2; ++slot) {
                uint t = slot == 0 ? cell.x : cell.y;
                float radius = float((t >> 16) & 255u) * 0.005; // m
                if (radius <= 0.0) continue;
                vec2 foot = (vec2(q) + vec2(float(t & 255u), float((t >> 8) & 255u)) / 255.0) * kTrunkCell - kDetailHalf;
                float gap = max(distance(p, foot) - radius, 0.0); // m bis zur Rinde
                visible *= 1.0 - 0.6 * exp(-gap / (0.3 + radius));
            }
        }
    return visible;
}

float detailAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kDetailStride - 1));
    return detailHeights[i.y * kDetailStride + i.x];
}
float coarseAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kCoarseCells - 1));
    return coarseHeights[i.y * kCoarseCells + i.x];
}

// Bilinear aus dem feinen bzw. groben Gitter (g = Gitterkoordinate)
float detailBilinear(vec2 g) {
    ivec2 i = ivec2(floor(g));
    vec2 t = g - vec2(i);
    return mix(mix(detailAt(i), detailAt(i + ivec2(1, 0)), t.x), mix(detailAt(i + ivec2(0, 1)), detailAt(i + ivec2(1, 1)), t.x), t.y);
}
float coarseBilinear(vec2 g) {
    ivec2 i = ivec2(floor(g));
    vec2 t = g - vec2(i);
    return mix(mix(coarseAt(i), coarseAt(i + ivec2(1, 0)), t.x), mix(coarseAt(i + ivec2(0, 1)), coarseAt(i + ivec2(1, 1)), t.x), t.y);
}

// Anteil des feinen Gitters: 1 im Tal, zum Rand des feinen Gebiets hin weich 0
float detailWeight(vec2 p) {
    float edge = max(abs(p.x), abs(p.y));
    return 1.0 - smoothstep(kDetailHalf - 80.0, kDetailHalf - 8.0, edge);
}

float terrainHeight(vec2 p) {
    float coarse = coarseBilinear((p + kCoarseHalf) / kCoarseSpacing);
    float w = detailWeight(p);
    if (w <= 0.0) return coarse;
    return mix(coarse, detailBilinear((p + kDetailHalf) / kDetailSpacing), w);
}

// Gepackte Normale (TerrainData): x und z als snorm16, y aus der Länge
vec3 unpackTerrainNormal(uint v) {
    vec2 xz = unpackSnorm2x16(v);
    return vec3(xz.x, sqrt(max(1.0 - dot(xz, xz), 0.0)), xz.y);
}
vec3 detailNormalAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kDetailStride - 1));
    return unpackTerrainNormal(detailNormals[i.y * kDetailStride + i.x]);
}
vec3 coarseNormalAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kCoarseCells - 1));
    return unpackTerrainNormal(coarseNormals[i.y * kCoarseCells + i.x]);
}

// Normale bei p (m), bilinear aus den Gitterpunkten (nicht normiert)
vec3 terrainNormal(vec2 p) {
    vec2 g = (p + kCoarseHalf) / kCoarseSpacing;
    ivec2 i = ivec2(floor(g));
    vec2 t = g - vec2(i);
    vec3 coarse = mix(mix(coarseNormalAt(i), coarseNormalAt(i + ivec2(1, 0)), t.x),
                      mix(coarseNormalAt(i + ivec2(0, 1)), coarseNormalAt(i + ivec2(1, 1)), t.x), t.y);
    float w = detailWeight(p);
    if (w <= 0.0) return coarse;
    g = (p + kDetailHalf) / kDetailSpacing;
    i = ivec2(floor(g));
    t = g - vec2(i);
    vec3 detail = mix(mix(detailNormalAt(i), detailNormalAt(i + ivec2(1, 0)), t.x),
                      mix(detailNormalAt(i + ivec2(0, 1)), detailNormalAt(i + ivec2(1, 1)), t.x), t.y);
    return mix(coarse, detail, w);
}

// Mulde (> 0) bzw. Grat (< 0) bei p, etwa -1..1, bilinear aus dem groben Gitter
float cavityAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kCoarseCells - 1));
    int k = i.y * kCoarseCells + i.x;
    return float((coarseCavity[k >> 2] >> (8 * (k & 3))) & 255u) / 127.5 - 1.0;
}
float terrainCavity(vec2 p) {
    vec2 g = (p + kCoarseHalf) / kCoarseSpacing;
    ivec2 i = ivec2(floor(g));
    vec2 t = g - vec2(i);
    return mix(mix(cavityAt(i), cavityAt(i + ivec2(1, 0)), t.x), mix(cavityAt(i + ivec2(0, 1)), cavityAt(i + ivec2(1, 1)), t.x), t.y);
}

#endif
