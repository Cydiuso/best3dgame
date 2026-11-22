// Sonnenschatten: mit RAY_SHADOWS ein Strahl je Pixel zur Sonne, abgefragt per Ray Query gegen die Szene aus
// src/renderer/lighting/ShadowScene.h (Gelände, Bäume, Spielerfiguren); mit MAP_SHADOWS aus Shadow Maps. Sonst volle Sonne.
// Nach common.glsl einzubinden.
#ifndef SHADOW_GLSL
#define SHADOW_GLSL

#ifdef RAY_SHADOWS
#include "tree.glsl"
#include "leafpattern.glsl"

layout(set = 1, binding = 0) uniform accelerationStructureEXT uShadowScene;
// Vertices (Vertex aus src/renderer/MeshData.h, 9 floats) und Indizes der Baummodelle: trifft der Strahl eine
// Laubkarte, entscheidet das Blattmuster an der Trefferstelle, ob dort ein Blatt ist oder eine Lücke
layout(set = 1, binding = 1, std430) readonly buffer TreeVertices { float treeVertices[]; };
layout(set = 1, binding = 2, std430) readonly buffer TreeIndices { uint treeIndices[]; };

vec3 treeVertexColor(uint index) {
    uint i = index * 9u + 6u;
    return vec3(treeVertices[i], treeVertices[i + 1u], treeVertices[i + 2u]);
}

// 1 = Sonne sichtbar, 0 = im Schatten. tMin überspringt die eigene Oberfläche (Ungenauigkeiten, Wind).
float sunVisibilityRaw(vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    vec3 origin = p + n * (dot(n, l) >= 0.0 ? 0.03 : -0.03);

    rayQueryEXT q;
    rayQueryInitializeEXT(q, uShadowScene, gl_RayFlagsTerminateOnFirstHitEXT, 0xFF, origin, tMin, l, 2000.0);
    while (rayQueryProceedEXT(q)) {
        // Kandidaten gibt es nur bei Laub (alles andere ist als undurchsichtig gebaut)
        uint tri = uint(rayQueryGetIntersectionInstanceCustomIndexEXT(q, false)) +
                   uint(rayQueryGetIntersectionPrimitiveIndexEXT(q, false));
        vec2 b = rayQueryGetIntersectionBarycentricsEXT(q, false);
        vec3 c0 = treeVertexColor(treeIndices[tri * 3u]);
        vec3 c1 = treeVertexColor(treeIndices[tri * 3u + 1u]);
        vec3 c2 = treeVertexColor(treeIndices[tri * 3u + 2u]);
        vec2 uv = c0.xy * (1.0 - b.x - b.y) + c1.xy * b.x + c2.xy * b.y;
        int kind = int(floor(c0.z * 0.5)) - 8;
        if (leafPattern(kind, uv, 0.004).coverage >= 0.5) rayQueryConfirmIntersectionEXT(q);
    }
    return rayQueryGetIntersectionTypeEXT(q, true) == gl_RayQueryCommittedIntersectionNoneEXT ? 1.0 : 0.0;
}
#elif defined(MAP_SHADOWS)
// Sonnenschatten per Shadow Maps (src/renderer/lighting/ShadowMaps.h): vier Tiefenbilder aus Sicht der Sonne
// ("Kaskaden"), nah fein, fern grob; die letzte (Weitsicht) enthält Bäume nur als einfache Formen.
// Muss zu ShadowMaps::Uniforms passen.
const int kCascadeCount = 4;
const int kFineCascades = 3; // Kaskaden mit echten Bäumen; danach nur die Weitsicht
layout(set = 1, binding = 0) uniform sampler2DArrayShadow uShadowMap;
layout(set = 1, binding = 1) uniform ShadowCascades {
    mat4 cascade[kCascadeCount]; // Welt -> Tiefenbild (xy: -1..1, z: 0 = zur Sonne hin .. 1)
    vec4 texel;   // Kantenlänge eines Pixels je Kaskade in m
    vec4 uvScale; // genutzter Anteil der Ebene je Kaskade (die Kaskade liegt in der Ecke bei 0,0)
    vec4 info;    // x = 1 / Größe der Ebene in Pixeln
} uCascades;

