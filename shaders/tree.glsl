// Shared parts of the tree shaders (bark.frag, leaves.frag), include after common.glsl.
#ifndef TREE_GLSL
#define TREE_GLSL

// Blending between the near and far detail level: both are drawn in the transition range and share the pixels via a
// fixed screen pattern (near level 0..a, far a..1). Felled trees are faded out the same way. instance.yz = share of the
// pixels that is drawn (from, to); false if this pixel does not belong to it.
#ifndef VERTEX_STAGE
bool lodKeep(vec3 instance) {
    float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    return dither >= instance.y && dither < instance.z;
}
#endif

// A color of a plant template as it comes with the instance (PlantLook in src/renderer/TreeData.h): sRGB bytes to
// linear, the fourth byte as it is. (Polynomial instead of pow: this runs per vertex)
vec4 plantColor(uint packed) {
    vec4 c = unpackUnorm4x8(packed);
    return vec4(c.rgb * (c.rgb * (c.rgb * 0.305306011 + 0.682171111) + 0.012522878), c.a);
}

// Random values 0..1 for a cell
vec4 hash4(ivec2 cell, uint salt) {
    uint h1 = hashU(uvec2(cell) + uvec2(salt * 7919u, salt * 104729u));
    uint h2 = hashU(uvec2(h1, salt + 17u));
    return vec4(h1 & 0xFFFFu, h1 >> 16, h2 & 0xFFFFu, h2 >> 16) * (1.0 / 65535.0);
}

#endif
