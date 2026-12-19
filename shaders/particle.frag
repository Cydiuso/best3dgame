#version 450
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"
#include "particle.glsl"

// Shape of the particles (particle.vert). Output with premultiplied alpha: rgb = color * opacity, a = opacity.
// Fireflies output a = 0 and only add light.
layout(location = 0) in vec2 vUV;
layout(location = 1) in vec3 vColor;
layout(location = 2) in float vAlpha;
layout(location = 3) flat in int vKind;
layout(location = 4) flat in float vPhase;
layout(location = 5) flat in float vSeed;
layout(location = 6) in float vFog;
layout(location = 7) flat in vec2 vHoleView;

layout(location = 0) out vec4 outColor;

// Depth of the opaque image (SceneCopy, as with the water); valid if scene.sunDir.w = 1
layout(set = 2, binding = 1) uniform sampler2D uSceneDepth;

// Value from the depth buffer -> distance along the view axis (m); as in water.frag
float viewDepth(float d) {
    float n = scene.fogColor.a, f = scene.zenithColor.a;
    return n * f / (d * (f - n) + n); // reversed-Z
}

// "Soft particles": 0 where something stands directly behind the fog (ground, trunk, water), up to 1 from 2.5 m
// distance.
// This way the flat bank does not cut into the world with a hard edge but gets thinner there – like real haze.
float softEdge() {
    if (scene.sunDir.w < 0.5) return 1.0;
    vec2 uv = gl_FragCoord.xy / vec2(textureSize(uSceneDepth, 0));
    float behind = viewDepth(textureLod(uSceneDepth, uv, 0.0).r) - viewDepth(gl_FragCoord.z);
    return smoothstep(0.0, 2.5, behind);
}

// Coverage with a soft edge of one pixel (dist > 0 = inside)
float cover(float dist) {
    return clamp(dist / max(fwidth(dist), 1e-4) + 0.5, 0.0, 1.0);
}

// Fog bank (one puff): very soft round patch; noise only changes the density (no holes, no edges), swirls slowly. Faded
// out at the bottom, plus soft where it touches the world (softEdge)
float fogShape(vec2 uv) {
    float t = scene.cameraPosTime.w;
    vec2 p = uv * vec2(1.8, 1.0);
    // two layers of value noise instead of fbm (4 layers): fog covers many pixels, every layer costs noticeably there
    vec2 o = vec2(vSeed * 37.0 + t * 0.03, vSeed * 11.0 - t * 0.02);
    float n = latticeNoise(p * 1.3 + o) * 0.65 + latticeNoise(p * 2.9 - o * 1.7 + 5.0) * 0.35;
    float r2 = dot(uv, uv);
    float blob = max(1.0 - r2, 0.0);
    blob *= blob; // falls off softly towards the edge
    return blob * mix(0.25, 1.0, smoothstep(0.2, 0.8, n)) * smoothstep(-1.0, -0.2, uv.y);
}

// Leaf: pointed oval along y with a midrib; shade < 1 at the rib
float leafShape(vec2 uv, out float shade) {
    float t = clamp(uv.y, -1.0, 1.0);
    float w = 0.48 * sqrt(max(1.0 - t * t, 0.0)) * (1.0 - 0.25 * t);
    shade = mix(0.82, 1.0, smoothstep(0.0, 0.06, abs(uv.x)));
    shade *= uv.x > 0.0 ? 1.0 : 0.88; // two leaf halves slightly differently bright
    float stem = cover(0.03 - abs(uv.x)) * step(uv.y, -0.8) * step(-1.0, uv.y);
    return max(cover(min(w - abs(uv.x), 0.92 - abs(uv.y))), stem);
}

// Bird from below/the side: body along y, wings across (x), beating up and down with the phase
float birdShape(vec2 uv) {
    float flap = sin(vPhase * 6.2831853);
    float ax = abs(uv.x);
    // Center line of the wing: at the root at the body, outside higher or lower depending on the beat, slightly curved
    float wingY = flap * ax * 0.55 - 0.18 * ax * ax + 0.05;
    float thickness = mix(0.17, 0.03, ax);
    float wing = cover(min(thickness - abs(uv.y - wingY), 0.98 - ax));
    float body = cover(1.0 - length(vec2(uv.x / 0.12, (uv.y - 0.05) / 0.42)));
    float tail = cover(min(0.1 + (-uv.y - 0.35) * 0.3 - ax, min(-uv.y - 0.3, 0.7 + uv.y)));
    return max(max(wing, body), tail);
}

