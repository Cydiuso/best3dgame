// What somebody made by hand or in a factory, as skins of a ground in depth: cardboard, paper in layers, bricks with studs, painted
// blocks of wood, the fields of a board, felt, and the front of a high-rise. Belongs to reliefskin.glsl and uses what stands there.
// Only the variant of the shader for grounds with such a skin knows any of it (kCraft): all others pay nothing
//
// The vertices say what they say of plates: g how far its edge is (1 = 0.5 m), b how deep under the open top it lies (1 = 0.5 m; the
// wall behind: how deep in it), a how near a wound is. A stud (vExtra.z = 1): g from its rim to its middle, b its height

const int kCardboard = 8, kPaper = 9, kStuds = 10, kBlocks = 11, kBoard = 12, kGlazing = 13, kFelt = 14; // ReliefSkin::Pattern

vec3  gGlow = vec3(0.0); // light of its own
float gSheen = 0.0;      // how glossy it is, 0..1

struct Spot { // what a pattern is told of a place
    vec3  p, n;
    vec2  q, pixel;       // the place on its face (m) and how much of it a pixel covers
    vec4  c;              // vColor
    float soft, torn, px, step; // 1 in the back; 0..1; the larger side of a pixel; how much of the depth a pixel covers (m)
    bool  behind, level, side, front; // in the wall behind; which way the face looks (front: towards the eye, and whole)
    int   arrangement;
};

vec3 paleOf(vec3 color, float much) { return mix(color, vec3(0.80, 0.77, 0.70), much); } // torn fibres of paper

// Where something was torn off a face, in tongues around a wound. x: below 0 whole, above it is gone; a metre is about 1
float tornAt(Spot w, float at, out float line) {
    vec4  flecks = noises(vec3(w.q * 2.1, 61.5)), small = noises(vec3(w.q * 7.0, 27.5));
    float e = w.c.a + 0.50 * (flecks.x - 0.5) + 0.13 * (small.x - 0.5) - at, wide = 0.035 + 0.10 * flecks.y * flecks.y;
    line = smoothstep(-wide - 0.6 * w.px, -wide * 0.6, e) * (1.0 - smoothstep(-0.4 * w.px, 0.4 * w.px + 0.004, e));
    return e;
}

