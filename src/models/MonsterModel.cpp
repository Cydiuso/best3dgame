#include "models/MonsterModel.h"

#include <algorithm>
#include <cmath>
#include <vector>

#include "math/Noise.h"
#include "math/Random.h"
#include "models/ModelKit.h"
#include "models/PlayerModel.h"
#include "world/Terrain.h"

namespace {

using namespace modelkit;

// Materials as in character.frag
constexpr int kCloth = 0, kPlant = 6, kStone = 7, kGlow = 8;

Vec3 paint(uint32_t srgb, int material, float shade = 1.0f) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(shade, 0.0f, 1.0f);
    c.x += 2.0f * (float)material;
    return c;
}
// Glow (character.frag): own color, unlit; keep below 1, the red channel also carries the material
Vec3 glow(uint32_t srgb, float strength) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(strength, 0.0f, 0.99f);
    c.x = std::min(c.x, 0.99f) + 2.0f * (float)kGlow;
    return c;
}

constexpr uint32_t kBark = 0x4A3626, kBarkDark = 0x2E2219, kBarkLight = 0x6A5038;
constexpr uint32_t kMoss = 0x4E6A2A, kMossDark = 0x34481C;

// Colors of an enemy from its style: dark and light bark and dark moss are shades of the two base colors; the eye color
// shifts somewhat in hue per individual (amber, greenish, orange by default)
struct Palette {
    uint32_t bark, barkDark, barkLight, moss, mossDark, eyes;
};

uint32_t shadeOf(uint32_t srgb, float factor) {
    uint32_t out = 0;
    for (int shift = 16; shift >= 0; shift -= 8)
        out |= (uint32_t)std::clamp((float)((srgb >> shift) & 0xFF) * factor, 0.0f, 255.0f) << shift;
    return out;
}

uint32_t hueShifted(uint32_t srgb, float degrees) {
    const float r = (float)((srgb >> 16) & 0xFF) / 255.0f, g = (float)((srgb >> 8) & 0xFF) / 255.0f,
                b = (float)(srgb & 0xFF) / 255.0f;
    const float high = std::max({r, g, b}), low = std::min({r, g, b}), range = high - low;
    if (range < 1e-4f) return srgb; // gray: no hue
    float hue = high == r ? (g - b) / range : high == g ? 2.0f + (b - r) / range : 4.0f + (r - g) / range; // 0..6
    hue = std::fmod(hue + degrees / 60.0f + 12.0f, 6.0f);
    // HSV -> RGB (saturation and value stay)
    const float x = range * (1.0f - std::abs(std::fmod(hue, 2.0f) - 1.0f));
    float rgb[3] = {0, 0, 0};
    const int sector = (int)hue;
    const int big = (sector + 1) / 2 % 3, mid = (7 - sector) % 3; // channel with the largest or middle share
    rgb[big] = range;
    rgb[mid] = x;
    uint32_t out = 0;
    for (int i = 0; i < 3; ++i) out = (out << 8) | (uint32_t)std::lround(std::clamp(rgb[i] + low, 0.0f, 1.0f) * 255.0f);
    return out;
}

Palette paletteOf(const MonsterStyle& style, uint16_t look) {
    static constexpr float kEyeShift[] = {0.0f, 45.0f, -18.0f}; // degrees
    return {style.body, shadeOf(style.body, 0.62f), shadeOf(style.body, 1.43f), style.growth,
            shadeOf(style.growth, 0.67f), hueShifted(style.eyes, kEyeShift[look % 3])};
}

// Branch as a tube along a Bézier curve, from base (thickness rootWidth) to the tip (0)
void addBranch(MeshData& mesh, const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float rootWidth,
               uint32_t color, int material = kCloth, int count = 7, float tipWidth = 0.0f) {
    const std::vector<Vec3> path = bezier(p0, p1, p2, p3, count);
    std::vector<float> width(path.size());
    std::vector<Vec3> side(path.size()), colors(path.size());
    for (size_t i = 0; i < path.size(); ++i) {
        const float t = (float)i / (float)(path.size() - 1);
        width[i] = rootWidth + (tipWidth - rootWidth) * t;
        side[i] = Vec3{1, 0, 0};
        colors[i] = paint(color, material, 1.0f - 0.25f * t);
    }
    addTube(mesh, path, width, width, side, colors, 7);
}