// Butterfly: two pairs of wings (particle.vert does the flapping), body as a line
float butterflyShape(vec2 uv, out float pattern) {
    vec2 a = vec2(abs(uv.x), uv.y);
    float upper = 1.0 - length((a - vec2(0.5, 0.25)) / vec2(0.5, 0.55));
    float lower = 1.0 - length((a - vec2(0.38, -0.4)) / vec2(0.36, 0.4));
    float wings = max(upper, lower);
    // dark edge and a spot on the forewing
    pattern = mix(0.45, 1.0, smoothstep(0.0, 0.18, wings)) * (1.0 - 0.5 * smoothstep(0.16, 0.08, length(a - vec2(0.55, 0.35))));
    float body = 1.0 - length(vec2(uv.x / 0.07, uv.y / 0.6));
    if (body > wings) pattern = 0.25;
    return cover(max(wings, body));
}

// An irregular bore, darkened spall, exposed edges and scattered chips. Noise stays attached
// to the struck surface. Suppress the small features once they fall below a pixel.
vec4 bulletHole(vec2 uv) {
    float r = length(uv);
    float pixel = max(length(dFdx(uv)), length(dFdy(uv)));
    float detail = 1.0 - smoothstep(0.035, 0.20, pixel);
    vec2 radial = uv / max(r, 0.001);
    vec2 seed = vec2(vSeed, 1.0 - vSeed) * 317.0;
    float chips = latticeNoise(radial * 4.8 + seed) - 0.5;
    float grain = latticeNoise(uv * 34.0 + seed) - 0.5;
    float cut = r + chips * 0.095 + grain * 0.045 * detail;
    float bore = cover(0.235 - cut);
    float rim = cover(0.325 - cut + chips * 0.19 + detail * grain * 0.083);
    float edge = cover(0.365 - cut + chips * 0.20 + grain * 0.10 * detail);
    float debris = latticeNoise(uv * 16.0 - seed);
    float flecks = smoothstep(0.68, 0.86, debris + grain * 0.35) * detail;
    float ash = (1.0 - smoothstep(0.30, 0.88, r - chips * 0.23)) * (0.62 + grain * 0.38);
    float fringe = max(flecks, ash) * (1.0 - smoothstep(0.72, 0.97, r));
    float a = max(max(edge, bore), fringe) * (1.0 - smoothstep(0.55, 1.5, pixel));

    // The lower lip inside the dent catches more light. Outside it, the paint flakes away.
    float lit = clamp(0.48 - dot(radial, vec2(sin(vPhase), cos(vPhase))) * 0.46 + chips * 0.55, 0.0, 1.0);
    float bevel = smoothstep(0.205, 0.26, cut) * (1.0 - smoothstep(0.275, 0.38, cut));
    vec3 lip = mix(vec3(0.042, 0.027, 0.022), vec3(0.57, 0.56, 0.51), lit) * (0.71 + grain * 0.65);
    lip *= 0.49 + bevel * (0.75 + 0.86 * max(0.0, chips + grain));
    vec3 col = mix(vec3(0.012, 0.008, 0.006), lip, max(rim, flecks * 0.45));

    // The bottom of the bore moves behind the opening as the eye moves past it.
    float inside = length(uv - vHoleView * 0.092) + grain * 0.027;
    float innerWall = smoothstep(0.127, 0.225, inside);
    vec3 cavity = mix(vec3(0.0025, 0.002, 0.0018), vec3(0.065, 0.053, 0.042) * (0.22 + lit), innerWall);
    col = mix(col, cavity, bore);

    // Reject pixels hanging over an edge or bridging a gap. Depth is reversed-Z in metres
    // after conversion. At a grazing angle allow for the depth change across an MSAA pixel.
    float z = viewDepth(gl_FragCoord.z);
    float tolerance = 0.008 + min(fwidth(z), 0.018);
    float behind = viewDepth(texelFetch(uSceneDepth, ivec2(gl_FragCoord.xy), 0).r) - z;
    a *= 1.0 - smoothstep(tolerance * 0.55, tolerance, abs(behind));
    return vec4(grade(mix(col * vColor, scene.fogColor.rgb, vFog)) * a, a);
}