// Smooth brown board in large pieces, their seams open or taped over, folds here and there. Torn: the waves of its core between two sheets
Surface cardboard(Spot w, Skin skin) {
    Surface s;
    vec2  q = w.q, size = max(skin.size.xy, vec2(0.5));
    float px = w.px, rough = skin.wet.w, variety = skin.size.z;
    Stone board = plateAt(q, size, min(0.72 * rough, 0.40), w.arrangement);
    vec4  own = drawn(board.at.x, board.at.y, 45), more = drawn(board.at.x, board.at.y, 59);
    vec4  wave = noises(vec3(q * vec2(0.60, 0.38), 5.5)), small = noises(vec3(q * 5.0, 17.5));
    vec2  towards, near = min(board.to.xz, board.to.yw), wide = board.to.xz + board.to.yw;
    float edge = blockEdge(board.to, 0.04, towards) - 0.009, joint = (1.0 - smoothstep(-0.5 * px, 0.5 * px + 0.006, edge)) * min(1.0, 0.022 / px);

    vec3 color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.66 + (own.x - 0.5) * variety + 0.55 * (wave.x - 0.5), 0.0, 1.0));
    color *= (1.0 + 0.16 * variety * (more.z - 0.5)) * mix(0.95, 1.04, board.to.z / max(wide.y, 1e-3)) * (0.97 + 0.06 * small.y);
    s.slope = (own.yz - 0.5) * 0.09 + (wave.zw - 0.5) * (0.22 + 0.45 * rough);
    // One feels the waves of the core through the sheet
    float flute = q.x * 6.2831853 / 0.17, seen = smoothstep(0.055, 0.020, w.pixel.x);
    s.slope.x += 0.085 * sin(flute) * seen;
    color *= 1.0 + 0.022 * cos(flute) * seen;
    // Its cut edge bends in a little and is pale
    float fall = clamp(1.0 - edge / 0.06, 0.0, 1.0);
    s.slope -= towards * (0.55 * fall * fall * clamp(0.04 / px, 0.0, 1.0));
    color *= 1.0 + 0.30 * skin.groove.w * (1.0 - smoothstep(0.006, 0.022 + px, edge)) * small.z;
    if (own.w < 0.42) { // a fold: pressed in, one side of it light and the other in the shade
        bool  upright = more.y < 0.6;
        float d = upright ? board.to.x - wide.x * mix(0.28, 0.72, more.x) : board.to.z - wide.y * mix(0.3, 0.7, more.x), at = d / 0.045;
        float bent = exp(-at * at) * min(1.0, 0.06 / px);
        s.slope += (upright ? vec2(1.0, 0.0) : vec2(0.0, 1.0)) * (-1.1 * at * bent);
        color *= 1.0 - 0.17 * bent;
    } else if (own.w > 0.88 && min(wide.x, wide.y) > 1.3 && !w.behind) { // printed: this side up
        vec2  v = vec2(board.to.y, board.to.z) - vec2(0.62, 0.34);
        float a = abs(abs(v.x) - 0.17), stem = max(a - 0.035, abs(v.y - 0.17) - 0.17), head = max(a * 0.80 + (v.y - 0.56) * 0.60, 0.33 - v.y);
        float ink = min(min(stem, head), max(abs(v.x) - 0.32, abs(v.y + 0.09) - 0.022));
        color = mix(color, skin.groove.rgb * 1.4, 0.50 * (1.0 - smoothstep(-0.5 * px, 0.5 * px + 0.004, ink)) * smoothstep(0.30, 0.55, small.w + 0.25));
    }
    color = mix(color, skin.groove.rgb, 0.75 * joint);
    s.open = 1.0 - 0.3 * joint;
    // Tape over some of the seams. Each seam runs through one corner of the lattice of plateAt: that corner says whether it is taped
    bool  even = ((board.at.x + board.at.y) & 1) == 0, left = board.to.x < board.to.y, low = board.to.z < board.to.w;
    ivec2 beside = board.at + (even ? (left ? ivec2(0, 1) : ivec2(1, 0)) : (left ? ivec2(0) : ivec2(1)));
    ivec2 under = board.at + (even ? (low ? ivec2(0) : ivec2(1)) : (low ? ivec2(1, 0) : ivec2(0, 1)));
    vec2  taped = step(vec2(drawn(beside.x, beside.y, 77).x, drawn(under.x, under.y, 77).x), vec2(0.24, 0.42)), half1 = vec2(0.13);
    vec2  on = smoothstep(vec2(-0.5 * px), vec2(0.5 * px + 0.003), half1 + 0.010 * (small.zw - 0.5) - near) * taped;
    float tape = max(on.x, on.y), rimmed = max(taped.x * lineAt(abs(near.x - half1.x - 0.008), 0.018, px), taped.y * lineAt(abs(near.y - half1.y - 0.008), 0.018, px));
    color *= 1.0 - 0.28 * rimmed * (1.0 - tape);
    if (tape > 0.0) {
        vec4  rim = rimOf(skin), streaks = noises(vec3(on.y > on.x ? q * vec2(0.7, 16.0) : q.yx * vec2(0.7, 16.0), 33.5));
        vec3  band = mix(skin.rock.rgb * vec3(1.22, 1.10, 0.84), rim.rgb, rim.a) * (0.92 + 0.16 * streaks.x) * (0.94 + 0.12 * wave.y);
        float line = on.y > on.x ? near.y : near.x;
        band *= 1.0 - 0.13 * (1.0 - smoothstep(0.008, 0.022 + px, line)) * min(1.0, 0.03 / px);
        color = mix(color, band, tape * 0.92), s.slope = mix(s.slope, (wave.zw - 0.5) * 0.25 + (streaks.zw - 0.5) * 0.10, 0.7 * tape);
        s.open = mix(s.open, 1.0, tape), gSheen = 0.22 * tape;
    }
    if (w.front && w.c.a > 0.02) { // the upper sheet is torn off around a wound
        float line, e = tornAt(w, 0.42, line), off = smoothstep(-0.4 * px, 0.4 * px + 0.004, e);
        float turn = q.x * 6.2831853 / 0.24, clear = smoothstep(0.11, 0.05, w.pixel.x), back = 0.5 + 0.5 * cos(turn);
        vec3  core = mix(skin.rockLow.rgb * 0.50, skin.rock.rgb * 0.92, mix(0.55, back, clear)) * mix(0.55, 1.0, smoothstep(0.0, 0.13, e)) * (0.92 + 0.16 * small.y);
        color = mix(color, paleOf(skin.rock.rgb, 0.60), 0.85 * line);
        color = mix(color, core, off), s.slope = mix(s.slope, vec2(0.75 * sin(turn) * clear, 0.0), off), gSheen *= 1.0 - off;
        s.open = mix(s.open, mix(0.85, 0.70 + 0.30 * back, clear), off);
    }
    if (w.torn > 0.04) { // cut through: sheet, waves, sheet, waves
        const float kThick = 0.30;
        float u = abs(w.n.y) > abs(w.n.x) ? w.p.x : w.p.y, f = (0.75 - w.p.z) / kThick + 0.20 * (wave.y - 0.5), layer = floor(f), blur = w.step / kThick;
        f -= layer;
        float sheet = 1.0 - smoothstep(0.11 - 0.5 * blur, 0.11 + 0.5 * blur, min(f, 1.0 - f));
        float turn = (u / 0.30 + drawn(int(layer), 3, 5).x) * 6.2831853, away = abs(f - 0.5 - 0.36 * sin(turn)) / (1.0 + 1.4 * abs(cos(turn)));
        float core = 1.0 - smoothstep(0.075 - 0.4 * blur, 0.085 + 0.4 * blur, away), clear = smoothstep(0.75, 0.35, max(blur, w.px / 0.16));
        vec3  hole = mix(skin.groove.rgb, skin.rockLow.rgb, 0.22), cut = mix(mix(hole, skin.rock.rgb * 0.95, core), paleOf(skin.rock.rgb * 1.1, 0.38), sheet);
        cut = mix(skin.rockLow.rgb * 0.95, cut, clear);
        float much = smoothstep(0.06, 0.26, w.torn + 0.10 * (small.x - 0.5));
        color = mix(color, cut * (0.90 + 0.20 * small.y), much), s.slope *= 1.0 - much, s.open = mix(s.open, mix(0.85, mix(0.55, 1.0, max(core, sheet)), clear), much), gSheen *= 1.0 - much;
    }
    s.color = color;
    return s;
}

// The upper edge of a layer of paper, in layers from the lowest
float layerAt(float x, float number, float arrangement) {
    vec4 n = noises(vec3(x, number * 3.7 + arrangement * 11.0, 9.5));
    float t = (n.x - 0.5) * 4.2;
    return number + 0.43 * t / sqrt(1.0 + t * t); // (two of them never cross)
}
vec3 layerColor(Skin skin, int number, int row) {
    vec4 own = drawn(number, row, 33), rim = rimOf(skin);
    vec3 color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.5 + (own.x - 0.5) * (0.5 + 1.5 * skin.size.z), 0.0, 1.0));
    return mix(color, rim.rgb, 0.85 * rim.a * step(own.y, 0.30)) * (1.0 + 0.14 * skin.size.z * (own.z - 0.5));
}

