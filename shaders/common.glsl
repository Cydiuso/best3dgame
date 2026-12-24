// Shared code of the world shaders (included via #include).
// Compiled with -DRAY_SHADOWS it becomes the variant with ray-traced shadows, with -DMAP_SHADOWS the one with shadow
// maps (see shadow.glsl). (For ray tracing GL_EXT_ray_query must be in the main file before the #include.)
#if defined(RAY_SHADOWS) || defined(MAP_SHADOWS)
const bool kSunShadows = true; // sunVisibility() returns real shadows
#else
const bool kSunShadows = false;
#endif

// Shader detail "simple" (Renderer::setSimpleShading, TargetFormat::simpleShading): set when creating the pipeline.
// Expensive details (many noise layers, extra texture accesses) then drop out – for weak GPUs and phones whose pixel
// shaders otherwise cost most of the frame time
layout(constant_id = 1) const bool kSimpleShading = false;

// What the ground of the landscape looks like (a project says it with its templates "landscape" and "material"), must
// match GroundPalette in src/renderer/GroundLook.h: the colors (rgb, linear) the large-scale ground is mixed of, in w
// other values. Everything that shows the ground reads these: terrain near and far, grass, water.
struct GroundLook {
    vec4 flatMoist, flatMiddle, flatLight, flatPale; // flat open ground: shades of its patches. w: share of the relief of
                                                     // its picture in the color, in the normal; amount of the patches with
                                                     // the picture of kPlantGround, of dry spots with bare soil
    vec4 flatSparse;                                 // ... where little grows; w = 1: flowers in the grass
    vec4 flatHigh, flatHighDry;                      // ... above the tree line: factor on the grass color; dry patches.
                                                     // w of flatHigh: how much the hue of all ground varies (0..1);
                                                     // of flatHighDry: what of the picture is left in the distance
    vec4 grassLush, grassDry, grassDark;             // patches of the grass; w of grassLush = factor on its height
    vec4 grassShort, grassTall, grassStraw, grassDeep, grassTip; // hues of single tufts, dry blade tips
    vec4 bareSpot, bareDry, bareMoist, bareSlope;    // bare soil; w of bareDry = amount of open cores in the grass
    vec4 plantsDeep, plantsLitter, plantsDry, plantsTrunk, plantsEdge; // ground under plants, at a trunk, at the edge
    vec4 farPlants;                                  // plants on far slopes; w = amount
    vec4 steepCool, steepWarm, steepDark, steepGrowth; // steep rock, large patches; growth on it (factor)
    vec4 loose;                                      // loose slopes
    vec4 high;                                       // high ground; w = from this height on (m above the valley)
    vec4 shore;
    vec4 waterBody, waterScatter, waterAbsorb;       // own color, light scattered in it, absorption per m
    vec4 place[7];                                   // per place (terrainmaterials.glsl): x = m per tile, y = gloss
};

