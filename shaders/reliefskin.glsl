// What the rules have built of a ground in depth (relief.frag, kinds from ReliefVertex::Skin on): walls of hewn stone, floors of
// timber, roofs, plaster - painted over flat faces from a few numbers of the vertices (game/ReliefRock). Needs reliefrock.glsl.
//
// vColor: r below 0.5 torn open, above 0.5 how much grows over it; g distance to the edge of its face (1 = 0.5 m); timber: g and b
// metres to its upper and lower face (1 = 2.55 m; upright: left and right). vExtra: light of the sky, which arrangement of the
// stones, a random number. Lengths are metres; every line gets as wide as a pixel and fades where it is narrower

const int kPatternRock = 0, kCourses = 1, kPlanks = 2, kTiles = 3, kPlaster = 4; // ReliefSkin::Pattern

vec4 drawn(int x, int y, int z) { return texelFetch(uNoise, ivec3(x & 63, y & 63, z & 63), 0); }

struct Stone {
    ivec2 at;
    vec4  to; // m to its left, right, lower and upper end
};
// must match stoneAt of game/ReliefRock.cpp
Stone stoneAt(vec2 p, vec2 size, int arrangement) {
    Stone s;
    float v = p.y / size.y;
    int   row = int(floor(v));
    float low = float(row) + 0.24 * (drawn(row, 31, 7).x - 0.5), high = float(row + 1) + 0.24 * (drawn(row + 1, 31, 7).x - 0.5);
    if (v < low) --row, high = low, low = float(row) + 0.24 * (drawn(row, 31, 7).x - 0.5);
    else if (v >= high) ++row, low = high, high = float(row + 1) + 0.24 * (drawn(row + 1, 31, 7).x - 0.5);
    vec4  own = drawn(row, 47 + 3 * arrangement, 11);
    float wide = size.x * (0.75 + 0.5 * own.x), u = p.x / wide + own.y * 16.0;
    int   z = 5 * arrangement + 19, column = int(floor(u));
    float left = float(column) + 0.56 * (drawn(column, row, z).x - 0.5), right = float(column + 1) + 0.56 * (drawn(column + 1, row, z).x - 0.5);
    if (u < left) --column, right = left, left = float(column) + 0.56 * (drawn(column, row, z).x - 0.5);
    else if (u >= right) ++column, left = right, right = float(column + 1) + 0.56 * (drawn(column + 1, row, z).x - 0.5);
    s.at = ivec2(column, row);
    s.to = vec4((u - left) * wide, (right - u) * wide, (v - low) * size.y, (high - v) * size.y);
    return s;
}

// How far inside a block with round corners (m, below 0 in the joint), and where its nearest edge lies
float blockEdge(vec4 to, float corner, out vec2 towards) {
    vec2 near = min(to.xz, to.yw), side = vec2(to.x < to.y ? -1.0 : 1.0, to.z < to.w ? -1.0 : 1.0), in1 = corner - near;
    if (in1.x > 0.0 && in1.y > 0.0) {
        float l = length(in1);
        towards = in1 / max(l, 1e-4) * side;
        return corner - l;
    }
    towards = near.x < near.y ? vec2(side.x, 0.0) : vec2(0.0, side.y);
    return min(near.x, near.y);
}

// A line of this width (m) where `away` is 0, seen by pixels of this size
float lineAt(float away, float width, float pixel) {
    return (1.0 - smoothstep(width * 0.5 - pixel * 0.5, width * 0.5 + pixel * 0.5 + 1e-4, away)) * min(1.0, width / max(pixel, 1e-5));
}

struct Surface {
    vec3  color;
    vec2  slope;  // of its height, along both axes of the face
    float open;   // how much light gets to it
};

