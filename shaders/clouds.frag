#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Volumetrische Wolken (src/renderer/passes/CloudRenderer.h): je Pixel des kleinen Wolkenbilds ein Strahl durch die
// Wolkenschicht. Ausgabe: rgb = Licht der Wolken (schon mit ihrer Deckkraft multipliziert), a = Durchlässigkeit.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;

const float kSigma = 0.012;      // Auslöschung je Meter bei voller Dichte (wie "dick" die Wolken wirken)
const int   kMaxSteps = 48;

float viewDepth(float d) { // Reversed-Z, wie water.frag
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

// Dichte 0..1 an p; weather = Bedeckung dort (cloudWeather)
float cloudDensity(vec3 p, float weather) {
    float h = (p.y - kCloudBottom) / (kCloudTop - kCloudBottom);
    // Höhenprofil: flache Unterseite, nach oben rund (Haufenwolken); dichte Bedeckung reicht höher
    float profile = smoothstep(0.0, 0.1, h) * (1.0 - smoothstep(0.35 + 0.55 * weather, 1.0, h));
    vec3 q = vec3(p.x + light.clouds.y, p.y, p.z + light.clouds.z);
    // Breiter als hoch: Wolken liegen flach in der Schicht statt als Kugeln
    float shape = textureLod(uNoise, q * vec3(1.0 / 3400.0, 1.0 / 1700.0, 1.0 / 3400.0), 0.0).r;
    float cover = weather * profile;
    // Rauschen nur dort, wo die Bedeckung hoch genug ist: ergibt einzelne Ballen, die mit der Bedeckung verschmelzen
    float d = clamp((shape - (1.0 - cover)) / max(cover, 0.08), 0.0, 1.0);
    if (d <= 0.0) return 0.0;
    // Feine Ränder: kleinere Ballen fressen sich in die Außenseite
    float detail = textureLod(uNoise, q / 650.0 + vec3(0.37, 0.11, 0.73), 0.0).r;
    return clamp(d - (1.0 - detail) * 0.35 * (1.0 - d), 0.0, 1.0);
}

void main() {
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(vFarPoint - cam);

    // Wo endet der Strahl? Am Gelände (Tiefe der Szene) oder nie (Himmel)
    float depth = textureLod(uSceneDepth, vUV, 0.0).r;
    float maxT = depth > 0.0 ? viewDepth(depth) / max(dot(dir, vForward), 0.05) : 1e9;

    // Abschnitt des Strahls in der Wolkenschicht
    float t0, t1;
    if (abs(dir.y) < 1e-4) {
        bool inside = cam.y > kCloudBottom && cam.y < kCloudTop;
        t0 = 0.0;
        t1 = inside ? 30000.0 : -1.0;
    } else {
        float ta = (kCloudBottom - cam.y) / dir.y, tb = (kCloudTop - cam.y) / dir.y;
        t0 = max(min(ta, tb), 0.0);
        t1 = max(ta, tb);
    }
    t1 = min(t1, min(maxT, 40000.0));
    if (light.clouds.x <= 0.01 || t1 <= t0) {
        outColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float len = t1 - t0;
    int steps = clamp(int(len / 90.0), 12, kMaxSteps);
    float stepLen = len / float(steps);
    float jitter = hash12(gl_FragCoord.xy * 1.37 + 0.5); // gegen Streifen (wird beim Vergrößern weich)
    vec3 l = scene.sunDir.xyz;
    // Vorwärtsstreuung: Blick zur Sonne lässt die Ränder aufleuchten
    float mu = dot(dir, l);
    float phase = 0.55 + 0.9 * pow(max(mu, 0.0), 6.0);

    float transmit = 1.0;
    vec3 light3 = vec3(0.0);
    for (int i = 0; i < steps; ++i) {
        float t = t0 + (float(i) + jitter) * stepLen;
        vec3 p = cam + dir * t;
        float weather = cloudWeather(p.xz);
        if (weather < 0.02) continue; // klarer Himmel hier: kein Rauschen lesen
        float d = cloudDensity(p, weather);
        if (d <= 0.001) continue;

        // Licht: drei kurze Schritte Richtung Sonne – wie viel Wolke liegt dazwischen?
        float toward = 0.0;
        for (int j = 1; j <= 3; ++j) {
            vec3 q = p + l * (float(j * j) * 70.0);
            toward += cloudDensity(q, cloudWeather(q.xz));
        }
        float sunlit = exp(-toward * 70.0 * kSigma * 2.5);
        // "Pulver": dünne Ränder dunkler als die Wolke beim Durchblick – gibt den Wolken Form
        float powder = 1.0 - exp(-d * 4.0);
        float h = clamp((p.y - kCloudBottom) / (kCloudTop - kCloudBottom), 0.0, 1.0);
        // Unterseite dunkler (dorthin kommt kaum Himmelslicht), oben hell
        float base = mix(0.55, 1.0, smoothstep(0.0, 0.45, h));
        vec3 lit = (kSunColor * (sunlit * powder * phase * 1.6) + light.ambientSky.rgb * mix(0.45, 1.15, h)) * base;

        float a = 1.0 - exp(-d * stepLen * kSigma);
        light3 += transmit * a * lit;
        transmit *= 1.0 - a;
        if (transmit < 0.02) break;
    }

    // Luftperspektive: ferne Wolken verschwimmen im Dunst zur Horizontfarbe
    float haze = fogAmount(cam + dir * min(mix(t0, t1, 0.3), 30000.0));
    light3 = mix(light3, scene.fogColor.rgb * (1.0 - transmit), haze);
    outColor = vec4(grade(light3), transmit); // grade ist linear: darf auf die vormultiplizierte Farbe
}