// must match SceneConstants in src/renderer/SceneConstants.h
layout(push_constant) uniform Scene {
    mat4 viewProj;
    vec4 cameraPosTime; // xyz = camera, w = time in s
    vec4 fogColor;      // rgb = horizon/fog color (linear), a = near plane of the camera (m)
    vec4 sunDir;        // xyz = direction to the sun (normalized), w = 1: scene copy (depth) valid in this frame,
                        // -1: the reflection probe is being drawn (without wind), -2: planar reflection
                        // (mirrorclip.glsl)
    vec4 zenithColor;   // rgb = sky color at the top (linear), a = far plane of the camera (m)
} scene;
// scene.sunDir is the main light source: the sun during the day, the moon at night (also for the shadows)
// Light of this frame (time of day), must match FrameLightData in src/renderer/Renderer.cpp
layout(set = 0, binding = 0) uniform FrameLight {
    vec4 keyColor;      // rgb = color and strength of the main light source (noon sun ~ 1, 0.87, 0.68)
    vec4 ambientSky;    // rgb = sky light from above, a = night 0..1 (stars)
    vec4 ambientGround; // rgb = light reflected from the ground
    vec4 sunDisc;       // xyz = direction to the sun, w = visibility of the disc
    vec4 moon;          // xyz = direction to the moon, w = phase (0 new moon, 0.5 full moon)
    vec4 moonVisible;   // x = visibility of the moon disc
    vec4 cloudScattering; // rgb direct light on clouds, w = authored atmosphere
    vec4 clouds;        // x = cover 0..1, yz = offset by the wind (m), w = cirrus 0..1
    mat4 cloudPrevViewProj; // camera of the last frame (clouds.frag: temporal smoothing)
    vec4 cloudHistory;  // x = frame counter 0..63, y = 1: cloud image of the last frame valid, zw = wind since then (m)
    vec4 cloudQuality;  // detail level of the clouds: x = full samples per ray, y = steps of the light path, z = factor fine step size
    vec4 shafts;        // light shafts: x = 0 off / 1 screen space / 2 + volumetric, y = 1: cloud image valid, z = strength
    vec4 wind;          // xy = direction it blows to (x, z of the world), z = strength 0..1, w = gust pattern offset x (m)
    vec4 windGust;      // x = gust pattern offset z (m), y = ground fog 0..1 (dense in the morning, SkyLight.cpp),
                        // z = mist 0..1 (weather: about 100 m of sight at 1), w = rain 0..1
    vec4 pond;          // xz = center of the pond, y = water level (m), w = radius (0 = no pond)
    vec4 debug;         // x = water view: 0 normal, 1 Fresnel, 2 normals, 3 only reflection, 4 SSR confidence;
                        // y = image view (Renderer::setPostView): 1 = only ambient occlusion;
                        // z = 1: ssaoapply.frag transfers the scene copy (without MSAA), w = 1: occlusion applies
    vec4 mirror;        // planar reflection: x = height of the water surface (m), y = 1: mirror image valid in this frame
    vec4 grassBendArea; // grass gives way: rectangle around all points (min x, min z, max x, max z; m), empty = none
    vec4 terrainShadow; // terrain shadow map (terrainShade): xy = corner (m), z = 1 / edge length (1/m), w = 1: valid
    vec4 grassContact;  // contact shadows of the grass (terrain.frag): xy = corner (m), z = 1 / edge length (1/m), w = 1: valid
    vec4 grassBenders[64]; // xyz foot point (m), w strength 0..1 (unused: 0); kMaxGrassBenders in GrassData.h
    GroundLook ground;     // the ground of the landscape
} light;

// Point lights by clusters (clustered forward, src/renderer/lighting/LightClusters.h). Must match GpuPointLights. Per
// cluster (tile of the image x depth slice) a list of the lights that reach it.
const int kLightTilesX = 16, kLightTilesY = 9, kLightSlices = 24, kMaxPointLights = 256;
const float kLightFar = 300.0; // m, LightClusters::kFar
struct PointLightData {
    vec4 posRadius;   // xyz position (m), w range (m)
    vec4 colorShadow; // rgb color x strength (linear), a shadow index (-1 = none; for later)
};
layout(set = 0, binding = 1, std430) readonly buffer PointLights {
    mat4 view;     // camera the clusters apply to
    vec4 frustum;  // x, y = tan(half field of view) horizontal, vertical; z = slices per ln(depth); w = near limit (m)
    uvec4 counts;  // x = number of lights
    PointLightData lights[kMaxPointLights];
    uint clusters[kLightTilesX * kLightTilesY * kLightSlices]; // bits 0-23 first index, 24-31 count
    uint indices[];
} pointLights;

// Terrain shadow map (src/renderer/lighting/TerrainShadow.h): r = height from which the sun comes over the mountains
// (m), g = distance of the occluding mountain (m)
layout(set = 0, binding = 2) uniform sampler2D uTerrainShadow;

// ---------------------------------------------------------------------------
// Noise
// ---------------------------------------------------------------------------
uint hashU(uvec2 p) {
    uint h = p.x * 1597334673u ^ p.y * 3812015801u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    h *= 0x297a2d39u;
    h ^= h >> 15;
    return h;
}

