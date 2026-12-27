// The rock of a ground in depth (relief.frag, kind Rock): painted from what its vertices know (game/ReliefRock), with a
// few cheap lookups into the noise. Needs relief.glsl and the sampler uNoise.
//
// vColor of rock: r below 0.5 freshly broken, above 0.5 how much grows over it; g distance to the edge of its flat face
// (1 = 0.5 m); b distance to the gap or the stone that stands out of it (1 = 1 m); a from the lower to the upper side of
// its stone. vExtra: light of the sky, the angle of the long axis of the stone (1 = 180 degrees), its random number

// How rich the rock is painted: 0 plain, 1 with hatching and stains, 2 also with fine grain, chips and lichen (kDetail:
// relief.frag)

// Smooth noise with a lattice spacing of 1: four independent values, 0..1
vec4 noises(vec3 p) {
    vec3 f = fract(p);
    return textureLod(uNoise, (floor(p) + f * f * (3.0 - 2.0 * f) + 0.5) / 64.0, 0.0);
}

// Changes the normal and the light of the sky that arrives, gives the color; wax: how wet it shines
vec3 rockAlbedo(vec3 p, vec4 rock, vec3 extra, float burnt, inout vec3 n, inout float sky, out float wax) {
    float pixel = 1.0 / relief.place.z; // m
    float edge = rock.g * 0.5, gap = rock.b, random = extra.z;
    float grown = max(rock.r * 2.0 - 1.0, 0.0), torn = max(1.0 - rock.r * 2.0, 0.0);
    vec4 broad = noises(p * vec3(0.62, 0.80, 0.62));
    // Strokes of a brush along the stone, a little crosswise from stone to stone
    vec4 strokes = vec4(0.5);
    vec2 axis = vec2(1.0, 0.0);
    if (kDetail > 0) {
        float turn = extra.y * 3.14159265 + (random - 0.5) * 0.5;
        axis = vec2(cos(turn), sin(turn));
        float along = dot(p.xy, axis), across = dot(p.xy, vec2(-axis.y, axis.x)) + p.z * 0.7;
        strokes = noises(vec3(along * 0.85, across * 7.0, random * 60.0 + along * 0.15));
        if (kDetail > 1) strokes = mix(strokes, noises(vec3(along * 2.1, across * 15.0, random * 90.0)), 0.42);
    }

    float up = smoothstep(relief.heights.x, relief.heights.y, p.y + (broad.x - 0.5) * 5.0);
    vec3 color = mix(relief.rockLow.rgb, relief.rock.rgb, up);
    // Layers of the rock: bands that run through all stones, bent a little
    float bands = relief.rockLow.w;
    if (bands > 0.0) {
        float height = p.y * 0.62 + broad.y * 1.1 + p.x * 0.05;
        vec4 layer = noises(vec3(height * 1.7, 7.5, 3.5));
        color = mix(color, mix(relief.rockLow.rgb * 0.80, relief.rock.rgb * 1.30, smoothstep(0.36, 0.64, layer.x)), bands);
        color *= 1.0 + bands * 0.35 * (layer.y - 0.5);
    }
    // Each stone another tone, lighter towards its upper side; broad stains, cooler and warmer
    float tone = (0.80 + 0.40 * random) * mix(0.80, 1.16, smoothstep(0.05, 0.95, rock.a));
    tone *= 0.82 + 0.36 * broad.z;
    color *= tone * mix(vec3(0.93, 0.98, 1.10), vec3(1.08, 1.0, 0.90), smoothstep(0.3, 0.7, broad.w));
    float hatch = smoothstep(0.50, 0.78, strokes.x) - smoothstep(0.52, 0.82, strokes.y);
    color *= (1.0 + 0.27 * hatch) * mix(0.74, 1.20, smoothstep(-0.55, 0.85, n.y));
    // Torn open: paler, without the colors of the weather, in splinters
    color = mix(color, (mix(relief.rock.rgb, vec3(dot(relief.rock.rgb, vec3(0.333))), 0.35) * (1.42 + 0.7 * (strokes.z - 0.5) + 0.35 * hatch) * mix(0.62, 1.15, smoothstep(-0.5, 0.8, n.y))), torn * 0.85);

    // The edges are worn and pale, as if drawn with a dry brush; into the gaps it gets dark
    float width = 0.015 + 0.085 * strokes.z * strokes.z + 0.035 * broad.y;
    float line = 1.0 - smoothstep(width * 0.55, width + pixel * 1.4, edge);
    // By night all rock goes towards blue violet and only its edges keep a warm light
    float night = 1.0 - relief.sunDirection.w;
    color = mix(color, dot(color, vec3(0.30, 0.50, 0.20)) * vec3(0.98, 0.86, 1.38), night * 0.62);
    float halo = 1.0 - smoothstep(0.0, 0.42, edge);
    float lightUp = 0.55 + 0.45 * smoothstep(-0.5, 0.5, n.y); // (from below they shine less)
    color *= 1.0 + relief.groove.w * lightUp * (1.0 - 0.6 * torn) * (0.95 * line * smoothstep(0.22, 0.75, 0.5 * strokes.w + 0.5 * broad.w) + 0.18 * halo * halo)
                       * mix(vec3(1.0), vec3(2.6, 1.15, 0.45), night);
    float crack = 1.0 - smoothstep(0.02, 0.09 + 0.07 * strokes.z + pixel, gap);
    float soft = 1.0 - smoothstep(0.0, 0.75, gap);
    color = mix(color, relief.groove.rgb, crack * 0.85);
    color *= 1.0 - 0.38 * soft * soft;
    sky *= 1.0 - 0.45 * soft;

    // Seen from near: chips broken out of the edges, a network of hair cracks, spots of pale lichen on what lies open
    vec3 grain = vec3(0.0);
    if (kDetail > 1) {
        vec4 fine = noises(p * vec3(5.2, 6.4, 5.2) + random * 40.0), small = noises(p * vec3(12.5, 14.0, 12.5));
        float near = smoothstep(0.075, 0.015, pixel); // (gone where it would only be noise)
        grain = (vec3(fine.xy, small.z) - 0.5) * near;
        float hair = 1.0 - smoothstep(0.010, 0.045, abs(fine.z - 0.5) + 0.20 * smoothstep(0.35, 0.65, broad.x));
        color *= 1.0 - 0.34 * hair * near * (1.0 - torn);
        float chip = smoothstep(0.62, 0.74, fine.w) * (1.0 - smoothstep(0.05, 0.30, edge));
        color *= 1.0 + near * (0.16 * (small.x - 0.5) + 0.34 * chip * lightUp);
        float spots = smoothstep(0.60, 0.72, small.w * 0.55 + fine.x * 0.45) * smoothstep(0.48, 0.66, broad.w) * sky * (1.0 - torn);
        color = mix(color, mix(color, vec3(dot(color, vec3(0.333))), 0.35) * vec3(1.34, 1.31, 1.02), 0.38 * spots * near);
    }

    // Moss, sand or snow: over what lies open, thinning out at its rim in flecks
    float fleck = 0.6 * broad.y + 0.4 * strokes.y;
    float cover = smoothstep(0.34, 0.60, grown * 1.15 + (fleck - 0.5) * 0.60) * (1.0 - burnt);
    vec3 green = mix(relief.coverDry.rgb, relief.cover.rgb, smoothstep(0.25, 0.65, fleck + 0.2 * grown));
    green *= 0.86 + 0.30 * strokes.z;
    color = mix(color, green, cover);
    // Wet at the waterline
    float damp = 1.0 - smoothstep(0.2, 1.4 + 1.1 * broad.x, p.y - relief.heights.z);
    color = mix(color, color * relief.wet.rgb, damp);
    wax = damp * 0.30 * smoothstep(0.35, 0.80, strokes.x); // (in streaks: a whole flat face would flash)
    // Planes chiselled by hand are never quite flat
    if (kDetail > 0) n = normalize(n + (vec3(broad.zw, strokes.w) - 0.5) * vec3(0.30, 0.30, 0.18) * (1.0 - 0.6 * cover));
    if (kDetail > 1) n = normalize(n + grain * vec3(0.42, 0.42, 0.20) * (1.0 - 0.5 * cover));
    return color;
}
