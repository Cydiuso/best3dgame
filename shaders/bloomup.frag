#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Bloom, Vergrößern (PostProcess): die kleinere Stufe mit einem 3x3-Zeltfilter weich vergrößern und auf die größere
// addieren (Mischung vormultipliziert, Alpha 0). So sammelt die größte Stufe den Schein aller Stufen: nah scharf,
// weit sehr weich.
// post.a.xy = Größe eines Texels der Quelle (der kleineren Stufe, UV), post.a.z = Gewicht der Quelle
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uSource;

vec3 tap(float x, float y) { return textureLod(uSource, vUV + vec2(x, y) * post.a.xy, 0.0).rgb; }

void main() {
    vec3 sum = tap(0, 0) * 4.0;
    sum += (tap(-1, 0) + tap(1, 0) + tap(0, -1) + tap(0, 1)) * 2.0;
    sum += tap(-1, -1) + tap(1, -1) + tap(-1, 1) + tap(1, 1);
    outColor = vec4(sum / 16.0 * post.a.z, 0.0);
}