// Random value 0..1 per integer cell
float hash12(vec2 p) {
    return float(hashU(uvec2(ivec2(floor(p))))) * (1.0 / 4294967295.0);
}

// Smooth value noise 0..1
float valueNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = hash12(i);
    float b = hash12(i + vec2(1, 0));
    float c = hash12(i + vec2(0, 1));
    float d = hash12(i + vec2(1, 1));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fbm(vec2 p) {
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += amp * valueNoise(p);
        p = p * 2.03 + 17.1;
        amp *= 0.5;
    }
    return sum / 0.9375;
}

// The same value noise from the texture (src/renderer/passes/NoiseLattice.h): per grid cell it holds the value of
// hash12, the four corners come with one access. The same pattern as valueNoise (rounded to 8 bits), but without the
// four integer hashes – for everything that is noised often per pixel (terrain, water, cloud shadows, haze). Only in
// pipelines with set 0 (FrameLight); bake shaders and whatever must match the C++ code exactly (wind) use valueNoise.
layout(set = 0, binding = 5) uniform sampler2D uNoiseLattice;
const float kNoiseLatticeSize = 2048.0; // NoiseLattice::kSize

float latticeNoise(vec2 p) {
    vec2 i = floor(p);
    vec2 f = p - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    // Point between the four texels of the cell: textureGather returns (0,1), (1,1), (1,0), (0,0)
    vec4 g = textureGather(uNoiseLattice, (i + 1.0) / kNoiseLatticeSize);
    return mix(mix(g.w, g.z, u.x), mix(g.x, g.y, u.x), u.y);
}

float latticeFbm(vec2 p) {
    float sum = 0.0, amp = 0.5;
    for (int i = 0; i < 4; ++i) {
        sum += amp * latticeNoise(p);
        p = p * 2.03 + 17.1;
        amp *= 0.5;
    }
    return sum / 0.9375;
}

// ---------------------------------------------------------------------------
// Wind (src/world/Wind.h): direction and strength of the frame, gusts as patches that move over the land with the wind.
// gustNoise/windGust compute exactly as in Wind.cpp (same hash) – the sound hears the gust the grass shows.
// ---------------------------------------------------------------------------
const float kWindGustCell = 32.0; // m, as in Wind.h
const int   kWindGustCells = 64;

// Value noise, repeats after period cells (power of two): this way the pattern can be shifted seamlessly
float gustNoise(vec2 p, int period) {
    vec2 i = floor(p), f = p - i;
    vec2 u = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i);
    int m = period - 1;
    float a = float(hashU(uvec2(c & m))) * (1.0 / 4294967295.0);
    float b = float(hashU(uvec2((c + ivec2(1, 0)) & m))) * (1.0 / 4294967295.0);
    float d0 = float(hashU(uvec2((c + ivec2(0, 1)) & m))) * (1.0 / 4294967295.0);
    float d1 = float(hashU(uvec2((c + ivec2(1, 1)) & m))) * (1.0 / 4294967295.0);
    return mix(mix(a, b, u.x), mix(d0, d1, u.x), u.y);
}

// Gust at xz: 0 (between the gusts) .. 1 (in the middle of a gust)
float windGust(vec2 xz) {
    vec2 p = (xz - vec2(light.wind.w, light.windGust.x)) / kWindGustCell;
    float n = 0.65 * gustNoise(p, kWindGustCells) + 0.35 * gustNoise(p * 2.0 + 0.5, kWindGustCells * 2);
    return smoothstep(0.35, 0.75, n);
}

// Local strength including gust (0..~1.4), like windLocal in Wind.h
float windLocal(vec2 xz) { return light.wind.z * (0.55 + 0.9 * windGust(xz)); }

// 0 while the reflection probe is being drawn: trees and grass stand still there (its faces are only redrawn now and
// then – with wind the mirror image would jump from pose to pose), otherwise 1
float windActive() { return scene.sunDir.w < -0.5 && scene.sunDir.w > -1.5 ? 0.0 : 1.0; } // probe: without wind

