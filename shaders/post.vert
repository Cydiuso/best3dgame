#version 450

// One triangle over the whole screen for the post-processing (PostProcess, AmbientOcclusion) – without scene sets
layout(location = 0) out vec2 vUV; // 0..1 over the image, (0, 0) top left

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = uv;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
