#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Modelle aus Dateien (ModelRenderer): ein Mesh je Modell in Modellkoordinaten, je Aufstellung eine Instanz mit
// Fußpunkt und Drehung. Vertex-Format ModelVertex (src/renderer/ModelData.h), Instanzen GpuModelInstance
// (ModelRenderer.cpp). Auch fürs Tiefenbild der Sonne (ohne Fragment-Shader; Set 0 ist dort nicht gebunden und wird
// hier nicht gelesen).
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec4 inUvFlags;   // uv, z Texturen (kMap*-Bits), w 1 = Farbe der Instanz
layout(location = 4) in vec4 inPlacement; // Instanz: xyz Fußpunkt (m), w Drehung um die Hochachse (Bogenmaß)
layout(location = 5) in vec4 inTint;      // Instanz: rgb Farbe (linear) für Vertices mit Instanzfarbe
layout(location = 6) in vec4 inTangent;   // xyz Tangente (Richtung von u), w ±1 Richtung der Bitangente

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;
layout(location = 3) out vec4 vUvFlags;
layout(location = 4) out vec4 vTangent;

// Drehung um y wie rotY in src/models/ModelKit.h (Blickrichtung): x' = c x - s z, z' = s x + c z
vec3 turn(vec3 p, float c, float s) { return vec3(c * p.x - s * p.z, p.y, s * p.x + c * p.z); }

void main() {
    float c = cos(inPlacement.w), s = sin(inPlacement.w);
    vWorld = inPlacement.xyz + turn(inPosition, c, s);
    vNormal = turn(inNormal, c, s);
    vTangent = vec4(turn(inTangent.xyz, c, s), inTangent.w);
    // Instanzfarbe ersetzt die Grundfarbe, das Material im Rotkanal bleibt
    float material = floor(inColor.r * 0.5);
    vColor = inUvFlags.w > 0.5 ? vec3(inTint.r + 2.0 * material, inTint.gb) : inColor;
    vUvFlags = inUvFlags;
    gl_Position = scene.viewProj * vec4(vWorld, 1.0);
}