// Local direction: that of the frame, twisted by up to ±10° (patches of a good 100 m, moving with the gusts; 16 cells
// of 128 m = the same repetition as the gust pattern) – not everything leans exactly parallel
vec2 windDir(vec2 xz) {
    float turn = (gustNoise((xz - vec2(light.wind.w, light.windGust.x)) / 128.0 + 7.5, 16) - 0.5) * 0.35;
    float c = cos(turn), s = sin(turn);
    return vec2(c * light.wind.x - s * light.wind.y, s * light.wind.x + c * light.wind.y);
}

// ---------------------------------------------------------------------------
// Sky, fog, light
// ---------------------------------------------------------------------------
// Color of the main light source: warm sun, reddish in the evening, cool moonlight at night (src/game/SkyLight.cpp).
// Ambient light deliberately weak so shadows stay rich (art design: more painting than summer brochure).
#define kSunColor (light.keyColor.rgb)

// Ambient light from the direction of the normal: sky at the top (cool), reflected from the ground at the bottom (warm,
// dark)
vec3 ambientLight(vec3 n) {
    return mix(light.ambientGround.rgb, light.ambientSky.rgb, n.y * 0.5 + 0.5);
}

#include "tonemap.glsl"

// Shared color grading for everything the world draws (sky, terrain, trees, figures): during the day only removes a
// little saturation (the color tables in post.frag make the colors strong and steer them; very strong colors should not
// tip into garish). Colors linear.
// At night additionally paler and slightly bluish – that is how the eye sees in the dark (colors disappear first). Not
// in the glow of a torch: there the eye sees colors again, the warm light should stay warm (gLocalLightShare).
// Linear (may be applied to added or premultiplied light).
float gLocalLightShare = 0.0; // share of the point lights in the brightness of this pixel (addLocalLight), 0..1
vec3 gradeLinear(vec3 col) {
    float luma = dot(col, vec3(0.2126, 0.7152, 0.0722));
    float night = light.ambientSky.a * (1.0 - gLocalLightShare);
    vec3 grey = luma * mix(vec3(1.0), vec3(0.78, 0.88, 1.15), night);
    return max(mix(grey, col, mix(0.95, 0.45, night)), 0.0);
}

// Last color stage of every world shader: only the grading. The image is an HDR intermediate image (RGBA16F, values
// above 1 are preserved); the shoulder (tonemap.glsl), bloom, LUT and vignette come afterwards in one pass over the
// whole image (post.frag, PostProcess)
vec3 grade(vec3 col) { return gradeLinear(col); }

// For premultiplied color (clouds: light already times cover): the color itself is graded, not the product
vec3 gradePremultiplied(vec3 col, float coverage) {
    return coverage > 1e-4 ? grade(col / coverage) * coverage : vec3(0.0);
}

// Sky color in the view direction (without the sun disc)
vec3 skyColor(vec3 dir) {
    dir = normalize(dir);
    vec3 col = mix(scene.fogColor.rgb, scene.zenithColor.rgb, pow(clamp(dir.y, 0.0, 1.0), 0.45));
    if (light.cloudScattering.w > 0.0)
        col = mix(scene.fogColor.rgb, scene.zenithColor.rgb, smoothstep(0.10, 0.76, dir.y));
    // somewhat darker below the horizon (only seen beyond the terrain, there is fog there anyway)
    col = mix(col, scene.fogColor.rgb * 0.85, clamp(-dir.y * 4.0, 0.0, 1.0));
    // Halo around the sun (larger and warmer in the evening) and a small, cool one around the moon
    float s = max(dot(dir, light.sunDisc.xyz), 0.0);
    col += vec3(1.0, 0.85, 0.6) * (pow(s, 8.0) * 0.20 + pow(s, 64.0) * 0.35) * light.sunDisc.w;
    float m = max(dot(dir, light.moon.xyz), 0.0);
    float lit = 0.5 - 0.5 * cos(6.2831853 * light.moon.w);
    col += vec3(0.55, 0.62, 0.8) * pow(m, 48.0) * 0.12 * lit * light.moonVisible.x;
    return col;
}