// Leg made of roots: hip -> knee (bent strongly forwards, slightly outwards) -> foot, plus three root toes
void addRootLeg(MeshData& mesh, const Palette& c, const Xform& hip, float side, float swing, float lift) {
    const Xform leg = hip.child({0, 0, 0}, rotX(swing));
    const Vec3 a = leg.point({0, 0.06f, 0});
    const Vec3 knee = leg.point({side * 0.06f, -0.36f + lift * 0.5f, -0.26f - lift * 0.3f});
    const Vec3 ankle = leg.point({side * 0.12f, -0.74f + lift, -0.02f});
    addBranch(mesh, a, a + (knee - a) * 0.7f + leg.dir({0, 0.06f, 0}), knee, ankle, 0.17f, c.bark, kCloth, 8, 0.1f);
    addEllipsoid(mesh, Xform{{}, knee}, {0, 0, 0}, {0.12f, 0.11f, 0.12f}, paint(c.barkDark, kCloth), 7, 4); // knots
    for (int toe = -1; toe <= 1; ++toe) {
        const Vec3 tip = ankle + leg.dir({0.15f * (float)toe + side * 0.04f, -0.06f, -0.26f + 0.08f * std::abs((float)toe)});
        addBranch(mesh, ankle, ankle + (tip - ankle) * 0.4f + Vec3{0, 0.05f, 0}, tip + Vec3{0, 0.02f, 0}, tip, 0.07f,
                  c.barkDark);
    }
}

// Arm as a long branch almost to the ground: shoulder -> elbow -> hand, three root claws at the hand; moss threads hang
// down
void addBranchArm(MeshData& mesh, const Palette& c, const Xform& shoulder, float raise, float side, float sway,
                  float time) {
    const Xform arm = shoulder.child({0, 0, 0}, rotX(raise) * rotZ(side * (0.22f + sway)));
    const Vec3 s = arm.point({0, 0, 0}), elbow = arm.point({side * 0.08f, -0.6f, -0.1f});
    const Vec3 hand = arm.point({side * 0.04f, -1.2f, -0.24f});
    addEllipsoid(mesh, Xform{arm.r, s}, {0, -0.05f, 0}, {0.17f, 0.2f, 0.17f}, paint(c.bark, kCloth), 8, 5); // shoulder
    addBranch(mesh, s, s + (elbow - s) * 0.7f, elbow, hand, 0.13f, c.bark, kCloth, 8, 0.06f);
    for (int f = -1; f <= 1; ++f) {
        const Vec3 tip = hand + arm.dir({0.1f * (float)f, -0.32f, -0.14f + 0.05f * std::abs((float)f)});
        addBranch(mesh, hand, hand + (tip - hand) * 0.3f, tip + arm.dir({0, 0.06f, -0.07f}), tip, 0.045f, c.barkDark);
    }
    for (int k = 0; k < 2; ++k) {
        const Vec3 top = elbow + (hand - elbow) * (0.2f + 0.4f * (float)k);
        const float wave = std::sin(time * 2.1f + (float)k * 1.7f + side) * 0.04f;
        const Vec3 bottom = top + Vec3{wave, -0.34f - 0.1f * (float)k, 0.02f};
        addBranch(mesh, top, top + Vec3{0, -0.1f, 0}, bottom + Vec3{-wave, 0.1f, 0}, bottom, 0.03f, c.mossDark, kPlant, 5);
    }
}

