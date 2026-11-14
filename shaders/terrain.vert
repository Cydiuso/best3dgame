#version 460
#extension GL_GOOGLE_include_directive : require
#define VERTEX_STAGE
#include "common.glsl"

// Gelände nach dem CDLOD-Verfahren (src/renderer/passes/TerrainRenderer.h): ein Gitterstück je Quadtree-Knoten, die
// Höhe aus zwei Gittern im GPU-Speicher. Konstanten müssen zu Terrain.h / Heightmap.h / TerrainRenderer.h passen.
layout(location = 0) in vec2 inGrid; // 0..kPatch
layout(location = 1) in vec4 inNode; // xy = Ecke (m), z = Kantenlänge (m), w = Stufe

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor; // r = Verdeckung unter Bäumen (1 = frei), g = Uferschlamm

layout(set = 2, binding = 0) readonly buffer DetailHeights { float detailHeights[]; };
layout(set = 2, binding = 1) readonly buffer DetailInfo { uint detailInfo[]; };
layout(set = 2, binding = 2) readonly buffer CoarseHeights { float coarseHeights[]; };

const float kDetailHalf = 1280.0, kDetailSpacing = 2.5;
const int kDetailStride = 1025;
const float kCoarseHalf = 8192.0, kCoarseSpacing = 16.0;
const int kCoarseCells = 1024;
const float kPatch = 32.0;
const float kLodRange = 256.0;

float detailAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kDetailStride - 1));
    return detailHeights[i.y * kDetailStride + i.x];
}
float coarseAt(ivec2 i) {
    i = clamp(i, ivec2(0), ivec2(kCoarseCells - 1));
    return coarseHeights[i.y * kCoarseCells + i.x];
}

// Bilinear aus dem feinen Gitter (g = Gitterkoordinate)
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

void main() {
    float size = inNode.z, level = inNode.w;
    float spacing = size / kPatch;
    vec2 p = inNode.xy + inGrid * spacing;

    // Morphen: gegen Ende des Bereichs dieser Stufe wandern die ungeraden Gitterpunkte stufenlos auf die geraden
    // (= Raster der nächsten Stufe). Am Rand zum gröberen Nachbarn sind sie dort ganz angekommen: keine Risse.
    float range = kLodRange * exp2(level);
    float dist = distance(vec3(p.x, terrainHeight(p), p.y), scene.cameraPosTime.xyz);
    float morph = clamp((dist - range * 0.75) / (range * 0.25), 0.0, 1.0);
    vec2 odd = fract(inGrid * 0.5) * 2.0;
    p -= odd * spacing * morph;

    float h = terrainHeight(p);
    // Normale aus den Nachbarhöhen: Abstand passend zum Raster (fein im Tal, sonst das grobe Gitter bzw. der
    // Punktabstand dieser Stufe – feiner als die Punkte bringt nichts, gäbe nur Flimmern)
    float eps = max(spacing, detailWeight(p) > 0.5 ? kDetailSpacing : kCoarseSpacing);
    float hl = terrainHeight(p - vec2(eps, 0.0)), hr = terrainHeight(p + vec2(eps, 0.0));
    float hd = terrainHeight(p - vec2(0.0, eps)), hu = terrainHeight(p + vec2(0.0, eps));
    vNormal = normalize(vec3(hl - hr, 2.0 * eps, hd - hu));

    // Bodeninfos aus dem feinen Gitter (nächster Punkt genügt: wird ohnehin interpoliert)
    float occlusion = 1.0, shore = 0.0;
    if (detailWeight(p) > 0.0) {
        ivec2 i = clamp(ivec2(round((p + kDetailHalf) / kDetailSpacing)), ivec2(0), ivec2(kDetailStride - 1));
        uint info = detailInfo[i.y * kDetailStride + i.x];
        occlusion = float(info & 255u) / 255.0;
        shore = float((info >> 8) & 255u) / 255.0;
    }

    vWorld = vec3(p.x, h, p.y);
    vColor = vec3(occlusion, shore, 0.0);
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
