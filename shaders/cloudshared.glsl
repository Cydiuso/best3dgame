// Shared by the cloud shaders (clouds.frag, cloudcomposite.frag) and lightshafts.frag (sun behind a cloud?); uNoise (3D
// noise) must be declared before.
// Fine noise that would be smaller than a pixel flickers (the noise texture has no mipmaps): then replace it by its
// mean. footprint = width of a pixel there (m), size = smallest shape in the noise (m)
float detailWeight(float footprint, float size) { return 1.0 - smoothstep(0.5 * size, 1.5 * size, footprint); }

// Marker in the cloud images (transmittance, otherwise 0..1): something stands in front of the cloud layer here. Such
// pixels count neither as the old image nor as a neighbor during upscaling – otherwise, where a moving tree or mountain
// just reveals sky, a bright strip "without cloud" would remain briefly (afterimage)
const float kCloudHidden = 2.0;

// Does something (tree, terrain) stand in front of this pixel that is nearer than the cloud layer? Then no cloud can be
// seen there – no matter what neighboring pixels of the smaller cloud image or the image of the last frame say.
// depth = depth of the scene (reversed-Z, 0 = sky), viewDistance = distance along the view axis (m), forward = view
// direction of the camera
bool cloudsHidden(float depth, float viewDistance, vec3 cam, vec3 dir, vec3 forward) {
    if (depth == 0.0) return false;
    float t = viewDistance / max(dot(dir, forward), 0.05); // distance along the ray
    if (cam.y > kCloudBottom && cam.y < kCloudTop) return false;
    float plane = cam.y < kCloudBottom ? kCloudBottom : kCloudTop;
    float entry = (plane - cam.y) / dir.y;
    return entry <= 0.0 || t < entry;
}

float remap(float x, float a, float b, float c, float d) { return c + (x - a) / (b - a) * (d - c); }

// Cloud at p, structure after Nubis (Schneider, Guerrilla): weather = cover there (cloudWeather).
// x = "profile": coarse shape, 0 at the edge .. 1 deep inside (the light is also based on it)
// y = density: the profile, eroded at the edges by fine noise (footprint < 0: only the profile, for light paths)
// How heavy the clouds are (0..1), by the cover: up to about half overcast loose fair-weather clouds (flat, thin,
// bright), only with a lot of cover tall, dense cumulus clouds with a dark bottom
float cloudHeaviness() { return smoothstep(0.45, 0.9, light.clouds.x); }

