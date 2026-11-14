#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Volumetrische Wolken (src/renderer/passes/CloudRenderer.h): je Pixel des kleinen Wolkenbilds ein Strahl durch die
// Wolkenschicht. Ausgabe: rgb = Licht der Wolken (schon mit ihrer Deckkraft multipliziert), a = Durchlässigkeit.
// Das Ergebnis wird mit dem des letzten Frames gemischt (zeitliche Glättung, siehe unten).
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;
layout(set = 2, binding = 3) uniform sampler2D uHistory; // Wolkenbild des letzten Frames

const float kSigma = 0.02;  // Auslöschung je Meter bei voller Dichte (wie "dick" die Wolken wirken)
const int   kMaxSteps = 48;
const float kNewWeight = 0.12; // Anteil des neuen Bilds je Frame: mittelt ~8 Frames

float viewDepth(float d) { // Reversed-Z, wie water.frag
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

// Dichte 0..1 an p; weather = Bedeckung dort (cloudWeather). detail = feine Ränder (für den Lichtweg nicht nötig)
float cloudDensity(vec3 p, float weather, bool detail) {
    float h = (p.y - kCloudBottom) / (kCloudTop - kCloudBottom);
    // Haufenwolken: flache Unterseite, nach oben wird die nötige Bedeckung größer – die Ballen laufen zu runden Kuppen
    // zusammen. Dichte Bedeckung türmt sich höher.
    float profile = smoothstep(0.0, 0.06, h) * (1.0 - smoothstep(0.3 + 0.6 * weather, 1.0, h));
    vec3 q = vec3(p.x + light.clouds.y, p.y, p.z + light.clouds.z);
    // Etwas breiter als hoch, aber nicht flach: so wirken sie wie Türme mit Volumen
    float shape = textureLod(uNoise, q * vec3(1.0 / 2600.0, 1.0 / 1500.0, 1.0 / 2600.0), 0.0).r;
    float cover = weather * profile;
    // Rauschen nur dort, wo die Bedeckung hoch genug ist: ergibt einzelne Ballen, die mit der Bedeckung verschmelzen
    float d = clamp((shape - (1.0 - cover)) / max(cover, 0.08), 0.0, 1.0);
    if (d <= 0.0 || !detail) return d;
    // Blumenkohl-Ränder: kleinere Ballen fressen sich in die Außenseite; unten zerfaserter als oben
    float fine = textureLod(uNoise, q / 520.0 + vec3(0.37, 0.11, 0.73), 0.0).r;
    float erode = mix(0.45, 0.3, clamp(h * 2.0, 0.0, 1.0));
    return clamp(d - (1.0 - fine) * erode * (1.0 - d), 0.0, 1.0);
}

// Henyey-Greenstein: wie viel Licht in Blickrichtung gestreut wird (1 = gleichmäßig in alle Richtungen)
float henyeyGreenstein(float mu, float g) {
    return (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
}

// Wolkenbild des letzten Frames an der Stelle, wo der Punkt p damals zu sehen war; false = außerhalb/ungültig
bool readHistory(vec3 p, out vec4 history) {
    history = vec4(0.0);
    if (light.cloudHistory.y < 0.5) return false;
    // Die Wolken sind seither mit dem Wind gezogen: derselbe Wolkenteil lag damals um die Verschiebung versetzt
    vec3 then = p + vec3(light.cloudHistory.z, 0.0, light.cloudHistory.w);
    vec4 clip = light.cloudPrevViewProj * vec4(then, 1.0);
    if (clip.w <= 0.0) return false;
    vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
    if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return false;
    history = textureLod(uHistory, uv, 0.0);
    return true;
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
        outColor = vec4(0.0, 0.0, 0.0, 1.0); // keine Wolken möglich (z. B. Gelände davor): ohne Rückblick
        return;
    }

    float len = t1 - t0;
    int steps = clamp(int(len / 70.0), 16, kMaxSteps);
    float stepLen = len / float(steps);
    // Versatz der Schritte: räumlich gestreut (Interleaved Gradient Noise) und jedes Frame anders (Goldener Schnitt) –
    // über die zeitliche Glättung mitteln sich so viele Lagen der Schritte
    vec2 px = gl_FragCoord.xy;
    float jitter = fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715))) + light.cloudHistory.x * 0.618034);
    vec3 l = scene.sunDir.xyz;
    // Streuung: kräftig nach vorn (Ränder leuchten gegen die Sonne) plus ein Teil rückwärts (Seite zur Sonne hell)
    float mu = dot(dir, l);
    float phase = mix(henyeyGreenstein(mu, -0.2), henyeyGreenstein(mu, 0.75), 0.18);

    float transmit = 1.0;
    vec3 light3 = vec3(0.0);
    float depthSum = 0.0, depthWeight = 0.0; // mittlere Entfernung der sichtbaren Wolke (für den Rückblick)
    for (int i = 0; i < steps; ++i) {
        float t = t0 + (float(i) + jitter) * stepLen;
        vec3 p = cam + dir * t;
        float weather = cloudWeather(p.xz);
        if (weather < 0.02) continue; // klarer Himmel hier: kein Rauschen lesen
        float d = cloudDensity(p, weather, true);
        if (d <= 0.001) continue;

        // Licht: fünf Schritte Richtung Sonne, immer länger (bis ~800 m) – wie viel Wolke liegt dazwischen?
        float toward = 0.0;
        for (int j = 0; j < 5; ++j) {
            float s = float(j) + 0.5;
            vec3 q = p + l * (40.0 * s * s);
            toward += cloudDensity(q, cloudWeather(q.xz), false) * (80.0 * s);
        }
        float od = toward * kSigma;
        // Mehrfachstreuung genähert: Licht, das schon gestreut wurde, kommt weiter ins Innere (schwächer, weicher).
        // Gibt den hellen Kern der Sonnenseite und dunkle, aber nicht schwarze Schattenseiten.
        float sun = exp(-od) * phase + 0.45 * exp(-od * 0.3) * mix(phase, 1.0, 0.6) + 0.2 * exp(-od * 0.08);
        // "Pulver": an dünnen Rändern ist weniger gestreutes Licht unterwegs – betont die Ballen innerhalb der Wolke
        float powder = 1.0 - 0.75 * exp(-d * 6.0);
        float h = clamp((p.y - kCloudBottom) / (kCloudTop - kCloudBottom), 0.0, 1.0);
        // Himmelslicht kommt von oben: Unterseiten bekommen wenig davon und werden grau
        float sky = mix(0.25, 1.0, smoothstep(0.0, 0.7, h));
        vec3 lit = kSunColor * (sun * powder * 1.5) + light.ambientSky.rgb * sky * 1.1;

        float a = 1.0 - exp(-d * stepLen * kSigma);
        float w = transmit * a;
        light3 += w * lit;
        depthSum += w * t;
        depthWeight += w;
        transmit *= 1.0 - a;
        if (transmit < 0.02) break;
    }

    // Luftperspektive: ferne Wolken verschwimmen im Dunst zur Horizontfarbe
    float haze = fogAmount(cam + dir * min(mix(t0, t1, 0.3), 30000.0));
    light3 = mix(light3, scene.fogColor.rgb * (1.0 - transmit), haze);
    vec4 fresh = vec4(grade(light3), transmit); // grade ist linear: darf auf die vormultiplizierte Farbe

    // Zeitliche Glättung: der Punkt, an dem die Wolke hier liegt (ohne Wolke: Eintritt in die Schicht), im letzten Bild
    float tCloud = depthWeight > 1e-4 ? depthSum / depthWeight : t0;
    vec4 history;
    if (readHistory(cam + dir * tCloud, history)) {
        // Weicht das alte Bild stark ab (Wolke neu ins Bild gekommen, Berg davor verschoben), schneller umschwenken
        float change = abs(history.a - fresh.a);
        outColor = mix(history, fresh, mix(kNewWeight, 0.6, smoothstep(0.25, 0.7, change)));
    } else {
        outColor = fresh;
    }
}