// The upright look: the figure of the players in plain clothes, moved by the same clock as the other looks
void appendFigure(MeshData& mesh, const MonsterPose& pose) {
    const MonsterStyle& style = pose.style;
    const float scale = (0.95f + 0.1f * hashToUnit(pose.look, 1, 77)) * style.scale;
    FigureShape shape; // the neutral build in the colors of the template
    shape.skin = {style.skin};
    shape.hairColor = {style.hair};
    shape.eyes = {style.eyes};
    shape.trousers = shadeOf(style.body, 0.55f);
    shape.shoes = shadeOf(style.body, 0.3f);
    shape.glowingEyes = style.glowingEyes;
    shape.skinLips = true;
    // Death: falls forwards and then sinks into the ground
    const float dying = pose.death >= 0 ? std::clamp(pose.death / 1.0f, 0.0f, 1.0f) : 0.0f;
    const float fall = dying * dying;
    const float sink = std::max(0.0f, pose.death - 1.2f) * 0.4f;

    PlayerPose figure;
    figure.feet = pose.feet + Vec3{0, 0.1f * fall * scale - sink, 0};
    figure.yaw = pose.yaw;
    figure.look = (uint8_t)pose.look;
    figure.shirtColor = style.body;
    figure.shape = &shape;
    figure.stretch = Vec3{style.width, 1.0f, 0.5f + 0.5f * style.width} * scale;
    figure.stoop = style.stoop;
    figure.topple = 1.5f * fall;
    figure.animation.phase = std::remainder(pose.walk, 2.0f * kPi);
    figure.animation.move = pose.move;
    figure.animation.time = pose.time + (float)pose.look;
    if (pose.hurt >= 0 && pose.hurt < kHurtSeconds) figure.animation.hurt = pose.hurt;

    // Blow: the arm goes up over the head and stays there (time to dodge), then strikes forwards; it is all the way in
    // front exactly at kMonsterStrikeAt, as with the other looks
    if (pose.attack >= 0 && pose.attack < kMonsterAttackSeconds) {
        const float t = pose.attack;
        constexpr float kDown = 0.2f, kRaised = 2.75f, kFront = 1.15f; // s, radians
        const float downStart = kMonsterStrikeAt - kDown;
        if (t < downStart) {
            figure.strikeWeight = smoothstep(0.0f, downStart * 0.8f, t);
            figure.strikeArm = kRaised;
            figure.strikeLean = 0.2f;
        } else {
            const float k = std::min(1.0f, (t - downStart) / kDown);
            figure.strikeWeight = 1.0f - smoothstep(kMonsterStrikeAt + 0.15f, kMonsterAttackSeconds, t);
            figure.strikeArm = kRaised + (kFront - kRaised) * k * k;
            figure.strikeLean = 0.2f - 0.65f * k * k;
            if (pose.missed) // into empty air: the arm swings on down
                figure.strikeArm -= 0.7f * smoothstep(kMonsterStrikeAt, kMonsterStrikeAt + 0.18f, t);
        }
    }
    appendPlayerModel(mesh, figure);
}

} // namespace