// Coloured paper, sheet before sheet: every lower one lies in front of the next and throws a soft shadow on it. Block width: the length
// of its waves, Block height: from one edge to the next. Torn paper is white
Surface paper(Spot w, Skin skin) {
    Surface s;
    vec2  q = w.q;
    float px = w.px, high = max(skin.size.y, 0.2), wide = max(skin.size.x, 0.4);
    vec4  small = noises(vec3(q * 6.0, 17.5)), wave = noises(vec3(q * 0.7, 5.5)), fibre = noises(vec3(q * vec2(17.0, 21.0), 41.5));
    float nearby = smoothstep(0.05, 0.015, px);
    vec3  color;
    s.open = 1.0;
    if (w.level || w.side) { // one looks on the edges of a pile
        vec3  at = w.p - w.n * 0.08;
        float z = w.p.z / 0.16 + 0.35 * (small.x - 0.5), line = lineAt(abs(fract(z) - 0.5) * 0.16, 0.014, w.step);
        float i = floor(at.y / high + 0.5), number = at.y / high > layerAt(at.x / wide, i, float(w.arrangement)) ? i : i - 1.0;
        color = layerColor(skin, int(number), 5) * (0.94 + 0.12 * wave.x) * (1.0 - 0.16 * line) * (1.0 + 0.10 * (drawn(int(floor(z)), 9, 3).x - 0.5) * smoothstep(0.12, 0.05, w.step));
        s.slope = (small.zw - 0.5) * 0.12;
    } else {
        float v = (q.y + 0.022 * (small.x - 0.5) + 0.010 * (fibre.x - 0.5) * nearby) / high, x = q.x / wide, i = floor(v + 0.5), at = layerAt(x, i, float(w.arrangement));
        float low = v > at ? at : layerAt(x, i - 1.0, float(w.arrangement)), up = v > at ? layerAt(x, i + 1.0, float(w.arrangement)) : at;
        int   number = int(v > at ? i : i - 1.0);
        float below = (v - low) * high, over = (up - v) * high; // m above the edge of the sheet in front, m under its own
        color = layerColor(skin, number, 5) * (0.95 + 0.10 * wave.x) * mix(1.06, 0.96, smoothstep(0.0, high, over));
        color *= 1.0 - (w.behind ? 0.30 : 0.50) * exp(-max(below, 0.0) / (0.07 + 0.08 * high)); // (the shadow of the sheet in front)
        float rim = (1.0 - smoothstep(0.010 + 0.022 * small.y, 0.016 + 0.030 * small.y + px, over)) * min(1.0, 0.030 / px);
        color = mix(color, paleOf(color * 1.25, 0.42), (w.behind ? 0.30 : 0.60) * min(skin.groove.w, 1.3) * rim);
        s.slope = (wave.zw - 0.5) * 0.30 + (small.zw - 0.5) * 0.10 + vec2(0.0, -0.45) * (1.0 - smoothstep(0.0, 0.05, over)) * smoothstep(0.05, 0.02, px);
    }
    color *= 1.0 + 0.07 * (fibre.y - 0.5) * nearby + 0.05 * smoothstep(0.72, 0.78, fibre.z) * nearby;
    if (w.front && w.c.a > 0.02) // sheet after sheet torn off, every one with a white edge
        for (int k = 0; k < 3; ++k) {
            float line, e = tornAt(w, 0.26 + 0.26 * float(k), line), off = smoothstep(-0.4 * px, 0.4 * px + 0.004, e);
            color = mix(color, vec3(0.80, 0.78, 0.73) * (0.90 + 0.14 * small.z), line);
            color = mix(color, layerColor(skin, k * 3 + w.arrangement, 19) * (1.0 - 0.42 * exp(-max(e, 0.0) / 0.07)), off);
            s.slope *= 1.0 - off;
        }
    if (w.torn > 0.04) { // a pile of sheets, white where it was torn
        float z = w.p.z / 0.11 + 0.9 * (wave.y - 0.5) + 0.5 * (small.x - 0.5), clear = smoothstep(0.9, 0.4, w.step / 0.11);
        vec4  own = drawn(int(floor(z)), 13, 21);
        float gap = lineAt(abs(fract(z) - 0.5) * 0.11, 0.020, w.step);
        vec3  pile = mix(vec3(0.74, 0.72, 0.67), layerColor(skin, int(floor(z)), 5), mix(0.30, own.w < 0.35 ? 0.85 : 0.12, clear)) * (1.0 - 0.34 * gap * clear) * (0.86 + 0.28 * small.y);
        float much = smoothstep(0.05, 0.22, w.torn + 0.10 * (small.x - 0.5));
        color = mix(color, pile, much), s.slope = mix(s.slope, (small.zw - 0.5) * 0.5, much), s.open = mix(s.open, 0.95, much);
    }
    s.color = color;
    return s;
}

// The brick at a place: rows of one height, in them bricks as long as whole studs, two share a cell. must match brickAt of game/ReliefRock.cpp
Stone brickAt(vec2 p, vec2 size, out float pitch) {
    Stone s;
    pitch = size.y / 1.2;
    float count = 2.0 * max(floor(size.x / pitch + 0.5), 2.0), row = floor(p.y / size.y);
    float u = p.x / pitch + floor(drawn(int(row), 3, 51).x * count), pair = floor(u / count);
    float split = floor(count * (0.28 + 0.44 * drawn(int(pair), int(row), 63).x) + 0.5), in1 = u - pair * count;
    bool  second = in1 >= split;
    s.at = ivec2(int(pair) * 2 + (second ? 1 : 0), int(row));
    s.to = vec4(in1 - (second ? split : 0.0), (second ? count : split) - in1, 0.0, 0.0) * pitch;
    s.to.zw = vec2(p.y - row * size.y, (row + 1.0) * size.y - p.y);
    return s;
}
vec3 brickColor(Skin skin, ivec2 at) {
    vec4 own = drawn(at.x, at.y, 45), rim = rimOf(skin);
    vec3 color = own.x < 0.36 ? skin.rockLow.rgb : skin.rock.rgb;
    if (own.x > 0.74) color = mix(mix(skin.rock.rgb, skin.rockLow.rgb, 0.5), rim.rgb, rim.a);
    return mix(mix(skin.rock.rgb, skin.rockLow.rgb, 0.4), color, min(1.6 * skin.size.z, 1.0)) * (1.0 + 0.20 * skin.size.z * (own.y - 0.5));
}

