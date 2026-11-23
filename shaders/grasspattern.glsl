// Blade pattern of the grass tufts (for grass.frag and grassbake.frag). Needs common.glsl.
//
// The pattern (several tapering, curved blades per sprite, plus heads for flowers) is procedural, but only computed
// once at startup: grassbake.frag (-> GRASS_BAKE) bakes eight varieties per tuft kind into the grass atlas
// (src/renderer/passes/PatternAtlas.h, set 0 binding 6), grass.frag only reads this texture. Otherwise the loop over up
// to twelve blades ran for every pixel of every sprite, also for the many empty ones – on phone GPUs the largest item
// of the grass. Varieties instead of an own pattern per tuft: four blade counts (as before by the random value of the
// tuft) times two arrangements, plus mirrored – in a meadow this does not stand out.
// The edges are stored as a ramp of kGrassRamp width in the atlas (as with the leaves, leafpattern.glsl).
#ifndef GRASSPATTERN_GLSL
#define GRASSPATTERN_GLSL

const float kGrassTexel = 1.0 / 256.0;        // PatternAtlas::kGrassSize: texels in sprite coordinates (uv.x 0..1)
const float kGrassRamp = 4.0 * kGrassTexel;   // width of the edge ramp in the atlas
const int   kGrassVariants = 8;               // varieties per tuft kind: 4 blade counts x 2 arrangements

// Random value of the tuft (0..1) for which variety v (0..7) is baked: determines blade count and width
float grassVariantTuft(int v) { return (float(v / 2) + 0.25 + 0.5 * float(v % 2)) / 4.0; }

#ifdef GRASS_BAKE
// ---- The patterns themselves (only when baking the atlas) ----

float rand(float n) { return fract(sin(n) * 43758.5453); }

// Share of the pixel that lies on a blade (0..1): several tapering, slightly curved blades per sprite. pixelWidth =
// width of a pixel in uv.x. blade = number of the frontmost blade hit (for its color)
// Tall tussocks: more and narrower blades that fall outwards from the middle (tussock instead of brush).
// Per tuft the number and width of the blades vary: dense brushes with fine blades next to loose ones with wide blades
float bladeCoverage(vec2 uv, float seed, float pixelWidth, int kind, float tuft, out float blade) {
    bool tall = kind == 2;
    int blades = (tall ? 8 : kind == 0 ? 6 : 4) + int(tuft * 4.0);
    float widthScale = mix(0.6, 1.1, fract(tuft * 17.3)) * (kind == 0 ? 0.8 : 1.0);
    float coverage = 0.0;
    blade = 0.0;
    for (int i = 0; i < blades; ++i) {
        float s = seed + float(i) * 13.17;
        float baseX  = tall ? 0.35 + 0.3 * rand(s) : 0.1 + 0.8 * rand(s);
        float height = 0.45 + 0.55 * rand(s + 1.3);
        float lean   = tall ? (baseX - 0.5) * 2.2 + (rand(s + 2.7) - 0.5) * 0.4 : (rand(s + 2.7) - 0.5) * 0.7;
        float y = uv.y / height; // 0..1 along the blade
        if (y >= 1.0) continue;
        float center = baseX + lean * y * y;
        float halfWidth = (tall ? 0.035 : 0.055) * widthScale * (1.0 - y);
        float inside = halfWidth - abs(uv.x - center); // > 0 inside the blade
        float c = clamp(inside / pixelWidth + 0.5, 0.0, 1.0);
        if (c > coverage) {
            coverage = c;
            blade = s;
        }
    }
    return coverage;
}

// Flowers: in flower tufts each of the first three blades carries a small head at the top (circle, undistorted in
// sprite units: the sprite is almost twice as wide as high). Returns coverage, the color comes from flowerColor
float flowerCoverage(vec2 uv, float seed, float pixelWidth) {
    float coverage = 0.0;
    for (int i = 0; i < 3; ++i) {
        float s = seed + float(i) * 13.17;
        float baseX  = 0.1 + 0.8 * rand(s);
        float height = 0.55 + 0.45 * rand(s + 1.3);
        float lean   = (rand(s + 2.7) - 0.5) * 0.6;
        vec2 head = vec2(baseX + lean, height * 0.97);
        float r = length((uv - head) * vec2(1.0, 0.55)) / 0.035; // < 1 in the flower
        coverage = max(coverage, clamp((1.0 - r) * 0.035 / pixelWidth + 0.5, 0.0, 1.0));
    }
    return coverage;
}

#else
// ---- In the game: the baked pattern from the atlas ----
// Eight layers per tuft kind (GrassKind): r = coverage as a ramp around the edge (0.5 = edge; blades and flowers), g =
// random value of the frontmost blade (for its color), b = coverage of the flowers only (also a ramp)
layout(set = 0, binding = 6) uniform sampler2DArray uGrassAtlas;

// Coverage (0..1) at uv of the sprite; bladeHash = random value of the blade, bloom = coverage of a flower.
// seed/tuft: random values of the sprite or tuft (grass.vert) – pick variety and mirroring
float grassPattern(vec2 uv, int kind, float seed, float tuft, float pixelWidth, out float bladeHash, out float bloom) {
    int cell = int(floor(seed));
    int variant = min(int(tuft * 4.0), 3) * 2 + (cell & 1);
    if ((cell & 2) != 0) uv.x = 1.0 - uv.x;
    // Mipmap by the pixel size, but at most up to about the blade width: averaged more coarsely, the thin blades would
    // disappear completely in the distance instead of staying at least one pixel wide
    float lod = min(log2(max(pixelWidth / kGrassTexel, 1.0)), 2.5);
    vec4 t = textureLod(uGrassAtlas, vec3(uv, float(kind * kGrassVariants + variant)), lod);
    float gain = max(kGrassRamp / pixelWidth, 1.0); // ramp -> edge one pixel wide
    bladeHash = t.g;
    bloom = clamp((t.b - 0.5) * gain + 0.5, 0.0, 1.0);
    return clamp((t.r - 0.5) * gain + 0.5, 0.0, 1.0);
}
#endif

#endif