// Density of a fog layer that gets exponentially thinner upwards, integrated over the segment cam -> p (exact).
// density: per m at height 0, falloff: 1 / scale height (m). Result: optical depth (haze = 1 - exp(-result))
float layerDepth(vec3 cam, vec3 p, float density, float falloff) {
    float d = length(p - cam);
    float camDensity = density * exp(-cam.y * falloff);
    float k = (p.y - cam.y) * falloff;
    float alongRay = abs(k) > 1e-3 ? (1.0 - exp(-k)) / k : 1.0; // mean density along the segment
    return d * camDensity * alongRay;
}

// Aerial perspective: share of haze between camera and worldPos (0..1). Two layers:
// - haze: clear at km distances, denser at valley height than above (peaks stay clearer)
// - ground fog: only in the lowest dozen meters (scale height 40 m), dense in the morning, a trace during the day
// (light.windGust.y) – valley floor and meadows blur at a few hundred meters, tree crowns and slopes above stay clear.
// Patchy (moist hollows, clearer spots), by the place of the target; replaces a uniform near haze that lay over
// everything as a gray veil.
float fogAmount(vec3 worldPos) {
    vec3 cam = scene.cameraPosTime.xyz;
    const float kDensity = 1.0 / 6000.0; // per m at valley height: ~49 % haze after 4 km, ~74 % after 8 km
    const float kFalloff = 1.0 / 800.0;  // every 800 m higher only a good third as dense
    float haze = layerDepth(vec3(cam.x, max(cam.y, 0.0), cam.z), worldPos, kDensity, kFalloff);
    // Ground fog: ~7 % over 500 m of valley floor during the day, ~25 % in the morning; patchy 0.3..1.7 times
    float patches = mix(0.3, 1.7, latticeNoise(worldPos.xz / 350.0 + 17.0));
    float groundDensity = mix(1.0 / 9000.0, 1.0 / 1800.0, light.windGust.y) * patches;
    float ground = layerDepth(cam, worldPos, groundDensity, 1.0 / 40.0);
    // Mist of the weather (light.windGust.z): one dense layer over the whole land, thinning over a few hundred metres
    // of height - at 1 the forest fades out after about a hundred metres, the peaks above the valley stay grey shapes
    float mist = light.windGust.z;
    float mistDepth = mist > 0.0 ? layerDepth(cam, worldPos, mist * sqrt(mist) / 40.0, 1.0 / 220.0) : 0.0;
    return clamp(1.0 - exp(-haze - min(ground, 3.0) - mistDepth), 0.0, 1.0);
}

// Color of the haze in the view direction: lighter and warmer towards the sun (light is scattered forwards in the haze)
// – with the same halo as the sky (skyColor), otherwise an edge between terrain and sky would show at the horizon
vec3 fogColorToward(vec3 dir) {
    float s = max(dot(normalize(dir), light.sunDisc.xyz), 0.0);
    return scene.fogColor.rgb + vec3(1.0, 0.85, 0.6) * pow(s, 8.0) * 0.20 * light.sunDisc.w;
}

vec3 applyFog(vec3 col, vec3 worldPos) {
    return mix(col, fogColorToward(worldPos - scene.cameraPosTime.xyz), fogAmount(worldPos));
}

// ---------------------------------------------------------------------------
// Clouds (layer kCloudBottom..kCloudTop m; drawn in clouds.frag)
// ---------------------------------------------------------------------------
// Bottom low enough that mountains reach into the clouds; room at the top for towering cumulus clouds
const float kCloudBottom = 900.0, kCloudTop = 3800.0;

// Which of the four pixels of a 2x2 block in the fine cloud image is recomputed in this frame (0/1 per axis); diagonal
// order so gaps fill quickly (clouds.frag, cloudresolve.frag)
vec2 cloudSubPixel() {
    int k = int(light.cloudHistory.x) & 3;
    return vec2(k == 1 || k == 2 ? 1.0 : 0.0, k == 1 || k == 3 ? 1.0 : 0.0);
}

