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
layout(location = 3) in vec4 vUvFlags; // uv, z kMap* bits, w parallax depth in UV units
layout(location = 4) in vec4 vTangent;
layout(location = 5) flat in float vOpacity;

// Set 2: textures of the model (ModelRenderer). Base color sRGB (the GPU returns linear values), the others linear
layout(set = 2, binding = 0) uniform sampler2D uBaseColor;
layout(set = 2, binding = 1) uniform sampler2D uNormalMap; // tangent space, 0..1 -> -1..1, +Y = bitangent
layout(set = 2, binding = 2) uniform sampler2D uOrm;       // R occlusion, G roughness, B metal

layout(location = 0) out vec4 outColor;

const int kMapBaseColor = 1, kMapNormal = 2, kMapOrm = 4, kMapUnlit = 8, kMapFiber = 16;

// Follow the view ray into the height field. Use the original gradients throughout so
// crossing a groove does not select a blurrier mip. Fade out subpixel and grazing relief.
vec2 reliefUv(vec2 uv, vec2 dx, vec2 dy, vec3 view, float scale) {
    float footprint = max(length(dx), length(dy));
    float strength = smoothstep(0.06, 0.24, view.z) * (1.0 - smoothstep(scale, 3.0 * scale, footprint));
    if (strength <= 0.0) return uv;
    vec2 ray = -view.xy * (scale * strength / max(view.z, 0.2));
    const int steps = 8;
    float previous = 1.0 - textureGrad(uNormalMap, uv, dx, dy).a;
    for (int i = 1; i <= steps; ++i) {
        float depth = float(i) / float(steps);
        float gap = 1.0 - textureGrad(uNormalMap, uv + ray * depth, dx, dy).a - depth;
        if (gap <= 0.0) {
            float fraction = previous / max(previous - gap, 0.00001);
            return uv + ray * ((float(i - 1) + fraction) / float(steps));
        }
        previous = gap;
    }
    return uv + ray;
}

void main() {
    int maps = int(vUvFlags.z + 0.5);
    vec2 uv = vUvFlags.xy;
    // Unlit parts may carry an HDR lens tint and never need a packed shading class.
    int material = (maps & kMapUnlit) != 0 ? 0 : int(floor(vColor.r * 0.5));
    vec3 albedo = vec3(vColor.r - 2.0 * float(material), vColor.g, vColor.b);
    vec2 dx = dFdx(uv), dy = dFdy(uv);
    vec3 n = normalize(gl_FrontFacing ? vNormal : -vNormal);
    if ((maps & kMapNormal) != 0 && (maps & kMapUnlit) == 0) {
        // Tangent space as in glTF, with the normal flipped for back faces.
        vec3 t = normalize(vTangent.xyz - n * dot(n, vTangent.xyz));
        vec3 b = cross(n, t) * vTangent.w;
        if (vUvFlags.w > 0.0) {
            vec3 view = normalize(scene.cameraPosTime.xyz - vWorld);
            uv = reliefUv(uv, dx, dy, view * mat3(t, b, n), vUvFlags.w);
        }
        vec3 m = textureGrad(uNormalMap, uv, dx, dy).xyz * 2.0 - 1.0;
        n = normalize(t * m.x + b * m.y + n * m.z);
    }

    float alpha = 1.0;
    if ((maps & kMapBaseColor) != 0) {
        vec4 texel = textureGrad(uBaseColor, uv, dx, dy);
        albedo *= texel.rgb;
        alpha = texel.a;
    }
    alpha = vOpacity < 0.0 ? 1.0 : vOpacity * alpha;
    if ((maps & kMapUnlit) != 0) {
        outColor = vec4(albedo, alpha);
        return;
    }

    float occlusion = 1.0, roughness = -1.0, metallic = 0.0;
    if ((maps & kMapOrm) != 0) {
        vec3 orm = textureGrad(uOrm, uv, dx, dy).rgb;
        occlusion = orm.r;
        roughness = orm.g;
        metallic = orm.b;
    }
    vec3 fiber = vec3(0);
    if ((maps & kMapFiber) != 0) {
        vec3 axis = vTangent.xyz - n * dot(vTangent.xyz, n);
        if (dot(axis, axis) > 1e-6) fiber = normalize(axis);
    }
    outColor = vec4(shadeCharacter(albedo, material, vWorld, n, occlusion, roughness, metallic, fiber), alpha);
}
