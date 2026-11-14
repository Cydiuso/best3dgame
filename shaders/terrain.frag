#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "terrain.glsl"

// Gelände (terrain.vert): Talgrund mit Gras, Blumen und Teichufer; Berge mit Wald, Matten, Fels und Schnee.
// Die Normale kommt je Pixel aus den Normalen-Gittern (terrain.glsl), dazu feines Relief aus Rauschen ("Bump").
// Jedes Muster blendet aus, bevor es kleiner als ein paar Pixel wird (visibleAt) – sonst flimmert es in der Ferne.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vColor; // r = Verdeckung unter Bäumen (1 = frei), g = Uferschlamm (0..1)

layout(location = 0) out vec4 outColor;

// Wie deutlich ein Muster mit Wellenlänge lambda (m) bei px m pro Pixel noch sein darf: 1 = gut aufgelöst,
// 0 = nur noch wenige Pixel groß (würde flimmern)
float visibleAt(float lambda, float px) { return 1.0 - smoothstep(lambda * 0.1, lambda * 0.3, px); }

// Wertrauschen von drei Seiten projiziert und nach der Normale gemischt ("triplanar"): an Steilwänden wäre ein
// Muster von oben senkrecht zu Streifen gezogen. w = Gewichte der Seiten (Summe 1)
// Seiten mit kaum Gewicht werden übersprungen: auf flachem Boden bleibt nur die Ansicht von oben (spart dort zwei
// Drittel der Rechnung; die Gewichte gehen mit der vierten Potenz der Normale, sind also meist fast 0 oder fast 1)
float triNoise(vec3 pos, vec3 w, float scale, float offset) {
    float sum = 0.0;
    if (w.x > 0.01) sum += w.x * valueNoise(pos.zy * scale + offset);
    if (w.y > 0.01) sum += w.y * valueNoise(pos.xz * scale + offset);
    if (w.z > 0.01) sum += w.z * valueNoise(pos.xy * scale + offset);
    return sum / max(w.x * step(0.01, w.x) + w.y * step(0.01, w.y) + w.z * step(0.01, w.z), 1e-4);
}

// Normale um feines Relief h (m) verbogen, über die Bildschirm-Ableitungen von Lage und Höhe (Mikkelsen, "Bump
// Mapping Unparametrized Surfaces on the GPU"): braucht keine Tangenten und kein zweites Rauschen für die Steigung
vec3 bumpNormal(vec3 n, vec3 pos, float h) {
    vec3 dpdx = dFdx(pos), dpdy = dFdy(pos);
    float dhdx = dFdx(h), dhdy = dFdy(h);
    vec3 r1 = cross(dpdy, n), r2 = cross(n, dpdx);
    float det = dot(dpdx, r1);
    if (abs(det) < 1e-8) return n;
    vec3 grad = sign(det) * (dhdx * r1 + dhdy * r2);
    return normalize(abs(det) * n - grad);
}