void main() {
    vec2 uv = vUV;
    float a = 0.0;
    vec3 col = vColor;

    if (vKind == kBulletHole) {
        if (scene.sunDir.w < 0.5) discard;
        outColor = bulletHole(uv);
        return;
    }
    if (vKind == kFog) {
        a = fogShape(uv) * softEdge();
        // somewhat lighter at the top (light from above), in its own shadow at the bottom – weakly: overlapping puffs
        // should be almost equally bright, otherwise the image jumps when their drawing order changes
        col *= mix(0.92, 1.06, uv.y * 0.5 + 0.5);
        outColor = vec4(grade(mix(col, scene.fogColor.rgb, vFog)) * a * vAlpha, a * vAlpha);
        return;
    }
    if (vKind == kFirefly) {
        // bright core, soft halo; pure light (alpha 0), without color grading – it glows by itself after all
        float r2 = dot(uv, uv);
        float glow = exp(-r2 * 40.0) * 1.6 + exp(-r2 * 5.0) * 0.28;
        glow *= smoothstep(1.0, 0.7, sqrt(r2));
        outColor = vec4(col * glow * vAlpha * (1.0 - vFog), 0.0);
        return;
    }
    if (vKind == kFlame) {
        // Flame tongue: round and wide at the bottom, pointed at the top; the tip licks (phase). Lighter inside,
        // yellowish-white core, deep orange outside. Glows (added), but covers a bit so it can also be seen during the
        // day
        float t = uv.y * 0.5 + 0.5; // 0 bottom .. 1 tip
        float x = uv.x - sin(t * 5.0 + vPhase * 6.2831853) * 0.18 * t;
        float halfWidth = 0.6 * pow(1.0 - t, 0.75) * smoothstep(0.0, 0.3, t);
        float body = clamp(1.0 - abs(x) / max(halfWidth, 1e-3), 0.0, 1.0);
        float glow = smoothstep(0.0, 0.45, body) * (1.0 - 0.5 * t);
        vec3 fire = mix(vec3(0.9, 0.18, 0.02), vec3(1.0, 0.62, 0.16), smoothstep(0.2, 0.7, body));
        fire = mix(fire, vec3(1.0, 0.9, 0.62), smoothstep(0.75, 1.0, body) * (1.0 - t));
        float a = glow * vAlpha;
        if (a < 0.003) discard;
        // Without color grading (glows by itself, like the fireflies – otherwise pale at night). May go above 1: the
        // HDR image keeps it, bloom makes the core glow, the shoulder (post.frag) limits it
        outColor = vec4(fire * col * glow * 1.6 * vAlpha * (1.0 - vFog), a * 0.35 * (1.0 - vFog));
        return;
    }
    if (vKind == kLeaf || vKind == kLeafGround) {
        float shade;
        a = leafShape(uv, shade);
        col *= shade;
    } else if (vKind == kBird) {
        a = birdShape(uv);
    } else if (vKind == kGnat) {
        a = smoothstep(1.0, 0.3, length(uv));
    } else if (vKind == kButterfly) {
        float pattern;
        a = butterflyShape(uv, pattern);
        col *= pattern;
    } else if (vKind == kBeetle) {
        // oval, glossy shell with a seam, small head at the front
        float shell = 1.0 - length(vec2(uv.x / 0.55, (uv.y + 0.1) / 0.8));
        float head = 1.0 - length(vec2(uv.x / 0.3, (uv.y - 0.75) / 0.22));
        a = cover(max(shell, head));
        col *= mix(0.6, 1.3, smoothstep(0.0, 0.5, shell)) * (abs(uv.x) < 0.03 && shell > 0.0 ? 0.5 : 1.0);
    } else if (vKind == kRain) {
        // streak: brightest in the middle across; y runs with the fall, so +1 is the drop and -1 the end of its
        // trail, which fades out long
        a = (1.0 - abs(uv.x)) * smoothstep(-1.0, 0.6, uv.y) * (1.0 - smoothstep(0.75, 1.0, uv.y));
    }
    a *= vAlpha;
    if (a < 0.003) discard;
    // Distance fog (computed in the vertex shader) and color grading as with everything else
    outColor = vec4(grade(mix(col, scene.fogColor.rgb, vFog)) * a, a);
}