// Lage von q in Kaskade c: xy = Bildkoordinate in der Ebene, z = Tiefe, w = Abstand zum Rand der Kaskade (0..0,5).
// w < 0: q liegt nicht in dieser Kaskade (Rand für marginTexel Pixel weiche Kante freigehalten).
vec4 cascadeCoords(int c, vec3 q, float marginTexel) {
    vec4 s = uCascades.cascade[c] * vec4(q, 1.0);
    vec2 uv = s.xy * 0.5 + 0.5; // 0..1 innerhalb der Kaskade
    float scale = uCascades.uvScale[c];
    float edge = min(min(uv.x, 1.0 - uv.x), min(uv.y, 1.0 - uv.y));
    bool inside = edge >= marginTexel * uCascades.info.x / scale && s.z >= 0.0 && s.z <= 1.0;
    return vec4(uv * scale, s.z, inside ? edge : -1.0); // uv in die Ecke der Ebene
}

// Sonne bei p laut Kaskade c (x: 1 = sichtbar), y = Abstand zum Rand der Kaskade (< 0: p liegt nicht darin).
// 3x3 Vergleiche im Pixelabstand, jeder davon bilinear gefiltert (2x2): Kante gleichmäßig weich über ~4 Pixel.
// Breiter als nötig für die Schärfe, aber so ändert sich der Wert kaum, wenn die Sonne wandert und das Pixelraster
// sich mitdreht (sonst unruhige Kanten). Wie beim Raytracing beginnt der Test erst tMin vom Punkt entfernt Richtung
// Sonne; dazu ein kleiner Versatz entlang der Normalen gegen Streifen auf schrägen Flächen ("Shadow Acne").
vec2 cascadeLit(int c, vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    float texel = uCascades.texel[c];
    vec3 q = p + l * tMin + n * (dot(n, l) >= 0.0 ? 1.5 : -1.5) * texel;
    vec4 s = cascadeCoords(c, q, 2.0);
    if (s.w < 0.0) return vec2(1.0, -1.0);
    float d = uCascades.info.x;
    float lit = 0.0;
    if (kSimpleShading) { // einfach: 2x2 Vergleiche (je bilinear) im halben Pixelabstand – Kante etwas schmaler
        for (int y = 0; y < 2; ++y)
            for (int x = 0; x < 2; ++x)
                lit += texture(uShadowMap, vec4(s.xy + (vec2(x, y) - 0.5) * d, float(c), s.z));
        return vec2(lit * 0.25, s.w);
    }
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            lit += texture(uShadowMap, vec4(s.xy + vec2(x, y) * d, float(c), s.z));
    return vec2(lit * (1.0 / 9.0), s.w);
}

// Weitsicht-Kaskade am Rand weich in volle Sonne übergehen lassen statt hart abzubrechen
float fadeLastCascade(vec2 lit) { return mix(lit.x, 1.0, smoothstep(0.08, 0.0, lit.y)); }

// Am Rand der letzten feinen Kaskade (echte Bäume) in die Weitsicht (einfache Formen) überblenden: die Schatten
// ändern dort ihre Form – sanft über ein Stück statt an einer Linie
const float kFineBlend = 0.06; // Anteil der Kaskade (Abstand zum Rand)

// 1 = Sonne sichtbar, 0 = im Schatten (weiche Kante aus mehreren Vergleichen)
float sunVisibilityRaw(vec3 p, vec3 n, float tMin) {
    for (int c = 0; c < kCascadeCount; ++c) {
        vec2 lit = cascadeLit(c, p, n, tMin);
        if (lit.y < 0.0) continue; // nicht in dieser Kaskade: die nächste, gröbere
        if (c == kCascadeCount - 1) return fadeLastCascade(lit);
        if (c == kFineCascades - 1 && lit.y < kFineBlend) {
            vec2 far = cascadeLit(kCascadeCount - 1, p, n, tMin);
            float farLit = far.y < 0.0 ? 1.0 : fadeLastCascade(far);
            return mix(farLit, lit.x, smoothstep(0.0, kFineBlend, lit.y));
        }
        return lit.x;
    }
    return 1.0;
}

