#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#define LEAF_BAKE // die Muster selbst rechnen statt sie aus dem Atlas zu lesen
#include "leafpattern.glsl"

// Backt beim Start das Blattmuster einer Laubart in eine Ebene des Laub-Atlas (src/renderer/passes/PatternAtlas.h).
// Die Kanten werden als Rampe der Breite kLeafRampUv geschrieben; leafPattern() macht daraus im Spiel wieder eine
// Kante in Pixelbreite. Aufteilung der Kanäle: siehe uLeafAtlas in leafpattern.glsl.
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vKind;

layout(location = 0) out vec4 outColor;

void main() {
    float outline;
    Leaf leaf = leafNear(vKind, vUV * 2.0 - 1.0, kLeafRampUv, outline);
    vec2 extra = vKind == kSpruce ? vec2(outline, 0.5) : leaf.tilt + 0.5;
    outColor = vec4(leaf.coverage, leaf.shade * 0.5, extra);
}
