#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#define GRASS_BAKE // die Muster selbst rechnen statt sie aus dem Atlas zu lesen
#include "grasspattern.glsl"

// Backt beim Start das Halmmuster einer Spielart in eine Ebene des Gras-Atlas (src/renderer/passes/PatternAtlas.h).
// Ebene = Büschelart * 8 + Spielart; die Kanten werden als Rampe der Breite kGrassRamp geschrieben, grassPattern()
// macht daraus im Spiel wieder eine Kante in Pixelbreite. Aufteilung der Kanäle: siehe uGrassAtlas.
layout(location = 0) in vec2 vUV;
layout(location = 1) flat in int vKind; // Ebene (atlasbake.vert)

layout(location = 0) out vec4 outColor;

void main() {
    int kind = vKind / kGrassVariants, variant = vKind % kGrassVariants;
    float tuft = grassVariantTuft(variant);
    float seed = 3.7 + float(vKind) * 11.3; // je Ebene eine eigene Anordnung der Halme
    // Im Bild ist uv.y = 0 der Boden; in der Textur liegt er damit in der ersten Zeile
    float blade;
    float coverage = bladeCoverage(vUV, seed, kGrassRamp, kind, tuft, blade);
    float bloom = kind == 3 ? flowerCoverage(vUV, seed, kGrassRamp) : 0.0;
    outColor = vec4(max(coverage, bloom), rand(blade + 5.1), bloom, 1.0);
}
