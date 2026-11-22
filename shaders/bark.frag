#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "tree.glsl"
#include "shadow.glsl"

// Rinde der Bäume. Farbe: r = Umfangsperioden K + Anteil am Umfang, g = Länge entlang des Asts (m),
// b = 2 * Rindenart + Verdeckung (siehe src/renderer/TreeData.h). Dazu die Schnittflächen gefällter Bäume.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) flat in vec3 vInstance;
layout(location = 4) in float vSun; // von tree.vert, für Rinde immer 1

layout(location = 0) out vec4 outColor;

// 1: nach dem Tiefen-Vorabdurchgang (treedepth.frag): nichts mehr verwerfen, siehe leaves.frag
layout(constant_id = 2) const int kAfterPrepass = 0;

const int kBarkOak = 0;
const int kBarkBirch = 1;
const int kBarkPine = 2;
const int kBarkSpruce = 3;
const int kBarkCut = 4; // Schnittfläche: r = Abstand von der Mitte (0..1), g = Radius (m)

// Hirnholz mit Jahresringen, Kern und Splint, außen ein Streifen Rinde
vec3 cutWood(float rel, float radius, vec3 world) {
    float wobble = valueNoise(world.xz * 9.0) * 0.6 + valueNoise(world.xz * 31.0) * 0.25;
    float rings = rel * radius / 0.009 + wobble;               // ein Ring ≈ 9 mm
    float ring = smoothstep(0.55, 0.95, fract(rings));          // dunkles Spätholz am Ende jedes Rings
    vec3 early = vec3(0.62, 0.42, 0.22), late = vec3(0.40, 0.25, 0.11);
    vec3 wood = mix(early, late, ring * 0.7);
    wood = mix(wood * vec3(0.85, 0.75, 0.65), wood, smoothstep(0.05, 0.6, rel)); // dunklerer Kern
    wood = mix(wood, wood * 1.15, smoothstep(0.65, 0.85, rel));                   // heller Splint
    wood *= 0.9 + 0.2 * valueNoise(world.xz * 60.0);                              // Sägespuren
    return mix(wood, vec3(0.08, 0.06, 0.045), smoothstep(0.88, 0.93, rel));       // Rinde
}