// Large bricks of plastic with studs (the body has those on top, game/ReliefRock). The wall behind is a plate full of studs. Broken: hollow
Surface studs(Spot w, Skin skin, float stud) {
    Surface s;
    vec2  size = max(skin.size.xy, vec2(0.3, 0.2));
    float px = w.px, pitch;
    vec4  wave = noises(vec3(w.q * 0.7, 5.5));
    gSheen = 0.40, s.open = 1.0, s.slope = vec2(0.0);
    if (stud > 0.98 && w.torn < 0.01) { // (one color, that of the brick it stands on)
        float high = 0.22 * size.y / 1.2;
        vec3  color = brickColor(skin, brickAt(vec2(w.p.x, w.p.y - w.c.b * high - 0.05), size, pitch).at);
        float rim = w.n.y > 0.6 ? 1.0 - smoothstep(0.10, 0.22 + 2.0 * px, w.c.g) : smoothstep(0.55, 0.95, w.c.b);
        s.color = color * (w.n.y > 0.6 ? 1.10 : mix(0.66, 1.0, w.c.b)) * (1.0 + 0.30 * skin.groove.w * rim * clamp(0.1 / px, 0.0, 1.0));
        return s;
    }
    if (w.behind && !w.level && !w.side) {
        Stone plate = plateAt(w.q, size * vec2(3.0, 5.0), 0.0, w.arrangement);
        brickAt(w.q, size, pitch);
        vec3  color = mix(mix(skin.rock.rgb, skin.rockLow.rgb, 0.65), brickColor(skin, plate.at), 0.30) * (0.94 + 0.12 * wave.x);
        vec2  v = (fract(w.q / pitch) - 0.5) * pitch;
        float radius = 0.30 * pitch, l = length(v), near = smoothstep(0.30, 0.10, px / pitch), edge = l - radius, joint = lineAt(min(min(plate.to.x, plate.to.y), min(plate.to.z, plate.to.w)), 0.024, px);
        float ring = exp(-edge * edge / (0.0016 * pitch * pitch + px * px)) * near;
        s.slope = v / max(l, 1e-3) * (-0.55 * ring);
        color *= 1.0 + near * (0.05 * (1.0 - smoothstep(-0.02, 0.02, edge)) - 0.24 * smoothstep(0.12 * pitch, 0.0, length(v + vec2(-0.05, 0.10) * pitch) - radius) * smoothstep(-0.01, 0.01, edge));
        s.color = mix(color, skin.groove.rgb, 0.45 * joint), gSheen = 0.15;
    } else {
        vec3  at = w.p - w.n * 0.06;
        Stone brick = brickAt(w.level || w.side ? at.xy : w.q, size, pitch);
        if (w.level) brick.to.zw = vec2(fract(w.p.z / (2.0 * pitch)), 1.0 - fract(w.p.z / (2.0 * pitch))) * 2.0 * pitch;
        else if (w.side) brick.to.xy = vec2(fract(w.p.z / (2.0 * pitch)), 1.0 - fract(w.p.z / (2.0 * pitch))) * 2.0 * pitch;
        vec2  towards, wide = brick.to.xz + brick.to.yw, in1 = brick.to.xz / max(wide, vec2(1e-3));
        float edge = blockEdge(brick.to, 0.05, towards) - 0.012, joint = (1.0 - smoothstep(-0.5 * px, 0.5 * px + 0.006, edge)) * min(1.0, 0.030 / px);
        vec3  color = brickColor(skin, brick.at) * mix(0.93, 1.05, in1.y) * (0.97 + 0.06 * wave.x);
        float fall = clamp(1.0 - edge / 0.060, 0.0, 1.0), clear = clamp(0.045 / px, 0.0, 1.0);
        s.slope = towards * (-0.95 * fall * fall * clear * (1.0 - joint));
        // Soft lights of a smooth surface: along its upper edge, and a wide one that fades towards its middle
        float upper = (1.0 - smoothstep(0.010, 0.045 + px, edge)) * clamp(0.15 + towards.y - 0.4 * towards.x, 0.0, 1.0) * clear;
        float shine = smoothstep(0.50, 0.74, in1.y) * (1.0 - smoothstep(0.78, 0.92, in1.y)) * smoothstep(0.03, 0.16, in1.x) * (1.0 - smoothstep(0.35, 0.80, in1.x));
        color += (0.06 + 0.5 * color) * (0.50 * upper + 0.22 * shine * (w.level ? 0.0 : 1.0)) * min(skin.groove.w, 1.5) * mix(1.0, 0.5, w.soft);
        color = mix(color, skin.groove.rgb, 0.72 * joint);
        s.color = color, s.open = 1.0 - 0.30 * joint;
        if (w.n.z > 0.62 && w.p.z < 0.66) { // a brick is missing: one sees into those behind it, hollow with round tubes
            vec2  v = (fract(w.q / pitch) - 0.5) * pitch;
            float tube = abs(length(v) - 0.33 * pitch) - 0.045 * pitch, on = 1.0 - smoothstep(-0.5 * px, 0.5 * px + 0.008, tube);
            vec3  base = mix(skin.rock.rgb, skin.rockLow.rgb, 0.5);
            on = mix(0.35, on, smoothstep(0.35, 0.15, px / pitch));
            s.color = mix(base * 0.34, base * 0.82, on), s.slope = vec2(0.0), s.open = mix(0.70, 1.0, on), gSheen = 0.1;
        }
    }
    if (w.torn > 0.04) { // cut through: thin walls around hollow cells
        vec2  v = vec2(abs(w.n.y) > abs(w.n.x) ? w.p.x : w.p.y, w.p.z), cell = vec2(abs(w.n.y) > abs(w.n.x) ? pitch : size.y, pitch);
        vec2  f = abs(fract(v / cell) - 0.5), blur = max(vec2(px, w.step) / cell, vec2(1e-3)), on = smoothstep(0.41 - 0.5 * blur, 0.41 + 0.5 * blur, f);
        float wall1 = mix(0.36, max(on.x, on.y), smoothstep(0.7, 0.3, max(blur.x, blur.y)));
        vec3  base = brickColor(skin, brickAt(w.p.xy, size, pitch).at);
        float much = smoothstep(0.08, 0.30, w.torn);
        s.color = mix(s.color, mix(base * 0.24, base * 1.12 + 0.03, wall1), much), s.slope *= 1.0 - much, s.open = mix(s.open, mix(0.6, 1.0, wall1), much), gSheen *= 1.0 - 0.6 * much;
    }
    return s;
}

// Raw wood where paint is gone or it is splintered. grain: 0..1, 0.5 is its mean
vec3 rawWood(float grain) { return mix(vec3(0.36, 0.205, 0.095), vec3(0.66, 0.44, 0.235), grain); }

