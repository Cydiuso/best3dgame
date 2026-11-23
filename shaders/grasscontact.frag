#version 450

// One soft patch per grass tuft (grasscontact.vert); the pipeline adds (premultiplied, alpha 0)
layout(location = 0) in vec2 vLocal;
layout(location = 1) flat in float vStrength;
layout(location = 0) out vec4 outColor; // r = occlusion (sum, saturates at 1)

void main() {
    float r2 = dot(vLocal, vLocal);
    // Dense towards the center (between the blade roots), fading softly outwards
    float f = max(1.0 - r2, 0.0);
    outColor = vec4(vStrength * f * f, 0.0, 0.0, 0.0);
}
