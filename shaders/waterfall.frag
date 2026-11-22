#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

// Vorhang eines Wasserfalls (Terrain::buildWaterfallMesh), gezeichnet nach dem Wasser (durchsichtig, ohne Tiefe zu
// schreiben). Wie in vielen Spielen (RiME, "Season"): ein Muster, das mit dem Wasser nach unten zieht, darin Schaum mit
// harter Kante – passt zum gemalten Stil. Das Muster läuft in "Flugzeit"-Koordinaten: oben fällt das Wasser langsam,
// unten schnell, Schaumflocken werden so nach unten hin zu langen Strähnen gezogen wie im echten Fall.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // r = gefallene Strecke (m), g = quer -1..1, b = Fallhöhe (m; zweite Schicht negativ)

layout(location = 0) out vec4 outColor;

void main() {
    const float kGravity = 9.81, kStart = 1.0; // m/s², Tempo an der Kante (m/s)
    float t = scene.cameraPosTime.w;
    float drop = max(vColor.r, 0.0);
    float across = vColor.g;
    float height = abs(vColor.b);
    float layer = vColor.b < 0.0 ? 1.0 : 0.0;

    // Flugzeit bis hierher (s): gleich weit auseinanderliegende Werte sind gleich alte Wasserteilchen
    float flight = (sqrt(kStart * kStart + 2.0 * kGravity * drop) - kStart) / kGravity;
    float q = (flight - t * 0.55) * 3.2 + layer * 0.37;
    vec2 p = vec2(across * 5.0 + layer * 0.21, q);
    float blobs = latticeNoise(p) * 0.6 + latticeNoise(p * vec2(2.3, 2.1) + 11.0) * 0.4;
    float streaks = latticeNoise(vec2(across * 13.0 + layer * 3.0, q * 0.35)); // lange Strähnen quer zum Fall
    float foamNoise = blobs * 0.65 + streaks * 0.35;

    // Unten (letzte 1,5 m) aufgewühlt und weißer; oben an der Kante dunkleres, glattes Wasser
    float bottom = smoothstep(height - 1.5, height, drop);
    float foam = smoothstep(0.5 - 0.25 * bottom, 0.62 - 0.2 * bottom, foamNoise);
    foam = max(foam, smoothstep(0.4, 1.0, drop / max(height, 1.0)) * 0.35);

    // Kanten ausgefranst, oben aus den Steinen heraus, unten unter dem Spiegel weg
    float edge = 1.0 - smoothstep(0.6, 1.0, abs(across) + (blobs - 0.5) * 0.5);
    float lip = smoothstep(0.0, 0.3, drop);
    float below = 1.0 - smoothstep(height - 0.05, height + 0.25, drop);

    // Licht: Schaum ist hell und matt, dünnes Wasser lässt auch von hinten Licht durch (daher nie ganz dunkel)
    vec3 n = normalize(vNormal);
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    if (dot(n, toCamera) < 0.0) n = -n;
    float above = smoothstep(0.0, 0.1, scene.sunDir.y);
    float sun = sunVisibility(vWorld, n, 0.1) * above;
    float lit = (max(dot(n, scene.sunDir.xyz), 0.0) * 0.7 + 0.3) * sun;
    vec3 ambient = light.ambientSky.rgb;
    vec3 water = vec3(0.20, 0.28, 0.27) * (ambient * 1.1 + kSunColor * lit * 0.45);
    vec3 white = vec3(0.80, 0.85, 0.85) * (ambient * 1.2 + kSunColor * lit * 0.9);
    vec3 col = mix(water, white, foam);

    float alpha = mix(0.45, 0.95, foam) * edge * lip * below;
    if (alpha < 0.01) discard;
    outColor = vec4(finalColor(col, vWorld), alpha);
}
