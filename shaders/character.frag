#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "characterlight.glsl"

// Player figures and small landscape details (props.vert). The material sits in the red channel of the vertex color:
// red = base color + 2 * material (see src/models/PlayerModel.cpp, PropModels.cpp). Within one body part the material
// is the same everywhere, so the interpolation stays in the right range.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    int material = int(floor(vColor.r * 0.5));
    vec3 albedo = vec3(vColor.r - 2.0 * float(material), vColor.g, vColor.b);
    if (material == kGlow) { // glow: own color (up to 1, above that the grading glows softly into the bright)
        outColor = vec4(finalColor(albedo * 1.6, vWorld), 1.0);
        return;
    }
    outColor = vec4(shadeCharacter(albedo, material, vWorld, vNormal), 1.0);
}
