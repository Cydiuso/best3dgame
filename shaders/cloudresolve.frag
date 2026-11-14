#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Zeitliches Hochrechnen der Wolken (src/renderer/passes/CloudRenderer.h): aus dem kleinen Bild der Strahlen
// (clouds.frag, ein Pixel je 2x2 hier) und dem feinen Bild des letzten Frames wird das feine Bild dieses Frames.
// Das eine Pixel je 2x2, auf das der Strahl dieses Frame gezielt hat, wird mit seinem alten Wert gemischt (glättet das
// Rauschen der Schritte); die anderen drei übernehmen den alten Wert. Der alte Wert wird an der Stelle gelesen, an der
// die Wolke im letzten Frame war (Kamera und Wind seither), und auf die Werte der Strahlen ringsum begrenzt – so zieht
// nichts nach, wenn sich etwas ändert (Berg schiebt sich davor, Kamera dreht schnell).
// "Ringsum" zählen nur Strahlen, die in ähnlicher Tiefe endeten wie dieses Pixel: an einer Bergkante sehen die Strahlen,
// die am Hang enden, weniger Wolke als der freie Himmel daneben (sonst gäbe es dort einen hellen Saum).
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;
layout(set = 2, binding = 3) uniform sampler2D uHistory; // feines Bild des letzten Frames
layout(set = 2, binding = 4) uniform sampler2D uMarch;   // Ergebnis der Strahlen (klein)

#include "cloudshared.glsl"

const float kNewWeight = 0.15; // Anteil des neuen Strahls (jedes Pixel bekommt alle vier Frames einen): mittelt ~12

// Entfernung, mit der der alte Wert gesucht wird: Eintritt in die Wolkenschicht (dahinter liegen die sichtbaren
// Wolken meist bald). Drehen der Kamera hängt nicht davon ab, nur Verschieben – und die Wolken sind weit weg.
float reprojectDistance(vec3 cam, vec3 dir) {
    if (cam.y > kCloudBottom && cam.y < kCloudTop) return 800.0;
    float plane = cam.y < kCloudBottom ? kCloudBottom : kCloudTop;
    float t = (plane - cam.y) / dir.y;
    return t > 0.0 ? min(t + 400.0, 30000.0) : 2000.0;
}

// Altes Bild scharf lesen (Catmull-Rom über 9 bilineare Zugriffe): die Wolken ziehen jedes Frame ein Stück mit dem Wind,
// bilinear nachgelesen verschwämmen sie dabei mit der Zeit
vec4 sampleSharp(sampler2D tex, vec2 uv) {
    vec2 size = vec2(textureSize(tex, 0));
    vec2 pos = uv * size;
    vec2 p1 = floor(pos - 0.5) + 0.5;
    vec2 f = pos - p1;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f));
    vec2 w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f));
    vec2 w3 = f * f * (-0.5 + 0.5 * f);
    vec2 w12 = w1 + w2;
    vec2 t0 = (p1 - 1.0) / size, t3 = (p1 + 2.0) / size, t12 = (p1 + w2 / w12) / size;
    vec4 c = textureLod(tex, vec2(t0.x, t0.y), 0.0) * w0.x * w0.y + textureLod(tex, vec2(t12.x, t0.y), 0.0) * w12.x * w0.y
           + textureLod(tex, vec2(t3.x, t0.y), 0.0) * w3.x * w0.y + textureLod(tex, vec2(t0.x, t12.y), 0.0) * w0.x * w12.y
           + textureLod(tex, vec2(t12.x, t12.y), 0.0) * w12.x * w12.y + textureLod(tex, vec2(t3.x, t12.y), 0.0) * w3.x * w12.y
           + textureLod(tex, vec2(t0.x, t3.y), 0.0) * w0.x * w3.y + textureLod(tex, vec2(t12.x, t3.y), 0.0) * w12.x * w3.y
           + textureLod(tex, vec2(t3.x, t3.y), 0.0) * w3.x * w3.y;
    return max(c, vec4(0.0));
}

float linearDepth(float depth) { // Reversed-Z, wie water.frag (0 = Himmel -> Fernebene)
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (depth * (f - n) + n);
}