void appendMonsterModel(MeshData& mesh, const MonsterPose& pose) {
    if (pose.style.look == EnemyLook::Figure) return appendFigure(mesh, pose);
    const MonsterStyle& style = pose.style;
    const float scale = (0.94f + 0.12f * hashToUnit(pose.look, 1, 77)) * style.scale;
    const Palette c = paletteOf(style, pose.look);
    const uint32_t eyes = c.eyes;

    // Death: tips forwards and sinks in (the roots pull it into the ground)
    const float dying = pose.death >= 0 ? std::clamp(pose.death / 1.4f, 0.0f, 1.0f) : 0.0f;
    const float fall = dying * dying * 1.2f;
    const float sink = std::max(0.0f, pose.death - 1.2f) * 0.5f;
    // Hit: flinch back briefly. Overhead blow: slowly raise the arm forwards and up over the head while leaning back
    // (easy to see – time to dodge), hold briefly, then strike fast from above forwards; the hand is all the way in
    // front exactly at kMonsterStrikeAt (then the server hits), afterwards the arm sinks back
    // Arm angle (radians about X): 0 hanging, ~0.65 horizontal forwards, ~2.5 over the head
    const float hurt = pose.hurt >= 0 && pose.hurt < 0.35f ? std::sin(pose.hurt / 0.35f * kPi) : 0.0f;
    float swingArm = 0, swingLean = 0;
    if (pose.attack >= 0 && pose.attack < kMonsterAttackSeconds) {
        const float t = pose.attack;
        constexpr float kDown = 0.2f; // s for the strike itself
        constexpr float kRaised = 2.6f, kFront = 0.4f;
        const float downStart = kMonsterStrikeAt - kDown;
        if (t < downStart) {
            const float up = smoothstep(0.0f, downStart * 0.8f, t);
            swingArm = kRaised * up + 0.08f * std::sin(t * 40.0f) * up; // trembles at the top with tension
            swingLean = -0.18f * up;
        } else if (t < kMonsterStrikeAt) {
            const float k = (t - downStart) / kDown;
            swingArm = kRaised + (kFront - kRaised) * k * k; // accelerates downwards
            swingLean = -0.18f + 0.4f * k;
        } else if (pose.missed) {
            // Into empty air: the momentum pulls the arm further down to beside the leg, it tips forwards after it
            constexpr float kThrough = -0.5f;
            const float through = smoothstep(kMonsterStrikeAt, kMonsterStrikeAt + 0.18f, t);
            const float back = smoothstep(kMonsterStrikeAt + 0.3f, kMonsterAttackSeconds, t);
            swingArm = (kFront + (kThrough - kFront) * through) * (1.0f - back);
            swingLean = (0.22f + 0.15f * through) * (1.0f - back);
        } else {
            const float back = smoothstep(kMonsterStrikeAt + 0.1f, kMonsterAttackSeconds, t);
            swingArm = kFront * (1.0f - back);
            swingLean = 0.22f * (1.0f - back);
        }
    }
    const float step = std::sin(pose.walk) * pose.move;
    const float bob = std::abs(std::cos(pose.walk)) * 0.06f * pose.move;
    const float breathe = std::sin(pose.time * 1.3f + (float)pose.look) * 0.015f;

    // Width: mainly in the shoulders, only half as strong in depth
    const Xform body{rotY(pose.yaw) * scaled({scale * style.width, scale, scale * (0.5f + 0.5f * style.width)}),
                     pose.feet + Vec3{0, -sink, 0}};
    const Xform root = body.child({0, 0, 0}, rotX(fall));
    const Xform hips = root.child({0, 0.8f - bob, 0}, rotZ(step * 0.07f));

    // Legs (short, strong, bent)
    addRootLeg(mesh, c, hips.child({-0.24f, 0, 0}), -1.0f, step * 0.55f, std::max(0.0f, step) * 0.14f);
    addRootLeg(mesh, c, hips.child({0.24f, 0, 0}), 1.0f, -step * 0.55f, std::max(0.0f, -step) * 0.14f);

    // Torso: bulky, stooped upper body of bark with dark rings
    const float lean = 0.5f - hurt * 0.3f + swingLean;
    const Xform torso = hips.child({0, 0.0f, 0}, rotX(lean) * rotY(step * 0.1f));
    const Ring trunk[] = {{-0.1f, 0.27f, 0.23f}, {0.18f, 0.33f, 0.28f}, {0.42f, 0.41f + breathe, 0.33f + breathe, 0, -0.02f},
                          {0.64f, 0.47f + breathe, 0.35f + breathe, 0, -0.03f}, {0.8f, 0.42f, 0.31f, 0, -0.03f},
                          {0.93f, 0.22f, 0.19f, 0, -0.06f}, {0.99f, 0.0f, 0.0f, 0, -0.06f}};
    const Vec3 trunkColors[] = {paint(c.barkDark, kCloth), paint(c.bark, kCloth), paint(c.barkLight, kCloth, 0.9f),
                                paint(c.bark, kCloth), paint(c.barkDark, kCloth), paint(c.bark, kCloth),
                                paint(c.bark, kCloth)};
    addLoft(mesh, torso, trunk, trunkColors, 12);
    // Bark bulges and cracks, the chest glows (like the eyes)
    for (int k = 0; k < 5; ++k) {
        const float a = (float)k * 1.3f + (float)pose.look;
        addEllipsoid(mesh, torso, {std::cos(a) * 0.36f, 0.25f + 0.1f * (float)(k % 3), std::sin(a) * 0.29f},
                     {0.08f, 0.18f, 0.08f}, paint(c.barkDark, kCloth), 6, 4);
    }
    const float emberGlow = (dying > 0 ? 1.0f - dying : 0.75f) + 0.15f * std::sin(pose.time * 2.3f + (float)pose.look);
    addBranch(mesh, torso.point({-0.12f, 0.3f, -0.33f}), torso.point({-0.04f, 0.42f, -0.37f}),
              torso.point({0.06f, 0.5f, -0.38f}), torso.point({0.1f, 0.62f, -0.36f}), 0.022f, c.bark, kCloth, 5, 0.012f);
    {
        const std::vector<Vec3> crack = bezier(torso.point({-0.1f, 0.31f, -0.345f}), torso.point({-0.03f, 0.43f, -0.385f}),
                                               torso.point({0.05f, 0.5f, -0.39f}), torso.point({0.09f, 0.61f, -0.37f}), 5);
        std::vector<float> width(crack.size(), 0.014f);
        std::vector<Vec3> side(crack.size(), Vec3{1, 0, 0}), colors(crack.size(), glow(eyes, emberGlow));
        addTube(mesh, crack, width, width, side, colors, 5);
    }
    // Moss on the shoulders and branches growing out of the back (silhouette)
    for (float s : {-1.0f, 1.0f})
        addEllipsoid(mesh, torso, {s * 0.32f, 0.8f, 0.04f}, {0.24f, 0.12f, 0.24f}, paint(c.moss, kPlant), 8, 4);
    for (int k = 0; k < 3; ++k) {
        const float x = (float)(k - 1) * 0.18f;
        const Vec3 a = torso.point({x, 0.7f + 0.05f * (float)(k % 2), 0.22f});
        const Vec3 tip = torso.point({x * 2.2f, 1.25f + 0.15f * (float)(k % 2), 0.6f});
        addBranch(mesh, a, torso.point({x * 1.2f, 0.9f, 0.32f}), torso.point({x * 1.8f, 1.1f, 0.5f}), tip, 0.06f,
                  c.barkLight);
    }

    // Head: low and far forward, a knot with a brow ridge, glowing eyes and a moss beard; two antler branches on top
    const Xform head = torso.child({0, 0.86f, -0.3f}, rotX(-lean * 0.9f + hurt * 0.3f));
    addEllipsoid(mesh, head, {0, 0.1f, 0}, {0.19f, 0.22f, 0.2f}, paint(c.bark, kCloth), 10, 6);
    addEllipsoid(mesh, head, {0, 0.17f, -0.14f}, {0.18f, 0.055f, 0.08f}, paint(c.barkDark, kCloth), 8, 4); // forehead
    addEllipsoid(mesh, head, {0, -0.02f, -0.15f}, {0.12f, 0.08f, 0.08f}, paint(c.barkDark, kCloth, 0.8f), 8, 4); // mouth
    const float eyeGlow = dying > 0 ? 1.0f - dying : 0.95f;
    for (float s : {-1.0f, 1.0f})
        addEllipsoid(mesh, head, {s * 0.075f, 0.1f, -0.18f}, {0.038f, 0.026f, 0.02f}, glow(eyes, eyeGlow), 8, 4);
    addEllipsoid(mesh, head, {0, 0.26f, 0.02f}, {0.17f, 0.07f, 0.16f}, paint(c.moss, kPlant), 8, 4);
    for (int k = -1; k <= 1; ++k) { // moss beard
        const Vec3 top = head.point({0.06f * (float)k, -0.06f, -0.14f});
        const float wave = std::sin(pose.time * 1.7f + (float)k) * 0.03f;
        const Vec3 bottom = head.point({0.09f * (float)k + wave, -0.38f - 0.06f * (float)(k == 0), -0.1f});
        addBranch(mesh, top, top + head.dir({0, -0.1f, -0.02f}), bottom + head.dir({0, 0.1f, 0}), bottom, 0.035f,
                  c.mossDark, kPlant, 5);
    }
    // Antlers: stretched from the base (style.antlers; 0 = none)
    const float antlers = style.antlers;
    for (float s : {-1.0f, 1.0f}) {
        if (antlers < 0.05f) break;
        const Vec3 base{s * 0.1f, 0.24f, 0.04f};
        const auto at = [&](const Vec3& local) { return head.point(base + (local - base) * antlers); };
        const float thick = std::min(1.0f, 0.5f + 0.5f * antlers);
        addBranch(mesh, at(base), at({s * 0.16f, 0.45f, 0.05f}), at({s * 0.3f, 0.6f, 0.2f}), at({s * 0.45f, 0.72f, 0.3f}),
                  0.05f * thick, c.barkLight);
        const Vec3 mid = at({s * 0.24f, 0.52f, 0.12f});
        addBranch(mesh, mid, mid + head.dir({s * 0.05f, 0.1f, -0.05f}) * antlers,
                  mid + head.dir({s * 0.12f, 0.18f, -0.12f}) * antlers, mid + head.dir({s * 0.14f, 0.24f, -0.2f}) * antlers,
                  0.025f * thick, c.barkLight);
    }

    // Arms: long and heavy, swing opposite to the legs; the right one winds up for the blow
    const float armSway = std::sin(pose.time * 1.1f + (float)pose.look) * 0.04f;
    addBranchArm(mesh, c, torso.child({-0.48f, 0.74f, -0.04f}), -step * 0.35f + hurt * 0.4f + lean * 0.4f, -1.0f, armSway,
                 pose.time);
    addBranchArm(mesh, c, torso.child({0.48f, 0.74f, -0.04f}), step * 0.35f + swingArm + hurt * 0.4f + lean * 0.4f, 1.0f,
                 -armSway, pose.time);
}

