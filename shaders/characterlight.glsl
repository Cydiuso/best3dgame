// Beleuchtung der Figuren und Gegenstände (character.frag, model.frag): je Material weiches Umlicht, Glanz, Randlicht,
// Sonne mit Schatten, Fackeln, Nebel. Nach common.glsl und shadow.glsl einzubinden.
#ifndef CHARACTERLIGHT_GLSL
#define CHARACTERLIGHT_GLSL

// Material im Rotkanal der Vertexfarbe: rot = Grundfarbe + 2 * Material (src/models/PlayerModel.cpp, PropModels.cpp)
const int kCloth = 0;
const int kSkin = 1;
const int kMetal = 2;
const int kLeather = 3;
const int kGlossy = 4; // Augen, Edelsteine
const int kHair = 5;
const int kPlant = 6; // Farn, Schilf: dünn, Licht scheint durch
const int kStone = 7; // Stein, Holz am Boden: rau; nahe am Wasser nass (dunkler, glänzend)
const int kGlow = 8;  // leuchtet selbst (Augen der Waldwesen, Kristall des Nexus): Farbe unbeleuchtet, nur Nebel

// Fertige Farbe (mit Nebel und Abstimmung) eines Punkts world mit Grundfarbe albedo (linear) und Normale normal.
// occlusion: gebackene Verdeckung 0..1 (dunkelt Umlicht und Fackeln ab, 1 = keine); roughness: Rauheit 0..1 aus einer
// Textur (bestimmt Glanz und Glanzschärfe), < 0 = Werte des Materials
vec3 shadeCharacter(vec3 albedo, int material, vec3 world, vec3 normal, float occlusion, float roughness) {
    vec3 n = normalize(normal);
    vec3 v = normalize(scene.cameraPosTime.xyz - world);
    if (dot(n, v) < 0.0) n = -n; // Innenseiten (z. B. Hutkrempe von unten)
    vec3 l = scene.sunDir.xyz;
    vec3 h = normalize(l + v);
    float ndl = dot(n, l);
    float ndv = max(dot(n, v), 0.0);

    // Je Material: weiches Umlicht (wrap), Glanz, Glanzschärfe, Randlicht
    float wrap = 0.15, specular = 0.04, shininess = 16.0, rim = 0.12;
    if (material == kSkin)    { wrap = 0.45; specular = 0.10; shininess = 24.0; rim = 0.18; }
    if (material == kMetal)   { wrap = 0.0;  specular = 0.90; shininess = 60.0; rim = 0.25; }
    if (material == kLeather) { wrap = 0.1;  specular = 0.18; shininess = 20.0; rim = 0.12; }
    if (material == kGlossy)  { wrap = 0.1;  specular = 1.20; shininess = 120.0; rim = 0.10; }
    if (material == kHair)    { wrap = 0.25; specular = 0.12; shininess = 10.0; rim = 0.22; }
    if (material == kPlant)   { wrap = 0.5;  specular = 0.06; shininess = 12.0; rim = 0.05; }
    if (material == kStone)   { wrap = 0.1;  specular = 0.03; shininess = 8.0;  rim = 0.04; }
    // Rauheit aus der Textur: glatt (lackiertes Holz) glänzt schärfer und stärker, rau (Stoff) kaum. Metall behält
    // seinen kräftigen Glanz und wird nur in der Schärfe abgestuft
    if (roughness >= 0.0) {
        float smooth01 = 1.0 - roughness;
        shininess = mix(6.0, 80.0, smooth01 * smooth01);
        if (material != kMetal) specular = mix(0.02, 0.3, smooth01 * smooth01);
    }
    // Nass am Teich (wie der Uferstreifen im Gelände, terrain.frag): bis knapp über dem Wasserspiegel dunkler und
    // glatter – nasser Stein glänzt, trockener ist matt
    float wet = 0.0;
    if (material == kStone && light.pond.w > 0.0) {
        wet = 1.0 - smoothstep(light.pond.y + 0.05, light.pond.y + 0.3, world.y);
        wet *= 1.0 - smoothstep(light.pond.w + 4.0, light.pond.w + 8.0, distance(world.xz, light.pond.xz));
        albedo *= mix(1.0, 0.55, wet);
        specular = mix(specular, 0.5, wet);
        shininess = mix(shininess, 60.0, wet);
    }

    float sunVisible = sunVisibility(world, n, 0.08);
    float diffuse = max((ndl + wrap) / (1.0 + wrap), 0.0) * sunVisible;
    vec3 ambient = ambientLight(n);
    // Leichte Verdeckung nach unten hin (Achseln, Innenseiten, unter dem Kinn), dazu die gebackene
    float ao = mix(0.75, 1.0, smoothstep(-0.8, 0.4, n.y)) * occlusion;

    vec3 base = albedo;
    if (material == kMetal) base *= 0.45; // Metall lebt von Reflexionen, nicht vom diffusen Licht
    vec3 color = base * (ambient * ao + kSunColor * 1.25 * diffuse);

    // Haut: Licht scheint rötlich durch, auch kurz hinter der Schattengrenze
    if (material == kSkin) color += albedo * vec3(0.28, 0.07, 0.04) * smoothstep(-0.4, 0.3, ndl);
    // Pflanzen: von hinten beschienen leuchten sie gelbgrün (wie das Laub, leaves.frag)
    if (material == kPlant) {
        float through = max(-ndl, 0.0) * 0.35 + pow(max(dot(-v, l), 0.0), 2.0);
        color += vec3(0.14, 0.24, 0.04) * kSunColor * through * mix(0.35, 1.0, sunVisible);
    }

    // Fackeln (Punktlichter); Pflanzen lassen von hinten durch. Gebackene Verdeckung nur zur Hälfte: ein Licht direkt
    // daneben erreicht auch Spalten
    color = addLocalLight(color, base * pointLighting(world, n, wrap, material == kPlant ? 0.5 : 0.0) *
                                     mix(1.0, occlusion, 0.5));

    // Glanzlicht (Blinn-Phong, normiert), bei Metall in der eigenen Farbe
    float spec = pow(max(dot(n, h), 0.0), shininess) * (shininess + 8.0) / 25.0 * specular * step(0.0, ndl) * sunVisible;
    vec3 specColor = material == kMetal ? mix(albedo, vec3(1.0), 0.25) : vec3(1.0);
    color += specColor * kSunColor * spec;

    // Metall spiegelt den Himmel (oben hell, unten Wiese)
    if (material == kMetal) {
        vec3 r = reflect(-v, n);
        vec3 env = r.y > 0.0 ? skyColor(r) : mix(vec3(0.08, 0.12, 0.05), scene.fogColor.rgb * 0.5, exp(r.y * 6.0));
        float fresnel = 0.35 + 0.65 * pow(1.0 - ndv, 5.0);
        color += env * mix(albedo, vec3(1.0), 0.2) * fresnel * 0.9;
    }

    // Randlicht vom Himmel: hebt die Figur vom Hintergrund ab
    color += scene.zenithColor.rgb * rim * pow(1.0 - ndv, 3.0) * (0.5 + 0.5 * n.y);

    return finalColor(color, world);
}

// Ohne Texturen (Figuren, Kleinkram): keine gebackene Verdeckung, Glanz nach Material
vec3 shadeCharacter(vec3 albedo, int material, vec3 world, vec3 normal) {
    return shadeCharacter(albedo, material, world, normal, 1.0, -1.0);
}

#endif
