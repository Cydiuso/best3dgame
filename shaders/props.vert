#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "mirrorclip.glsl"

// Kleinkram der Landschaft (Steine, Farne, Äste, Schilf; src/models/PropModels.cpp): ein festes Mesh in
// Weltkoordinaten, Material im Rotkanal wie die Figuren (character.frag). Pflanzen schwingen im Wind wie das Gras:
// Im ganzzahligen Teil des Grünkanals steckt, wie weit diese Ecke bei voller Neigung ausschlägt (je Stufe 5 cm;
// 0 = fest, z. B. Steine und die Halmbasis). Hier abgezogen, character.frag bekommt die reine Farbe – das muss im
// Vertex-Shader passieren, entlang eines Halms ändert sich der Wert, interpoliert ergäbe er Unsinn.
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vColor;

void main() {
    float level = floor(inColor.g * 0.5);
    float reach = level * 0.05; // m Ausschlag bei voller Neigung
    vec3 p = inPosition;
#ifndef SHADOW_CASTER // Tiefenbild der Sonne: ohne Wind (dort ist FrameLight nicht gebunden; wie bei den Bäumen)
    if (reach > 0.0) {
        // Wie grass.vert: Neigung in Windrichtung nach Stärke und Böe, dazu langsames Schwingen und Zittern
        float t = scene.cameraPosTime.w;
        float local = windLocal(p.xz);
        float sway = sin(t * 1.4 + p.x * 0.35 + p.z * 0.22) * 0.6 + sin(t * 2.3 + p.x * 0.9 - p.z * 0.5) * 0.4;
        float flutter = sin(t * 7.0 + dot(p.xz, vec2(3.1, 2.3)) + reach * 9.0);
        float bend = windActive() * min(local * 0.5 + sway * (0.1 + 0.3 * local) + flutter * 0.08 * local, 1.1);
        p.xz += windDir(p.xz) * bend * reach;
        p.y -= 0.4 * bend * bend * reach; // geneigt reicht die Spitze weniger hoch
    }
#endif
    vWorld = p;
    vNormal = inNormal;
    vColor = vec3(inColor.r, inColor.g - 2.0 * level, inColor.b);
    mirrorClip(p);
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
