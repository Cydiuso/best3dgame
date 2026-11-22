#version 460
#extension GL_GOOGLE_include_directive : require
#define VERTEX_STAGE
#include "common.glsl"
#include "terrain.glsl"
#include "mirrorclip.glsl"

// Gelände nach dem CDLOD-Verfahren (src/renderer/passes/TerrainRenderer.h): ein Gitterstück je Quadtree-Knoten, die
// Höhe aus zwei Gittern im GPU-Speicher (terrain.glsl). Die Normale kommt erst im Fragment-Shader dazu (je Pixel).
// Konstanten müssen zu TerrainRenderer.h passen.
layout(location = 0) in vec2 inGrid; // 0..kPatch
layout(location = 1) in vec4 inNode; // xy = Ecke (m), z = Kantenlänge (m), w = Stufe

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec4 vColor; // r = Verdeckung unter Bäumen (1 = frei), g = Uferschlamm, ba = Grasmaske (world/Grass.h)

const float kPatch = 32.0;
// Variante (GraphicsPipelineDesc::shaderVariant, wie terrain.frag): Bit 1 = schlanker Ablauf für Handy-GPUs, die Stufen
// reichen halb so weit (TerrainRenderer::kLodRange / kMobileLodRange)
layout(constant_id = 2) const int kTerrainVariant = 0;
const float kLodRange = (kTerrainVariant & 2) != 0 ? 192.0 : 384.0;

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

    // Bodeninfos aus dem feinen Gitter (nächster Punkt genügt: wird ohnehin interpoliert)
    float occlusion = 1.0, shore = 0.0, open = 1.0, lit = 1.0;
    if (detailWeight(p) > 0.0) {
        ivec2 i = clamp(ivec2(round((p + kDetailHalf) / kDetailSpacing)), ivec2(0), ivec2(kDetailStride - 1));
        uint info = detailInfo[i.y * kDetailStride + i.x];
        occlusion = float(info & 255u) / 255.0;
        shore = float((info >> 8) & 255u) / 255.0;
        open = float((info >> 16) & 255u) / 255.0;
        lit = float(info >> 24) / 255.0;
    }

    vWorld = vec3(p.x, terrainHeight(p), p.y);
    vColor = vec4(occlusion, shore, open, lit);
    mirrorClip(vWorld);
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