void main() {
    vec2 p = vWorld.xz;
    float height = vWorld.y; // m über dem Tal
    float dist = length(vWorld - scene.cameraPosTime.xyz);
    float px = max(length(dFdx(vWorld)), length(dFdy(vWorld))); // m pro Pixel (auf schrägen Flächen mehr)
    float near = 1.0 - smoothstep(8.0, 35.0, dist); // Talgrund-Details nur in der Nähe (gegen Flimmern)
    vec3 n = normalize(terrainNormal(p));
    float slope = 1.0 - n.y;

    // --- Talgrund ---------------------------------------------------------------------------------------------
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
    albedo = mix(albedo, vec3(0.20, 0.16, 0.10), smoothstep(0.30, 0.55, slope));

    // --- Berge: Wald an den unteren Hängen, darüber Matten, Geröll, Fels, oben Schnee ---------------------------
    // Erst ab 30 m über dem Tal (darunter wirkt nichts davon): spart auf dem Talgrund fast alles Rauschen. Die
    // Ableitungen für das Relief (bumpNormal) werden danach für alle Pixel gemeinsam gebildet.
    float relief = 0.0;
    if (height > 30.0) {
        vec3 tw = pow(abs(n), vec3(4.0));
        tw /= tw.x + tw.y + tw.z;
        float large = triNoise(vWorld, tw, 0.02, 0.0);  // ~50 m: Farbflecken
        float mid = triNoise(vWorld, tw, 0.12, 13.0);   // ~8 m: Blöcke, Buckel
        float fine = triNoise(vWorld, tw, 0.6, 29.0);   // ~1,7 m: Körnung
        float visMid = visibleAt(8.0, px), visFine = visibleAt(1.7, px);
        float ground = fbm(p * 0.004) - 0.5;
        // Mulden und Grate aus der Form (vorberechnet, terrain.glsl): gliedern den Hang in jeder Entfernung
        float cavity = terrainCavity(p);
        float hollow = smoothstep(0.03, 0.45, cavity), crest = smoothstep(0.03, 0.35, -cavity);

        // Wald (dunkel, bläulich grün) in großen Flecken bis zur Baumgrenze, nur wo es nicht zu steil ist, lieber in
        // Mulden; von Nahem getupft wie einzelne Kronen
        float treeLine = 650.0 + 180.0 * ground + 80.0 * hollow;
        float forest = smoothstep(0.48, 0.58, fbm(p * 0.0025 + 40.0) + 0.12 * hollow - 0.1 * crest)
                     * smoothstep(60.0, 140.0, height)
                     * (1.0 - smoothstep(treeLine - 60.0, treeLine, height)) * (1.0 - smoothstep(0.35, 0.5, slope));
        float crowns = valueNoise(p * 0.3);
        vec3 forestColor = vec3(0.030, 0.065, 0.035) * (0.85 + 0.3 * valueNoise(p * 0.03))
                         * mix(1.0, 0.6 + 0.8 * crowns, visibleAt(3.5, px));
        albedo = mix(albedo, forestColor, forest);

        // Bergmatten über der Baumgrenze: Flecken von saftig bis trocken, in Mulden grüner
        vec3 meadow = albedo * vec3(1.1, 1.0, 0.8);
        meadow = mix(meadow, vec3(0.20, 0.19, 0.09), smoothstep(0.45, 0.75, large) * 0.6 * (1.0 - hollow));
        meadow *= 0.85 + 0.3 * mid * visMid;

        // Fels. Mehrere Gesteinstöne in großen Flecken (grau-bläulich, ocker, dunkel), darauf senkrechte
        // Abrinnspuren an Steilwänden, Schichtbänder in zwei Größen, Blöcke, Körnung, Risse und Flechten
        float kind = valueNoise(p * 0.004 + 7.0) * 0.6 + large * 0.4;
        vec3 rockBase = mix(vec3(0.22, 0.23, 0.245), vec3(0.37, 0.31, 0.23), smoothstep(0.35, 0.7, kind));
        rockBase = mix(rockBase, vec3(0.13, 0.125, 0.12), smoothstep(0.55, 0.8, valueNoise(p * 0.009 + 21.0)) * 0.7);
        // Abrinnspuren: Rauschen von der Seite, senkrecht 10x gestreckt (~15 m breit, ~150 m lang; fein ~4 m)
        float sideW = tw.x + tw.z;
        float streak = sideW > 0.05 ? (tw.x * valueNoise(vec2(vWorld.z * 0.065, height * 0.0065))
                                       + tw.z * valueNoise(vec2(vWorld.x * 0.065, height * 0.0065 + 5.0))) / sideW : 0.5;
        float streakFine = sideW > 0.05 ? (tw.x * valueNoise(vec2(vWorld.z * 0.25, height * 0.025 + 9.0))
                                           + tw.z * valueNoise(vec2(vWorld.x * 0.25, height * 0.025 + 3.0))) / sideW : 0.5;
        float streaks = mix(0.5, streak, visibleAt(15.0, px)) * 0.7 + mix(0.5, streakFine, visibleAt(4.0, px)) * 0.3;
        float warp = 30.0 * large + dot(p, vec2(0.03, -0.02));
        float bandsCoarse = valueNoise(vec2((height + warp) * 0.055, 7.0)) * visibleAt(18.0, px);
        float strata = valueNoise(vec2((height + warp) * 0.17, 3.0)) * visibleAt(6.0, px);
        float crack = 1.0 - abs(triNoise(vWorld, tw, 0.22, 41.0) * 2.0 - 1.0);
        crack = smoothstep(0.86, 0.97, crack) * visibleAt(4.5, px);
        float tone = 0.75 + 0.5 * (streaks - 0.5) * sideW + 0.35 * (bandsCoarse - 0.25) + 0.25 * (strata - 0.5)
                   + 0.3 * (mid - 0.5) * visMid + 0.2 * (fine - 0.5) * visFine;
        vec3 rock = rockBase * clamp(tone, 0.35, 1.4);
        rock *= 1.0 - 0.5 * crack;
        rock = mix(rock, rock * vec3(0.85, 1.0, 0.7), smoothstep(0.6, 0.85, large) * 0.5 * (1.0 - crest)); // Flechten

        // Fels auf Steilem und Graten, in Mulden halten sich Matten und Geröll
        float rocky = max(smoothstep(0.30, 0.50, slope + 0.12 * (mid - 0.5) + 0.15 * crest - 0.12 * hollow)
                          * smoothstep(30.0, 150.0, height),
                          smoothstep(treeLine + 150.0, treeLine + 400.0, height + 80.0 * (large - 0.5) - 120.0 * hollow));
        // Geröll am Fuß der Felsen und in Rinnen: grau-braun gesprenkelt
        float scree = max(smoothstep(0.18, 0.30, slope), hollow * smoothstep(0.12, 0.25, slope)) * (1.0 - rocky)
                    * smoothstep(treeLine - 150.0, treeLine + 50.0, height);
        vec3 screeColor = mix(vec3(0.17, 0.155, 0.13), vec3(0.32, 0.30, 0.26), mix(0.5, fine, visFine) * 0.6 + mid * 0.4);

        albedo = mix(albedo, mix(meadow, rock, 0.5 * (1.0 - hollow)), smoothstep(treeLine, treeLine + 150.0, height));
        albedo = mix(albedo, screeColor, scree * 0.8);
        albedo = mix(albedo, rock, rocky);

        // Schnee auf flacheren Stellen weit oben, in Mulden und Rinnen tiefer hinab, auf Graten weggeweht
        float snowLine = 1150.0 + 220.0 * ground + 60.0 * (large - 0.5) - 180.0 * hollow + 60.0 * crest;
        float snow = smoothstep(snowLine, snowLine + 80.0, height)
                   * (1.0 - smoothstep(0.40 + 0.15 * hollow, 0.65 + 0.15 * hollow, slope + 0.25 * (mid - 0.5) * visMid));
        vec3 snowColor = vec3(0.80, 0.82, 0.86) * (0.93 + 0.1 * large);
        albedo = mix(albedo, snowColor, snow);

        // Mulden liegen im Schatten der Ränder (dunkler), Grate fangen Licht
        albedo *= (1.0 - 0.3 * hollow * (1.0 - 0.6 * snow)) * (1.0 + 0.1 * crest);

        // Feines Relief: Fels kantig (Bänder, Blöcke, Risse), Schnee weich gewellt
        relief = (0.7 * strata + 1.4 * mid * visMid + 0.25 * fine * visFine - 0.5 * crack) * rocky * (1.0 - snow)
               + 0.4 * mid * visMid * scree + 0.5 * large * snow;
    }
    vec3 shadeNormal = bumpNormal(n, vWorld, relief);

    // Ohne Raytracing dunkelt die vorberechnete Verdeckung unter den Kronen auch die Sonne ab, mit Raytracing
    // übernimmt das der echte Schatten. Der Schattentest nimmt die glatte Normale (sonst Streifen durch das Relief).
    vec3 col = lighting(albedo, shadeNormal, vColor.r, sunVisibility(vWorld, n, 0.05));
    outColor = vec4(finalColor(col, vWorld), 1.0);
}