void main() {
    ivec2 fine = ivec2(gl_FragCoord.xy);
    ivec2 coarse = fine >> 1;
    ivec2 marchSize = textureSize(uMarch, 0);
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(vFarPoint - cam);
    // Etwas Näheres als die Wolken davor (Baum, Hang): keine Wolke, und nichts aus dem letzten Frame übernehmen – sonst
    // zögen beim Bewegen Wolken über den Baum
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    float here = linearDepth(depth);
    if (cloudsHidden(depth, here, cam, dir, vForward)) {
        outColor = vec4(0.0, 0.0, 0.0, kCloudHidden);
        return;
    }

    // Die Strahlen ringsum (3x3 im kleinen Bild), soweit sie in ähnlicher Tiefe endeten und nichts davor stand:
    // - "upscaled": weich vergrößerter Wert für dieses Pixel (Gewichte wie bilinear)
    // - Mittelwert ± 1,25 Standardabweichungen der Nachbarn: dorthin werden der neue Strahl und der alte Wert begrenzt.
    //   (Nicht kleinster/größter Wert: einzelne verrauschte Strahlen zögen den Bereich jedes Frame anders auf, das alte
    //   Bild flackerte mit. Und einzelne Ausreißer – ein Strahl hat eine dünne Stelle verfehlt oder anders getroffen als
    //   alle Nachbarn – blieben als dunkle oder helle Flecken stehen.)
    vec2 inCoarse = (vec2(fine & 1) + 0.5) * 0.5; // Mitte dieses Pixels im kleinen Pixel, 0..1
    vec4 fresh = vec4(0.0), upscaled = vec4(0.0), sum = vec4(0.0), sumSq = vec4(0.0);
    float upWeight = 0.0, count = 0.0;
    bool freshValid = false;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            ivec2 at = clamp(coarse + ivec2(x, y), ivec2(0), marchSize - 1);
            vec4 c = texelFetch(uMarch, at, 0);
            if (c.a > 1.001) continue; // dort stand etwas vor der Wolkenschicht (kCloudHidden)
            float there = linearDepth(textureLod(uSceneDepth, (vec2(at) + 0.5) / vec2(marchSize), 0.0).r);
            if (abs(here - there) > 0.25 * min(here, there)) continue; // endete woanders (Hang gegen Himmel)
            vec2 d = abs(vec2(x, y) + 0.5 - inCoarse);
            float w = max(0.0, 1.0 - d.x) * max(0.0, 1.0 - d.y);
            upscaled += w * c;
            upWeight += w;
            if (x == 0 && y == 0) {
                fresh = c;
                freshValid = true;
            } else {
                sum += c;
                sumSq += c * c;
                count += 1.0;
            }
        }
    if (count == 0.0) { // kein vergleichbarer Nachbar (schmaler Spalt zwischen Ästen): nur der eigene Strahl, falls da
        outColor = freshValid ? fresh : vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    vec4 mean = sum / count;
    vec4 spread = sqrt(max(sumSq / count - mean * mean, vec4(0.0))) * 1.25 + 0.01;
    vec4 lo = mean - spread, hi = mean + spread;
    if (freshValid) fresh = clamp(fresh, lo, hi);
    upscaled = upWeight > 0.05 ? upscaled / upWeight : mean;

    bool valid = light.cloudHistory.y > 0.5;
    vec4 history = vec4(0.0);
    float motion = 0.0; // wie weit sich die Stelle seit dem letzten Frame im Bild bewegt hat (feine Pixel)
    if (valid) {
        // Die Wolken sind seither mit dem Wind gezogen: derselbe Wolkenteil lag damals um die Verschiebung versetzt
        vec3 p = cam + dir * reprojectDistance(cam, dir) + vec3(light.cloudHistory.z, 0.0, light.cloudHistory.w);
        vec4 clip = light.cloudPrevViewProj * vec4(p, 1.0);
        vec2 uv = clip.xy / max(clip.w, 1e-4) * 0.5 + 0.5;
        valid = clip.w > 0.0 && all(greaterThanEqual(uv, vec2(0.0))) && all(lessThanEqual(uv, vec2(1.0)));
        motion = length((uv - vUV) * vec2(textureSize(uHistory, 0)));
        if (valid) {
            history = sampleSharp(uHistory, uv);
            // Im letzten Frame stand hier (oder gleich daneben) etwas davor: das alte Bild weiß nichts über die Wolke.
            // Schon eine Durchlässigkeit knapp über 1 heißt, dass ein markiertes Pixel mit eingeflossen ist.
            valid = history.a <= 1.001;
            history = clamp(history, lo, hi);
        }
    }

    // Bewegt sich das Bild (Kamera dreht, läuft), wird das alte Bild jedes Frame verschoben nachgelesen und dabei
    // weicher; dann zählt das Neue mehr – etwas unruhiger, aber scharf. Im Stand bleibt es ruhig.
    float moving = smoothstep(0.2, 2.5, motion);
    bool marched = freshValid && all(equal(vec2(fine & 1), cloudSubPixel())); // auf dieses Pixel zielte der Strahl
    if (marched)
        outColor = valid ? mix(history, fresh, mix(kNewWeight, 0.7, moving)) : fresh;
    else
        outColor = valid ? mix(history, upscaled, 0.6 * moving) : upscaled; // ohne alten Wert: weich vergrößert
    outColor = clamp(outColor, vec4(0.0), vec4(vec3(1e4), 1.0)); // Durchlässigkeit > 1 hellte das Bild auf
}
