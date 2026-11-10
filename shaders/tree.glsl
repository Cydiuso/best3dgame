// Gemeinsames der Baum-Shader (bark.frag, leaves.frag), nach common.glsl einzubinden.
#ifndef TREE_GLSL
#define TREE_GLSL

// Überblendung zwischen naher und ferner Detailstufe: beide werden im Übergangsbereich gezeichnet und teilen
// sich die Pixel über ein festes Bildschirmmuster (nahe Stufe 0..a, ferne a..1). Ebenso werden gefällte Bäume
// ausgeblendet. instance.yz = Anteil der Pixel, der gezeichnet wird (von, bis); false, wenn dieses Pixel nicht dazugehört.
#ifndef VERTEX_STAGE
bool lodKeep(vec3 instance) {
    float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    return dither >= instance.y && dither < instance.z;
}
#endif

// Zufallswerte 0..1 für eine Zelle
vec4 hash4(ivec2 cell, uint salt) {
    uint h1 = hashU(uvec2(cell) + uvec2(salt * 7919u, salt * 104729u));
    uint h2 = hashU(uvec2(h1, salt + 17u));
    return vec4(h1 & 0xFFFFu, h1 >> 16, h2 & 0xFFFFu, h2 >> 16) * (1.0 / 65535.0);
}

#endif
