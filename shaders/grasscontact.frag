#version 450

// Ein weicher Fleck je Grasbüschel (grasscontact.vert); die Pipeline addiert (vormultipliziert, Alpha 0)
layout(location = 0) in vec2 vLocal;
layout(location = 1) flat in float vStrength;
layout(location = 0) out vec4 outColor; // r = Verdeckung (Summe, sättigt bei 1)

void main() {
    float r2 = dot(vLocal, vLocal);
    // Zur Mitte hin dicht (zwischen den Halmwurzeln), nach außen weich auslaufend
    float f = max(1.0 - r2, 0.0);
    outColor = vec4(vStrength * f * f, 0.0, 0.0, 0.0);
}
