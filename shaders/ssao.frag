#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Umgebungsverdeckung im Bildraum (SSAO, AmbientOcclusion): wie viel der Halbkugel über einem Punkt von naher
// Geometrie verdeckt ist – dunkelt Ecken, Spalten und den Boden unter Figuren und Bauteilen ab. Halbe Auflösung, nur aus
// der Tiefe der Szenenkopie (Normale aus den Nachbarpixeln). Je Pixel 12 Proben in der Halbkugel, nach einem festen
// 4x4-Muster gedreht; ssaoblur.frag mittelt das Muster weg.
// post.a = (tan(halber Blickwinkel) waagrecht, senkrecht, nahe, ferne Ebene (m))
// post.b = (Texel des Tiefenbilds (UV) x, y, Radius (m), größter Radius im Bild (Anteil der Bildhöhe))
// post.c = (Abstand, ab dem die Verdeckung ausblendet (m), Abstand, ab dem sie fehlt (m))
// Ausgabe: r = Verdeckung (1 = frei), g = Abstand entlang der Blickachse (m, für das tiefenrichtige Glätten)
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;
layout(set = 0, binding = 0) uniform sampler2D uDepth;

const int kSamples = 12;
const float kThickness = 0.15; // m: so dick nimmt die Verdeckung jedes Ding an (ab doppelt so weit dahinter: frei)

// Tiefenwert (Reversed-Z, perspectiveVk in src/math/Math.h) -> Abstand entlang der Blickachse (m)
float viewDepth(float d) {
    float n = post.a.z, f = post.a.w;
    return n * f / (d * (f - n) + n);
}

// Punkt im Kameraraum (x rechts, y oben, Blick nach -z) zu Bildpunkt uv und Abstand z
vec3 viewPosition(vec2 uv, float z) { return vec3((uv.x * 2.0 - 1.0) * post.a.x * z, (1.0 - 2.0 * uv.y) * post.a.y * z, -z); }
vec3 positionAt(vec2 uv) { return viewPosition(uv, viewDepth(textureLod(uDepth, uv, 0.0).r)); }