// Weicher Schatten für Laub: Mittel über eine Scheibe vom Radius kLeafShadowRadius statt der scharfen Kante.
// Warum: Laub wird je Vertex abgefragt, und in einer Krone liegen die Schatten der Nachbarblätter dicht wie Rauschen.
// Wandert die Sonne (Tageszeit), kippt ein Vertex sonst zwischen hell und dunkel, und mit ihm die ganze Laubkarte –
// das Laub flackert. Gemittelt ändert sich der Wert nur langsam; die Krone wirkt innen trotzdem dunkler.
// Bevorzugt die mittlere Kaskade (~6-10 cm pro Pixel): die Scheibe ist dort nur wenige Pixel groß, 9 Abfragen reichen.
const float kLeafShadowRadius = 0.4; // m
float sunVisibilitySoftRaw(vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    // Erst die Kaskade wählen (nur Rechnen), dann einmal abfragen: eine Schleife "abfragen, bis eine passt" rechnen
    // Handy-GPUs flach durch – alle vier Kaskaden für jede Laubecke. Von hinten nach vorn durch die Wunschliste, die
    // bevorzugte passende bleibt stehen
    const int order[kCascadeCount] = int[kCascadeCount](1, 0, 2, 3);
    int c = -1;
    vec4 s = vec4(0.0);
    float radiusTexel = 1.0;
    for (int i = kCascadeCount - 1; i >= 0; --i) {
        int k = order[i];
        float texel = uCascades.texel[k];
        float r = max(kLeafShadowRadius / texel, 1.0);
        vec3 q = p + l * tMin + n * (dot(n, l) >= 0.0 ? 1.5 : -1.5) * texel;
        vec4 t = cascadeCoords(k, q, r + 1.0);
        if (t.w >= 0.0) {
            c = k;
            s = t;
            radiusTexel = r;
        }
    }
    if (c < 0) return 1.0;
    // Mitte und 8 Punkte auf einem Ring; jede Abfrage ist selbst bilinear gefiltert
    float r = radiusTexel * uCascades.info.x;
    float lit = texture(uShadowMap, vec4(s.xy, float(c), s.z));
    const int ring = kSimpleShading ? 4 : 8; // einfach: 4 Punkte auf dem Ring (90°-Schritte)
    for (int k = 0; k < ring; ++k) {
        float a = float(k) * (6.2831853 / float(ring)) + 0.39; // etwas gedreht gegen Ausrichtung am Raster
        lit += texture(uShadowMap, vec4(s.xy + vec2(cos(a), sin(a)) * r, float(c), s.z));
    }
    lit /= float(ring + 1);
    if (c == kCascadeCount - 1) lit = mix(lit, 1.0, smoothstep(0.08, 0.0, s.w));
    return lit;
}
#else
float sunVisibilityRaw(vec3 p, vec3 n, float tMin) { return 1.0; }
#endif

#ifndef MAP_SHADOWS
// Ohne Shadow Maps gibt es kein Pixelraster, das flackern könnte: gleiche Abfrage wie sonst
float sunVisibilitySoftRaw(vec3 p, vec3 n, float tMin) { return sunVisibilityRaw(p, n, tMin); }
#endif

// Gemeinsame Schnittstelle: Sonne (bzw. Mond) bei p sichtbar? Schatten von Bäumen/Figuren/Gelände in der Nähe, der
// Berge (Gelände-Schattenkarte) und der Wolken
float sunVisibility(vec3 p, vec3 n, float tMin) { return sunVisibilityRaw(p, n, tMin) * cloudShade(p) * terrainShade(p); }
float sunVisibilitySoft(vec3 p, vec3 n, float tMin) {
    return sunVisibilitySoftRaw(p, n, tMin) * cloudShade(p) * terrainShade(p);
}

#endif
