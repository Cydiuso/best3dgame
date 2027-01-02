// Shared by the shaders of a map in 2D (flat.frag, flatlight.frag): the data of a layer. Define FLAT_LAYER_BINDING
// (its binding in set 0) before including

const float kPicturePixels = 8.0; // a picture has 8 pixels per m (FlatView::kPixelsPerMeter)

// The layer (FlatRenderer LayerData, std430): its light and, behind it, the two planes of its shadow mask
struct Lamp {
    vec4 place; // xy: screen pixels, z: radius (pixels), w: strength
    vec4 color; // rgb, linear light
    vec4 line;  // xy: from the middle of a tube of light to one end (screen pixels), else 0
};
layout(std430, set = 0, binding = FLAT_LAYER_BINDING) readonly buffer Layer {
    vec4  origin;       // xy: screen pixels of the plane's origin, z: screen pixels per m, w: number of lamps
    vec4  depth;        // x: from here down (m) the light of the sky fades out and the haze begins, y: gone here,
                        // z: thickness of the haze (1 = as built in)
    vec4  ambient;      // rgb, linear light
    vec4  sunDirection; // xyz towards the sun in the plane (x right, y up, z towards the viewer)
    vec4  sun;          // rgb
    vec4  hazeTint;     // rgb on the colours of the mist, w the mist over the horizon of the far water (0..1)
    vec4  voidColor;    // rgb (sRGB): below the level, what a pit fades into; w: length of the view over water (units), 0 = kSeaFocal
    ivec4 mask;         // first column and row, columns and rows of the shadow mask (0 columns: none)
    ivec4 lightMap;     // first column and row, columns and rows of the light image (picture pixels of the view)
    ivec4 fillRect;     // x, y, width, height in the sprite atlas
    vec4  fillParams;   // ground: texel origin, scale, relief
    vec4  sky;          // xy light direction or position, z daylight (-1 off), w cloud cover
    vec4  waves;        // x displacement in metres, y signed wind strength, z blend shore tiles, w shimmer above the water
    vec4  island;       // xy: size of the target in pixels, z: the picture of a ground in depth lies over this layer,
                        // w: the small image of the ground is there (both: FlatRenderer.h)
    vec4  toneA;        // rgb (sRGB), w 1 = given. Water: the air over the horizon; clouds: where the light falls
    vec4  toneB;        // the same. Water: the sky overhead that it mirrors, w 1 + veil; clouds: their shade
    vec4  cave;         // rgb (sRGB), strength of the glow of the water under a roof of rock
    vec4  look;         // x: diameter of the sun or moon (units), y: foam at the shore, z: curls of the clouds, w: stars
    vec4  seaLost[6];   // the slopes (variance) each level of the waves no longer shows: 8 levels of 3 tiles, one after another
    Lamp  lamps[64];
    uint  bits[];       // a bit per picture pixel, row by row: the plane of what is solid, then of what only shades
} layer;

// The place of a lamp nearest to a point of the screen: its own, or on a tube of light the nearest of it
vec2 lampAt(vec4 place, vec4 line, vec2 point) {
    float long2 = dot(line.xy, line.xy);
    return long2 > 0.0 ? place.xy + line.xy * clamp(dot(point - place.xy, line.xy) / long2, -1.0, 1.0) : place.xy;
}

// Share of the light of the sky that reaches a point y m high: it fades out with the depth below the ground
float skyOpen(float y) {
    float deep = clamp((layer.depth.x - y) / (layer.depth.x - layer.depth.y), 0.0, 1.0);
    return 1.0 - deep * (2.0 - deep) * 0.97;
}