ModelInstance monsterModelInstance(const MonsterPose& pose) {
    const MonsterStyle& style = pose.style;
    const Vec3 forward{std::sin(pose.yaw), 0, -std::cos(pose.yaw)};
    float push = 0; // m forwards (at size 1)
    if (pose.attack >= 0 && pose.attack < kMonsterAttackSeconds) {
        constexpr float kDown = 0.2f; // s for the thrust itself, like the strike of the built-in looks
        const float t = pose.attack, start = kMonsterStrikeAt - kDown;
        if (t < start) push = -0.35f * smoothstep(0.0f, start * 0.8f, t);
        else if (t < kMonsterStrikeAt) push = -0.35f + 1.0f * (t - start) / kDown;
        else push = 0.65f * (1.0f - smoothstep(kMonsterStrikeAt + 0.05f, kMonsterAttackSeconds, t));
    }
    if (pose.hurt >= 0 && pose.hurt < 0.35f) push -= 0.18f * std::sin(pose.hurt / 0.35f * kPi);
    const float bob = std::abs(std::sin(pose.walk)) * 0.07f * pose.move;
    const float dying = pose.death >= 0 ? std::clamp(pose.death / 1.4f, 0.0f, 1.0f) : 0.0f;
    ModelInstance instance;
    instance.model = (ModelId)style.modelIndex;
    instance.scale = style.scale * (1.0f - 0.3f * dying);
    instance.position = pose.feet + forward * (push * style.scale) + Vec3{0, (bob - dying * dying * 1.3f) * style.scale, 0};
    instance.yaw = pose.yaw + std::sin(pose.walk) * 0.07f * pose.move; // sways with the step
    return instance;
}

