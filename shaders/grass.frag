#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vUV;
layout(location = 2) flat in vec3 vAlbedo;
layout(location = 3) flat in float vSeed;
layout(location = 4) flat in float vOcclusion;
layout(location = 5) in float vSun; // Sonne (1 = frei), mit Raytracing je Ecke berechnet (grass.vert)
layout(location = 6) flat in int vKind; // GrassKind: 0 kurz, 1 mittel, 2 hoch, 3 Blumen
layout(location = 7) flat in float vTuft; // Zufallswert je Büschel
layout(location = 8) flat in vec3 vNormal; // Normale der Halmebene (grass.vert)

layout(location = 0) out vec4 outColor;

// Bei MSAA bestimmt Alpha, wie viele Abtastpunkte eines Pixels ein Halm abdeckt (Alpha-to-Coverage),
// dadurch werden die Halmkanten geglättet. Ohne MSAA wird hart bei halber Abdeckung abgeschnitten.
layout(constant_id = 0) const bool kAlphaToCoverage = false;

#include "grasspattern.glsl"

// Blütenfarbe je Büschel: Gelb (Hahnenfuß), Weiß (Margerite, Schafgarbe), Violett (Glockenblume, Flockenblume).
// Gedämpft, keine grellen Töne (Art Design)
vec3 flowerColor(float pick) {
    return pick < 0.45 ? vec3(0.62, 0.48, 0.06) : pick < 0.75 ? vec3(0.62, 0.60, 0.52) : vec3(0.26, 0.15, 0.42);
}

void main() {
    // Ableitungen vor jeder Verzweigung bilden (müssen in einheitlichem Kontrollfluss stehen)
    float pixelWidth = max(length(vec2(dFdx(vUV.x), dFdy(vUV.x))), 1e-5);
    float bladeHash, bloom;
    float coverage = grassPattern(vUV, vKind, vSeed, vTuft, pixelWidth, bladeHash, bloom);
    if (coverage < (kAlphaToCoverage ? 0.02 : 0.5)) discard;

    // Jeder Halm etwas anders hell; manche mit trockener, strohgelber Spitze. Wurzel dunkel (vom Büschel verschattet),
    // aber nicht schwarz
    vec3 albedo = vAlbedo * mix(0.8, 1.12, vUV.y) * mix(0.8, 1.15, bladeHash);
    float dryTip = step(0.7, bladeHash) * smoothstep(0.5, 0.95, vUV.y);
    albedo = mix(albedo, vec3(0.30, 0.26, 0.10), dryTip * 0.55);
    // Blüte vor dem Halm (die Abdeckung entscheidet, was man sieht); Köpfchen stehen oben, also kaum verdeckt
    albedo = mix(albedo, flowerColor(vTuft), step(0.5, bloom));
    float sun = vSun;

    // Zwei Seiten: die Ebene zeigt zur Kamera hin. Halb nach oben gebogen, damit das Licht weich über den Büschel
    // läuft statt hart von Ebene zu Ebene zu wechseln. Die Kronen-Verdeckung dunkelt Gras weniger ab als den Boden
    // (die Halme ragen ins Streulicht)
    vec3 toCamera = normalize(scene.cameraPosTime.xyz - vWorld);
    vec3 facing = dot(vNormal, toCamera) < 0.0 ? -vNormal : vNormal;
    vec3 n = normalize(mix(facing, vec3(0.0, 1.0, 0.0), 0.5));
    float ao = mix(0.45, 1.0, vOcclusion);
    // Kontaktschatten im Büschel: unten verdecken die Halme einander – weniger Himmelslicht und, stärker, weniger
    // Sonne. Im Schatten ist der Fuß daher kaum dunkler als die Spitze, in der Sonne deutlich (wie echte Halme)
    float root = smoothstep(0.0, 0.55, vUV.y);
    vec3 col = lighting(albedo, n, ao, sun * mix(0.35, 1.0, root), mix(0.55, 1.0, root));
    // Fackeln: weich um den Büschel, dünne Halme lassen von hinten viel durch; unten verdecken sie sich gegenseitig
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.6, 0.6) * mix(0.4, 1.0, root));

    // Durchscheinen: Licht von hinter der Ebene dringt durch das dünne Blatt (stärker zur Spitze hin, wo es frei
    // steht), zusätzlich der helle Saum direkt im Gegenlicht
    float through = pow(max(dot(-facing, scene.sunDir.xyz), 0.0), 2.0) * 0.25;
    float backLight = pow(max(dot(-toCamera, scene.sunDir.xyz), 0.0), 4.0) * 0.5;
    col += albedo * kSunColor * (through + backLight) * mix(0.3, 1.0, vUV.y) * ao * sun;

    outColor = vec4(finalColor(col, vWorld), kAlphaToCoverage ? coverage : 1.0);
}
