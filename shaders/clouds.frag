#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Volumetrische Wolken (src/renderer/passes/CloudRenderer.h): je Pixel des kleinen Wolkenbilds ein Strahl durch die
// Wolkenschicht. Ausgabe: rgb = Licht der Wolken (schon mit ihrer Deckkraft multipliziert), a = Durchlässigkeit.
// Jedes Frame zielt der Strahl auf ein anderes der vier Pixel des feinen Bilds (cloudresolve.frag rechnet hoch).
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vFarPoint;
layout(location = 2) flat in vec3 vForward;

layout(location = 0) out vec4 outColor;

layout(set = 2, binding = 0) uniform sampler2D uSceneDepth;
layout(set = 2, binding = 1) uniform sampler3D uNoise;
#include "cloudshared.glsl"

const float kSigma = 0.05;       // Auslöschung je Meter bei voller Dichte entlang des Blicks (scharfe Ränder)
const float kLightSigma = 0.028; // dasselbe für die Lichtwege: Licht dringt weiter ein als der Blick (Mehrfachstreuung)
const int   kMaxSteps = 160;     // höchstens so viele Schritte je Strahl (grobe und feine zusammen)
// Je nach Einstellung "Wolken" (FrameLight.cloudQuality): x = höchstens so viele volle Proben (mit Lichtweg) je Strahl,
// y = Schritte des Lichtwegs, z = Faktor auf die feine Schrittweite

float viewDepth(float d) { // Reversed-Z, wie water.frag
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n);
}

float remap(float x, float a, float b, float c, float d) { return c + (x - a) / (b - a) * (d - c); }

// Wolke an p, Aufbau nach Nubis (Schneider, Guerrilla): weather = Bedeckung dort (cloudWeather).
// x = "Profil": grobe Form, 0 am Rand .. 1 tief innen (danach richtet sich auch das Licht)
// y = Dichte: das Profil, an den Rändern von feinem Rauschen angefressen (footprint < 0: nur das Profil, für Lichtwege)
vec2 cloudDensity(vec3 p, float weather, float footprint) {
    float h = (p.y - kCloudBottom) / (kCloudTop - kCloudBottom);
    // Haufenwolken: flache Unterseite; wie hoch sie sich türmen, hängt an der Bedeckung (dichte Stellen = Türme)
    float top = mix(0.35, 1.0, weather * weather); // auch kleine Haufenwolken ~1 km hoch
    float profileH = smoothstep(0.0, 0.08, h) * (1.0 - smoothstep(top * 0.45, top, h));
    vec3 q = vec3(p.x + light.clouds.y, p.y, p.z + light.clouds.z);
    // Grundform (Perlin-Worley): zusammenhängende Körper mit runden Ausbuchtungen
    float shape = textureLod(uNoise, q * vec3(1.0 / 3200.0, 1.0 / 2600.0, 1.0 / 3200.0), 0.0).g;
    float cover = sqrt(weather) * profileH; // auch bei mittlerer Bedeckung dort schon richtige Wolken, nicht nur Fetzen
    // Zum Boden und zur Kuppe hin läuft das Profil weich aus – sonst wären dort glatte Schnittflächen, in die die Erosion
    // nichts fressen kann
    float fade = smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(top * 0.55, top, h));
    // Steigt schnell auf 1: auch kleine Wolken haben einen festen Kern, den die Erosion nicht ganz wegfrisst
    float profile = clamp(remap(shape, 1.0 - cover, 1.0 - cover * 0.6, 0.0, 1.0), 0.0, 1.0) * fade;
    if (profile <= 0.0 || footprint < 0.0) return vec2(profile);
    // Erosion: feines Rauschen frisst sich in die Ränder – Remap(Profil, Rauschen, 1, 0, 1). Oben bauschig: gefressen
    // wird zwischen den Ballen (Wolke wächst); unten fasrig: umgekehrt, gefressen wird in den Ballen (verdunstet)
    // Zwei Größen: Bausche von ~100 m, darin kleinere von ~35 m (Blumenkohl); in der Ferne weich ausgeblendet
    float coarseBillow = textureLod(uNoise, q / 420.0 + vec3(0.37, 0.11, 0.73), 0.0).r;
    float fineBillow = textureLod(uNoise, q / 150.0 + vec3(0.71, 0.29, 0.53), 0.0).r;
    float billow = mix(0.5, coarseBillow, detailWeight(footprint, 40.0)) * 0.65
                 + mix(0.5, fineBillow, detailWeight(footprint, 15.0)) * 0.35;
    float noise = mix(billow, 1.0 - billow, smoothstep(0.03, 0.25, h)) * 0.8;
    float density = clamp(remap(profile, noise, 1.0, 0.0, 1.0), 0.0, 1.0);
    // Unterseiten weicher
    return vec2(profile, density * mix(0.6, 1.0, smoothstep(0.0, 0.15, h)));
}