Surface splinters(Spot w, vec2 q, vec4 broad) {
    Surface s;
    vec4 fibres = noises(vec3(q.x * 1.6, q.y * 24.0, 9.5));
    s.color = rawWood(clamp(0.5 + 1.1 * (fibres.x - 0.5) * smoothstep(0.06, 0.02, w.px) + 0.9 * (broad.x - 0.5), 0.0, 1.0)) * (0.80 + 0.40 * broad.y);
    s.slope = (broad.yz - 0.5) * vec2(0.3, 1.5), s.open = 1.0;
    return s;
}

// Blocks or boards of wood, each painted in one color, the grain under the paint, their edges worn to the wood
Surface woodBlocks(Spot w, Skin skin) {
    Surface s;
    vec2  size = max(skin.size.xy, vec2(0.3, 0.15));
    float px = w.px, rough = skin.wet.w, variety = skin.size.z;
    Stone block = stoneAt(w.q, w.level ? vec2(size.x, max(size.y, 0.5)) : size, w.arrangement);
    vec4  own = drawn(block.at.x, block.at.y, 41), more = drawn(block.at.x, block.at.y, 53), streaks, rim = rimOf(skin), wave = noises(vec3(w.q * 1.1, 5.5)), small = noises(vec3(w.q * 6.0, 17.5));
    vec2  towards, wide = block.to.xz + block.to.yw;
    float edge = blockEdge(block.to, min(0.10, 0.25 * size.y), towards) - 0.014, joint = 1.0 - smoothstep(-0.5 * px, 0.5 * px + 0.008, edge);
    bool  stands = wide.y > wide.x * 1.1;
    float grain = grainOf(stands ? w.q.yx : w.q, own.x, stands ? w.pixel.yx : w.pixel, streaks);
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.5 + (own.x < 0.5 ? -1.0 : 1.0) * min(variety, 0.5) + 0.25 * (own.x - 0.5), 0.0, 1.0)); // (one pot of paint or the other)
    color = mix(color, rim.rgb, rim.a * step(0.74, own.y) * min(variety * 2.0, 1.0));
    color *= (0.90 + 0.20 * grain) * (1.0 + 0.16 * variety * (own.z - 0.5)) * mix(0.94, 1.05, block.to.z / max(wide.y, 1e-3)) * (0.95 + 0.10 * wave.x);
    float bend = min(0.085, 0.3 * size.y), fall = clamp(1.0 - edge / bend, 0.0, 1.0);
    s.slope = towards * (-0.95 * fall * fall * clamp(bend / px * 0.6, 0.0, 1.0) * (1.0 - joint)) + (own.zw - 0.5) * 0.08 + (wave.zw - 0.5) * 0.18;
    s.slope += (stands ? vec2(1.0, 0.0) : vec2(0.0, 1.0)) * ((streaks.y - 0.5) * 0.22 * smoothstep(0.05, 0.02, px));
    if (more.x > 0.74 && min(wide.x, wide.y) > 0.6 && !w.level) { // a groove cut along its edges
        vec2  out1;
        float l = blockEdge(block.to - 0.20 * min(wide.x, wide.y), 0.08, out1), on = exp(-l * l / (0.0005 + 0.3 * px * px)) * min(1.0, 0.045 / px);
        color *= 1.0 - 0.24 * on;
        s.slope += out1 * ((l > 0.0 ? 0.55 : -0.55) * on);
    }
    color *= 1.0 + 0.30 * skin.groove.w * (1.0 - smoothstep(0.012, 0.035 + px, edge)) * (0.35 + 0.65 * clamp(towards.y, 0.0, 1.0)) * (1.0 - joint);
    float gone = smoothstep(0.50, 0.58, small.x * 0.55 + wave.y * 0.55 - edge * 2.6 + 0.40 * (rough - 0.65) + 0.10 * (more.y - 0.5)) * step(0.01, rough);
    color = mix(color, rawWood(grain), 0.85 * gone * (1.0 - joint) * mix(1.0, 0.6, w.soft));
    s.color = mix(color, skin.groove.rgb * 0.7, 0.9 * joint), s.open = 1.0 - 0.40 * joint, gSheen = 0.20 * (1.0 - gone) * (1.0 - rough);
    bool missing = w.n.z > 0.62 && w.p.z < 0.64 && w.c.a > 0.02;
    if (w.torn > 0.04 || missing) {
        Surface raw = splinters(w, w.level || w.side ? w.q.yx : w.q, wave);
        float   much = missing ? 1.0 : smoothstep(0.08, 0.40, w.torn);
        if (missing) raw.color *= 0.55;
        s.color = mix(s.color, raw.color, much), s.slope = mix(s.slope, raw.slope, much), s.open = mix(s.open, raw.open, much), gSheen *= 1.0 - much;
    }
    return s;
}

