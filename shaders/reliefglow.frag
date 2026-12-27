#version 450

// The light that a ground in depth throws around itself (ReliefRenderer::prepareGlow), in three steps:
//   0  a quarter of the picture wide and high: rgb what shines brightly, a where the body covers the sky (mipmaps are made of it)
//   1  as large: what shines spreads softly (option "Bloom"), and shafts of a low sun or the moon go past the edges of the body
//      (option "Light shafts")
//   2  laid over the finished picture: only adds light
layout(set = 0, binding = 0) uniform sampler2D uFrom; // step 0: the picture, colours multiplied by their coverage; else what the step before made
layout(push_constant) uniform PC {
    vec4  light;  // xy: sun or moon (0..1 of the picture), z: its diameter (share of the height), w: strength of the shafts
    vec4  color;  // rgb linear, w: time (s)
    float bloom, threshold, aspect, waterline; // strength; from which brightness on; width by height; height of the water (0..1 of the picture)
    float srgbTarget, pad0, pad1, pad2;
} pc;

layout(constant_id = 2) const int kStep = 0; // (GraphicsPipelineDesc::shaderVariant); step 1 with many steps along a shaft: 3

layout(location = 0) out vec4 outColor;

float hash1(float n) { return fract(sin(n * 12.9898) * 43758.547); }
// `count` soft strokes once around (turn: 0..1, moved: strokes), without a seam
float strokes(float turn, float count, float moved) {
    float a = turn * count + moved, f = fract(a), n = floor(a);
    return mix(hash1(mod(n, count)), hash1(mod(n + 1.0, count)), f * f * (3.0 - 2.0 * f));
}

vec4 brightest() {
    vec2 texel = 1.0 / vec2(textureSize(uFrom, 0)), at = gl_FragCoord.xy / vec2(textureSize(uFrom, 0)) * 4.0;
    vec4 c = 0.25 * (textureLod(uFrom, at + vec2(-1, -1) * texel, 0.0) + textureLod(uFrom, at + vec2(1, -1) * texel, 0.0) +
                     textureLod(uFrom, at + vec2(-1, 1) * texel, 0.0) + textureLod(uFrom, at + vec2(1, 1) * texel, 0.0));
    float most = max(c.r, max(c.g, c.b));
    return vec4(c.rgb * smoothstep(pc.threshold, pc.threshold + 0.30, most), c.a);
}

vec3 spread(vec2 at) {
    const float weights[5] = float[5](0.30, 0.26, 0.20, 0.14, 0.10);
    vec3 sum = vec3(0.0);
    for (int k = 0; k < 5; ++k) {
        vec2 texel = 0.75 * exp2(float(k)) / vec2(textureSize(uFrom, 0));
        for (int i = 0; i < 4; ++i)
            sum += 0.25 * weights[k] * textureLod(uFrom, at + vec2(i < 2 ? 1 : -1, (i & 1) == 0 ? 1 : -1) * (i == 0 || i == 3 ? 1.0 : 0.85) * texel, float(k)).rgb;
    }
    return sum;
}

float shafts(vec2 at) {
    const int steps = kStep == 3 ? 28 : 14;
    vec2 to = pc.light.xy - at;
    float away = length(to * vec2(pc.aspect, 1.0)), fall = exp(-1.9 * away);
    float jitter = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
    float open = 0.0;
    for (int i = 0; i < steps; ++i) open += 1.0 - textureLod(uFrom, at + to * ((float(i) + jitter) / float(steps)), 1.0).a;
    open /= float(steps);
    // Not only a veil but broad soft shafts that change slowly
    float turn = atan(to.y, to.x * pc.aspect) / 6.2831853 + 0.5, t = pc.color.w;
    float rays = strokes(turn, 13.0, t * 0.03) * 0.65 + strokes(turn, 31.0, -t * 0.05) * 0.35;
    rays = mix(0.45, 1.15, smoothstep(0.25, 0.80, rays));
    float over = mix(1.0, 0.3, smoothstep(pc.waterline - 0.01, pc.waterline + 0.05, at.y)); // (on the water the path of the light tells enough)
    return pc.light.w * fall * open * sqrt(open) * rays * over * smoothstep(0.0, 1.6 * pc.light.z + 0.02, away);
}

void main() {
    if (kStep == 0) {
        outColor = brightest();
    } else if (kStep == 2) {
        vec3 c = textureLod(uFrom, gl_FragCoord.xy * pc.light.xy, 0.0).rgb; // (here: 1 / size of the target)
        // (a grain of half a step hides the steps of 8 bits in a wide faint glow)
        c += (fract(52.9829 * fract(dot(gl_FragCoord.xy, vec2(0.06711, 0.00584)))) - 0.5) / 700.0 * step(1e-4, c);
        if (pc.srgbTarget < 0.5) c = pow(max(c, 0.0), vec3(1.0 / 2.2)) * 0.6;
        outColor = vec4(max(c, 0.0), 0.0);
    } else {
        vec2 at = gl_FragCoord.xy / vec2(textureSize(uFrom, 0));
        vec3 c = pc.bloom > 0.0 ? pc.bloom * spread(at) : vec3(0.0);
        if (pc.light.w > 0.0) c += pc.color.rgb * shafts(at);
        outColor = vec4(c, 1.0);
    }
}