void appendCrystal(MeshData& mesh, const Vec3& base, float health, float time, uint32_t glowColor, float scale) {
    health = std::clamp(health, 0.0f, 1.0f);
    const size_t firstVertex = mesh.vertices.size();
    const Xform root{{}, base};
    // Base: three stepped rings of stone blocks (octagonal, as if hewn)
    const uint32_t stoneColors[] = {0x7A766C, 0x6A665E, 0x8A857A};
    for (int tier = 0; tier < 3; ++tier) {
        const float r = 1.35f - 0.3f * (float)tier, y0 = -0.3f + 0.32f * (float)tier, y1 = y0 + 0.34f;
        for (int k = 0; k < 8; ++k) {
            const float a0 = (float)k / 8.0f * 2.0f * kPi, a1 = (float)(k + 1) / 8.0f * 2.0f * kPi - 0.04f;
            const float ri = r - 0.42f;
            const Vec3 c[8] = {{std::cos(a0) * ri, y0, std::sin(a0) * ri}, {std::cos(a0) * r, y0, std::sin(a0) * r},
                               {std::cos(a0) * ri, y1, std::sin(a0) * ri}, {std::cos(a0) * r, y1, std::sin(a0) * r},
                               {std::cos(a1) * ri, y0, std::sin(a1) * ri}, {std::cos(a1) * r, y0, std::sin(a1) * r},
                               {std::cos(a1) * ri, y1, std::sin(a1) * ri}, {std::cos(a1) * r, y1, std::sin(a1) * r}};
            addHexa(mesh, root, c, paint(stoneColors[(k + tier) % 3], kStone));
        }
    }
    // Middle: column with a rune band that glows like the crystal
    const Ring pillar[] = {{0.6f, 0.36f, 0.36f}, {1.15f, 0.3f, 0.3f}, {1.25f, 0.4f, 0.4f}, {1.32f, 0.0f, 0.0f}};
    addLoft(mesh, root, pillar, paint(0x5E5A52, kStone), 8);
    const uint32_t crystal = health > 0.35f ? glowColor : 0xFF7A4A; // badly damaged: glows red
    const float strength = 0.35f + 0.6f * health + 0.05f * std::sin(time * 3.0f);
    const Ring band[] = {{0.92f, 0.315f, 0.315f}, {1.0f, 0.315f, 0.315f}};
    addLoft(mesh, root, band, glow(crystal, strength * 0.8f), 8);

    // Crystal: floats, rotates slowly, elongated octahedron; shards circle around it
    const float hover = 2.1f + 0.08f * std::sin(time * 1.4f);
    const Xform gem = root.child({0, hover, 0}, rotY(time * 0.5f));
    // Faces glow with different brightness (like facets in the light), otherwise the crystal would be a flat surface
    auto octahedron = [&](const Xform& t, float w, float h, uint32_t srgb, float bright) {
        const Vec3 top = t.point({0, h, 0}), bottom = t.point({0, -h, 0});
        Vec3 ring[4];
        for (int k = 0; k < 4; ++k)
            ring[k] = t.point({std::cos((float)k * kPi * 0.5f) * w, 0, std::sin((float)k * kPi * 0.5f) * w});
        for (int k = 0; k < 4; ++k) {
            for (const Vec3& tip : {top, bottom}) {
                const Vec3 color = glow(srgb, bright * (tip.y > t.o.y ? 1.0f : 0.7f) * (k % 2 ? 0.82f : 1.0f));
                const Vec3 a = ring[k], b = ring[(k + 1) % 4];
                Vec3 n = normalize(cross(b - a, tip - a));
                if (dot(n, (a + b + tip) * (1.0f / 3.0f) - t.o) < 0) n = n * -1.0f;
                const uint32_t i = (uint32_t)mesh.vertices.size();
                mesh.vertices.push_back({a, n, color});
                mesh.vertices.push_back({b, n, color});
                mesh.vertices.push_back({tip, n, color});
                mesh.indices.insert(mesh.indices.end(), {i, i + 1, i + 2});
            }
        }
    };
    octahedron(gem, 0.32f, 0.62f, crystal, strength);
    const int shards = 3 + (int)std::lround(health * 3.0f); // the shards crumble away with the health
    for (int k = 0; k < shards; ++k) {
        const float a = time * 0.9f + (float)k * 2.0f * kPi / (float)shards;
        const Xform shard = root.child({std::cos(a) * 0.85f, hover + 0.25f * std::sin(time * 2.0f + (float)k), std::sin(a) * 0.85f},
                                       rotY(-a) * rotZ(0.4f));
        octahedron(shard, 0.07f, 0.16f, crystal, strength * 0.9f);
    }
    if (scale != 1.0f) // (larger or smaller as a whole, around its foot point)
        for (size_t i = firstVertex; i < mesh.vertices.size(); ++i)
            mesh.vertices[i].position = base + (mesh.vertices[i].position - base) * scale;
}