// Where clouds are (0..1), large-scale: moves with the wind, amount by the cover (light.clouds.x). Shared by the clouds
// themselves and their shadows on the ground, so both match.
// Over the mountains (from ~1.5 km from the valley core, heightmap) somewhat more clouds form: the air rises at the
// slopes there.
// The mountains do not move with the wind – hence without the wind offset.
float cloudWeather(vec2 xz) {
    // Fixed offset: puts the valley into an area with average cover at the start (without it, it would lie in a deep
    // hole of the noise and stay free for the first minutes until the wind pushes it on)
    vec2 p = (xz + light.clouds.yz + vec2(18000.0, 12000.0)) / 7000.0;
    // Large-scale (~7 km) denser and looser areas, single clouds (~1.5 km) in them that move over everything – also
    // over the valley, not only at the mountains
    float n = latticeNoise(p) * 0.4 + latticeNoise(p * 2.3 + 7.0) * 0.25 + latticeNoise(p * 4.7 + 3.0) * 0.35;
    float cover = light.clouds.x;
    float mountains = smoothstep(1200.0, 3500.0, length(xz)) * 0.05 * smoothstep(0.05, 0.4, cover);
    // Threshold by the distribution of n (median ~0.49, 10 %/90 % at ~0.32/0.66): so with cover c about the share c of
    // the sky gets clouds; closed at 1
    float lo = 0.68 - 0.4 * cover - 0.2 * smoothstep(0.7, 1.0, cover);
    return smoothstep(lo, lo + 0.12 + 0.2 * cover, n + mountains) * smoothstep(0.0, 0.08, cover);
}

// Shadow of the mountains at point p: 1 = free, 0 = a mountain stands between p and the sun (or moon). For large
// distances (mountains, hills from ~12 m) that shadow maps and the ray-tracing scene do not capture. The edge gets
// softer with the distance of the mountain (penumbra: the sun disc is ~0.5° large, plus the resolution of the map); it
// fades out towards the edge of the map. sunVisibility (shadow.glsl) includes it.
float terrainShade(vec3 p) {
    vec4 area = light.terrainShadow;
    if (area.w < 0.5) return 1.0;
    vec2 uv = (p.xz - area.xy) * area.z;
    float inside = min(min(uv.x, uv.y), min(1.0 - uv.x, 1.0 - uv.y)); // distance to the edge (share of the map)
    if (inside <= 0.0) return 1.0;
    vec2 s = textureLod(uTerrainShadow, uv, 0.0).rg;
    float width = 2.0 + s.y * 0.012; // m: half width of the penumbra
    float lit = smoothstep(-width, width, p.y - s.x + 0.5);
    return mix(1.0, lit, smoothstep(0.0, 0.04, inside));
}

// Cloud shadow at point p: 1 = free, smaller = a cloud stands between p and the sun (or moon). Soft and large-scale –
// only from the cover map, not from every cloud fiber.
float cloudShade(vec3 p) {
    if (light.clouds.x <= 0.01) return 1.0;
    vec3 l = scene.sunDir.xyz;
    float t = (0.5 * (kCloudBottom + kCloudTop) - p.y) / max(l.y, 0.08);
    vec2 xz = p.xz + l.xz * t;
    if (kSimpleShading) {
        // Simple: only the largest layer of cloudWeather (patches ~7 km) – the shadows still move with the wind and
        // follow the cover, only without the single clouds in it
        float n = latticeNoise((xz + light.clouds.yz + vec2(18000.0, 12000.0)) / 7000.0);
        float lo = 0.68 - 0.4 * light.clouds.x;
        return 1.0 - 0.7 * smoothstep(0.15, 0.7, smoothstep(lo - 0.15, lo + 0.1, n) * smoothstep(0.0, 0.08, light.clouds.x));
    }
    float w = cloudWeather(xz);
    return 1.0 - 0.7 * smoothstep(0.15, 0.7, w);
}