void main() {
    // Welches der vier feinen Pixel dieses Frame dran ist (cloudresolve.frag nutzt dieselbe Reihenfolge); Versatz in
    // Pixeln dieses Bilds: ±1/4
    vec2 shift = (cloudSubPixel() - 0.5) * 0.5;
    vec3 farPoint = vFarPoint + dFdx(vFarPoint) * shift.x + dFdy(vFarPoint) * shift.y;
    vec2 uv = vUV + vec2(dFdx(vUV).x, dFdy(vUV).y) * shift;
    vec3 cam = scene.cameraPosTime.xyz;
    vec3 dir = normalize(farPoint - cam);
    // Breite eines Pixels dieses Bilds als Winkel (Bogenmaß): wie fein Details noch sein dürfen, ohne zu flimmern
    float pixelAngle = length(dFdx(vFarPoint)) / length(vFarPoint - cam);

    // Wo endet der Strahl? Am Gelände (Tiefe der Szene) oder nie (Himmel)
    float depth = textureLod(uSceneDepth, uv, 0.0).r;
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
    // Gelände oder Baum vor der Schicht: markieren (siehe kCloudHidden)
    bool hidden = depth > 0.0 && (t1 <= t0 || maxT <= t0);
    t1 = min(t1, min(maxT, 40000.0));
    if (light.clouds.x <= 0.01 || t1 <= t0) {
        outColor = vec4(0.0, 0.0, 0.0, hidden ? kCloudHidden : 1.0); // keine Wolken möglich
        return;
    }

    // Schrittweite (Nubis: "adaptiv"): durch leeren Himmel grob, nur das Profil prüfen; trifft der Strahl eine Wolke,
    // einen groben Schritt zurück und fein weiter – so fein, dass die kleinen Bausche nicht verschwimmen (mit der
    // Entfernung gröber, dort sind sie auch kleiner im Bild; tief in der Wolke ebenfalls, dort sieht man wenig).
    // Nach einigen leeren feinen Schritten wieder grob. Der grobe Schritt bleibt klein genug, dass er dünne
    // Wolkenteile nicht je nach Versatz mal trifft, mal überspringt (sonst flackern sie).
    float len = t1 - t0;
    float coarse = clamp(len / 48.0, 60.0, 200.0);
    int maxSamples = int(light.cloudQuality.x), lightSteps = int(light.cloudQuality.y);
    float fineScale = light.cloudQuality.z;
    // Versatz der Schritte: räumlich gestreut (Interleaved Gradient Noise) und alle vier Frames anders (Goldener
    // Schnitt) – beim Hochrechnen mitteln sich so viele Lagen der Schritte
    vec2 px = gl_FragCoord.xy;
    float jitter = fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715))) + floor(light.cloudHistory.x / 4.0) * 0.618034);
    vec3 l = scene.sunDir.xyz;
    // Streuung: kräftig nach vorn (Ränder leuchten gegen die Sonne) plus ein Teil rückwärts (Seite zur Sonne hell)
    float mu = dot(dir, l);
    // Zwei Keulen gemischt (wie Nubis): die schmale vorn ergibt den Silberrand
    float phase = mix(henyeyGreenstein(mu, -0.15), henyeyGreenstein(mu, 0.8), 0.15);

    float transmit = 1.0;
    vec3 light3 = vec3(0.0), lastLit = vec3(0.0);
    float t = t0 + jitter * coarse;
    int fineLeft = 0;  // > 0: im feinen Modus, so viele leere feine Schritte noch, bevor es wieder grob weitergeht
    int samples = 0;
    bool budgetLeft = true;
    for (int i = 0; i < kMaxSteps && t < t1; ++i) {
        if (samples >= maxSamples) {
            budgetLeft = false;
            break;
        }
        vec3 p = cam + dir * t;
        float fine = clamp(t * 0.006, 12.0, 80.0) * fineScale * (1.0 + 0.04 * float(samples));
        float weather = cloudWeather(p.xz);
        if (fineLeft == 0) {
            // grob: nur nachsehen, ob hier Wolke ist
            if (weather >= 0.02 && cloudDensity(p, weather, -1.0).x > 0.0) {
                // Fein bleiben, bis die Fundstelle sicher erreicht ist – sonst ginge es davor wieder grob weiter, der
                // Rand würde erneut gefunden, und der Strahl käme nie voran (durchsichtige Sprenkel in der Wolke)
                fineLeft = 4 + int(ceil(min(coarse, t - t0) / fine));
                t = max(t - coarse, t0) + jitter * fine;
            } else {
                t += coarse;
            }
            continue;
        }
        t += fine;
        vec2 cloud = weather < 0.02 ? vec2(0.0) : cloudDensity(p, weather, t * pixelAngle);
        float d = cloud.y, profile = cloud.x;
        if (d <= 0.001) {
            if (profile <= 0.0) fineLeft--;
            continue;
        }
        fineLeft = max(fineLeft, 4);
        ++samples;
        float h = clamp((p.y - kCloudBottom) / (kCloudTop - kCloudBottom), 0.0, 1.0);

        // Direktes Licht: einige Schritte Richtung Sonne, immer länger (bis ~800 m) – wie viel Wolke liegt dazwischen?
        float toward = 0.0, spread = 5.0 / float(lightSteps);
        for (int j = 0; j < lightSteps; ++j) {
            float s = (float(j) + 0.5) * spread;
            vec3 q = p + l * (40.0 * s * s);
            toward += cloudDensity(q, cloudWeather(q.xz), -1.0).x * (80.0 * s * spread);
        }
        // Beer-Lambert, aber zur Sonne hin und tief im Inneren gelockert: dort streut das Licht viele Male und kommt
        // trotzdem durch – die Wolke glüht von innen (Nubis)
        float relax = mix(1.0, mix(0.85, 0.55, profile), smoothstep(0.5, 0.95, mu));
        float od = toward * kLightSigma * relax;
        // Mehrfachstreuung genähert: schon gestreutes Licht kommt weiter ins Innere (schwächer, weicher)
        float sun = exp(-od) * phase + 0.3 * exp(-od * 0.25) * mix(phase, 1.0, 0.7) + 0.08 * exp(-od * 0.06);
        // Wahrscheinlichkeit, dass Licht zum Auge zurückgestreut wird, wächst nach innen: dünne Ränder sind dunkler,
        // Spalten zwischen den Bauschen heller (sichtbar mit der Sonne im Rücken)
        float inScatter = mix(1.0, mix(0.55, 1.0, sqrt(profile)), 0.5 + 0.5 * smoothstep(0.3, -0.6, mu));
        // Himmelslicht: außen mehr als innen (umgekehrtes Profil), verdeckt durch Wolke darüber
        float above = cloudDensity(p + vec3(0.0, 250.0, 0.0), weather, -1.0).x * 250.0
                    + cloudDensity(p + vec3(0.0, 700.0, 0.0), weather, -1.0).x * 450.0;
        float ambient = mix(0.35, 1.0, 1.0 - profile) * exp(-above * kLightSigma * 0.08);
        // Unterseite: das Sonnenlicht müsste durch die ganze Wolke darüber – dunkler als der kurze Lichtweg meint; sie
        // sieht den Boden statt des Himmels (dessen zurückgeworfenes Licht färbt sie leicht)
        float base = smoothstep(0.0, 0.3, h);
        vec3 skyLight = light.ambientSky.rgb * mix(0.4, 1.0, base) + light.ambientGround.rgb * (1.0 - base) * 0.5;
        vec3 lit = kSunColor * (sun * inScatter * mix(0.35, 1.0, base) * 2.4) + skyLight * ambient * 0.9;

        float a = 1.0 - exp(-d * fine * kSigma);
        light3 += transmit * a * lit;
        transmit *= 1.0 - a;
        lastLit = lit;
        // Fast dicht: den Rest als dicht zählen. Sonst schienen helle Dinge dahinter (Sterne, Mond) als Flecken durch.
        if (transmit < 0.02) {
            light3 += transmit * lit;
            transmit = 0.0;
            break;
        }
    }
    // Proben oder Schritte aufgebraucht, aber noch mitten in der Wolke: der Rest gilt als dicht und so hell wie zuletzt.
    // Sonst bliebe der Strahl halb durchsichtig und der Himmel schiene als Sprenkel durch die Wolke.
    if ((!budgetLeft || t < t1) && fineLeft > 0 && samples > 0 && transmit > 0.0) {
        light3 += transmit * lastLit;
        transmit = 0.0;
    }

    // Luftperspektive: ferne Wolken verschwimmen im Dunst zur Horizontfarbe
    float haze = fogAmount(cam + dir * min(mix(t0, t1, 0.3), 30000.0));
    light3 = mix(light3, scene.fogColor.rgb * (1.0 - transmit), haze);
    outColor = vec4(grade(light3), transmit); // grade ist linear: darf auf die vormultiplizierte Farbe
}
