#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

// Lichtstrahlen in das kleine Bild rechnen (src/renderer/passes/LightShaftRenderer.h). Ausgabe: Stärken (mal
// kSunColor), noch ohne das, was von der Tiefe des einzelnen Bildpixels abhängt – das rechnet lightshaftcomposite.frag
// je Pixel des großen Bilds dazu:
//   r   = Bildraum-Strahlen; dort mal "wie viel Luft liegt vor der Fläche"
//   gba = volumetrisch: Anteil sonnenbeschienener Luft in den Abschnitten kVolumeSplit (0-8, 8-20, 20-50 m) mal
//         Streuung; dort zählen nur die Abschnitte bis zur Fläche
// Warum: ein Pixel des kleinen Bilds deckt 4x4 Pixel ab. Hinge sein Wert an einer einzigen Tiefe, spränge er an jedem
// Stamm und Ast mit kleinster Bewegung zwischen "nah" und "fern" – die Ränder flackerten.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 4) uniform sampler3D uNoise;   // Rauschen der Wolken (CloudRenderer), für sunThroughClouds
layout(set = 2, binding = 5) uniform sampler2D uSkyMask; // Sonnenhimmel je kleinem Pixel (lightshaftmask.frag)
#include "cloudshared.glsl"

const int   kScreenSamples = 40;   // Schritte Richtung Sonne im Bild
const float kScreenRange = 0.55;   // höchstens so weit (Anteil der Bildhöhe)
const float kVolumeRange = 50.0;   // m: Lichtschächte entstehen auf wenigen Dutzend Metern; weiter wäre nur Dunst
const vec4  kVolumeSplit = vec4(0.0, 8.0, 20.0, kVolumeRange); // m: Grenzen der Abschnitte (wie im Mischen)

// Wie viel Sonnenhimmel an uv zu sehen ist (0..1): Himmel mal Durchlässigkeit der Wolken, gemittelt und bilinear
// gefiltert (lightshaftmask.frag)
float skyLight(vec2 uv) { return textureLod(uSkyMask, uv, 0.0).r; }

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

// Volumetrisch: Strahl durch die Luft, je Schritt "sieht dieser Punkt die Sonne?". Immer die vollen kVolumeRange, ohne
// auf die Tiefe zu achten; Ergebnis je Abschnitt (kVolumeSplit) der Anteil sonnenbeschienener Luft. Das Mischen nimmt
// davon nur, was vor der Fläche des Bildpixels liegt. Schächte zwischen Stämmen, Licht durch Kronenlücken.
// Nah feiner, fern gröber: dort sind die Schächte im Bild breiter.
vec3 volumeShafts(vec3 cam, vec3 dir, float jitter) {
#ifdef RAY_SHADOWS
    const int perPart[3] = int[3](5, 5, 6); // Ray Queries sind teuer
#else
    const int perPart[3] = int[3](8, 8, 12);
#endif
    vec3 lit = vec3(0.0);
    for (int part = 0; part < 3; ++part) {
        float from = kVolumeSplit[part], dt = (kVolumeSplit[part + 1] - from) / float(perPart[part]);
        float sum = 0.0;
        for (int i = 0; i < perPart[part]; ++i) {
            vec3 p = cam + dir * (from + (float(i) + jitter) * dt);
            sum += sunVisibility(p, vec3(0.0, 1.0, 0.0), 0.05);
        }
        lit[part] = sum / float(perPart[part]);
    }
    return lit;
}

// Fester Versatz der Schritte je Pixel (4x4-Bayer-Muster, 0..1): lightshaftblur.frag mittelt genau darüber, dann
// bleibt weder Körnung noch Streifen. Fest statt wechselnd, sonst flimmerte es (die Strahlen haben kein zeitliches
// Glätten).
float bayerJitter(ivec2 p) {
    const float m[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    return (m[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}

// Wie viel Sonne die Wolken zur Kamera durchlassen (0 = Sonne steckt in einer Wolke): ein Strahl von der Kamera zur
// Sonne durch die Wolkenschicht, mit derselben Form wie die sichtbaren Wolken (cloudDensity, ohne feine Erosion). Ohne
// Sonne gibt es weder Strahlen im Bild noch Schächte in der Luft.
// Früher galt das Wolkenbild an der Stelle der Sonne – stand aber ein Baum davor, fiel die Abfrage auf die grobe
// Wetterkarte zurück, und im Wald leuchteten Strahlen aus den Kronen, obwohl die Sonne hinter einer Wolke stand.
// Für jedes Pixel gleich (hängt nur an Kamera und Sonne); 32 Schritte, je ein 3D-Rauschwert.
float sunThroughClouds(vec3 cam) {
    if (light.clouds.x <= 0.01) return 1.0;
    vec3 l = scene.sunDir.xyz;
    float sinElev = max(l.y, 0.03);
    float t0 = max((kCloudBottom - cam.y) / sinElev, 0.0);
    float t1 = min(max((kCloudTop - cam.y) / sinElev, 0.0), t0 + 30000.0); // tief stehende Sonne: lange Wege
    const int steps = 32;
    float dt = (t1 - t0) / float(steps);
    float depth = 0.0; // durchquerte Wolke in m bei voller Dichte
    for (int i = 0; i < steps; ++i) {
        vec3 p = cam + l * (t0 + (float(i) + 0.5) * dt);
        float weather = cloudWeather(p.xz);
        if (weather < 0.02) continue;
        depth += cloudDensity(p, weather, -1.0).x * dt;
    }
    // Die Erosion frisst die Ränder an: dort ist die sichtbare Wolke dünner als die Grundform. Daher schwächer als
    // beim Blick in die Wolke (kSigma = 0,05 je m) – an einem dünnen Rand bleiben die Strahlen, aus dem Inneren nicht.
    return exp(-depth * 0.012);
}

void main() {
    float strength = light.shafts.z;
    if (light.shafts.x < 0.5 || strength <= 0.001) {
        outColor = vec4(0.0);
        return;
    }
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 l = scene.sunDir.xyz;
    float sun = sunThroughClouds(cam) * strength;
    if (sun <= 0.003) {
        outColor = vec4(0.0);
        return;
    }
    vec3 dir = normalize(vFarPoint - cam);
    float mu = dot(dir, l);
    float jitter = bayerJitter(ivec2(gl_FragCoord.xy));

    vec4 result = vec4(0.0);
    // Sonne im Bild (bzw. knapp daneben, die Strahlen reichen herein)?
    vec4 sunClip = scene.viewProj * vec4(cam + l * 10000.0, 1.0);
    vec2 sunUV = sunClip.xy / max(sunClip.w, 1e-4) * 0.5 + 0.5;
    float facing = smoothstep(0.1, 0.6, dot(vForward, l));
    if (sunClip.w > 0.0 && facing > 0.0) {
        vec2 size = vec2(textureSize(uSceneDepth, 0));
        result.r = screenShafts(sunUV, size.x / size.y, jitter) * facing * 0.9;
    }
    if (light.shafts.x > 1.5) {
        // Vorwärtsstreuung, schmal: zur Sonne hin kräftig, quer dazu kaum, von ihr weg nichts (begrenzt: direkt zur
        // Sonne würde die Luft sonst überstrahlen). Kein Grundanteil: die Luft leuchtet sonst in jeder Richtung und legt
        // einen milchigen Schleier über das ganze Bild – es wirkt überbelichtet und flach
        float g = 0.6;
        float phase = min((1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5), 3.0) * 0.035;
        result.gba = volumeShafts(cam, dir, jitter) * phase;
    }
    outColor = result * sun;
}
