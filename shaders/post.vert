#version 450

// Ein Dreieck über den ganzen Bildschirm für die Nachbearbeitung (PostProcess, AmbientOcclusion) – ohne Szenen-Sets
layout(location = 0) out vec2 vUV; // 0..1 über das Bild, (0, 0) oben links

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = uv;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