// The fields of a board for a game in two colors, every one begins at a multiple of its size from the point 0, 0. Roughness below 0.15:
// printed card, otherwise inlaid wood. Rim color: its frame
Surface boardFields(Spot w, Skin skin) {
    Surface s;
    vec2  size = max(skin.size.xy, vec2(0.25)), q = w.q;
    if (w.level) size.y = size.x;
    float px = w.px, rough = skin.wet.w, variety = skin.size.z, wood = smoothstep(0.10, 0.20, rough);
    vec2  u = q / size, f = fract(u);
    ivec2 at = ivec2(floor(u));
    bool  light = ((at.x + at.y) & 1) == 0;
    vec4  own = drawn(at.x, at.y, 41), streaks, wave = noises(vec3(q * 0.8, 5.5)), small = noises(vec3(q * 6.0, 17.5));
    vec2  near2 = min(f, 1.0 - f) * size;
    float grain = mix(0.5, grainOf(light ? q : q.yx, own.x, light ? w.pixel : w.pixel.yx, streaks), wood), edge = min(near2.x, near2.y);
    // (from very far the two colors are one)
    vec2  soft1 = clamp(near2 / (0.5 * px + 1e-4), 0.0, 1.0);
    float much = 0.5 + 0.5 * (light ? 1.0 : -1.0) * soft1.x * soft1.y * (1.0 - smoothstep(0.35, 0.80, px / min(size.x, size.y))) * (w.behind ? 0.50 : 1.0); // (calmer in the back)
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, much);
    color *= (0.86 + 0.28 * grain) * (1.0 + 0.24 * variety * (own.y - 0.5)) * (0.95 + 0.10 * wave.x);
    s.slope = (wave.zw - 0.5) * 0.16 + (own.zw - 0.5) * 0.05 * wood;
    float inlay = lineAt(edge, 0.020, px);
    color = mix(color, skin.groove.rgb, mix(0.25, 0.60, wood) * inlay);
    color *= 1.0 + 0.10 * skin.groove.w * (1.0 - smoothstep(0.02, 0.05 + px, edge)) * (1.0 - inlay);
    gSheen = mix(0.12, 0.30, wood), s.open = 1.0;
    // Its frame, with a thin bright line inside
    vec4  rim = rimOf(skin);
    vec3  frame = mix(skin.rockLow.rgb * 0.62, rim.rgb, rim.a) * (0.90 + 0.20 * mix(small.y, streaks.x, wood));
    float in1 = w.c.g * 0.5, whole = 1.0 - smoothstep(0.02, 0.12, w.c.a);
    if (w.level || w.side) { if (w.side || w.n.y < 0.0) color = frame; }
    else {
        color = mix(color, skin.rock.rgb * 1.08, 0.80 * whole * lineAt(abs(in1 - 0.215), 0.020, px));
        color *= 1.0 - 0.22 * whole * (1.0 - smoothstep(0.18, 0.27, in1));
        float on = whole * (1.0 - smoothstep(0.175 - 0.5 * px, 0.180 + 0.5 * px, in1));
        color = mix(color, frame * (1.0 + 0.30 * skin.groove.w * (1.0 - smoothstep(0.01, 0.03 + px, in1))), on);
    }
    float gone = rough * smoothstep(0.60, 0.72, small.x * 0.5 + wave.y * 0.6 - 0.8 * min(edge, in1) + 0.05);
    color = mix(color, rawWood(grain), 0.55 * gone);
    s.color = color;
    bool missing = w.n.z > 0.62 ? w.p.z < 0.66 && w.c.a > 0.02 : w.c.a > 0.10 && w.torn <= 0.04 && !w.behind; // (or the side of the next one)
    if (w.torn > 0.04 || missing) {
        Surface raw = splinters(w, w.level || w.side ? w.q.yx : w.q, wave);
        if (wood < 0.5) { // grey board, in layers
            float line = lineAt(abs(fract(w.p.z / 0.14) - 0.5) * 0.14, 0.02, w.step);
            raw.color = vec3(0.43, 0.395, 0.34) * (0.85 + 0.30 * small.y) * (1.0 - (missing ? 0.0 : 0.30) * line), raw.slope = (small.zw - 0.5) * 0.4;
        }
        float bare = missing ? 1.0 : smoothstep(0.06, 0.30, w.torn);
        s.color = mix(s.color, raw.color * (missing ? 0.68 : 1.0), bare), s.slope = mix(s.slope, raw.slope, bare), gSheen *= 1.0 - bare;
    }
    return s;
}

// Thick felt, sewn together from large pieces and hemmed along its edge; where it is torn white wool comes out
Surface felt(Spot w, Skin skin) {
    Surface s;
    vec2  q = w.q, size = max(skin.size.xy, vec2(0.8));
    float px = w.px, variety = skin.size.z, clear = smoothstep(0.035, 0.012, px);
    Stone piece = plateAt(q, size, 0.36, w.arrangement);
    vec4  own = drawn(piece.at.x, piece.at.y, 45), wave = noises(vec3(q * 0.8, 5.5)), tuft = noises(vec3(q * 3.3 + wave.xy * 2.0, 17.5)), fine = noises(vec3(q * 19.0 + tuft.xy * 3.0, 31.5)), rim = rimOf(skin);
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.60 + (own.x - 0.5) * 1.3 * variety + 0.5 * (wave.x - 0.5) + 0.35 * (tuft.x - 0.5), 0.0, 1.0));
    color *= (1.0 + 0.18 * variety * (own.y - 0.5)) * (1.0 + clear * (0.16 * (fine.x - 0.5) + 0.10 * smoothstep(0.68, 0.76, fine.y)));
    vec2  towards;
    float edge = blockEdge(piece.to, 0.10, towards), sunk = exp(-edge * edge / 0.0040) * min(1.0, 0.08 / px);
    s.slope = (wave.zw - 0.5) * 0.45 + (tuft.zw - 0.5) * 0.45 * smoothstep(0.10, 0.04, px) - towards * (0.75 * sunk);
    color *= 1.0 - 0.24 * sunk;
    // Stitches: across the seams, and as a hem along what one sees of its edge
    vec3  thread = mix(paleOf(skin.rock.rgb, 0.55), rim.rgb, rim.a);
    float along = abs(towards.x) > 0.5 ? q.y : q.x, dash = abs(fract(along / 0.30) - 0.5) * 0.30, stitch = (1.0 - smoothstep(0.020 - 0.5 * px, 0.022 + 0.5 * px, dash)) * (1.0 - smoothstep(0.070 - 0.5 * px, 0.072 + 0.5 * px, edge));
    if (w.front && !w.behind) {
        vec2  way = vec2(dFdx(w.c.g), dFdy(w.c.g));
        float in1 = w.c.g * 0.5, run = abs(way.x) > abs(way.y) ? q.y : q.x, hem = 1.0 - smoothstep(0.02, 0.10, w.c.a);
        float line = (1.0 - smoothstep(0.018 - 0.5 * px, 0.020 + 0.5 * px, abs(in1 - 0.20))) * smoothstep(0.07 - 0.5 * px, 0.07 + 0.5 * px, abs(fract(run / 0.34) - 0.5) * 0.34);
        stitch = max(stitch, line * hem);
        color *= 1.0 - 0.18 * hem * exp(-(in1 - 0.20) * (in1 - 0.20) / 0.0016);
        color *= 1.0 + 0.14 * skin.groove.w * (1.0 - smoothstep(0.0, 0.10, in1));
    }
    color = mix(color, thread * (0.90 + 0.20 * fine.z), 0.85 * stitch * clamp(0.05 / px, 0.0, 1.0) * mix(1.0, 0.5, w.soft));
    s.open = 1.0 - 0.15 * sunk;
    float line = 0.0, e = w.front && w.c.a > 0.02 ? tornAt(w, 0.55, line) : -1.0, much = max(smoothstep(-0.06, 0.10, e), smoothstep(0.05, 0.25, w.torn));
    if (much > 0.0) { // wool: round white tufts
        vec3 wool = vec3(0.74, 0.71, 0.65) * (0.72 + 0.40 * tuft.x + 0.10 * fine.x);
        color = mix(color, wool, much), s.slope = mix(s.slope, (tuft.zw - 0.5) * 1.5, much), s.open = mix(s.open, 0.75 + 0.35 * tuft.x, much);
    }
    s.color = color;
    return s;
}