// Hewn blocks in rows. soft: 1 for what lies back in the shade, less relief
Surface courses(vec2 q, vec2 pixel, Skin skin, vec2 size, int arrangement, float soft) {
    Surface s;
    float rough = skin.wet.w, px = max(pixel.x, pixel.y);
    vec4  wave = noises(vec3(q * 1.9, 3.5)), small = noises(vec3(q * 6.5, 11.5));
    Stone stone = stoneAt(q + (wave.xy - 0.5) * 0.05 * rough, size, arrangement);
    vec4  own = drawn(stone.at.x, stone.at.y, 41), more = drawn(stone.at.x, stone.at.y, 53);
    vec2  towards;
    float corner = min(0.05 + 0.13 * own.w, 0.3 * size.y);
    float edge = blockEdge(stone.to, corner, towards) - 0.020 - 0.012 * rough;
    edge -= rough * (0.050 * max(small.x - 0.45, 0.0) + 0.10 * smoothstep(0.62, 0.78, wave.z) * smoothstep(0.5, 0.9, more.x)); // (worn, and some corners broken off)
    float joint = 1.0 - smoothstep(-0.55 * px, 0.55 * px + 0.012, edge);
    float round1 = 0.05 + 0.05 * more.y, fall = clamp(1.0 - edge / round1, 0.0, 1.0);
    s.slope = towards * (-1.15 * fall * fall * clamp(round1 / px * 0.6, 0.0, 1.0)) * (1.0 - joint);
    s.slope += ((own.yz - 0.5) * 0.26 + (wave.zw - 0.5) * 0.40 + (small.yz - 0.5) * 0.15 * smoothstep(0.09, 0.03, px)) * (0.35 + rough) * (1.0 - joint);
    s.slope *= mix(1.0, 0.62, soft);

    // Each stone another tone between both colors, a few much darker, a few pale; lighter towards its upper edge
    float variety = skin.size.z, tone = own.x;
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.5 + (tone - 0.5) * (0.6 + 1.1 * variety) + 0.35 * (wave.w - 0.5), 0.0, 1.0));
    color *= 1.0 + variety * (0.42 * (more.z - 0.5) - 0.24 * step(0.88, more.w) + 0.22 * step(more.w, 0.10));
    color *= mix(vec3(1.0), mix(vec3(0.93, 0.99, 1.09), vec3(1.10, 1.0, 0.88), own.y), 0.35 + 0.65 * variety);
    float upper = stone.to.z / max(stone.to.z + stone.to.w, 1e-3);
    color *= mix(0.86, 1.10, upper);
    // Strokes of the brush along the block
    if (kDetail > 0) {
        vec4 strokes = noises(vec3(q.x * 1.1, q.y * 8.5, own.z * 60.0));
        float hatch = smoothstep(0.55, 0.66, strokes.x) - smoothstep(0.56, 0.68, strokes.y);
        color *= 1.0 + 0.15 * hatch * mix(1.0, 0.7, soft);
        // Its worn edges are pale, most of all the upper ones, as if drawn with a dry brush
        float wide = 0.014 + 0.050 * strokes.z * strokes.z, up = 0.45 + 0.55 * clamp(towards.y * 1.2 + 0.25, 0.0, 1.0);
        float pale = (1.0 - smoothstep(wide * 0.5, wide + px, edge)) * (1.0 - joint) * smoothstep(0.30, 0.70, 0.5 * strokes.w + 0.5 * wave.y);
        color *= 1.0 + skin.groove.w * 0.62 * pale * up * mix(1.0, 0.6, soft);
    }
    if (kDetail > 1) { // pores and chips of the chisel
        float near = smoothstep(0.055, 0.015, px);
        vec4  fine = noises(vec3(q * 15.0, own.x * 30.0));
        color *= 1.0 + near * (0.10 * (fine.x - 0.5) - 0.22 * smoothstep(0.73, 0.77, fine.y) + 0.12 * smoothstep(0.74, 0.78, fine.z));
        s.slope += (fine.zw - 0.5) * 0.18 * near * (1.0 - joint);
    }
    float deep = 1.0 - smoothstep(0.0, 0.13, edge);
    color *= 1.0 - 0.26 * deep * deep;
    s.color = mix(color, skin.groove.rgb * (0.85 + 0.5 * small.w), joint * mix(0.92, 0.78, soft));
    s.open = 1.0 - 0.45 * joint - 0.14 * deep;
    return s;
}

