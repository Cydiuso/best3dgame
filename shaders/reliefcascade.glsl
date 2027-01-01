// Shared by reliefcascade.vert and reliefcascade.frag: falling water in a ground in depth (ReliefData.h ReliefCascade). The
// push constants are those of the models (relief.glsl Piece), read under names of their own. Needs relief.glsl

// The sheet of water
#define FALL_X       piece.rowX.x // its middle (m)
#define FALL_TOP     piece.rowX.y // where it leaves the rock, where it lands, and where it begins at the moment (m)
#define FALL_BOTTOM  piece.rowX.z
#define FALL_BEGINS  piece.rowX.w
#define FALL_WIDTH   piece.rowY.x
#define FALL_Z       piece.rowY.y // m in front of the plane
#define FALL_LIP     piece.rowY.z // m it comes out of the rock
#define FALL_FLOW    piece.rowY.w // how much water, 1 = a full sheet
#define FALL_GAP     piece.rowZ.xyz // a round thing it parts around: middle and radius (m), 0 = none
#define FALL_SEED    piece.rowZ.w
#define FALL_FOAM    piece.cell.rgb
#define FALL_TIME    piece.cell.w
// 0: the sheet, 1: foam and mist where it lands (x, y = FALL_X, FALL_TOP; strength = FALL_FLOW)
#define FALL_SPRAY   piece.more.x
#define FALL_MIST    piece.more.y

// Water falls faster and faster until the air holds it: a calm, heavy fall (m/s², m/s)
const float kPull = 4.6, kFastest = 6.5, kFirst = 1.3;
// Seconds the water has been on its way `drop` metres below the lip. Patterns in this measure go with the water and are
// drawn out as it gets faster, by themselves
float travelled(float drop) {
    float k = kPull / (kFastest * kFastest);
    float e = exp(k * (max(drop, 0.0) + kFirst * kFirst / (2.0 * kPull)));
    return log(e + sqrt(max(e * e - 1.0, 0.0))) * kFastest / kPull;
}

// Four numbers 0..1 of two whole ones
vec4 chances(float a, float b) {
    uvec4 v = uvec4(uint(a) * 1597334677u + 77u, uint(b) * 3812015801u + 31u, uint(a) * 2798796415u + uint(b), uint(b) * 1979697793u + 5u);
    v = (v ^ (v >> 15)) * 2246822519u;
    v ^= v.wxyz >> 7;
    v = (v ^ (v >> 13)) * 3266489917u;
    return vec4((v ^ (v >> 16)) & 0xffffu) / 65535.0;
}
