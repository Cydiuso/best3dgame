#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "tree.glsl"
#include "leafpattern.glsl"

// Laub der Bäume: Karten, auf die hier einzelne Blätter, Nadelzweige oder Nadelbüschel gezeichnet werden.
// Farbe: r, g = Position auf der Karte (-1..1), b = 2 * (8 + Laubart) + Verdeckung (siehe src/renderer/TreeData.h)
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;
layout(location = 4) in float vSun; // mit Raytracing: Sonne (je Ecke der Karte berechnet, siehe tree.vert)

layout(location = 0) out vec4 outColor;

// Mit MSAA steuert Alpha die abgedeckten Abtastpunkte (weiche Blattkanten), sonst harte Schwelle
layout(constant_id = 0) const bool kAlphaToCoverage = false;
// 1: nach dem Tiefen-Vorabdurchgang (treedepth.frag, TreeRenderer): der Tiefentest "gleich" lässt nur noch das
// sichtbare Blatt durch, hier wird nichts mehr verworfen (ohne discard kann die GPU vorab testen)
layout(constant_id = 2) const int kAfterPrepass = 0;

void main() {
    // Ableitungen vor jeder Verzweigung
    vec2 uv = vColor.rg;
    float pixelUv = max(max(length(dFdx(uv)), length(dFdy(uv))), 1e-5);

    if (kAfterPrepass == 0 && !lodKeep(vInstance)) discard;

    int kind = int(floor(vColor.b * 0.5)) - 8;
    float exposure = clamp(vColor.b - 2.0 * float(kind + 8), 0.0, 1.0);

    Leaf leaf = leafPattern(kind, uv, pixelUv);
    vec3 albedo = kind == kSpruce ? vec3(0.034, 0.088, 0.046)
                : kind == kPine   ? vec3(0.055, 0.115, 0.035)
                : kind == kBirch  ? vec3(0.095, 0.20, 0.035)
                                  : vec3(0.055, 0.15, 0.026);
    if (kAfterPrepass == 0 && leaf.coverage < (kAlphaToCoverage ? 0.02 : 0.5)) discard;

    // Bäume unterscheiden sich etwas: manche gelblicher, manche dunkler
    float tint = vInstance.x;
    albedo *= mix(vec3(0.8, 0.85, 0.9), vec3(1.25, 1.12, 0.7), tint);

    vec3 n = normalize(vNormal + vec3(leaf.tilt.x, 0.0, leaf.tilt.y) * 0.8);
    vec3 l = scene.sunDir.xyz;
    vec3 v = normalize(scene.cameraPosTime.xyz - vWorld);
    float diffuse = clamp(dot(n, l) * 0.6 + 0.4, 0.0, 1.0);
    vec3 ambient = ambientLight(n);
    // Sonnenlicht: mit Raytracing echter Schatten (größerer Mindestabstand, weil der Wind das Blatt gegenüber
    // der Schattengeometrie verschiebt), sonst Abschätzung über die Lage in der Krone
    float sun = kSunShadows ? vSun * mix(0.6, 1.0, exposure) : exposure * exposure * vSun; // vSun ohne RT immer 1
    vec3 col = albedo * (ambient * mix(0.45, 1.0, exposure) + kSunColor * 1.3 * diffuse * sun);
    // Licht durch das Blatt (Transmission, stilisiert): Blätter sind dünn, ein von hinten beschienenes Blatt leuchtet
    // gelbgrün. Zwei Anteile:
    // - through: die Rückseite zeigt zur Sonne (unabhängig vom Blick) – Kronen sind keine massiven Körper, auch die
    //   Schattenseite bekommt etwas Licht durch die Blätter davor
    // - forward: man schaut gegen die Sonne – dann leuchtet die ganze Krone am Rand und in Lücken (Vorwärtsstreuung)
    // Nadeln sind dicker und dichter gepackt als Blätter: lassen weniger durch. Im Kroneninneren (exposure klein) kommt
    // weniger an, und hinter beschatteten Teilen der Krone nur ein Rest
    // Durchgelassenes Licht ist heller und gelber als das zurückgeworfene (Chlorophyll filtert Rot und Blau stärker
    // als Grün), daher eine eigene Farbe statt der Grundfarbe; Bäume mit gelblicher Tönung auch hier gelblicher
    vec3 transColor = (kind == kSpruce || kind == kPine) ? vec3(0.07, 0.13, 0.03) : vec3(0.17, 0.30, 0.04);
    transColor *= mix(vec3(0.85, 0.9, 0.9), vec3(1.2, 1.1, 0.7), tint);
    float through = max(dot(-n, l), 0.0);
    float forward = pow(max(dot(-v, l), 0.0), 2.0);
    float transmitted = (through * 0.35 + forward) * mix(0.3, 1.0, exposure) * mix(0.35, 1.0, sun);
    col += transColor * kSunColor * transmitted;
    // leichter Glanz
    col += kSunColor * pow(max(dot(n, normalize(l + v)), 0.0), 24.0) * 0.05 * sun;
    // Fackeln: Blätter sind dünn, von unten beschienen leuchten sie auch auf der Oberseite
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.6, 0.5));
    col *= leaf.shade;

    outColor = vec4(finalColor(col, vWorld), kAlphaToCoverage ? leaf.coverage : 1.0);
}
