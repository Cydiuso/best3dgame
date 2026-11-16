#version 450

// Kontaktschatten der Grasbüschel (src/renderer/lighting/GrassContact.h): je Büschel ein weicher Fleck in der Karte von
// oben. Größe und Art wie in grass.vert (kWidth, kHeight, kKindWidth/kKindHeight, Größe 0,6..1,4).

layout(push_constant) uniform Params {
    vec4 area; // xy = Ecke der Karte (m, kleinstes x/z), z = 1 / Kantenlänge (1/m)
} params;

// Pro Instanz (GrassInstance in src/renderer/GrassData.h)
layout(location = 0) in vec3 inPosition; // Fußpunkt
layout(location = 1) in vec4 inParams;   // Rang, Größe, Verdeckung, Art + Farbvariation (je 0..1)

layout(location = 0) out vec2 vLocal;     // -1..1 über den Fleck
layout(location = 1) flat out float vStrength;

const float kWidth = 0.9;  // m bei Größe 1 (grass.vert)
const float kHeight = 0.5; // m bei Größe 1
const float kKindHeight[4] = float[4](0.55, 1.0, 1.8, 1.15);
const float kKindWidth[4] = float[4](1.1, 1.0, 0.75, 0.9);
// Wie viel Licht ein Büschel unter sich nimmt: kurzes Gras wenig, hohe dichte Horste viel
const float kKindStrength[4] = float[4](0.55, 0.8, 1.0, 0.7);

const vec2 kCorners[6] = vec2[6](vec2(-1, -1), vec2(1, -1), vec2(1, 1), vec2(-1, -1), vec2(1, 1), vec2(-1, 1));

void main() {
    int kind = int(inParams.w * 255.0 + 0.5) >> 6;
    float scale = mix(0.6, 1.4, inParams.y);
    // Der Fleck reicht etwas über die Halmbasis hinaus: höhere Büschel beschatten einen größeren Kreis
    float radius = 0.5 * kWidth * scale * kKindWidth[kind] * 0.75 + 0.25 * kHeight * scale * kKindHeight[kind];
    vec2 c = kCorners[gl_VertexIndex];
    vec2 p = inPosition.xz + c * radius;
    vLocal = c;
    vStrength = kKindStrength[kind];
    vec2 uv = (p - params.area.xy) * params.area.z;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
