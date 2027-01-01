// Shared by relief.vert and relief.frag: what a ground in depth is drawn with (ReliefRenderer.cpp ReliefBlock, std140)
struct Skin { // linear; w: brightness, saturation, pale edges, roughness, cover, pattern (ReliefSkin::Pattern)
    vec4 rock, rockLow, groove, wet, cover, coverDry;
    vec4 size;       // m: width and height of a block; z variety, w color of its painted edge as 1 + 0xRRGGBB (sRGB), 0: none
};
layout(std140, set = 0, binding = 0) uniform Relief {
    mat4 shadow;       // world -> depth image of the sun
    vec4 place;        // xy: screen pixels of the point 0, 0 of the play plane, z: pixels per m, w: distance of the eye (m)
    vec4 eye;          // xy: the point of the plane the eye looks at (m), zw: size of the picture (pixels)
    vec4 sunDirection; // xyz towards the sun or moon, w daylight 0..1
    vec4 sunColor;     // rgb, w: edge of a pixel of the depth image (m)
    vec4 skyColor;     // light from above, w time (s)
    vec4 groundColor;  // light from below, w wind -1..1
    vec4 rock, rockLow, groove, wet, cover, coverDry; // linear; w: brightness, layers in the rock, pale edges, shallows (m, 0 = none), saturation, -
    vec4 heights;      // m: the low color, the high color, the waterline, width of a plate
    vec4 extent;       // x: depth behind the plane (m), y: scorched places, z: lamps, w: nearest point drawn (m in front)
    vec4 haze;         // rgb what lies far behind fades into, w how much
    vec4 turnX, turnY, turnZ; // rows: the scene turned before the eye; w: x, y of the point it turns about, 1 = it is turned
    vec4 eyePlace;     // xyz: where the eye is in the scene (m)
    vec4 shape;        // x: how much of the depth image of the sun 4 m are, y: how far around a place its light is taken away (m),
                       // z: how much darker what is built gets behind the plane, 0..1
    vec4 scorched[48]; // x, y, radius (m), strength
    vec4 lampPlace[36]; // x, y (m), reach (m), strength
    vec4 lampColor[36];  // w: 1 = it is hemmed in (lampReach)
    vec4 shockPlace[16]; // x, y, reach (m), strength; the first without strength ends the list
    vec4 shockTime[16];  // x: s since it went off, y: how fast its front runs (m/s)
    vec4 indoors;        // rgb the faint light in front of the wall behind, w how dark it is there by day
    Skin skins[8];       // what the rules have built of the ground
    vec4 lampGrid;       // xy its lower left corner (m), zw cells per m: which lamps reach a place
    uvec4 lampCells[168]; // 24 x 14 cells from the lower left, two in each: the bits of their lamps
    vec4 lampReach[576]; // per lamp 64 ways, counter-clockwise from the left: m to where a wall ends its light
    vec4 scorchGrid;     // as lampGrid, for the burnt places
    uvec4 scorchCells[28]; // 8 x 7 cells
} relief;

// A model or a loose piece (the ground itself: unmoved)
layout(push_constant) uniform Piece {
    vec4 rowX, rowY, rowZ; // model -> scene
    vec4 tint;             // rgb linear, a opacity
    vec4 cell;             // section of its picture: corner, size
    vec4 more;             // x: light of its own, y: 1 = it is moved, zw: half a texel of its picture
} piece;
