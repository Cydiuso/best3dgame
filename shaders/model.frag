#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // Schattenstrahlen (shadow.glsl)
#endif
#include "common.glsl"
#include "shadow.glsl"
#include "characterlight.glsl"

// Modelle aus Dateien (model.vert): Grundfarbe aus Vertexfarbe (Material im Rotkanal wie character.frag), je nach
// Vertex mal Grundfarben-Textur, mit Normal Map und gebackener Verdeckung/Rauheit/Metall (ORM, wie Blender es backt);
// beleuchtet wie die Figuren.
layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec3 vColor;
layout(location = 3) in vec4 vUvFlags; // uv, z Texturen (Bits wie kMap* in src/renderer/ModelData.h)
layout(location = 4) in vec4 vTangent;

// Set 2: Texturen des Modells (ModelRenderer). Grundfarbe sRGB (die GPU liefert lineare Werte), die anderen linear
layout(set = 2, binding = 0) uniform sampler2D uBaseColor;
layout(set = 2, binding = 1) uniform sampler2D uNormalMap; // Tangentenraum, 0..1 -> -1..1, +Y = Bitangente
layout(set = 2, binding = 2) uniform sampler2D uOrm;       // R Verdeckung, G Rauheit, B Metall

layout(location = 0) out vec4 outColor;

const int kMapBaseColor = 1, kMapNormal = 2, kMapOrm = 4;

void main() {
    int maps = int(vUvFlags.z + 0.5);
    vec2 uv = vUvFlags.xy;
    int material = int(floor(vColor.r * 0.5));
    vec3 albedo = vec3(vColor.r - 2.0 * float(material), vColor.g, vColor.b);
    if ((maps & kMapBaseColor) != 0) albedo *= texture(uBaseColor, uv).rgb;

    // Rückseiten (doppelseitige Flächen): Normale umdrehen, bevor die Normal Map sie verbiegt
    vec3 n = normalize(gl_FrontFacing ? vNormal : -vNormal);
    if ((maps & kMapNormal) != 0) {
        // Tangentenraum wie in glTF: T aus den Daten (zur Normalen senkrecht gemacht), B = (N x T) * w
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
