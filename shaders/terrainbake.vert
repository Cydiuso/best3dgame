#version 450

// Ein Dreieck über das ganze Zielbild (Backen der Bodentexturen, terrainbake.frag)
layout(location = 0) out vec2 vUV; // 0..1 über die Kachel

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = uv;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