void appendBed(MeshData& mesh, const Vec3& base, float yaw, uint32_t blanket) {
    // Frame rotates with yaw; -z (front) is the head end
    const Xform bed{rotY(yaw), base};
    const Vec3 wood = paint(0x6E4A2C, kCloth), woodDark = paint(0x4A3020, kCloth);
    for (float x : {-0.45f, 0.45f})
        for (float z : {-0.95f, 0.95f}) {
            const float top = z < 0 ? 0.62f : 0.38f; // head end higher
            addBox(mesh, bed, {x - 0.05f, -0.1f, z - 0.05f}, {x + 0.05f, top, z + 0.05f}, woodDark);
        }
    for (float x : {-0.45f, 0.45f}) addBox(mesh, bed, {x - 0.04f, 0.16f, -0.95f}, {x + 0.04f, 0.26f, 0.95f}, wood);
    addBox(mesh, bed, {-0.45f, 0.36f, -0.97f}, {0.45f, 0.58f, -0.93f}, wood); // headboard
    addBox(mesh, bed, {-0.45f, 0.16f, 0.93f}, {0.45f, 0.32f, 0.97f}, wood);   // footboard
    addBox(mesh, bed, {-0.42f, 0.24f, -0.92f}, {0.42f, 0.36f, 0.92f}, paint(0xC9B06A, kCloth)); // straw mattress
    // Blanket over two thirds, overhanging a little at the sides; pillow at the head end
    addBox(mesh, bed, {-0.46f, 0.3f, -0.35f}, {0.46f, 0.39f, 0.92f}, paint(blanket, kCloth, 0.85f));
    addEllipsoid(mesh, bed, {0, 0.42f, -0.7f}, {0.3f, 0.07f, 0.15f}, paint(0xE6DCC6, kCloth), 10, 4);
}

