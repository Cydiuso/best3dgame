#version 450
#extension GL_GOOGLE_include_directive : require
#define VERTEX_STAGE
#include "common.glsl"

// Ein Dreieck über den ganzen Bildschirm, dazu je Ecke die Richtung des Sichtstrahls (für die Wolken)
layout(location = 0) out vec2 vUV;       // 0..1 über das Bild
layout(location = 1) out vec3 vFarPoint; // Punkt auf der Fernebene (Weltkoordinaten)
layout(location = 2) flat out vec3 vForward; // Blickrichtung der Kamera (Mitte des Bildes)

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vec2 ndc = uv * 2.0 - 1.0;
    mat4 inv = inverse(scene.viewProj);
    vec4 p = inv * vec4(ndc, 0.0, 1.0); // Tiefe 0 = Fernebene (Reversed-Z)
    vFarPoint = p.xyz / p.w;
    vec4 c = inv * vec4(0.0, 0.0, 0.0, 1.0);
    vForward = normalize(c.xyz / c.w - scene.cameraPosTime.xyz);
    vUV = uv;
    gl_Position = vec4(ndc, 0.0, 1.0);
}