vec2 cloudDensity(vec3 p, float weather, float footprint) {
    float h = (p.y - kCloudBottom) / (kCloudTop - kCloudBottom);
    // Cumulus clouds: flat bottom; how high they tower depends on the cover (dense spots = towers). In fair weather
    // they stay flat (~600-900 m, cumulus humilis), towers only appear with a lot of cover
    float towers = weather * weather * mix(0.3, 1.0, cloudHeaviness());
    float top = mix(0.28, 1.0, towers);
    float profileH = smoothstep(0.0, 0.08, h) * (1.0 - smoothstep(top * 0.45, top, h));
    vec3 q = vec3(p.x + light.clouds.y, p.y, p.z + light.clouds.z);
    // Base shape (Perlin-Worley): connected bodies with round bulges
    float shape = textureLod(uNoise, q * vec3(1.0 / 3200.0, 1.0 / 2600.0, 1.0 / 3200.0), 0.0).g;
    // In fair weather the cover breaks up into smaller single clouds (~1 km): a finer base shape mixed in
    float fair = 1.0 - cloudHeaviness();
    if (fair > 0.0 && light.cloudScattering.w == 0.0) {
        float small = textureLod(uNoise, q * vec3(1.0 / 1200.0, 1.0 / 1000.0, 1.0 / 1200.0) + vec3(0.41, 0.0, 0.17), 0.0).g;
        shape = mix(shape, small, 0.45 * fair);
    }
    // Broken cloud banks for authored atmospheres. Use the same intermediate scale
    // for the coarse march and for self-shadowing to keep their silhouettes aligned.
    if (light.cloudScattering.w > 0.0) {
        float lobes = textureLod(uNoise, q / 680.0 + vec3(0.58, 0.19, 0.83), 0.0).g;
        shape += (lobes - 0.5) * 0.47;
    }
    float cover = sqrt(weather) * profileH; // real clouds there even at medium cover, not just shreds
    // Towards the ground and the top the profile fades out softly – otherwise there would be smooth cut faces there
    // into which the erosion cannot eat anything
    float fade = smoothstep(0.0, 0.12, h) * (1.0 - smoothstep(top * 0.55, top, h));
    // Rises quickly to 1: even small clouds have a solid core that the erosion does not eat away completely
    float profile = clamp(remap(shape, 1.0 - cover, 1.0 - cover * 0.6, 0.0, 1.0), 0.0, 1.0) * fade;
    if (profile <= 0.0 || footprint < 0.0) return vec2(profile);
    // Erosion: fine noise eats into the edges – Remap(profile, noise, 1, 0, 1). Billowy at the top: eaten between the
    // billows (the cloud grows); wispy at the bottom: the other way round, eaten in the billows (evaporates)
    // Three sizes: puffs of ~100 m, smaller ones of ~35 m inside (cauliflower), fine fibers of ~12 m at the edge; each
    // faded out softly in the distance (the finest only near – otherwise it flickers)
    float coarseBillow = textureLod(uNoise, q / 420.0 + vec3(0.37, 0.11, 0.73), 0.0).r;
    float fineBillow = textureLod(uNoise, q / 150.0 + vec3(0.71, 0.29, 0.53), 0.0).r;
    float wispWeight = detailWeight(footprint, 5.0);
    float wisp = wispWeight > 0.0 ? textureLod(uNoise, q / 52.0 + vec3(0.13, 0.61, 0.29), 0.0).r : 0.5;
    float billow = mix(0.5, coarseBillow, detailWeight(footprint, 40.0)) * 0.58
                 + mix(0.5, fineBillow, detailWeight(footprint, 15.0)) * 0.3
                 + mix(0.5, wisp, wispWeight) * 0.12;
    // Top/bottom measured in the own cloud (h / top), not in the whole layer: a flat fair-weather cloud would otherwise
    // have almost only the transition and stay smooth
    float within = h / top;
    float noise = mix(billow, 1.0 - billow, smoothstep(0.08, 0.6, within)) * mix(0.8, 0.95, fair); // frizzier
    float density = clamp(remap(profile, noise, 1.0, 0.0, 1.0), 0.0, 1.0);
    // Bottoms softer; fair-weather clouds a bit thinner (but the edges stay solid – otherwise the puffs wash out)
    return vec2(profile, density * mix(0.6, 1.0, smoothstep(0.0, 0.35, within)) * mix(0.85, 1.0, cloudHeaviness()));
}

// Henyey-Greenstein: how much light is scattered in the view direction (1 = evenly in all directions)
float henyeyGreenstein(float mu, float g) {
    return (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * mu, 1.5);
}

// Cirrus clouds: thin ice at ~9 km altitude. Two kinds as in the real sky: long, soft streaks (cirrus, pulled by the
// high-altitude wind) and softly patterned fields (cirrocumulus). A surface instead of a volume – you only see through
// it; hence computed at full resolution when blending (cloudcomposite.frag), sharp and without history. Own large-scale
// distribution (not bound to the cumulus clouds); they move faster with the wind (it blows stronger up there).
// pixelAngle: width of a pixel (radians), against flicker.
// rgb = light (multiplied by opacity), a = opacity.
// Streaks of the cirrus clouds in wind direction wind (unit vector): somewhat stretched, finer fibers inside; 0..1.
// seed shifts the third axis of the noise texture (other streaks, slow change of shape)
float cirrusStreaks(vec2 xz, vec2 wind, float footprint, float seed) {
    vec2 r = vec2(dot(xz, wind), dot(xz, vec2(-wind.y, wind.x)));
    float streaks = textureLod(uNoise, vec3(r.x / 9000.0, 0.67 + seed, r.y / 3000.0), 0.0).g;
    float fibers = textureLod(uNoise, vec3(r.x / 3600.0, 0.83 + seed * 1.3, r.y / 1000.0), 0.0).g;
    float s = mix(0.5, streaks, detailWeight(footprint, 180.0)) * 0.75 + mix(0.5, fibers, detailWeight(footprint, 80.0)) * 0.3;
    return smoothstep(0.3, 0.9, s);
}

