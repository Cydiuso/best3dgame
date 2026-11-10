// Sonnenschatten per Raytracing: ein Strahl je Pixel zur Sonne, abgefragt per Ray Query gegen die Szene aus
// src/renderer/ShadowScene.h (Gelände, Bäume, Spielerfiguren). Ohne RAY_SHADOWS immer volle Sonne.
// Nach common.glsl einzubinden.
#ifndef SHADOW_GLSL
#define SHADOW_GLSL

#ifdef RAY_SHADOWS
#include "tree.glsl"
#include "leafpattern.glsl"

layout(set = 0, binding = 0) uniform accelerationStructureEXT uShadowScene;
// Vertices (Vertex aus src/renderer/MeshData.h, 9 floats) und Indizes der Baummodelle: trifft der Strahl eine
// Laubkarte, entscheidet das Blattmuster an der Trefferstelle, ob dort ein Blatt ist oder eine Lücke
layout(set = 0, binding = 1, std430) readonly buffer TreeVertices { float treeVertices[]; };
layout(set = 0, binding = 2, std430) readonly buffer TreeIndices { uint treeIndices[]; };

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
#else
float sunVisibility(vec3 p, vec3 n, float tMin) { return 1.0; }
#endif

#endif
