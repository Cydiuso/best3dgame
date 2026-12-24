#version 460
#extension GL_GOOGLE_include_directive : require
#ifdef RAY_SHADOWS
#extension GL_EXT_ray_query : require // shadow rays (shadow.glsl)
#endif
#define VERTEX_STAGE // no fragment functions from tree.glsl
#include "common.glsl"
#include "shadow.glsl"
#include "mirrorclip.glsl"

// Per instance (GrassInstance in src/renderer/passes/GrassRenderer.h)
layout(location = 0) in vec3 inPosition; // foot point
layout(location = 1) in vec4 inParams;   // rotation, size, occlusion, color variation (each 0..1)

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec2 vUV;          // x across the sprite, y = height (0 ground .. 1 top)
layout(location = 2) flat out vec3 vAlbedo;
layout(location = 3) flat out float vSeed;
layout(location = 4) flat out float vOcclusion;
// With ray tracing: sun at this vertex (1 = free). Per vertex instead of per pixel: grass overlaps many times.
layout(location = 5) out float vSun;
layout(location = 6) flat out int vKind;    // GrassKind (src/renderer/GrassData.h)
layout(location = 7) flat out float vTuft;  // random value per tuft (all three sprites the same: flower color)
layout(location = 8) flat out vec3 vNormal; // normal of the blade plane (one side; grass.frag turns it towards the camera)

// Thinning with distance (src/renderer/GrassData.h): inParams.x is the fixed rank of the tuft. It stands as long as
// grassKeep(distance) lies above its rank, and shrinks to 0 shortly before (kRankFade = kGrassRankFade) – so single
// tufts disappear bit by bit, never all at one line.
const float kRankFade = 0.08;
const float kBendRadius = 0.8; // m: the grass gives way this far around a figure
const float kWidth = 0.9;   // m at size 1
const float kHeight = 0.5;  // m at size 1

// Per kind (GrassKind: short, medium, tall, flowers): factor on height and width
const float kKindHeight[4] = float[4](0.55, 1.0, 1.8, 1.15);
const float kKindWidth[4] = float[4](1.1, 1.0, 0.75, 0.9);

const vec2 kCorners[6] = vec2[6](
    vec2(0, 0), vec2(1, 0), vec2(1, 1),
    vec2(0, 0), vec2(1, 1), vec2(0, 1));

