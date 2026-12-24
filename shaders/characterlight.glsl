// Lighting of the figures and objects (character.frag, model.frag): per material soft ambient light, gloss, rim light,
// sun with shadows, torches, fog. Include after common.glsl and shadow.glsl.
#ifndef CHARACTERLIGHT_GLSL
#define CHARACTERLIGHT_GLSL

// Material in the red channel of the vertex color: red = base color + 2 * material (src/models/PlayerModel.cpp,
// PropModels.cpp)
const int kCloth = 0;
const int kSkin = 1;
const int kMetal = 2;
const int kLeather = 3;
const int kGlossy = 4; // eyes, gems
const int kHair = 5;
const int kPlant = 6; // leaves, stalks: thin, light shines through
const int kStone = 7; // stone, wood on the ground: rough; wet close to the water (darker, glossy)
const int kGlow = 8;  // glows by itself (eyes of the forest creatures, crystal of the nexus): color unlit, only fog

// Finished color (with fog and grading) of a point world with base color albedo (linear) and normal normal.
// occlusion: baked occlusion 0..1 (darkens ambient light and torches, 1 = none); roughness: roughness 0..1 from a
// texture (determines gloss and its sharpness), < 0 = values of the material
vec3 shadeCharacter(vec3 albedo, int material, vec3 world, vec3 normal, float occlusion, float roughness, float metallic, vec3 fiber) {
    vec3 n = normalize(normal);
    vec3 v = normalize(scene.cameraPosTime.xyz - world);
    if (dot(n, v) < 0.0) n = -n; // inner sides (e.g. hat brim from below)
    vec3 l = scene.sunDir.xyz;
    vec3 h = normalize(l + v);
    float ndl = dot(n, l);
    float ndv = max(dot(n, v), 0.0);

    // Per material: soft ambient light (wrap), gloss, gloss sharpness, rim light
    float wrap = 0.15, specular = 0.04, shininess = 16.0, rim = 0.12;
    if (material == kSkin)    { wrap = 0.45; specular = 0.10; shininess = 24.0; rim = 0.18; }
    if (material == kMetal)   { wrap = 0.0;  specular = 0.90; shininess = 60.0; rim = 0.25; }
    if (material == kLeather) { wrap = 0.1;  specular = 0.18; shininess = 20.0; rim = 0.12; }
    if (material == kGlossy)  { wrap = 0.1;  specular = 1.20; shininess = 120.0; rim = 0.10; }
    if (material == kHair)    { wrap = 0.25; specular = 0.12; shininess = 10.0; rim = 0.22; }
    if (material == kPlant)   { wrap = 0.5;  specular = 0.06; shininess = 12.0; rim = 0.05; }
    if (material == kStone)   { wrap = 0.1;  specular = 0.03; shininess = 8.0;  rim = 0.04; }
    // Keep fractional metal coverage, including the averages in distant mip levels.
    // Rough surfaces have broader, weaker reflections of both sun and local lights.
    if (roughness >= 0.0) {
        float smooth01 = 1.0 - roughness;
        shininess = mix(6.0, 96.0, smooth01 * smooth01);
        specular = mix(0.025 + 0.18 * smooth01 * smooth01, 0.9 - 0.65 * roughness, metallic);
        wrap = mix(wrap, 0.0, metallic);
        rim = mix(rim, 0.20, metallic);
    }
    // Wet at the pond (like the shore strip in the terrain, terrain.frag): darker and smoother up to just above the
    // water level – wet stone shines, dry stone is matte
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
    // Slight occlusion towards the bottom (armpits, inner sides, under the chin), plus the baked one
    float ao = mix(0.75, 1.0, smoothstep(-0.8, 0.4, n.y)) * occlusion;

    vec3 base = albedo * mix(1.0, 0.45, metallic);
    vec3 color = base * (ambient * ao + kSunColor * 1.25 * diffuse);

    // Skin: light shines through reddish, also briefly behind the shadow border
    if (material == kSkin) color += albedo * vec3(0.28, 0.07, 0.04) * smoothstep(-0.4, 0.3, ndl);
    // Plants: lit from behind they glow yellow-green (like the leaves, leaves.frag)
    if (material == kPlant) {
        float through = max(-ndl, 0.0) * 0.35 + pow(max(dot(-v, l), 0.0), 2.0);
        color += vec3(0.14, 0.24, 0.04) * kSunColor * through * mix(0.35, 1.0, sunVisible);
    }

    vec3 specColor = mix(vec3(1.0), mix(albedo, vec3(1.0), 0.25), metallic);
    vec3 gloss = specColor * ((shininess + 8.0) / 25.0 * specular);
    // Evaluate the highlight in the same cluster traversal as the diffuse term.
    // Figures without a roughness map retain their diffuse-only local lighting.
    bool strands = dot(fiber, fiber) > 0.0;
    if (strands && roughness < 0.0) roughness = 0.48;
    float alpha = max(0.065, roughness * roughness);
    vec3 f0 = mix(vec3(0.04), albedo, metallic);
    PointSurface surface = PointSurface(base, v, f0, roughness >= 0.0 ? alpha * alpha : 0.0, fiber);
    vec3 local = pointLighting(world, n, wrap, material == kPlant ? 0.5 : 0.0, surface);
    color = addLocalLight(color, local * mix(1.0, occlusion, 0.5));

    float spec = pow(max(dot(n, h), 0.0), shininess) * step(0.0, ndl) * sunVisible;
    if (strands) color += kSunColor * fiberGloss(fiber, n, h, roughness, base) * max(ndl, 0.0) * sunVisible;
    else color += gloss * kSunColor * spec;

    // Rough metal reflects a diffuse approximation of the environment. Avoid sharp
    // horizon lines and sun halos across brushed or oxidized surfaces.
    if (metallic > 0.0) {
        vec3 r = reflect(-v, n);
        vec3 env = r.y > 0.0 ? skyColor(r) : mix(vec3(0.08, 0.12, 0.05), scene.fogColor.rgb * 0.5, exp(r.y * 6.0));
        float blur = max(roughness, 0.0);
        env = mix(env, ambient, blur * (2.0 - blur));
        float fresnel = 0.35 + 0.65 * pow(1.0 - clamp(ndv, 0.0, 1.0), 5.0);
        color += env * mix(albedo, vec3(1.0), 0.2) * (fresnel * 0.9 * metallic * occlusion);
    }

    // Rim light from the sky: sets the figure off against the background
    color += scene.zenithColor.rgb * rim * pow(1.0 - ndv, 3.0) * (0.5 + 0.5 * n.y);

    return finalColor(color, world);
}

// Without textures (figures, small details): no baked occlusion, gloss by material
vec3 shadeCharacter(vec3 albedo, int material, vec3 world, vec3 normal) {
    return shadeCharacter(albedo, material, world, normal, 1.0, -1.0, material == kMetal ? 1.0 : 0.0, vec3(0));
}

#endif
