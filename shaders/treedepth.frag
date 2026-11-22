#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "tree.glsl"
#include "leafpattern.glsl"

// Tiefen-Vorabdurchgang der Bäume im Bild (TreeRenderer, ohne MSAA): schreibt nur die Tiefe – für Laub dort, wo das
// Blattmuster ein Blatt hat, für Rinde überall; in beiden Fällen nur die Pixel der Detailstufe (lodKeep). Genau die
// Regeln von leaves.frag bzw. bark.frag, die danach nur noch dort die Farbe rechnen, wo die Tiefe passt.
// Warum: die Laubkarten liegen vielfach übereinander, und mit discard kann die GPU verdeckte Pixel nicht vorab
// verwerfen – jede Karte liefe durch den ganzen Licht-Shader (Adreno 750: Bäume ~16 von 44 ms bei 4,5 MPixel).
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;

const float kLeafCode = 16.0; // wie in tree.vert

void main() {
    // Ableitungen vor jeder Verzweigung (wie leaves.frag)
    vec2 uv = vColor.rg;
    float pixelUv = max(max(length(dFdx(uv)), length(dFdy(uv))), 1e-5);
    if (!lodKeep(vInstance)) discard;
    if (vColor.b < kLeafCode) return; // Rinde: voll
    int kind = int(floor(vColor.b * 0.5)) - 8;
    if (leafPattern(kind, uv, pixelUv).coverage < 0.5) discard;
}
