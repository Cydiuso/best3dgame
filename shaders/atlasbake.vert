#version 450

// One triangle over the whole target image (baking the pattern atlases: leafbake.frag, grassbake.frag,
// src/renderer/passes/PatternAtlas.h). The layer (leaf kind or grass variety) comes as the instance number (vkCmdDraw
// with firstInstance = layer)
layout(location = 0) out vec2 vUV; // 0..1 over the card
layout(location = 1) flat out int vKind;

void main() {
    vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    vUV = uv;
    vKind = gl_InstanceIndex;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