void appendCamp(MeshData& mesh, const Terrain& terrain, const Vec3& center, uint32_t seed) {
    Random rng(((uint64_t)seed << 8) ^ 0xD0A7ull);
    auto ground = [&](float x, float z) { return Vec3{x, terrain.heightAt(x, z), z}; };
    // Totem in the middle: trunk with a face and glowing eyes
    {
        const Vec3 base = ground(center.x, center.z);
        const Xform t{{}, base};
        const Ring trunk[] = {{-0.4f, 0.45f, 0.45f}, {0.5f, 0.38f, 0.36f}, {2.4f, 0.32f, 0.3f}, {3.3f, 0.36f, 0.34f},
                              {3.6f, 0.0f, 0.0f}};
        addLoft(mesh, t, trunk, paint(kBark, kCloth), 10);
        for (float s : {-1.0f, 1.0f})
            addEllipsoid(mesh, t, {s * 0.13f, 2.9f, -0.31f}, {0.07f, 0.05f, 0.03f}, glow(0xF2B83E, 0.95f), 8, 4);
        addEllipsoid(mesh, t, {0, 3.35f, 0}, {0.42f, 0.14f, 0.42f}, paint(kMoss, kPlant), 10, 4);
        for (float s : {-1.0f, 1.0f})
            addBranch(mesh, t.point({s * 0.2f, 3.2f, 0}), t.point({s * 0.6f, 3.6f, 0}), t.point({s * 0.9f, 4.1f, 0.2f}),
                      t.point({s * 1.0f, 4.6f, 0.3f}), 0.09f, kBarkLight);
    }
    // Huts: conical, made of bark, with a dark entrance towards the center
    const int huts = 4 + (int)(rng.uniform() * 3.0f);
    for (int i = 0; i < huts; ++i) {
        const float a = ((float)i + rng.range(-0.25f, 0.25f)) / (float)huts * 2.0f * kPi;
        const float r = rng.range(7.0f, 11.0f), size = rng.range(1.4f, 2.0f);
        const Vec3 base = ground(center.x + std::sin(a) * r, center.z - std::cos(a) * r);
        const Xform hut{rotY(a), base};
        const Ring cone[] = {{-0.3f, size, size}, {0.5f * size, size * 0.85f, size * 0.85f},
                             {1.2f * size, size * 0.45f, size * 0.45f}, {1.75f * size, 0.0f, 0.0f}};
        // All cross-sections in the same material (character.frag reads it from the interpolated red channel)
        const Vec3 coneColors[] = {paint(kBarkDark, kCloth), paint(kBark, kCloth), paint(kBarkLight, kCloth, 0.9f),
                                   paint(kMoss, kCloth)};
        addLoft(mesh, hut, cone, coneColors, 9);
        // Entrance towards the center of the camp (+z in the frame of the hut points there, see rotY(a))
        addEllipsoid(mesh, hut, {0, 0.25f, size * 0.86f}, {0.4f, 0.65f, 0.12f}, paint(0x120E0A, kCloth), 8, 4, 0.0f,
                     kPi * 0.5f);
        // poles stick out of the tip
        for (int k = 0; k < 3; ++k) {
            const float b = (float)k * 2.1f;
            addBranch(mesh, hut.point({0, 1.5f * size, 0}), hut.point({std::cos(b) * 0.1f, 1.8f * size, std::sin(b) * 0.1f}),
                      hut.point({std::cos(b) * 0.25f, 2.0f * size, std::sin(b) * 0.25f}),
                      hut.point({std::cos(b) * 0.35f, 2.15f * size, std::sin(b) * 0.35f}), 0.05f, kBarkLight);
        }
    }
}

void appendSpawnMarker(MeshData& mesh, const Vec3& base) {
    const Xform t{{}, base};
    for (int k = 0; k < 6; ++k) {
        const float a = (float)k * kPi / 3.0f;
        addEllipsoid(mesh, t, {std::cos(a) * 0.9f, 0.08f, std::sin(a) * 0.9f}, {0.22f, 0.16f, 0.22f}, paint(0x6A665E, kStone), 7, 4);
    }
    const Ring post[] = {{-0.2f, 0.09f, 0.09f}, {1.7f, 0.06f, 0.06f}, {1.75f, 0.0f, 0.0f}};
    addLoft(mesh, t, post, paint(kBarkDark, kCloth), 8);
    addEllipsoid(mesh, t, {0, 2.05f, 0}, {0.2f, 0.28f, 0.2f}, glow(0xE0483A, 0.9f), 8, 5);
}
