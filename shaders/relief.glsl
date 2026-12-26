// Shared by relief.vert and relief.frag: what a ground in depth is drawn with (ReliefRenderer.cpp ReliefBlock, std140)
layout(std140, set = 0, binding = 0) uniform Relief {
    mat4 shadow;       // world -> depth image of the sun
    vec4 place;        // xy: screen pixels of the point 0, 0 of the play plane, z: pixels per m, w: distance of the eye (m)
    vec4 eye;          // xy: the point of the plane the eye looks at (m), zw: size of the picture (pixels)
    vec4 sunDirection; // xyz towards the sun or moon, w daylight 0..1
    vec4 sunColor;     // rgb, w: edge of a pixel of the depth image (m)
    vec4 skyColor;     // light from above, w time (s)
    vec4 groundColor;  // light from below, w wind -1..1
    vec4 rock, rockLow, groove, wet, cover, coverDry; // linear; w: brightness, layers in the rock, pale edges, -, saturation, -
    vec4 heights;      // m: the low color, the high color, the waterline, width of a plate
    vec4 extent;       // x: depth behind the plane (m), y: scorched places, z: lamps, w: nearest point drawn (m in front)
    vec4 haze;         // rgb what lies far behind fades into, w how much
    vec4 scorched[48]; // x, y, radius (m), strength
    vec4 lampPlace[16]; // x, y (m), reach (m), strength
    vec4 lampColor[16];
} relief;
