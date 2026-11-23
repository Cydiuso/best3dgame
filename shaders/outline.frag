#version 450
#extension GL_GOOGLE_include_directive : require
#include "post.glsl"

// Outline around chosen objects (OutlineRenderer): colors the pixels next to their mask.
// post.a = color (linear) and width of the line in pixels; post.b.xy = size of one pixel of the window in UV.
// mask: depth image into which only the chosen objects were drawn (cleared to 1) – covered where the depth is below 1.
layout(set = 0, binding = 0) uniform sampler2D mask;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

float covered(vec2 uv) { return texture(mask, uv).r < 1.0 ? 1.0 : 0.0; }

void main() {
    if (covered(vUV) > 0.5) discard; // the object itself stays as it is: the line lies around it

    // Two rings of eight directions each (the inner one turned by half a step): how much of the surroundings is
    // covered. At a straight edge at most half of it; the farther from the edge, the less – that fades the line out
    // softly instead of ending it with steps.
    const int kTaps = 8;
    float sum = 0.0;
    for (int i = 0; i < kTaps; ++i) {
        float outer = 6.2831853 * float(i) / float(kTaps);
        float inner = outer + 3.1415927 / float(kTaps);
        sum += covered(vUV + vec2(cos(outer), sin(outer)) * post.a.w * post.b.xy);
        sum += covered(vUV + vec2(cos(inner), sin(inner)) * post.a.w * 0.5 * post.b.xy);
    }
    float share = sum / float(2 * kTaps);
    if (share <= 0.0) discard;
    // Almost completely surrounded: a small gap inside the object (between the leaves of a crown), not its border –
    // without this every gap in the foliage would get a line and the tree would be painted over
    float alpha = smoothstep(0.0, 0.14, share) * (1.0 - smoothstep(0.62, 0.85, share));
    outColor = vec4(post.a.rgb, alpha);
}