// Last step of every world shader: fog, then color grading
vec3 finalColor(vec3 col, vec3 worldPos) {
    return grade(applyFog(col, worldPos));
}

// Share of the grass tufts still standing at distance d (m, to the camera) – like grassKeep in src/renderer/GrassData.h
// (kGrassThinStart/kGrassThinEnd). Grass thins out, the ground takes over (terrain.frag).
float grassKeep(float d) { return 1.0 - smoothstep(15.0, 75.0, d); }

// Base color of the grass: large patches of lush, dry and dark grass (in a landscape without grass the shades of its
// flat ground). Ground and grass sprites use the same function so they match.
vec3 grassAlbedo(vec2 p) {
    // simple: one noise layer instead of four (same patch size, only smoother edges)
    float a = kSimpleShading ? latticeNoise(p * 0.015) : latticeFbm(p * 0.015);
    float b = kSimpleShading ? latticeNoise(p * 0.09 + 31.0) : latticeFbm(p * 0.09 + 31.0);
    vec3 albedo = mix(light.ground.grassLush.rgb, light.ground.grassDry.rgb, smoothstep(0.50, 0.72, a));
    return mix(albedo, light.ground.grassDark.rgb, smoothstep(0.45, 0.75, b) * 0.55);
}

// Sun + sky light from above / ground light from below; ao = occlusion (1 = free), sunVisible = share of the sunlight
// that arrives (shadow, 1 = full sun)
// indirect = occlusion of the ambient light only (contact: trunk foot, ground between grass, roots of the blades),
// leaves the sun untouched
vec3 lighting(vec3 albedo, vec3 n, float ao, float sunVisible, float indirect) {
    float sun = max(dot(n, scene.sunDir.xyz), 0.0) * sunVisible;
    vec3 ambient = ambientLight(n);
    // without shadows ao also replaces the missing shadow (under tree crowns), with them only the fine crevices
    return albedo * (ambient * ao * indirect + kSunColor * 1.3 * sun * mix(kSunShadows ? 0.85 : 0.5, 1.0, ao));
}
vec3 lighting(vec3 albedo, vec3 n, float ao, float sunVisible) { return lighting(albedo, n, ao, sunVisible, 1.0); }

// The diffuse-only overload below sets alpha2 to zero, so those passes
// need neither a view direction nor a specular calculation in their light loop.
struct PointSurface {
    vec3 diffuse;
    vec3 view;
    vec3 specular;
    float alpha2;
    vec3 fiber; // zero for ordinary surfaces
};

// Kajiya-Kay highlights. The outer cuticle produces a narrow reflection, with
// a broader tinted lobe shifted the other way by scattering within the fibers.
vec3 fiberGloss(vec3 axis, vec3 n, vec3 h, float roughness, vec3 base) {
    float shift = dot(n, h);
    vec2 tilt = dot(axis, h) + vec2(0.08, -0.16) * shift;
    vec2 lobes = exp(-tilt * tilt * vec2(1.0, 0.32) / max(0.006, roughness * roughness * 0.15));
    return (vec3(0.072) * lobes.x + (vec3(0.017) + 0.35 * base) * lobes.y) * max(shift, 0.0);
}