void main() {
    // Mitte des Tiefen-Texels, das gelesen wird (das kleine Pixel liegt zwischen vier großen): Lage und Tiefe passen so
    // genau zusammen – sonst Streifen auf flachem Boden
    vec2 fullSize = 1.0 / post.b.xy;
    vec2 uv = (floor(vUV * fullSize) + 0.5) * post.b.xy;
    float depth = textureLod(uDepth, uv, 0.0).r;
    float z = depth > 0.0 ? viewDepth(depth) : 1e4;
    if (z >= post.c.y) { // Himmel und Ferne: nichts zu tun
        outColor = vec4(1.0, min(z, 6e4), 0.0, 0.0);
        return;
    }
    vec3 p = viewPosition(uv, z);

    // Normale aus den Nachbarn; je Achse die Seite mit dem kleineren Tiefensprung (an Kanten sonst schräg)
    vec2 texel = post.b.xy;
    vec3 right = positionAt(uv + vec2(texel.x, 0.0)), left = positionAt(uv - vec2(texel.x, 0.0));
    vec3 down = positionAt(uv + vec2(0.0, texel.y)), up = positionAt(uv - vec2(0.0, texel.y));
    vec3 dx = abs(right.z - p.z) < abs(left.z - p.z) ? right - p : p - left;
    vec3 dy = abs(down.z - p.z) < abs(up.z - p.z) ? down - p : p - up;
    // Entartet (beide Nachbarn auf demselben Tiefenwert, kein Tiefenunterschied): zur Kamera hin annehmen – normalize
    // von 0 gäbe NaN, das sich über Glätten und Vergrößern zu 10x10-Pixel-Flecken ausbreitet
    vec3 c = cross(dx, dy);
    vec3 n = dot(c, c) > 1e-20 ? normalize(c) : normalize(-p);
    if (dot(n, -p) < 0.0) n = -n; // zur Kamera hin

    // Festes 4x4-Muster (Bayer) für Drehung und Länge der Proben
    const float kBayer[16] = float[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    float pattern = (kBayer[cell.y * 4 + cell.x] + 0.5) / 16.0;
    float turn = pattern * 6.2831853;
    vec3 helper = abs(n.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 t = normalize(cross(helper, n)), b = cross(n, t);

    // Nahe Flächen sind im Bild riesig: dort den Radius begrenzen (sonst weit verstreute Proben, langsam und fleckig)
    float radius = min(post.b.z, post.b.w * 2.0 * post.a.y * z);
    float bias = 0.03 + 0.003 * z; // gegen Streifen auf flachem Boden (Genauigkeit der Tiefe, schräger Blick)
    float occlusion = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        // Kosinus-gewichtete Halbkugel nach der Fibonacci-Spirale, Länge zur Mitte hin dichter
        float h = (float(i) + 0.5) / float(kSamples);
        float sinTheta = sqrt(h), cosTheta = sqrt(1.0 - h);
        float phi = float(i) * 2.3999632 + turn;
        vec3 dir = (t * cos(phi) + b * sin(phi)) * sinTheta + n * cosTheta;
        float len = fract(float(i) * 0.618034 + pattern);
        len = mix(0.12, 1.0, len * len) * radius;
        vec3 s = p + dir * len;
        float sz = -s.z;
        if (sz <= post.a.z) continue;
        vec2 suv = vec2(s.x / (sz * post.a.x) * 0.5 + 0.5, 0.5 - s.y / (sz * post.a.y) * 0.5);
        if (any(lessThan(suv, vec2(0.0))) || any(greaterThan(suv, vec2(1.0)))) continue;
        float sd = textureLod(uDepth, suv, 0.0).r;
        float sceneZ = sd > 0.0 ? viewDepth(sd) : 1e6;
        // Verdeckt, wenn die Szene dort vor der Probe liegt – aber nur, wenn sie nah am Punkt ist (ein Ast weit
        // vor einer Wand wirft keine Verdeckung auf sie)
        float inRange = smoothstep(0.0, 1.0, radius / max(abs(z - sceneZ), 1e-3));
        // Nahe Proben zählen voll, ferne kaum: der Kontakt in Ecken und am Fuß bleibt, lockeres Gegenüber (Blätter einer
        // Krone, Halme) dunkelt weniger ab
        float near = 1.0 - (len / radius) * (len / radius);
        // Dicke: liegt die Probe weit hinter der verdeckenden Fläche, ist das ein dünnes Ding (Blatt, Halm) – Licht kommt
        // seitlich vorbei. Ohne das gäbe jede Blattkarte auf der dahinter einen dunklen Rand, der beim Bewegen als
        // Streifen durch die Krone zieht. Ecken fester Körper bleiben: dort liegen die Proben nah an der Fläche
        float behind = sz - sceneZ;
        float thin = 1.0 - smoothstep(kThickness, kThickness * 2.0, behind);
        occlusion += step(bias, behind) * inRange * near * thin;
    }
    // Kurve: einzelne verdeckte Proben wirken kaum, Ecken und Spalten dafür deutlich (1,3: gleicht die Gewichtung nach
    // Nähe aus – eine volle Ecke soll weiter fast schwarz werden)
    float ao = pow(max(1.0 - occlusion / float(kSamples) * 1.3, 0.0), 1.8); // pow einer (gerundet) negativen Zahl wäre NaN
    // Laub und Gras: die Tiefe springt dort in beiden Richtungen (Krümmung quer und längs groß), bei festen Körpern ist
    // sie in mindestens einer Richtung glatt (Boden, Stamm, Wand – auch an deren Kanten). Laub und Halme haben schon
    // eigene Verdeckung (Lage in der Krone, Halmwurzeln); doppelt dunkelte es die ganze Krone ab
    float bendX = abs(left.z + right.z - 2.0 * p.z), bendY = abs(up.z + down.z - 2.0 * p.z);
    float foliage = smoothstep(0.004, 0.03, min(bendX, bendY) / z);
    ao = mix(ao, 1.0, foliage * 0.8);
    ao = mix(ao, 1.0, smoothstep(post.c.x, post.c.y, z));
    outColor = vec4(ao, z, 0.0, 0.0);
}