// What a wall is filled with: small broken stones in pale mortar. Shows where it was torn open
Surface rubble(vec2 q, vec2 pixel, Skin skin) {
    Surface s;
    float px = max(pixel.x, pixel.y);
    vec2  g = q / 0.34 + (noises(vec3(q * 2.3, 8.5)).xy - 0.5) * 0.5;
    ivec2 base = ivec2(floor(g));
    float first = 9.0, second = 9.0;
    vec2  to = vec2(0.0);
    ivec2 which = base;
    for (int j = -1; j <= 1; ++j)
        for (int i = -1; i <= 1; ++i) {
            ivec2 c = base + ivec2(i, j);
            vec2  d = vec2(c) + 0.15 + 0.7 * drawn(c.x, c.y, 29).xy - g;
            float l = dot(d, d);
            if (l < first) second = first, first = l, to = d, which = c;
            else second = min(second, l);
        }
    vec4  own = drawn(which.x, which.y, 37);
    float edge = (sqrt(second) - sqrt(first)) * 0.17 - 0.016;
    float joint = 1.0 - smoothstep(-0.6 * px, 0.6 * px + 0.02, edge);
    vec4  small = noises(vec3(q * 9.0, 21.5));
    s.slope = -to * (0.95 * (1.0 - joint)) + (small.xy - 0.5) * 0.5 + (own.xy - 0.5) * 0.5 * (1.0 - joint);
    vec3 stone = mix(skin.rockLow.rgb, skin.rock.rgb, own.z) * (0.80 + 0.62 * own.w);
    vec3 mortar = mix(skin.rock.rgb, vec3(dot(skin.rock.rgb, vec3(0.40, 0.42, 0.18))) * vec3(1.12, 1.0, 0.80), 0.5) * (0.72 + 0.30 * small.z);
    s.color = mix(stone * (1.0 + 0.4 * (1.0 - smoothstep(0.0, 0.05, edge)) * small.w), mortar, joint);
    s.open = 1.0 - 0.32 * joint;
    return s;
}

// The grain of wood along x: streaks, a knot here and there. 0.5 is its mean
float grainOf(vec2 q, float which, vec2 pixel, out vec4 streaks) {
    streaks = noises(vec3(q.x * 0.9, q.y * 21.0, which * 60.0));
    vec4 broad = noises(vec3(q.x * 0.55, q.y * 5.5, which * 60.0 + 7.0));
    float near = smoothstep(0.06, 0.02, pixel.y);
    return 0.5 + (streaks.x - 0.5) * 0.9 * near + (broad.x - 0.5) * 0.8;
}

// Boards side by side, along x
Surface boards(vec2 q, vec2 pixel, Skin skin, vec2 size, int arrangement, float shade) {
    Surface s;
    Stone board = stoneAt(q, size, arrangement);
    vec4  own = drawn(board.at.x, board.at.y, 43), streaks;
    vec2  towards;
    float edge = blockEdge(board.to, 0.02, towards) - 0.009, px = max(pixel.x, pixel.y);
    float joint = 1.0 - smoothstep(-0.5 * px, 0.5 * px + 0.008, edge), fall = clamp(1.0 - edge / 0.035, 0.0, 1.0);
    float grain = grainOf(q, own.x, pixel, streaks);
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.5 + (own.y - 0.5) * (0.6 + skin.size.z) + (grain - 0.5) * 0.9, 0.0, 1.0));
    color *= (0.90 + 0.30 * grain) * (1.0 + 0.30 * (own.z - 0.5) * (0.4 + skin.size.z));
    color *= 1.0 + 0.45 * skin.groove.w * (1.0 - smoothstep(0.008, 0.022 + px, edge)) * (1.0 - joint) * streaks.w * (0.5 + 0.5 * towards.y);
    // A nail at each end
    vec2  nail = vec2(min(board.to.x, board.to.y) - 0.11, min(board.to.z, board.to.w) - 0.07);
    color *= 1.0 - 0.6 * lineAt(length(nail), 0.045, px);
    s.color = mix(color, skin.groove.rgb * 0.5, joint) * shade;
    s.slope = towards * (-0.8 * fall * fall * (1.0 - joint)) + vec2(0.0, (streaks.y - 0.5) * 0.55) + (own.zw - 0.5) * 0.14;
    s.open = 1.0 - 0.5 * joint;
    return s;
}

