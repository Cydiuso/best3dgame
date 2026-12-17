#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "characterlight.glsl"

// Models from files (model.vert): base color from the vertex color (material in the red channel as in character.frag),
// depending on the vertex times the base color texture, with normal map and baked occlusion/roughness/metal (ORM, as
// Blender bakes it); lit like the figures.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) in vec4 vUvFlags; // uv, z textures (bits like kMap* in src/renderer/ModelData.h)
layout(location = 4) in vec4 vTangent;

// Set 2: textures of the model (ModelRenderer). Base color sRGB (the GPU returns linear values), the others linear
layout(set = 2, binding = 0) uniform sampler2D uBaseColor;
layout(set = 2, binding = 1) uniform sampler2D uNormalMap; // tangent space, 0..1 -> -1..1, +Y = bitangent
layout(set = 2, binding = 2) uniform sampler2D uOrm;       // R occlusion, G roughness, B metal

layout(location = 0) out vec4 outColor;

const int kMapBaseColor = 1, kMapNormal = 2, kMapOrm = 4, kMapUnlit = 8;

void main() {
    int maps = int(vUvFlags.z + 0.5);
    vec2 uv = vUvFlags.xy;
    int material = int(floor(vColor.r * 0.5));
    vec3 albedo = vec3(vColor.r - 2.0 * float(material), vColor.g, vColor.b);
    if ((maps & kMapBaseColor) != 0) albedo *= texture(uBaseColor, uv).rgb;

    if ((maps & kMapUnlit) != 0) {
        outColor = vec4(albedo, 1.0);
        return;
    }

    // Back sides (double-sided surfaces): flip the normal before the normal map bends it
    vec3 n = normalize(gl_FrontFacing ? vNormal : -vNormal);
    if ((maps & kMapNormal) != 0) {
        // Tangent space as in glTF: T from the data (made perpendicular to the normal), B = (N x T) * w
        vec3 t = normalize(vTangent.xyz - n * dot(n, vTangent.xyz));
        vec3 b = cross(n, t) * vTangent.w;
        vec3 m = texture(uNormalMap, uv).xyz * 2.0 - 1.0;
        n = normalize(t * m.x + b * m.y + n * m.z);
    }

    float occlusion = 1.0, roughness = -1.0;
    if ((maps & kMapOrm) != 0) {
        vec3 orm = texture(uOrm, uv).rgb;
        occlusion = orm.r;
        roughness = orm.g;
        if (orm.b > 0.5) material = kMetal;
    }
    outColor = vec4(shadeCharacter(albedo, material, vWorld, n, occlusion, roughness), 1.0);
}
