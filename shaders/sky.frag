#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

layout(location = 0) in vec3 vFarPoint;
layout(location = 0) out vec4 outColor;

// Sterne: je Himmelszelle höchstens einer, an zufälliger Stelle und zufällig hell; funkeln leicht
float stars(vec3 dir) {
    if (dir.y < 0.0) return 0.0;
    // Richtung auf eine Fläche über dem Betrachter abbilden (zum Horizont hin gestaucht, dort ist eh Dunst)
    vec2 p = dir.xz / (dir.y + 0.25) * 90.0;
    vec2 cell = floor(p);
    float h = hash12(cell);
    if (h < 0.93) return 0.0;
    vec2 pos = cell + vec2(hash12(cell + 17.3), hash12(cell + 41.9));
    float d = length(p - pos);
    float twinkle = 0.75 + 0.25 * sin(scene.cameraPosTime.w * (2.0 + 3.0 * h) + h * 40.0);
    return smoothstep(0.12, 0.0, d) * (h - 0.93) / 0.07 * twinkle * smoothstep(0.0, 0.25, dir.y);
}

// Mondscheibe mit Phase: beleuchtet ist die Seite zur Sonne; zunehmend rechts, abnehmend links (von uns aus).
// Die Grenze (Terminator) ist eine Ellipse, die mit der Phase über die Scheibe wandert.
vec3 moonDisc(vec3 dir) {
    const float kRadius = 0.022; // Bogenmaß, etwas größer als in echt (wirkt am Bildschirm sonst winzig)
    vec3 m = light.moon.xyz;
    float c = dot(dir, m);
    if (c < cos(kRadius * 1.3)) return vec3(0.0);
    // Ebene Koordinaten auf der Scheibe (-1..1): rechts = waagrecht, oben = nach oben
    vec3 right = normalize(cross(m, vec3(0.0, 1.0, 0.0)));
    vec3 up = cross(right, m);
    vec2 q = vec2(dot(dir, right), dot(dir, up)) / kRadius;
    float r = length(q);
    float disc = smoothstep(1.0, 0.92, r);
    float w = sqrt(max(1.0 - q.y * q.y, 0.0));
    float phase = light.moon.w;
    float edge = w * cos(6.2831853 * phase); // Terminator
    float lit = phase < 0.5 ? smoothstep(edge - 0.08, edge + 0.08, q.x) : smoothstep(-edge + 0.08, -edge - 0.08, q.x);
    // Flecken ("Meere") und ein Hauch Erdschein auf der dunklen Seite
    float maria = 0.7 + 0.3 * valueNoise(q * 2.3 + 7.0);
    vec3 surface = vec3(0.92, 0.9, 0.84) * maria;
    return (surface * lit * 0.85 + vec3(0.025, 0.03, 0.045)) * disc;
}

void main() {
    vec3 dir = normalize(vFarPoint - scene.cameraPosTime.xyz);
    vec3 col = skyColor(dir);
    float night = light.ambientSky.a;
    col += vec3(0.85, 0.9, 1.0) * stars(dir) * night * 0.9;
    // Sonnenscheibe (abends rötlicher)
    float s = dot(dir, light.sunDisc.xyz);
    vec3 sunColor = mix(vec3(1.0, 0.45, 0.2), vec3(1.0, 0.87, 0.68), smoothstep(0.0, 0.3, light.sunDisc.y));
    col += sunColor * smoothstep(0.9994, 0.9997, s) * 4.0 * light.sunDisc.w;
    // Mond: deckt Sterne und Himmel ab, wo er steht
    vec3 moon = moonDisc(dir);
    float moonMask = smoothstep(0.0, 0.01, max(moon.r, moon.g));
    col = mix(col, col * 0.3 + moon, moonMask * light.moonVisible.x);
    outColor = vec4(grade(col), 1.0);
}