// A floor of timber: boards on top, under them the heads of the joists that carry them, below all a beam along its edge
Surface timber(vec3 p, vec3 n, vec2 pixel, Skin skin, float below, float above, bool upright, bool level, bool side, int arrangement) {
    float every = max(skin.size.x, 0.5), wide = max(skin.size.y, 0.12);
    if (upright) // a post: boards that stand
        return boards(side ? vec2(p.y, p.z) : vec2(p.y, p.x), pixel.yx, skin, vec2(3.4, wide), arrangement, 1.0);
    if (level && n.y > 0.0) return boards(vec2(p.x, p.z), pixel, skin, vec2(3.2, wide), arrangement, 1.0);
    int   at = int(floor(p.x / every));
    vec4  own = drawn(at, 61, 13 + arrangement);
    float half1 = min(0.18 + 0.06 * own.x, 0.34 * every), off = p.x - (float(at) + 0.5 + 0.16 * (own.y - 0.5)) * every, px = max(pixel.x, pixel.y);
    Surface s;
    if (level) { // from below: the joists, and the boards between them in the dark
        float in1 = half1 - abs(off);
        vec4  streaks;
        if (in1 < 0.0) {
            s = boards(vec2(p.x, p.z), pixel, skin, vec2(3.2, wide), arrangement, 0.55);
            s.color *= mix(0.45, 1.0, smoothstep(0.0, 0.35, -in1));
            return s;
        }
        float grain = grainOf(vec2(p.z, p.x), own.z, pixel.yx, streaks);
        s.color = mix(skin.rockLow.rgb, skin.rock.rgb, 0.25 + 0.5 * grain) * (0.9 + 0.25 * own.w);
        s.slope = vec2(-sign(off) * -0.9 * pow(clamp(1.0 - in1 / 0.06, 0.0, 1.0), 2.0) + (streaks.y - 0.5) * 0.3, 0.0);
        s.open = 1.0;
        return s;
    }
    float along = side ? p.z : p.x, thick = below + above;
    float board = min(0.19, 0.22 * thick), beam = min(0.34, 0.28 * thick);
    if (below < board) {
        s = boards(vec2(along, board * 0.5 - below + 40.0 * wide), pixel, skin, vec2(3.2, 80.0), arrangement, 1.0);
        float low = board - below, edge = min(below, low);
        s.color *= (1.0 - 0.75 * lineAt(low, 0.030, px)) * (1.0 + 0.5 * skin.groove.w * (1.0 - smoothstep(0.010, 0.030 + px, below))) * 1.10;
        s.slope.y += (below < low ? 0.7 : -0.7) * pow(clamp(1.0 - edge / 0.05, 0.0, 1.0), 2.0);
        return s;
    }
    if (above < beam || side) {
        float y = side ? below - board : beam - above, high = side ? thick - board : beam;
        s = boards(vec2(along * 0.8 + 3.7, (side ? 0.0 : 31.0) + y), pixel, skin, vec2(5.0, side ? 0.34 : 80.0), arrangement, 0.88);
        float edge = min(y, high - y);
        s.color *= (1.0 - 0.8 * lineAt(y, 0.034, px)) * (1.0 + 0.45 * skin.groove.w * (1.0 - smoothstep(0.012, 0.035 + px, max(y - 0.02, 0.0))));
        s.slope.y += (y < high - y ? 0.8 : -0.8) * pow(clamp(1.0 - edge / 0.06, 0.0, 1.0), 2.0);
        if (!side) { // a wooden peg into every joist
            float peg = length(vec2(off, y - beam * 0.5));
            s.color *= 1.0 - 0.55 * lineAt(abs(peg - 0.050), 0.018, px) + 0.16 * (1.0 - smoothstep(0.03, 0.045 + px, peg));
        }
        return s;
    }
    float y = below - board, high = thick - board - beam, in2 = min(half1 - abs(off), min(y, high - y) - 0.015);
    vec4  streaks = noises(vec3(p.x * 9.0, p.y * 9.0, own.x * 50.0));
    // Between the joists it goes in: dark, darkest under the boards
    float sunk = smoothstep(0.0, 0.30, y);
    vec3  dark = mix(skin.groove.rgb * 0.45, skin.rockLow.rgb * 0.34, 0.65 * sunk) * (0.85 + 0.3 * streaks.x);
    dark *= mix(0.5, 1.0, smoothstep(0.0, 0.22, abs(off) - half1));
    float far = smoothstep(0.018, 0.055, px); // (from afar a calm band, no row of black holes)
    dark = mix(dark, skin.rockLow.rgb * 0.50, 0.75 * far);
    // The head of a joist: rings around a heart that lies somewhere in it, cracks from there outwards
    vec2  heart = vec2(off - 0.10 * (own.z - 0.5), y - high * (0.45 + 0.2 * own.w));
    float ring = length(heart) * (1.0 + 0.16 * (streaks.y - 0.5)), turn = atan(heart.y, heart.x);
    float rings = (0.5 + 0.5 * sin(ring * 95.0 + 5.0 * streaks.z)) * smoothstep(0.035, 0.012, px);
    float split = smoothstep(0.93, 0.99, sin(turn * 2.0 + own.y * 20.0 + 2.5 * (streaks.w - 0.5))) * smoothstep(0.03, 0.12, ring);
    vec3  head = mix(skin.rock.rgb, skin.rockLow.rgb, 0.22 + 0.34 * rings) * vec3(1.16, 1.06, 0.92) * (1.0 - 0.45 * split) * (0.92 + 0.3 * (own.w - 0.5)) * (1.0 - 0.26 * far);
    head *= 1.0 + 0.45 * skin.groove.w * (1.0 - smoothstep(0.010, 0.035 + px, in2)) * streaks.y;
    float cover = smoothstep(-0.5 * px, 0.5 * px + 0.004, in2);
    s.color = mix(dark, head, cover);
    vec2 towards = half1 - abs(off) < min(y, high - y) ? vec2(sign(off), 0.0) : vec2(0.0, y < high - y ? 1.0 : -1.0);
    s.slope = towards * (-0.9 * pow(clamp(1.0 - in2 / 0.05, 0.0, 1.0), 2.0)) * cover;
    s.open = mix(0.45 + 0.35 * far, 1.0, cover);
    return s;
}