// Wertrauschen, in x periodisch (damit die Rinde um den Ast herum nahtlos ist)
float periodicNoise(vec2 p, float period) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float x0 = mod(i.x, period), x1 = mod(i.x + 1.0, period);
    float a = hash12(vec2(x0, i.y)), b = hash12(vec2(x1, i.y));
    float c = hash12(vec2(x0, i.y + 1.0)), d = hash12(vec2(x1, i.y + 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

void main() {
    if (kAfterPrepass == 0 && !lodKeep(vInstance)) discard;

    int kind = int(floor(vColor.b * 0.5));
    float exposure = clamp(vColor.b - 2.0 * float(kind), 0.0, 1.0);
    // Ecken ohne Normale (Spitzen dünner Zweige): normalize gäbe NaN – im HDR-Bild ein schwarzes Quadrat, das Bloom zu
    // einem hellen Fleck verschmiert
    vec3 n = dot(vNormal, vNormal) > 1e-12 ? normalize(vNormal) : vec3(0.0, 1.0, 0.0);
    if (kind == kBarkCut) {
        vec3 wood = cutWood(clamp(vColor.r, 0.0, 1.0), vColor.g, vWorld);
        float sunCut = kSunShadows ? sunVisibility(vWorld, n, 0.05) : 1.0;
        outColor = vec4(finalColor(lighting(wood, n, 1.0, sunCut), vWorld), 1.0);
        return;
    }
    // Dünne Zweige haben keine ganze Furche am Umfang (0): mindestens eine Periode, sonst rechnet periodicNoise
    // mod(x, 0) = NaN – im HDR-Bild schwarze Flecken, die Bloom zu hellen Klecksen verschmiert
    float K = max(floor(vColor.r), 1.0);
    float u = fract(vColor.r) * K; // in Furchen (eine Furche ≈ 12 cm)
    float v = vColor.g / 0.12;     // ebenso entlang des Asts

    vec3 albedo;
    float relief; // 0 = Furche, 1 = Borke außen
    if (kind == kBarkBirch) {
        // weiß mit dunklen Querstrichen (Lentizellen) und dunkler, rissiger Borke am Fuß
        float marks = periodicNoise(vec2(u * 2.0, v * 9.0), 2.0 * K);
        float patches = periodicNoise(vec2(u, v * 0.35), K);
        float dark = smoothstep(0.74, 0.8, marks) * 0.85;
        float foot = smoothstep(14.0, 4.0, v + patches * 6.0);
        albedo = mix(vec3(0.62, 0.60, 0.55), vec3(0.035, 0.03, 0.028), max(dark, foot * smoothstep(0.35, 0.55, periodicNoise(vec2(u, v * 1.5), K))));
        relief = 1.0 - dark * 0.5;
    } else {
        // Furchen längs des Stamms: schmale Rillen dort, wo das Rauschen die Mitte kreuzt (quer dicht, längs
        // gestreckt), dazu feine Struktur auf der Borke. Kiefer und Fichte eher in Platten und Schuppen.
        float stretch = kind == kBarkPine ? 0.9 : kind == kBarkSpruce ? 1.6 : 0.3;
        float furrow = abs(periodicNoise(vec2(u * 4.0, v * stretch * 1.5), 4.0 * K) * 2.0 - 1.0);
        float breaks = abs(periodicNoise(vec2(u * 3.0, v * stretch * 4.5), 3.0 * K) * 2.0 - 1.0); // Querrisse
        float fine = periodicNoise(vec2(u * 8.0, v * stretch * 6.0), 8.0 * K);
        relief = smoothstep(0.05, 0.3, furrow) * smoothstep(0.0, 0.12, breaks) * (0.7 + 0.3 * fine);
        vec3 crack = vec3(0.045, 0.033, 0.024);
        vec3 bark = kind == kBarkSpruce ? vec3(0.10, 0.075, 0.058) : vec3(0.14, 0.105, 0.075);
        if (kind == kBarkPine) // Kiefer: unten graubraun, oben rötlich-orange und glatter
            bark = mix(vec3(0.12, 0.085, 0.06), vec3(0.36, 0.14, 0.05), smoothstep(50.0, 80.0, v));
        albedo = mix(crack, bark, relief);
        // etwas Moos und Flechten auf der Nordseite unten
        float moss = smoothstep(0.2, -0.6, vNormal.z) * smoothstep(25.0, 2.0, v);
        if (kind == kBarkOak) albedo = mix(albedo, vec3(0.05, 0.075, 0.025), moss * 0.35 * relief);
    }
    albedo *= 0.85 + 0.3 * periodicNoise(vec2(u, v * 0.08), K); // großflächige Helligkeitsunterschiede

    float ao = exposure * mix(0.5, 1.0, relief);
    // Schattenstrahl nur in der Nähe; weiter weg sind Äste und Stämme nur wenige Pixel groß, dort reicht die
    // Abschätzung über die Lage in der Krone
    float sun = vSun;
    if (kSunShadows)
        sun = distance(vWorld, scene.cameraPosTime.xyz) < 40.0 ? sunVisibility(vWorld, n, 0.1)
                                                               : exposure * exposure * vSun * terrainShade(vWorld);
    // Stammfuß: der Stamm beginnt 0,4 m unter dem Boden (TreeModels.cpp), v zählt Furchen ab dort. Bis ~0,6 m über
    // dem Boden fällt weniger Himmelslicht hin (passt zur Abdunklung des Bodens um den Stamm, trunkFootOcclusion)
    float foot = mix(0.45, 1.0, smoothstep(0.4 / 0.12, 1.0 / 0.12, v));
    vec3 col = lighting(albedo, n, ao, sun, foot);
    col = addLocalLight(col, albedo * pointLighting(vWorld, n, 0.0, 0.0) * mix(0.5, 1.0, relief)); // Furchen dunkler
    outColor = vec4(finalColor(col, vWorld), 1.0);
}
