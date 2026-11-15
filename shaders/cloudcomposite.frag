#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Legt das kleine Wolkenbild über das Hauptbild (Mischung: Farbe + Szene * Durchlässigkeit, siehe CloudRenderer).
// Von den vier nächsten Wolken-Pixeln zählen die mehr, deren Tiefe zu diesem Pixel passt – sonst färbten Wolken
// hinter einem Berg dessen Kante (Saum). Die Schleierwolken (cirrus) kommen hier dazu – in voller Auflösung, dort wo
// Himmel zu sehen ist, hinter den Haufenwolken.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;
layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;
layout(set = 2, binding = 2) uniform sampler2D uClouds;
#include "cloudshared.glsl"

float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

void main() {
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(vFarPoint - cam);
    float depthHere = textureLod(uSceneDepth, vUV, 0.0).r;
    float here = viewDepth(depthHere);
    // Steht hier etwas vor der Wolkenschicht (Baum, Hang): Bild unverändert lassen. Sonst brächte das Vergrößern des
    // kleineren Wolkenbilds an dünnen Ästen und Rändern Wolke auf den Baum (er sähe durchsichtig aus)
    float pixelAngle = length(dFdx(vFarPoint)) / length(vFarPoint - cam); // Breite eines Pixels (Bogenmaß)
    if (cloudsHidden(depthHere, here, cam, dir, vForward)) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec2 lowSize = vec2(textureSize(uClouds, 0));
    vec2 g = vUV * lowSize - 0.5;
    vec2 base = floor(g), f = g - base;
    vec4 sum = vec4(0.0);
    float weights = 0.0;
    for (int k = 0; k < 4; ++k) {
        vec2 o = vec2(k & 1, k >> 1);
        vec2 uv = (base + o + 0.5) / lowSize;
        float bilinear = (o.x > 0.5 ? f.x : 1.0 - f.x) * (o.y > 0.5 ? f.y : 1.0 - f.y);
        float there = viewDepth(textureLod(uSceneDepth, uv, 0.0).r);
        vec4 c = textureLod(uClouds, uv, 0.0);
        if (c.a > 1.001) continue; // dort stand etwas vor der Wolkenschicht (kCloudHidden)
        float w = bilinear / (0.02 + abs(here - there) / here) + 1e-4;
        sum += w * c;
        weights += w;
    }
    vec4 clouds = weights > 0.0 ? sum / weights : vec4(0.0, 0.0, 0.0, 1.0);

    if (depthHere == 0.0) { // Himmel
        vec4 c = cirrus(cam, dir, dot(dir, scene.sunDir.xyz), pixelAngle);
        clouds.rgb += clouds.a * gradePremultiplied(c.rgb, c.a);
        clouds.a *= 1.0 - c.a;
    }
    outColor = clouds;
}
