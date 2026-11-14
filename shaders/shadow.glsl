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
float sunVisibility(vec3 p, vec3 n, float tMin) {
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
// Sonnenschatten per Shadow Maps (src/renderer/lighting/ShadowMaps.h): drei Tiefenbilder aus Sicht der Sonne ("Kaskaden"),
// nah fein, fern grob. Muss zu ShadowMaps::Uniforms passen.
layout(set = 1, binding = 0) uniform sampler2DArrayShadow uShadowMap;
layout(set = 1, binding = 1) uniform ShadowCascades {
    mat4 cascade[3]; // Welt -> Tiefenbild (xy: -1..1, z: 0 = zur Sonne hin .. 1)
    vec4 texel;      // xyz = Kantenlänge eines Pixels der Kaskade in m, w = 1 / Größe der Ebene in Pixeln
    vec4 uvScale;    // xyz = genutzter Anteil der Ebene (die Kaskade liegt in der Ecke bei 0,0)
} uCascades;

// 1 = Sonne sichtbar, 0 = im Schatten (weiche Kante aus mehreren Vergleichen). Wie beim Raytracing beginnt der
// Test erst tMin vom Punkt entfernt Richtung Sonne; dazu ein kleiner Versatz entlang der Normalen gegen
// Streifen auf schrägen Flächen ("Shadow Acne").
float sunVisibility(vec3 p, vec3 n, float tMin) {
    vec3 l = scene.sunDir.xyz;
    for (int c = 0; c < 3; ++c) {
        float texel = uCascades.texel[c];
        vec3 q = p + l * tMin + n * (dot(n, l) >= 0.0 ? 1.5 : -1.5) * texel;
        vec4 s = uCascades.cascade[c] * vec4(q, 1.0);
        vec2 uv = s.xy * 0.5 + 0.5; // 0..1 innerhalb der Kaskade
        float scale = uCascades.uvScale[c];
        // Liegt der Punkt in dieser Kaskade (mit Rand für die weiche Kante)? Sonst die nächste, gröbere.
        vec2 edge = min(uv, 1.0 - uv);
        if (min(edge.x, edge.y) < 2.0 * uCascades.texel.w / scale || s.z < 0.0 || s.z > 1.0) continue;
        uv *= scale; // in die Ecke der Ebene
        // 4 Vergleiche, jeder davon bilinear gefiltert (2x2): weiche Kante über etwa 3x3 Pixel
        float d = uCascades.texel.w * 0.5;
        float lit = texture(uShadowMap, vec4(uv + vec2(-d, -d), float(c), s.z))
                  + texture(uShadowMap, vec4(uv + vec2(d, -d), float(c), s.z))
                  + texture(uShadowMap, vec4(uv + vec2(-d, d), float(c), s.z))
                  + texture(uShadowMap, vec4(uv + vec2(d, d), float(c), s.z));
        lit *= 0.25;
        // Am Rand der letzten Kaskade weich in volle Sonne übergehen statt hart abzubrechen
        if (c == 2) lit = mix(lit, 1.0, smoothstep(0.08, 0.0, min(edge.x, edge.y)));
        return lit;
    }
    return 1.0;
}
#else
float sunVisibility(vec3 p, vec3 n, float tMin) { return 1.0; }
#endif

#endif