// A roof: rows of tiles, each with a round lower edge that lies on the row below
Surface tiles(vec2 q, vec2 pixel, Skin skin, int arrangement) {
    Surface s;
    vec2  size = max(skin.size.xy, vec2(0.1));
    vec4  wave = noises(vec3(q * 1.3, 2.5));
    float px = max(pixel.x, pixel.y), v = (q.y + (wave.x - 0.5) * 0.07) / size.y, row = floor(v), high = v - row;
    float u = q.x / size.x + 0.5 * mod(row, 2.0), over = (fract(u) - 0.5) * 2.0;
    if (high < 0.34 * over * over) { // (below the round edge: the tile of the row under it shows)
        row -= 1.0, high += 1.0;
        u = q.x / size.x + 0.5 * mod(row, 2.0), over = (fract(u) - 0.5) * 2.0;
    }
    ivec2 at = ivec2(int(floor(u)), int(row));
    vec4  own = drawn(at.x, at.y, 17 + arrangement), small = noises(vec3(q * 8.0, own.x * 40.0));
    float low = (high - 0.34 * over * over) * size.y, covered = (high - (1.0 + 0.34 * pow(1.0 - abs(over), 2.0))) * size.y; // m above its edge; below 0: m under the next row
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.5 + (own.x - 0.5) * (0.5 + 1.2 * skin.size.z), 0.0, 1.0));
    color *= (1.0 + skin.size.z * 0.5 * (own.y - 0.5)) * mix(1.10, 0.74, smoothstep(0.0, 1.0, high)) * (0.88 + 0.24 * small.x);
    color *= 1.0 + 0.55 * skin.groove.w * (1.0 - smoothstep(0.012, 0.045 + px, low)) * smoothstep(0.25, 0.7, small.y);
    color *= mix(0.45, 1.0, smoothstep(0.0, 0.09, -covered)); // (the shadow of the row above)
    float between = lineAt((1.0 - abs(over)) * 0.5 * size.x, 0.022, px) * step(0.02, low);
    s.color = mix(color, skin.groove.rgb, 0.75 * between);
    s.slope = vec2(0.42 * over, -0.30) * (1.0 - between) * smoothstep(0.35, 0.10, px) + (small.zw - 0.5) * 0.3 + (own.zw - 0.5) * 0.22;
    s.open = 1.0 - 0.25 * between;
    return s;
}

