#version 450

// One tile of the screen in which large pictures of the interface lie over each other (see HudRenderer.cpp, hudjoined.frag)
layout(push_constant) uniform PC {
    vec2  screen; // swapchain size in pixels
    float srgbTarget;
    float behind;
} pc;

struct Tile {
    uvec2 corner, size; // pixels
    uint  first, count; // its pictures in the list
};
layout(std430, set = 1, binding = 2) readonly buffer Tiles { Tile tiles[]; };

layout(location = 0) flat out uvec2 vPictures; // first, count

void main() {
    Tile tile = tiles[gl_InstanceIndex];
    vec2 corner = vec2(gl_VertexIndex == 1 || gl_VertexIndex == 2 || gl_VertexIndex == 4, gl_VertexIndex == 2 || gl_VertexIndex >= 4);
    vPictures = uvec2(tile.first, tile.count);
    gl_Position = vec4((vec2(tile.corner) + corner * vec2(tile.size)) / pc.screen * 2.0 - 1.0, 0.0, 1.0);
}
