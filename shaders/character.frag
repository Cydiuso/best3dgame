#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "characterlight.glsl"

// Spielerfiguren und Kleinkram der Landschaft (props.vert). Das Material steckt im Rotkanal der Vertexfarbe:
// rot = Grundfarbe + 2 * Material (siehe src/models/PlayerModel.cpp, PropModels.cpp). Innerhalb eines Körperteils ist
// das Material überall gleich, die Interpolation bleibt also im richtigen Bereich.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;

layout(location = 0) out vec4 outColor;

void main() {
    int material = int(floor(vColor.r * 0.5));
    vec3 albedo = vec3(vColor.r - 2.0 * float(material), vColor.g, vColor.b);
    if (material == kGlow) { // Glühen: eigene Farbe (bis 1, darüber leuchtet die Abstimmung weich ins Helle)
        outColor = vec4(finalColor(albedo * 1.6, vWorld), 1.0);
        return;
    }
    outColor = vec4(shadeCharacter(albedo, material, vWorld, vNormal), 1.0);
}