// Smooth plaster, laid on by hand; where it has come off one sees small stones
Surface plaster(vec2 q, vec2 pixel, Skin skin, int arrangement, float soft) {
    Surface s;
    vec4  broad = noises(vec3(q * 0.42, 14.5)), middle = noises(vec3(q * vec2(1.5, 2.3), 25.5)), small = noises(vec3(q * 7.0, 33.5));
    float px = max(pixel.x, pixel.y);
    float bare = broad.x + 0.34 * (middle.x - 0.5) + 0.07 * (small.x - 0.5) - (0.97 - 0.34 * skin.wet.w); // above 0: gone
    vec3  color = mix(skin.rockLow.rgb, skin.rock.rgb, clamp(0.68 + 0.9 * (broad.y - 0.5) + 0.5 * (middle.y - 0.5), 0.0, 1.0));
    color *= (1.0 + 0.20 * (broad.z - 0.5)) * mix(vec3(0.97, 0.99, 1.04), vec3(1.05, 1.0, 0.93), broad.w) * (0.95 + 0.10 * small.y);
    float crack = lineAt(abs(middle.z - 0.5) * 0.45 + 0.10 * smoothstep(0.30, 0.55, broad.z), 0.014, px);
    color *= 1.0 - 0.42 * crack;
    s.slope = (middle.zw - 0.5) * 0.45 + (small.zw - 0.5) * 0.16;
    s.open = 1.0;
    if (bare > -0.06) {
        Surface under = courses(q, pixel, skin, vec2(0.62, 0.27), arrangement, soft);
        float off = smoothstep(-0.004, 0.008 + px * 0.15, bare), rim = smoothstep(-0.055, -0.004, bare) * (1.0 - off);
        under.color *= 0.66 * mix(0.55, 1.0, smoothstep(0.0, 0.07, bare));
        color *= 1.0 + 0.22 * rim;
        s.color = mix(color, under.color, off), s.slope = mix(s.slope, under.slope, off), s.open = mix(1.0, under.open, off);
        return s;
    }
    s.color = color;
    return s;
}

