#version 450

// A finished picture over the layers behind it: that of a ground in depth (ReliefRenderer), or sea and sky worked out in fewer
// pixels (FlatRenderer). Its colors are already multiplied by their coverage. As large as the target: pixel for pixel; smaller
// (option "Render resolution"): enlarged, a ground with its edges kept clear, sea and sky, which are soft, by one lookup
layout(set = 0, binding = 0) uniform sampler2D uPicture;
layout(push_constant) uniform PC {
    float srgbTarget; // 1 = the target stores sRGB itself
    float scaled;     // the picture is as large as the target: 0, smaller: 1, smaller and soft: 0.5
    vec2  target;     // size of the target (pixels)
    float faded;      // 0 = as it is .. 1 = not seen (a ground in depth while it gives way to another one)
} pc;

layout(location = 0) out vec4 outColor;

// Catmull-Rom from five smooth lookups (the four corners, which hardly count, are left out)
vec4 enlarged(vec2 at) {
    vec2 size = vec2(textureSize(uPicture, 0)), p = at * size, middle = floor(p - 0.5) + 0.5, f = p - middle;
    vec2 w0 = f * (-0.5 + f * (1.0 - 0.5 * f)), w1 = 1.0 + f * f * (-2.5 + 1.5 * f);
    vec2 w2 = f * (0.5 + f * (2.0 - 1.5 * f)), w3 = f * f * (-0.5 + 0.5 * f), w12 = w1 + w2;
    vec2 a = (middle - 1.0) / size, b = (middle + w2 / w12) / size, c = (middle + 2.0) / size;
    vec4 sum = textureLod(uPicture, b, 0.0) * (w12.x * w12.y) + textureLod(uPicture, vec2(b.x, a.y), 0.0) * (w12.x * w0.y) +
               textureLod(uPicture, vec2(a.x, b.y), 0.0) * (w0.x * w12.y) + textureLod(uPicture, vec2(c.x, b.y), 0.0) * (w3.x * w12.y) +
               textureLod(uPicture, vec2(b.x, c.y), 0.0) * (w12.x * w3.y);
    sum /= w12.x * w12.y + w12.x * w0.y + w0.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    return clamp(sum, 0.0, 1.0);
}

void main() {
    vec4 c = pc.scaled > 0.75 ? enlarged(gl_FragCoord.xy / pc.target)
           : pc.scaled > 0.25 ? textureLod(uPicture, gl_FragCoord.xy / pc.target, 0.0) : texelFetch(uPicture, ivec2(gl_FragCoord.xy), 0);
    if (c.a <= 0.0 && dot(c.rgb, vec3(1.0)) <= 0.0) discard; // (without coverage it may still add light)
    if (pc.srgbTarget < 0.5) {
        float cover = max(c.a, 1e-3);
        vec3 straight = c.rgb / cover;
        c.rgb = mix(straight * 12.92, 1.055 * pow(max(straight, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, straight)) * cover;
    }
    outColor = c * (1.0 - pc.faded); // (premultiplied: all four)
}
