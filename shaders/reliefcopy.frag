#version 450

// The finished picture of a ground in depth over the layers behind it (ReliefRenderer), pixel for pixel. Its colors are
// already multiplied by their coverage
layout(set = 0, binding = 0) uniform sampler2D uPicture;
layout(push_constant) uniform PC { float srgbTarget; } pc; // 1 = the target stores sRGB itself

layout(location = 0) out vec4 outColor;

void main() {
    vec4 c = texelFetch(uPicture, ivec2(gl_FragCoord.xy), 0);
    if (c.a <= 0.0) discard;
    if (pc.srgbTarget < 0.5) {
        vec3 straight = c.rgb / c.a;
        c.rgb = mix(straight * 12.92, 1.055 * pow(max(straight, vec3(1e-6)), vec3(1.0 / 2.4)) - 0.055, step(0.0031308, straight)) * c.a;
    }
    outColor = c;
}