// A point light at world with normal n. Falloff by the square of the distance (+1 m², so it does not get infinitely
// bright close to the flame), softly to 0 towards the range (as in UE4: (1 - (d/r)^4)^2).
// wrap > 0: light wraps more softly around the shape (leaves, grass, skin); through: share that shines through from
// behind
vec3 pointLightAt(PointLightData p, vec3 world, vec3 n, float wrap, float through, PointSurface surface) {
    vec3 toLight = p.posRadius.xyz - world;
    float d2 = dot(toLight, toLight), r2 = p.posRadius.w * p.posRadius.w;
    if (d2 >= r2) return vec3(0.0);
    float fade = clamp(1.0 - (d2 * d2) / (r2 * r2), 0.0, 1.0);
    float attenuation = fade * fade / (d2 + 1.0);
    vec3 l = toLight * inversesqrt(max(d2, 1e-6));
    float ndl = dot(n, l);
    float facing = max((ndl + wrap) / (1.0 + wrap), 0.0) + through * max(-ndl, 0.0);
    vec3 response = surface.diffuse * facing;
    if (surface.alpha2 > 0.0 && ndl > 0.0) {
        vec3 h = l + surface.view;
        h *= inversesqrt(max(dot(h, h), 1e-6));
        if (dot(surface.fiber, surface.fiber) > 0.0) {
            float roughness = sqrt(sqrt(surface.alpha2));
            response += ndl * fiberGloss(surface.fiber, n, h, roughness, surface.diffuse);
            return p.colorShadow.rgb * attenuation * response;
        }
        float ndh = clamp(dot(n, h), 0.0, 1.0);
        // Trowbridge-Reitz distribution with Schlick visibility. At a grazing angle
        // a smooth floor reflects nearby lights in long, narrow highlights.
        float ndv = clamp(dot(n, surface.view), 0.001, 1.0);
        float a2 = surface.alpha2;
        float denom = ndh * ndh * (a2 - 1.0) + 1.0;
        float k = sqrt(a2) * 0.5;
        float visibility = 0.25 / (mix(ndv, 1.0, k) * mix(ndl, 1.0, k));
        float distribution = a2 / (denom * denom);
        float grazing = pow(1.0 - clamp(dot(l, h), 0.0, 1.0), 5.0);
        vec3 fresnel = mix(surface.specular, vec3(1.0), grazing);
        response += fresnel * min(50.0, ndl * distribution * visibility);
    }
    return p.colorShadow.rgb * attenuation * response;
}

// Adds the light of the point lights (already multiplied by the base color) and remembers its share of the brightness –
// how strongly the nightly desaturation applies depends on it (gradeLinear)
vec3 addLocalLight(vec3 col, vec3 added) {
    float a = dot(added, vec3(0.2126, 0.7152, 0.0722)), b = dot(col, vec3(0.2126, 0.7152, 0.0722));
    gLocalLightShare = clamp(a / max(a + b, 1e-5), 0.0, 1.0);
    return col + added;
}

// Sum of the point lights at world. If the point lies in the image of the camera,
// only the lights of its cluster; otherwise (mirror, probe, other camera) all – rare and then just slower.
vec3 pointLighting(vec3 world, vec3 n, float wrap, float through, PointSurface surface) {
    uint count = pointLights.counts.x;
    if (count == 0u) return vec3(0.0);
    vec3 v = (pointLights.view * vec4(world, 1.0)).xyz;
    float depth = -v.z; // distance in front of the camera (m)
    vec2 ndc = v.xy / (max(depth, 1e-4) * pointLights.frustum.xy);
    vec3 sum = vec3(0.0);
    if (depth > 0.0 && abs(ndc.x) <= 1.0 && abs(ndc.y) <= 1.0) {
        if (depth > kLightFar) return sum;
        int slice = depth <= pointLights.frustum.w ? 0
                  : min(int(log(depth / pointLights.frustum.w) * pointLights.frustum.z), kLightSlices - 1);
        ivec2 tile = clamp(ivec2(floor((ndc * 0.5 + 0.5) * vec2(kLightTilesX, kLightTilesY))), ivec2(0),
                           ivec2(kLightTilesX - 1, kLightTilesY - 1));
        uint cell = pointLights.clusters[(slice * kLightTilesY + tile.y) * kLightTilesX + tile.x];
        uint first = cell & 0xFFFFFFu, inCell = cell >> 24;
        for (uint i = 0u; i < inCell; ++i)
            sum += pointLightAt(pointLights.lights[pointLights.indices[first + i]], world, n, wrap, through, surface);
    } else {
        for (uint i = 0u; i < count; ++i) sum += pointLightAt(pointLights.lights[i], world, n, wrap, through, surface);
    }
    return sum;
}

vec3 pointLighting(vec3 world, vec3 n, float wrap, float through) {
    return pointLighting(world, n, wrap, through, PointSurface(vec3(1), vec3(0), vec3(0), 0.0, vec3(0)));
}
