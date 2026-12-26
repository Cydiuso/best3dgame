#version 450

// The small image of the ground of a layer (FlatRenderer::shrinkIsland): the picture of a ground in depth, a quarter as
// wide and high, each pixel the mean of sixteen. The sea reads it (flat.frag): the island on its head in the water, where
// the surf runs, what lies under a roof of rock
layout(set = 0, binding = 0) uniform sampler2D uPicture; // colours multiplied by their coverage

layout(location = 0) out vec4 outColor;

void main() {
    vec2 texel = 1.0 / vec2(textureSize(uPicture, 0)), at = gl_FragCoord.xy * 4.0 * texel;
    outColor = 0.25 * (textureLod(uPicture, at + vec2(-1, -1) * texel, 0.0) + textureLod(uPicture, at + vec2(1, -1) * texel, 0.0) +
                       textureLod(uPicture, at + vec2(-1, 1) * texel, 0.0) + textureLod(uPicture, at + vec2(1, 1) * texel, 0.0));
}