void main() {
    int sprite = gl_VertexIndex / 6; // 3 sprites per tuft, rotated by 60° each
    vec2 c = kCorners[gl_VertexIndex % 6];

    // Kind and color variation share one byte (GrassInstance::tint)
    int packed = int(inParams.w * 255.0 + 0.5);
    int kind = packed >> 6;
    float tint = float(packed & 63) / 63.0;

    float keep = grassKeep(distance(inPosition, scene.cameraPosTime.xyz));
    float rank = inParams.x * (1.0 - kRankFade);
    // The remaining ones somewhat larger (up to 1.4 times where hardly any stand anymore): the area stays grassy
    // instead of sparse
    float scale = mix(0.6, 1.4, inParams.y) * clamp((keep - rank) / kRankFade, 0.0, 1.0) * (1.0 + 0.4 * (1.0 - keep));
    float tuftHash = fract(sin(dot(inPosition.xz, vec2(27.17, 63.41))) * 9831.7);
    float height = kHeight * scale * kKindHeight[kind] * light.ground.grassLush.w;

    // Rotation from rank and place: the rank alone would mean that in the distance only similarly rotated tufts remain
    float angle = fract(inParams.x * 17.0 + tuftHash) * 6.2831853 + float(sprite) * 1.0471976;
    vec3 across = vec3(cos(angle), 0.0, sin(angle));
    vec3 side = vec3(-across.z, 0.0, across.x); // perpendicular to the plane
    vec3 p = inPosition + across * ((c.x - 0.5) * kWidth * scale * kKindWidth[kind]) + vec3(0.0, c.y * height, 0.0);

    // Against the cardboard look: every plane tips a bit sideways at the top (randomly forwards or backwards), so the
    // tuft spreads into a cup instead of three vertical sheets. About every third tuft also leans as a whole in one
    // direction (pressed down by the wind, grown towards the sun)
    float spriteHash = fract(tuftHash * 7.13 + float(sprite) * 0.618);
    p += side * ((spriteHash - 0.5) * 0.7 * c.y * height);
    float leanAmount = smoothstep(0.62, 1.0, tuftHash) * 0.45; // blade heights
    float leanAngle = fract(tuftHash * 13.7) * 6.2831853;
    p.xz += vec2(cos(leanAngle), sin(leanAngle)) * (leanAmount * c.y * c.y * height);
    vNormal = normalize(side + vec3(0.0, -(spriteHash - 0.5) * 0.7, 0.0)); // tilt roughly taken along

    // Figures push the grass aside (effects/GrassTrail): away from every point, completely flat under the feet, in
    // their trail it rises again bit by bit. Only tufts in the rectangle around all points compute this.
    float press = 0.0;
    vec2 pushDir = vec2(0.0);
    vec4 area = light.grassBendArea;
    if (all(greaterThan(inPosition.xz, area.xy - kBendRadius)) && all(lessThan(inPosition.xz, area.zw + kBendRadius))) {
        for (int i = 0; i < 64; ++i) {
            vec4 b = light.grassBenders[i];
            if (b.w <= 0.0) break; // only unused ones behind it
            vec2 d = inPosition.xz - b.xz;
            float r = length(d);
            if (r > kBendRadius || abs(inPosition.y - b.y) > 1.5) continue;
            float f = b.w * (1.0 - smoothstep(0.2, kBendRadius, r));
            pushDir += (r > 0.01 ? d / r : across.xz) * f;
            press = max(press, f);
        }
    }
    if (press > 0.0) {
        // The blade tips as a whole (not only the tip) and gets lower doing so
        p.xz += normalize(pushDir + vec2(1e-5)) * (press * height * (0.6 * c.y + 0.5 * c.y * c.y));
        p.y -= 0.6 * press * press * c.y * height;
    }

    // Wind (common.glsl): tips lean in the wind direction and swing, the base stays. The stronger it blows, the deeper
    // the lean and the wider the swing; in strong wind the blades additionally tremble quickly.
    // Gusts move over the meadow as lighter, flattened patches. Frequencies fixed (otherwise the phases would jump when
    // the strength changes), only the amplitudes grow.
    float t = scene.cameraPosTime.w;
    vec2 dir = windDir(inPosition.xz);
    float local = windLocal(inPosition.xz);
    float sway = sin(t * 1.6 + inPosition.x * 0.35 + inPosition.z * 0.22) * 0.6
               + sin(t * 2.7 + inPosition.x * 0.9 - inPosition.z * 0.5) * 0.4;
    float flutter = sin(t * 8.5 + inParams.x * 40.0 + float(sprite) * 2.1 + dot(inPosition.xz, vec2(1.3, 0.7)));
    // Deflection of the tip in blade heights
    float bend = windActive() * (1.0 - press) * min(local * 0.55 + sway * (0.08 + 0.3 * local) + flutter * 0.1 * local * local, 1.1);
    float tip = c.y * c.y;
    p.xz += dir * (bend * tip * height);
    p.y -= 0.45 * bend * bend * c.y * height; // leaning, the blade gets lower (about the same length)

    vWorld = p;
    vUV = c;
    // The same color as the ground below; short grass somewhat drier, tall tussocks gray-green (like fescue and tufted
    // hair-grass, which stand in meadows as dense, bluish-gray tussocks)
    vec3 albedo = grassAlbedo(inPosition.xz) * mix(0.8, 1.2, tint);
    if (kind == 0) albedo = mix(albedo, light.ground.grassShort.rgb, 0.2);
    if (kind == 2) albedo = mix(albedo, light.ground.grassTall.rgb, 0.45);
    // Hue per tuft, subtle: yellowish, dark forest green or desaturated (otherwise one single green mass)
    float hue = fract(tuftHash * 31.3);
    vec3 shifted = hue < 0.33 ? light.ground.grassStraw.rgb : hue < 0.66 ? light.ground.grassDeep.rgb
                                                       : vec3(dot(albedo, vec3(0.3, 0.59, 0.11)));
    albedo = mix(albedo, shifted, 0.12 + 0.2 * fract(tuftHash * 5.7));
    // In the shadow of the crowns it grows darker and more blue-green
    albedo = mix(albedo, albedo * vec3(0.7, 0.85, 0.8), smoothstep(0.9, 0.5, inParams.z));
    vAlbedo = albedo;
    vKind = kind;
    vTuft = fract(sin(dot(inPosition.xz, vec2(39.346, 11.135))) * 24634.6345);
    vSeed = fract(sin(dot(inPosition.xz, vec2(12.9898, 78.233))) * 43758.5453) * 100.0 + float(sprite) * 7.0;
    vOcclusion = inParams.z;
    vSun = kSunShadows && scale > 0.0 ? sunVisibility(p, vec3(0.0, 1.0, 0.0), 0.05) : 1.0;
    mirrorClip(p);
    gl_Position = scene.viewProj * vec4(p, 1.0);
}
