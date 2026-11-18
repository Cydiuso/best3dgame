#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"
#include "tonemap.glsl"

// Abschluss des Bildes (PostProcess::recordComposite): HDR-Bild + Bloom -> Schulter (Tonemapping) -> Farbabstimmung
// aus der 3D-Tabelle (LUT) -> ganz leichte Vignette -> Dithering. Schreibt ins sRGB-Bild der Swapchain; das HUD kommt
// danach und bleibt unberührt.
// post.a: x = Stärke des Bloom (0 = aus), y = Vignette (Abdunklung in den Ecken, 0..1), z = 1: LUT anwenden,
//         w = Ansicht (0 normal, 2 nur Bloom)
// post.b: rgb = Hintergrund im Modellbetrachter (linear), w = 1: Modellbetrachter (Alpha 0 = Hintergrund, bleibt roh)
// post.c: x = Seitenverhältnis (Breite / Höhe), y = Anteil Goldstunde, z = Anteil Nacht (Rest: Tag)
// post.d: xy = ein Pixel des Szenenbilds in UV, z = Nachschärfen (0 = aus; Renderauflösung unter 100 %)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uScene; // HDR-Bild, gleiche Größe
layout(set = 0, binding = 1) uniform sampler2D uBloom; // größte Bloom-Stufe (halbe Größe)
// Farbabstimmung je Stimmung: sRGB-Wert -> sRGB-Wert (ColorGrading.h)
layout(set = 0, binding = 2) uniform sampler3D uLutDay;
layout(set = 0, binding = 3) uniform sampler3D uLutGolden;
layout(set = 0, binding = 4) uniform sampler3D uLutNight;

vec3 toSrgb(vec3 c) {
    c = clamp(c, 0.0, 1.0);
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
vec3 toLinear(vec3 s) {
    s = clamp(s, 0.0, 1.0);
    return mix(s / 12.92, pow((s + 0.055) / 1.055, vec3(2.4)), step(0.04045, s));
}

// Rauschen gleichmäßig über 0..1, fest je Pixel ("Interleaved Gradient Noise", Jimenez 2014) – gleiche Bilder bei
// gleichem Befehl, kein Flimmern
float pixelNoise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

// Mitten der Randtexel treffen: 0 und 1 liegen auf den äußersten Einträgen der Tabelle
vec3 lutCoord(vec3 s, sampler3D lut) {
    float size = float(textureSize(lut, 0).x);
    return s * ((size - 1.0) / size) + 0.5 / size;
}

// Kleiner gerechnetes Bild wird beim Hochrechnen weich: Kanten gegen die vier Nachbarn anheben (Unschärfemaske),
// begrenzt auf deren Spanne – so entstehen keine hellen/dunklen Säume, auch nicht an der Sonne (HDR-Werte)
vec3 sharpened(vec3 center) {
    vec2 px = post.d.xy;
    vec3 n = textureLod(uScene, vUV + vec2(0.0, -px.y), 0.0).rgb;
    vec3 s = textureLod(uScene, vUV + vec2(0.0, px.y), 0.0).rgb;
    vec3 w = textureLod(uScene, vUV + vec2(-px.x, 0.0), 0.0).rgb;
    vec3 e = textureLod(uScene, vUV + vec2(px.x, 0.0), 0.0).rgb;
    vec3 lo = min(center, min(min(n, s), min(w, e)));
    vec3 hi = max(center, max(max(n, s), max(w, e)));
    return clamp(center + (4.0 * center - n - s - w - e) * post.d.z, lo, hi);
}

void main() {
    vec4 scene = textureLod(uScene, vUV, 0.0);
    vec3 raw = post.d.z > 0.0 ? sharpened(scene.rgb) : scene.rgb;
    // Schutz: ein Shader, der NaN oder Unendlich liefert, gäbe sonst schwarze bzw. weiße Flecken
    vec3 color = any(isnan(raw)) || any(isinf(raw)) ? vec3(0.0) : max(raw, 0.0);
    if (post.a.x > 0.0) {
        vec3 bloom = textureLod(uBloom, vUV, 0.0).rgb * post.a.x;
        color = post.a.w > 1.5 ? bloom : color + bloom;
    }
    vec3 s = toSrgb(shoulder(color));
    if (post.a.z > 0.5) {
        // (jede Tabelle kann eine eigene Größe haben, wenn sie aus einer Datei kommt)
        vec3 day = textureLod(uLutDay, lutCoord(s, uLutDay), 0.0).rgb;
        vec3 golden = textureLod(uLutGolden, lutCoord(s, uLutGolden), 0.0).rgb;
        vec3 night = textureLod(uLutNight, lutCoord(s, uLutNight), 0.0).rgb;
        s = day * max(1.0 - post.c.y - post.c.z, 0.0) + golden * post.c.y + night * post.c.z;
    }
    // Vignette: elliptisch nach dem Bildformat, 0 in der Mitte, 1 in den Ecken; erst ab einem Drittel des Wegs
    vec2 p = (vUV - 0.5) * vec2(post.c.x, 1.0);
    float r2 = dot(p, p) / (0.25 * (post.c.x * post.c.x + 1.0));
    s *= 1.0 - post.a.y * smoothstep(0.3, 1.0, r2);
    // Dithering um eine halbe 8-Bit-Stufe: sanfte Verläufe (Himmel, Nebel) zeigen sonst Stufen
    s += (pixelNoise(gl_FragCoord.xy) - 0.5) / 255.0;
    vec3 result = toLinear(s); // die sRGB-Swapchain kodiert selbst
    if (post.b.w > 0.5) result = mix(post.b.rgb, result, clamp(scene.a, 0.0, 1.0));
    outColor = vec4(result, 1.0);
}