// The front of a high-rise: floors (Block height) with a band of windows between mullions (Block width). By night some rooms are lit, in
// the color of the rim or cool, more of them with Variety; by day the glass shows the sky. Broken: dark rooms, slabs, steel and pipes
Surface glazing(Spot w, Skin skin) {
    Surface s;
    vec2  size = max(skin.size.xy, vec2(0.5, 1.0)), q = w.q;
    float px = w.px, night = 1.0 - relief.sunDirection.w, variety = skin.size.z, rough = skin.wet.w;
    vec4  wave = noises(vec3(q * 0.5, 5.5)), small = noises(vec3(q * vec2(5.0, 3.0), 17.5)), rim = rimOf(skin);
    vec3  wall = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.6 + 0.8 * (wave.x - 0.5), 0.0, 1.0)) * (0.95 + 0.10 * small.x);
    s.open = 1.0, s.slope = (wave.zw - 0.5) * 0.10;
    if (w.level) { // a roof or what hangs over: slabs
        float joint = max(lineAt(abs(fract(q.x / (2.0 * size.x)) - 0.5) * 2.0 * size.x, 0.02, w.pixel.x), lineAt(abs(fract(q.y / 1.5) - 0.5) * 1.5, 0.02, w.pixel.y));
        s.color = wall * (1.0 - 0.35 * joint);
    } else {
        float v = q.y / size.y, floor1 = floor(v), up = (v - floor1) * size.y, u = q.x / size.x, column = floor(u), across = (u - column - 0.5) * size.x;
        vec4  own = drawn(int(column), int(floor1), 41), level1 = drawn(int(floor1), 17, 9);
        float sill = 0.30 * size.y, head = size.y - 0.05 * size.y; // m: where the band of windows begins and ends
        float half1 = 0.5 * size.x - 0.045; // half a pane
        float pane = min(half1 - abs(across), min(up - sill, head - up) - 0.03), glass = smoothstep(-0.5 * px, 0.5 * px + 0.004, pane) * clamp(1.5 - px / (0.35 * size.x), 0.0, 1.0);
        glass = mix(0.62 * smoothstep(-0.5 * px, 0.5 * px, min(up - sill, head - up)), glass, smoothstep(0.55, 0.25, w.pixel.x / size.x));
        // The spandrel: a plate under every window, a thin bright edge over it
        float seam = lineAt(size.x * 0.5 - abs(across), 0.018, w.pixel.x), sheet = up < sill ? 1.0 : 0.0;
        vec3  frame = mix(wall, wall * (0.92 + 0.16 * own.y), sheet) * mix(1.0, mix(0.86, 1.06, clamp(up / sill, 0.0, 1.0)), sheet);
        frame *= 1.0 - 0.30 * seam * sheet;
        frame *= 1.0 + 0.40 * skin.groove.w * lineAt(abs(up - sill + 0.02), 0.045, w.pixel.y) - 0.25 * lineAt(abs(up - 0.02), 0.05, w.pixel.y);
        frame = mix(frame, wall * 0.62, (1.0 - sheet) * (1.0 - lineAt(abs(across) - size.x * 0.5 + 0.02, 0.03, px) * 0.5));
        // Dark glass. What it shows of the sky runs over the panes at a slant, each pane stands a little differently
        float lean = (q.x * 0.35 + q.y) * 0.16 + 0.20 * (own.z - 0.5) + 0.25 * (wave.y - 0.5), in1 = clamp((up - sill) / (head - sill), 0.0, 1.0);
        float mirror = smoothstep(0.35, 0.50, fract(lean)) * (1.0 - smoothstep(0.62, 0.80, fract(lean)));
        vec3  sky = mix(relief.haze.rgb, relief.skyColor.rgb, 0.5);
        vec3  dark = skin.groove.rgb * (0.75 + 0.50 * in1) * (0.88 + 0.24 * own.w) + sky * mix(0.30, 0.07, max(night, w.soft)) * (0.30 + 0.70 * mirror) * (0.35 + 0.65 * in1);
        // Rooms: two to five windows that are lit together
        float run = 2.0 + floor(3.99 * level1.x), room = floor((column + floor(level1.y * 7.0)) / run);
        vec4  lamp = drawn(int(room), int(floor1), 57 + 6 * w.arrangement);
        float lit = step(lamp.x, 0.12 + 0.55 * variety) * (1.0 - smoothstep(0.35, 0.60, w.c.a)), strong = lit * (0.58 + 0.42 * lamp.z) * mix(0.10, 1.0, night);
        vec3  warm = rim.a > 0.0 ? rim.rgb : vec3(1.0, 0.56, 0.22), tone = lamp.y < 0.66 ? mix(warm, warm * vec3(1.0, 1.12, 1.35), lamp.w) : vec3(0.42, 0.70, 0.95);
        // (a ceiling that shines, a blind drawn down in some of them, something dark that stands at the window)
        float blind = step(0.72, own.x) * smoothstep(-0.02, 0.02, in1 - mix(0.35, 0.80, own.y)), near = smoothstep(0.30, 0.12, px / size.x);
        tone = mix(tone, vec3(1.0, 0.95, 0.86), 0.30 * in1 * in1 * (1.0 - blind));
        float inside = mix(0.62, 1.0, in1 * in1) + 0.40 * near * lineAt(abs(in1 - 0.87), 0.06, w.pixel.y / size.y) * (1.0 - blind);
        float stood = smoothstep(0.065, 0.025, px / size.x) * lit; // (not from afar: there it would be a pattern)
        if (stood * glass > 0.0) {
            float high = head - sill, y = up - sill, fuzz = 0.5 * px + 0.012, x = across - 0.5 * (own.w - 0.5) * size.x; // (m above the sill, m beside what stands there)
            float stands = smoothstep(fuzz, -fuzz, y - 0.20 * high * step(own.y, 0.60)); // a long table, on it a screen, a plant or somebody
            if (own.z < 0.22) stands = max(stands, smoothstep(fuzz, -fuzz, min(max(abs(x) - 0.22, abs(y - 0.37 * high) - 0.12), max(abs(x) - 0.04, abs(y - 0.24 * high) - 0.12))));
            else if (own.z < 0.40) { // (leaves all around, above a pot)
                vec2  leaf = vec2(x, y - 0.36 * high);
                float turn = atan(leaf.x, leaf.y + 1e-4);
                stands = max(stands, smoothstep(fuzz, -fuzz, min(length(leaf) - 0.34 * (0.45 + 0.55 * abs(cos(turn * 2.5))) * (0.6 + 0.4 * cos(turn)), max(abs(x) - 0.10, y - 0.30 * high))));
            } else if (own.z < 0.54) stands = max(stands, smoothstep(fuzz, -fuzz, min(length(vec2(x, y - 0.66 * high)) - 0.12, max(abs(x) - 0.20 + 0.10 * smoothstep(0.40, 0.60, y / high), y - 0.58 * high))));
            inside *= 1.0 - 0.58 * stood * stands * (1.0 - 0.6 * blind);
        }
        inside *= 1.0 - 0.34 * blind;
        dark = mix(dark, tone * 0.20, lit * 0.45 * inside * mix(0.35, 1.0, night));
        s.color = mix(frame, dark, glass), gSheen = 0.5 * glass;
        float deep = glass * (1.0 - smoothstep(0.0, 0.10, head - up)) * near; // (the frame throws a shadow on the glass)
        s.color *= 1.0 - 0.35 * deep;
        gGlow = tone * (inside * strong * glass * (w.behind ? 0.55 : 1.20));
        s.slope = mix(s.slope + vec2(-sign(across) * 0.5 * smoothstep(0.05, 0.0, abs(half1 - abs(across))) * (1.0 - sheet), 0.0), (own.yz - 0.5) * 0.05, glass);
        // Streaks of rain and dirt under the windows
        if (rough * sheet > 0.0) s.color *= 1.0 - 0.28 * rough * smoothstep(0.50, 0.75, noises(vec3(q.x * 4.0, q.y * 0.5, 44.5)).x) * smoothstep(0.0, 0.5, up / sill);
        if (w.n.z > 0.62 && w.p.z < 0.66 && w.c.a > 0.02 && !w.behind) { // the front is gone: one looks into a dark room
            float slab = smoothstep(-0.5 * px, 0.5 * px, 0.14 * size.y - up), pipe = 0.0;
            vec2  from = vec2(abs(fract(q.x / 1.9 + 0.3) - 0.5) * 1.9, 0.0);
            pipe = smoothstep(-0.5 * px, 0.5 * px, 0.055 - from.x);
            vec3 room1 = mix(skin.groove.rgb * 0.55, skin.rockLow.rgb * 0.30, in1) * (0.8 + 0.4 * small.y);
            room1 = mix(room1, skin.rockLow.rgb * (0.45 + 0.6 * smoothstep(0.055, 0.0, from.x)), pipe);
            s.color = mix(room1, skin.rock.rgb * 0.60, slab), s.slope = vec2(0.0), s.open = 0.85, gGlow = vec3(0.0), gSheen = 0.0;
        }
    }
    if (w.torn > 0.04) { // broken concrete at every floor, between them dark with pipes and steel; the glass in front is a thin bright edge
        float v = w.p.y / size.y, up = fract(v) * size.y, blur = max(fwidth(w.p.y), 1e-4);
        float slab = smoothstep(-0.5 * blur, 0.5 * blur, 0.20 * size.y - abs(up - 0.08 * size.y) - 0.06 * (small.y - 0.5));
        float z = fract(w.p.z / 0.85 + 0.2) - 0.5, pipe = smoothstep(-w.step, w.step, 0.10 - abs(z) * 0.85), shell = smoothstep(0.60 - w.step, 0.60 + w.step, w.p.z);
        vec3  grey = vec3(dot(skin.rock.rgb, vec3(0.3, 0.5, 0.2))) * (0.80 + 0.55 * small.x) + 0.03;
        vec3  inner = mix(mix(skin.groove.rgb * 0.7, skin.rockLow.rgb * 0.45, wave.x), steelOf(skin) * (0.45 + 0.9 * smoothstep(0.10, 0.0, abs(z + 0.03))), 0.8 * pipe);
        vec3  cut = mix(mix(inner, grey, slab), skin.rock.rgb * 1.05, 0.75 * shell);
        // (rods stick out of the slab: rust)
        float rod = slab * (1.0 - smoothstep(0.03, 0.035 + w.step, length(vec2(abs(fract(w.p.z / 0.45) - 0.5) * 0.45, (up - 0.08 * size.y) * 0.8))));
        cut = mix(cut, vec3(0.16, 0.065, 0.030), 0.8 * rod);
        float much = smoothstep(0.08, 0.30, w.torn);
        s.color = mix(s.color, cut, much), s.slope = mix(s.slope, (small.zw - 0.5) * 0.7 * slab, much), s.open = mix(s.open, mix(0.7, 1.0, slab), much);
        gGlow *= 1.0 - much, gSheen *= 1.0 - much;
    }
    return s;
}

Surface crafted(Spot w, Skin skin, int pattern, float stud) {
    if (pattern == kCardboard) return cardboard(w, skin);
    if (pattern == kPaper) return paper(w, skin);
    if (pattern == kStuds) return studs(w, skin, stud);
    if (pattern == kBlocks) return woodBlocks(w, skin);
    if (pattern == kBoard) return boardFields(w, skin);
    if (pattern == kFelt) return felt(w, skin);
    return glazing(w, skin);
}
