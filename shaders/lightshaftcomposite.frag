#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Legt das kleine Bild der Lichtstrahlen auf das Hauptbild (addiert, src/renderer/passes/LightShaftRenderer.h). Das
// kleine Bild ist weich und hängt nicht an der Tiefe; was von ihr abhängt, rechnet dieses Pixel mit seiner eigenen
// Tiefe aus – so bleiben Ränder von Ästen und Stämmen scharf und ruhig, und hinter einem nahen Ast leuchtet kein Saum.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 3) uniform sampler2D uShafts; // geglättet (lightshaftblur.frag): r Bildraum, gba volumetrisch je Abschnitt
layout(set = 2, binding = 6) uniform sampler2D uSceneColor; // Szenenkopie (HDR, vor Wasser und Wolken)

const vec4 kVolumeSplit = vec4(0.0, 8.0, 20.0, 50.0); // m: Abschnitte des Lichtwegs, wie lightshafts.frag

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    vec4 shafts = textureLod(uShafts, vUV, 0.0);
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    vec3 dir = normalize(vFarPoint - scene.cameraPosTime.xyz);
    float distance = depth > 0.0 ? viewDepth(depth) / max(dot(dir, vForward), 0.05) : 1e9; // m entlang des Blicks
    // Bildraum: das Licht entsteht in der Luft zwischen Auge und Oberfläche – vor einem nahen Baum ist da kaum Luft,
    // vor den Bergen und dem Himmel viel. Ohne das läge ein heller Schleier auf jedem Baum vor der Sonne.
    float airAmount = 1.0 - exp(-distance / 150.0);
    // Volumetrisch: beschienene Luft (m) in den Abschnitten vor der Fläche; nur was davor liegt, leuchtet
    vec3 overlap = clamp(vec3(distance) - kVolumeSplit.xyz, vec3(0.0), kVolumeSplit.yzw - kVolumeSplit.xyz);
    float litMeters = dot(shafts.gba, overlap);
    // Das ist Anteil beschienener Luft mal Weglänge, wobei die Weglänge nur bis 30 m mitzählt (Teilen durch mindestens
    // 30 m). Sonst gäben die kurzen Strahlen im Wald (der nächste Stamm ist nah) kaum Licht und das offene Feld viel
    // Dunst – umgekehrt, als man es sieht: im dunklen Wald fallen die hellen Schächte auf, über dem Feld nur ein Hauch
    float volume = litMeters / max(min(distance, kVolumeSplit.w), 30.0);
    // Vor offenem Himmel nur ein Teil: dort sieht man kaum Strahlen (nichts wirft Schatten hinein), nur gleichmäßiges
    // Glühen, und um die Sonne hat der Himmel schon seinen Lichthof (skyColor). Voll ergäbe das eine weiße Fläche
    float sky = depth > 0.0 ? 1.0 : 0.6;
    vec3 light = kSunColor * (shafts.r * airAmount * sky + volume);
    // Wirkung wie Aufhellen ("Screen": Ziel + Licht * (1 - Ziel)) – vor dem hellen Himmel um die Sonne liefe eine
    // einfache Summe sonst ins Weiße. Das Bild ist aber HDR (Ziel kann über 1 liegen, dort würde Screen abdunkeln):
    // daher addiert, und das (1 - Ziel) aus der Szenenkopie nach der Schulter (so hell, wie das Pixel am Ende aussieht)
    vec3 shown = shoulder(max(textureLod(uSceneColor, vUV, 0.0).rgb, 0.0));
    outColor = vec4((1.0 - exp(-gradeLinear(light))) * (1.0 - shown), 0.0);
}
