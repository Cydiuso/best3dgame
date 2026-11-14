#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

// Lichtstrahlen in das kleine Bild rechnen (src/renderer/passes/LightShaftRenderer.h). Ausgabe: rgb = Licht, das zum
// Bild addiert wird.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler2D uClouds; // feines Wolkenbild, a = Durchlässigkeit (> 1: Gelände davor)

const int   kScreenSamples = 40;   // Schritte Richtung Sonne im Bild
const float kScreenRange = 0.55;   // höchstens so weit (Anteil der Bildhöhe)
const float kVolumeRange = 50.0;   // m: Lichtschächte entstehen auf wenigen Dutzend Metern; weiter wäre nur Dunst

float viewDepth(float d) { // Reversed-Z, wie water.frag
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

// Wie viel Sonnenhimmel an uv zu sehen ist: Himmel (keine Tiefe) mal Durchlässigkeit der Wolken davor
float skyLight(vec2 uv) {
    if (textureLod(uSceneDepth, uv, 0.0).r > 0.0) return 0.0;
    if (light.shafts.y < 0.5) return 1.0; // keine Wolken in diesem Frame
    float t = textureLod(uClouds, uv, 0.0).a;
    return t > 1.001 ? 0.0 : t;
}

// Bildraum: vom Pixel aus im Bild Richtung Sonne gehen und das Himmelslicht sammeln, nah an der Sonne stärker. Liegt
// dazwischen ein Baum oder eine Wolke, fehlt ein Teil – der Schatten im Licht ist der Strahl.
float screenShafts(vec2 sunUV, float aspect, float jitter) {
    vec2 delta = sunUV - vUV;
    vec2 deltaSquare = delta * vec2(aspect, 1.0); // Abstände im Bild ohne Verzerrung durch das Seitenverhältnis
    float dist = length(deltaSquare);
    vec2 stepUV = delta * (min(dist, kScreenRange) / max(dist, 1e-4)) / float(kScreenSamples);
    float sum = 0.0;
    for (int i = 0; i < kScreenSamples; ++i) {
        vec2 uv = vUV + stepUV * (float(i) + jitter);
        if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) break;
        float toSun = length((sunUV - uv) * vec2(aspect, 1.0));
        sum += skyLight(uv) * exp(-toSun * 5.0); // Himmel nahe der Sonne leuchtet am meisten
    }
    // Nur dort, wo der Weg zur Sonne kurz ist, ergibt das Strahlen; weiter weg verblasst es
    return sum / float(kScreenSamples) * exp(-dist * 1.6);
}

// Volumetrisch: Strahl durch die Luft bis zur Oberfläche, je Schritt "sieht dieser Punkt die Sonne?". Die Luft streut
// das Licht, vor allem nach vorn (Henyey-Greenstein) – Schächte zwischen Stämmen, Licht durch Kronenlücken.
float volumeShafts(vec3 cam, vec3 dir, float depth, float jitter) {
    float maxT = depth > 0.0 ? viewDepth(depth) / max(dot(dir, vForward), 0.05) : kVolumeRange;
    maxT = min(maxT, kVolumeRange);
#ifdef RAY_SHADOWS
    const int steps = 16; // Ray Queries sind teuer
#else
    const int steps = 28;
#endif
    float dt = maxT / float(steps);
    float lit = 0.0;
    for (int i = 0; i < steps; ++i) {
        vec3 p = cam + dir * ((float(i) + jitter) * dt);
        lit += sunVisibility(p, vec3(0.0, 1.0, 0.0), 0.05);
    }
    // Anteil sonnenbeschienener Luft auf dem Weg; die Weglänge zählt nur bis 30 m mit. Sonst gäben die kurzen Strahlen
    // im Wald (der nächste Stamm ist nah) kaum Licht und das offene Feld viel Dunst – umgekehrt, als man es sieht:
    // im dunklen Wald fallen die hellen Schächte auf, über dem Feld nur ein Hauch Dunst
    return lit / float(steps) * min(maxT / 30.0, 1.0);
}

