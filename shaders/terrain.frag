#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor; // r = Verdeckung unter Bäumen (1 = frei), g = Uferschlamm (0..1)

layout(location = 0) out vec4 outColor;

void main() {
    vec3 n = normalize(vNormal);
    vec2 p = vWorld.xz;
    float dist = length(vWorld - scene.cameraPosTime.xyz);
    float near = 1.0 - smoothstep(8.0, 35.0, dist); // Details nur in der Nähe (gegen Flimmern)

    vec3 albedo = grassAlbedo(p);

    // Feine Halmstruktur
    float detail = valueNoise(p * 4.0) * 0.6 + valueNoise(p * 11.0) * 0.4;
    albedo *= mix(1.0, 0.7 + 0.6 * detail, near);

    // Vereinzelte Blumen (gelb und weiß)
    vec2 cell = floor(p * 1.5);
    vec2 inCell = fract(p * 1.5);
    vec2 flowerPos = vec2(hash12(cell + 3.0), hash12(cell + 5.0)) * 0.6 + 0.2;
    float flower = step(0.965, hash12(cell)) * (1.0 - smoothstep(0.05, 0.09, length(inCell - flowerPos))) * near;
    vec3 flowerColor = hash12(cell + 11.0) > 0.5 ? vec3(0.85, 0.65, 0.05) : vec3(0.80, 0.80, 0.75);
    albedo = mix(albedo, flowerColor, flower);

    // Schlammiges Ufer am Teich
    albedo = mix(albedo, vec3(0.13, 0.10, 0.06), vColor.g);

    // Steile Hänge: Erde statt Gras
    float slope = 1.0 - n.y;
    albedo = mix(albedo, vec3(0.20, 0.16, 0.10), smoothstep(0.30, 0.55, slope));

    // Berge (vWorld.y in m über dem Tal): Wald an den unteren Hängen, darüber Matten, Fels, oben Schnee.
    // Aus der Ferne gesehen – große, ruhige Flächen, keine feinen Muster (sonst flimmert es)
    float height = vWorld.y;
    float ground = fbm(p * 0.004) - 0.5;
    // Wald (dunkel, bläulich grün) in großen Flecken bis zur Baumgrenze, nur wo es nicht zu steil ist
    float treeLine = 650.0 + 180.0 * ground;
    float forest = smoothstep(0.48, 0.58, fbm(p * 0.0025 + 40.0)) * smoothstep(60.0, 140.0, height)
                 * (1.0 - smoothstep(treeLine - 60.0, treeLine, height)) * (1.0 - smoothstep(0.35, 0.5, slope));
    albedo = mix(albedo, vec3(0.030, 0.065, 0.035) * (0.85 + 0.3 * valueNoise(p * 0.03)), forest);
    // Über der Baumgrenze: Bergwiese, dann Fels (grau, leicht warm, mit großen Bändern)
    vec3 rock = mix(vec3(0.20, 0.19, 0.18), vec3(0.34, 0.31, 0.27), valueNoise(vec2(p.x * 0.01, height * 0.05)));
    float rocky = max(smoothstep(0.30, 0.50, slope) * smoothstep(30.0, 150.0, height),
                      smoothstep(treeLine + 150.0, treeLine + 400.0, height));
    albedo = mix(albedo, mix(albedo * vec3(1.1, 1.0, 0.8), rock, 0.5), smoothstep(treeLine, treeLine + 150.0, height));
    albedo = mix(albedo, rock, rocky);
    // Schnee auf flacheren Stellen weit oben; Grenze schwankt
    float snowLine = 1150.0 + 220.0 * ground;
    float snow = smoothstep(snowLine, snowLine + 80.0, height) * (1.0 - smoothstep(0.40, 0.65, slope));
    albedo = mix(albedo, vec3(0.80, 0.82, 0.86), snow);

    // Ohne Raytracing dunkelt die vorberechnete Verdeckung unter den Kronen auch die Sonne ab, mit Raytracing
    // übernimmt das der echte Schatten
    vec3 col = lighting(albedo, n, vColor.r, sunVisibility(vWorld, n, 0.05));
    outColor = vec4(finalColor(col, vWorld), 1.0);
}