const float kCirrusHeight = 9000.0;
vec4 cirrus(vec3 cam, vec3 dir, float mu, float pixelAngle) {
    if (dir.y < 0.01) return vec4(0.0);
    float t = (kCirrusHeight - cam.y) / dir.y;
    vec2 xz = cam.xz + dir.xz * t + light.clouds.yz * 1.8;
    // The veils change their shape slowly: the third axis of the noise textures moves with time (from the wind offset,
    // so from the server time – the same for everyone). A full cycle takes about 100 min.
    float evolve = length(light.clouds.yz) / 60000.0;
    // Only in places: fields of a few kilometers, clear sky in between. How much of it is decided by the weather
    // (light.clouds.w, 0 = no veils)
    float field = latticeNoise(xz / 16000.0 + vec2(13.0, 5.0)) * 0.7 + latticeNoise(xz / 6000.0 + vec2(3.0, 9.0)) * 0.3;
    float cover = light.clouds.w;
    float amount = smoothstep(0.95 - 0.6 * cover, 1.15 - 0.5 * cover, field) * smoothstep(0.0, 0.1, cover);
    if (amount < 0.01) return vec4(0.0);
    // Width of a pixel on the layer (seen at a grazing angle it gets longer)
    float footprint = t * pixelAngle / sqrt(max(dir.y, 0.05));
    // Wide, soft areas determine where veils are; streaks or softly patterned fields inside
    float veil = textureLod(uNoise, vec3(xz.x / 26000.0, 0.31 + evolve, xz.y / 17000.0), 0.0).g;
    float mask = smoothstep(0.4, 0.75, veil) * amount;
    if (mask <= 0.0) return vec4(0.0);
    // The high-altitude wind does not blow the same everywhere: crossfade between two directions over the sky. With
    // only one direction all streaks would converge perspectively onto the same vanishing point.
    float turn = smoothstep(0.3, 0.7, latticeNoise(xz / 22000.0 + vec2(71.0, 19.0)));
    float streaks = mix(cirrusStreaks(xz, vec2(0.8, 0.6), footprint, evolve),
                        cirrusStreaks(xz, vec2(-0.26, 0.97), footprint, 0.11 + evolve), turn);
    // Fields with a soft, irregular pattern (cirrocumulus from afar): connected cloudlets from the Perlin-Worley base
    // shape, large and with little contrast – small, hard dots would look like salt on the veil.
    // The third axis of the noise texture moves slowly with the place, otherwise the pattern would repeat visibly.
    float slice = latticeNoise(xz / 3000.0 + vec2(5.0, 23.0));
    float mottle = textureLod(uNoise, vec3(xz.x / 2600.0, 0.13 + slice * 0.5 + evolve, xz.y / 2200.0), 0.0).g;
    mottle = mix(0.5, smoothstep(0.25, 0.8, mottle), detailWeight(footprint, 120.0));
    float mottleArea = smoothstep(0.45, 0.7, latticeNoise(xz / 15000.0 + vec2(41.0, 7.0)));
    // Streaks: thin veil with bright bands; patterned fields: somewhat denser, softly mottled
    float d = mask * mix(mix(0.25, 1.0, streaks), mix(0.5, 1.0, mottle) * mix(0.75, 1.0, streaks), mottleArea);
    // Thinner towards the horizon (otherwise a flat cover up to the edge)
    float alpha = d * 0.5 * smoothstep(0.02, 0.2, dir.y);
    // Ice scatters strongly forwards: bright around the sun; otherwise sun and sky mixed (pink/orange in the evening)
    vec3 col = kSunColor * (0.7 + 0.6 * henyeyGreenstein(mu, 0.6) * 0.3) + light.ambientSky.rgb * 0.8;
    col = mix(col, fogColorToward(dir), fogAmount(cam + dir * min(t, 30000.0)) * 0.7);
    col *= 1.0 - 0.7 * light.ambientSky.a; // at night only weakly lit by the moon
    return vec4(col * alpha, alpha);
}