// Fester Versatz der Schritte je Pixel (4x4-Bayer-Muster, 0..1): lightshaftblur.frag mittelt genau darüber, dann
// bleibt weder Körnung noch Streifen. Fest statt wechselnd, sonst flimmerte es (die Strahlen haben kein zeitliches
// Glätten).
float bayerJitter(ivec2 p) {
    const float m[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (m[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}

// Wie viel die Wolken von der Sonne durchlassen (0 = dahinter). Steht die Sonne im Bild, gilt das Wolkenbild an ihrer
// Stelle (genau die Wolke, die man sieht); sonst die Wetterkarte entlang des Sonnenstrahls über der Kamera. Steckt die
// Sonne hinter einer Wolke, gibt es in der Luft keine Schächte – sunVisibility dunkelt Wolkenschatten nur zu 70 % ab.
float sunThroughClouds(vec3 cam, vec2 sunUV, bool onScreen) {
    if (light.clouds.x <= 0.01) return 1.0;
    if (onScreen && light.shafts.y > 0.5) {
        float sum = 0.0, count = 0.0;
        for (int k = 0; k < 5; ++k) {
            vec2 o = k == 0 ? vec2(0.0) : vec2(k == 1 ? 1.0 : k == 2 ? -1.0 : 0.0, k == 3 ? 1.0 : k == 4 ? -1.0 : 0.0);
            float t = textureLod(uClouds, sunUV + o * 0.015, 0.0).a;
            if (t > 1.001) continue; // Baum oder Berg vor der Sonne: sagt nichts über die Wolken
            sum += t;
            count += 1.0;
        }
        if (count > 0.0) return smoothstep(0.1, 0.8, sum / count);
    }
    vec3 l = scene.sunDir.xyz;
    float t = (0.5 * (kCloudBottom + kCloudTop) - cam.y) / max(l.y, 0.08);
    return 1.0 - smoothstep(0.15, 0.55, cloudWeather(cam.xz + l.xz * t));
}

void main() {
    float strength = light.shafts.z;
    if (light.shafts.x < 0.5 || strength <= 0.001) {
        outColor = vec4(0.0);
        return;
    }
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(vFarPoint - cam);
    vec3 l = scene.sunDir.xyz;
    float mu = dot(dir, l);
    float jitter = bayerJitter(ivec2(gl_FragCoord.xy));
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;

    vec3 result = vec3(0.0);
    // Sonne im Bild (bzw. knapp daneben, die Strahlen reichen herein)?
    vec4 sunClip = scene.viewProj * vec4(cam + l * 10000.0, 1.0);
    vec2 sunUV = sunClip.xy / max(sunClip.w, 1e-4) * 0.5 + 0.5;
    bool sunOnScreen = sunClip.w > 0.0 && all(greaterThanEqual(sunUV, vec2(0.0))) && all(lessThanEqual(sunUV, vec2(1.0)));
    float facing = smoothstep(0.1, 0.6, dot(vForward, l));
    if (sunClip.w > 0.0 && facing > 0.0) {
        vec2 size = vec2(textureSize(uSceneDepth, 0));
        // Das Licht entsteht in der Luft zwischen Auge und Oberfläche: vor einem nahen Baum ist da kaum Luft, vor den
        // Bergen und dem Himmel viel. Ohne das läge ein heller Schleier auf jedem Baum vor der Sonne.
        float air = depth > 0.0 ? 1.0 - exp(-viewDepth(depth) / 150.0) : 1.0;
        result += kSunColor * screenShafts(sunUV, size.x / size.y, jitter) * facing * air * 0.9;
    }
    if (light.shafts.x > 1.5) {
        // Vorwärtsstreuung: zur Sonne hin deutlich, quer dazu nur ein Hauch, von ihr weg fast nichts
        // (begrenzt: direkt zur Sonne würde die Luft sonst überstrahlen)
        float g = 0.45;
        float phase = min((1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5), 2.0) * 0.06 + 0.02;
        float sun = sunThroughClouds(cam, sunUV, sunOnScreen);
        if (sun > 0.01) result += kSunColor * volumeShafts(cam, dir, depth, jitter) * phase * sun;
    }
    outColor = vec4(result * strength, 0.0);
}