// As rockAlbedo of reliefrock.glsl, of what the rules have built
vec3 skinAlbedo(vec3 p, int kind, vec4 c, vec3 extra, float burnt, inout vec3 n, inout float sky, out float wax) {
    Skin skin = relief.skins[kind & 7];
    int  pattern = int(skin.coverDry.w + 0.5), arrangement = int(extra.y + 0.5);
    bool behind = (kind & 8) != 0;
    float grown = max(c.r * 2.0 - 1.0, 0.0), torn = max(1.0 - c.r * 2.0, 0.0), soft = behind ? 1.0 : 0.0;
    bool level = abs(n.y) > 0.62, side = !level && abs(n.x) > 0.62;
    vec2 q = level ? p.xz : side ? vec2(p.z + 0.37, p.y) : p.xy;
    vec3 along = side ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0), across = level ? vec3(0.0, 0.0, 1.0) : vec3(0.0, 1.0, 0.0);
    vec2 pixel = max(fwidth(q), vec2(1e-4));
    Surface s;
    if (pattern == kPlanks && !behind) s = timber(p, n, pixel, skin, c.g * 2.55, c.b * 2.55, (kind & 32) != 0, level, side, arrangement);
    else if (pattern == kTiles) s = tiles(q, pixel, skin, arrangement);
    else if (pattern == kPlaster) s = plaster(q, pixel, skin, arrangement, soft);
    else if (pattern == kPlanks) s = boards(q.yx, pixel.yx, skin, vec2(3.4, max(skin.size.y, 0.12)), arrangement, 1.0); // (a wall of boards)
    else if (level && pattern == kCourses) s = courses(q, pixel, skin, vec2(0.95, 0.8) * skin.size.y * 1.35, arrangement, 0.6); // flagstones
    else if (pattern == kCourses) s = courses(q, pixel, skin, skin.size.xy, arrangement, soft);
    else s = rubble(q * 0.45, pixel * 0.45, skin);
    if (torn > 0.04 && pattern != kPlanks) {
        Surface inner = rubble(q, pixel, skin);
        float much = smoothstep(0.10, 0.34, torn);
        s.color = mix(s.color, inner.color, much), s.slope = mix(s.slope, inner.slope, much), s.open = mix(s.open, inner.open, much);
    } else if (torn > 0.04) { // splintered: pale raw wood in long fibres
        vec4 fibres = noises(vec3(q.x * 1.6, q.y * 24.0, 9.5)), broad = noises(vec3(q.x * 2.2, q.y * 9.0, 31.5));
        vec3 raw = mix(skin.rock.rgb, vec3(dot(skin.rock.rgb, vec3(0.45, 0.4, 0.15))) * vec3(1.25, 1.0, 0.66), 0.45) * (0.85 + 0.9 * fibres.x) * (0.7 + 0.6 * broad.x);
        s.color = mix(s.color, raw, smoothstep(0.1, 0.5, torn)), s.slope = mix(s.slope, (broad.yz - 0.5) * vec2(0.3, 1.8), torn);
    }

    vec3 color = s.color;
    vec4 broad = noises(p * vec3(0.50, 0.62, 0.50));
    // Stains of many years, running down from the edges; cooler and warmer
    vec4 runs = noises(vec3(q.x * 1.7, q.y * 0.28, 44.5));
    color *= 1.0 - 0.30 * smoothstep(0.52, 0.80, 0.6 * runs.x + 0.4 * broad.x);
    color *= mix(vec3(0.95, 0.99, 1.06), vec3(1.05, 1.0, 0.93), smoothstep(0.3, 0.7, broad.w)) * (0.90 + 0.20 * broad.z);
    if (pattern != kPlanks && !behind) { // its outline is worn and pale
        float edge = c.g * 0.5, width = 0.020 + 0.06 * runs.z * runs.z, line = 1.0 - smoothstep(width * 0.5, width + pixel.x, edge);
        color *= 1.0 + 0.55 * skin.groove.w * line * (1.0 - torn) * smoothstep(0.25, 0.65, broad.y);
    }
    if (behind) color = mix(color, vec3(dot(color, vec3(0.30, 0.55, 0.15))), 0.08) * 0.88;
    float grey = dot(color, vec3(0.2126, 0.7152, 0.0722));
    color = max(mix(vec3(grey), color, skin.rockLow.w), 0.0) * skin.rock.w;
    // By night towards blue violet, as the rock (not where a lamp stands beside it: that is light, this is paint)
    float night = 1.0 - relief.sunDirection.w;
    color = mix(color, dot(color, vec3(0.30, 0.50, 0.20)) * vec3(0.98, 0.90, 1.26), night * 0.42);
    sky *= s.open;

    // Moss, snow or sand on what lies under the open sky
    float cover = 0.0;
    if (grown > 0.0) {
        float fleck = 0.55 * broad.y + 0.45 * noises(vec3(q * 4.5, 51.5)).x;
        cover = smoothstep(0.30, 0.56, grown * 1.1 + (fleck - 0.5) * 0.75) * smoothstep(0.0, 0.15, grown) * (1.0 - burnt);
        color = mix(color, mix(skin.coverDry.rgb, skin.cover.rgb, smoothstep(0.30, 0.62, fleck + 0.2 * grown)) * (0.82 + 0.36 * runs.w), cover);
    }
    float damp = 1.0 - smoothstep(0.2, 1.4 + 1.1 * broad.x, p.y - relief.heights.z);
    color = mix(color, color * skin.wet.rgb, damp);
    wax = damp * 0.25 * smoothstep(0.35, 0.80, runs.y);
    n = normalize(n - (along * s.slope.x + across * s.slope.y) * (1.0 - 0.7 * cover));
    return color;
}
