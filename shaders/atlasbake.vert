#version 450

// Ein Dreieck über das ganze Zielbild (Backen der Muster-Atlanten: leafbake.frag, grassbake.frag,
// src/renderer/passes/PatternAtlas.h). Die Ebene (Laubart bzw. Spielart des Grases) kommt als Instanznummer
// (vkCmdDraw mit firstInstance = Ebene)
layout(location = 0) out vec2 vUV; // 0..1 über die Karte
layout(location = 1) flat out int vKind;

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = uv;
    vKind = gl_InstanceIndex;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
