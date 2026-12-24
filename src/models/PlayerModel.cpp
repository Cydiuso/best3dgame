#include "models/PlayerModel.h"

#include "models/ModelKit.h"
#include "models/SproutModel.h" // a kart with the sprout at the wheel
#include "rules/SideScroller.h" // powers a vehicle shows
#include "world/Felling.h" // timing of the axe blow

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <vector>

// Structure of a figure
// -----------------
// A small skeleton (pelvis -> chest -> head, shoulders -> upper/lower arm -> hand, hip -> thigh/shin -> foot) is posed
// from the animation every frame. Every body part is a "loft": a sequence of elliptical cross-sections along the bone,
// with smooth normals. Clothing lies over it as a somewhat larger hull (sleeves, skirt, boot shaft), open ends look
// like real sleeve or shaft openings.
//
// Coordinates in the body system: x = right, y = up, z = back (the figure looks along -z), meters.
// The eyes of the neutral figure are at 1.70 m; what a figure looks like says its FigureShape (rules/Race.h).

namespace {

using namespace modelkit;

// ---------------------------------------------------------------------------
// Material (encoded in the red channel for character.frag: red = base color + 2 * material)
// ---------------------------------------------------------------------------
enum Material { kCloth = 0, kSkin = 1, kMetal = 2, kLeather = 3, kGlossy = 4, kHair = 5 };

Vec3 paint(uint32_t srgb, Material material, float shade = 1.0f) {
    Vec3 c = linearColorFromHex(srgb) * std::clamp(shade, 0.0f, 1.0f);
    c.x += 2.0f * (float)material;
    return c;
}

Material materialOf(const ItemDef& item) {
    switch (item.material) {
    case ItemMaterial::Metal: return kMetal;
    case ItemMaterial::Leather: return kLeather;
    default: return kCloth;
    }
}

const FigureShape& shapeOf(const PlayerPose& pose) { return pose.shape ? *pose.shape : neutralFigure(); }
constexpr uint32_t kTeeth = 0xE6DCC2;
constexpr uint32_t kEyeWhite = 0xEEEAE4;
constexpr uint32_t kBuckle = 0xC9A13A;

// Axe in its own system: grip (right hand) at the origin, handle along +y to the head, edge towards -z
void addAxe(MeshData& mesh, const Xform& t, const ItemDef& axe) {
    const Vec3 wood = paint(axe.color, kLeather, 0.95f);
    constexpr Ring kHandle[] = {
        {-0.125f, 0.0f, 0.0f},      {-0.12f, 0.017f, 0.022f}, {-0.095f, 0.019f, 0.025f}, {-0.06f, 0.015f, 0.02f},
        {0.25f, 0.013f, 0.018f},    {0.52f, 0.014f, 0.019f},  {0.62f, 0.015f, 0.02f},    {0.63f, 0.0f, 0.0f},
    };
    addLoft(mesh, t, kHandle, wood, 10);
    // leather wrapping at the grip
    constexpr Ring kWrap[] = {{-0.09f, 0.0205f, 0.026f}, {0.03f, 0.018f, 0.023f}};
    addLoft(mesh, t, kWrap, paint(0x4A3020, kLeather), 10);

    // Stone axe: head of matte stone with leather binding instead of iron
    const bool stone = axe.style == ItemStyle::kStoneAxe;
    const Vec3 iron = stone ? paint(axe.accent, kCloth, 0.9f) : paint(axe.accent, kMetal, 0.75f);
    const Vec3 edge = stone ? paint(0xA8A49C, kCloth) : paint(0xE4E8EC, kMetal);
    if (stone) {
        constexpr Ring kLashing[] = {{0.5f, 0.022f, 0.028f}, {0.67f, 0.022f, 0.028f}};
        addLoft(mesh, t, kLashing, paint(0x5A3E28, kLeather), 8);
    }
    addBox(mesh, t, {-0.021f, 0.53f, -0.032f}, {0.021f, 0.645f, 0.032f}, iron); // eye around the handle
    // Blade: gets thinner and wider towards the edge. side = -1: edge towards -z, +1: towards +z (the battle axe has
    // two somewhat larger blades instead of blade and poll)
    const bool doubleAxe = axe.style == ItemStyle::kDoubleAxe;
    const float flare = doubleAxe ? 0.035f : 0.0f; // m, the edge reaches this much higher
    auto addBlade = [&](float side) {
        const float z0 = 0.032f * side, z1 = 0.135f * side, z2 = 0.15f * side;
        const float lo = 0.48f - flare, hi = 0.69f + flare;
        const Vec3 blade[8] = {{-0.016f, 0.535f, z0}, {0.016f, 0.535f, z0}, {-0.016f, 0.64f, z0}, {0.016f, 0.64f, z0},
                               {-0.004f, lo, z1},     {0.004f, lo, z1},     {-0.004f, hi, z1},    {0.004f, hi, z1}};
        addHexa(mesh, t, blade, iron);
        const Vec3 bevel[8] = {{-0.004f, lo, z1},          {0.004f, lo, z1},          {-0.004f, hi, z1},
                               {0.004f, hi, z1},           {-0.0008f, lo - 0.008f, z2}, {0.0008f, lo - 0.008f, z2},
                               {-0.0008f, hi + 0.008f, z2}, {0.0008f, hi + 0.008f, z2}};
        addHexa(mesh, t, bevel, edge);
    };
    addBlade(-1.0f);
    if (doubleAxe) addBlade(1.0f);
    else addBox(mesh, t, {-0.017f, 0.545f, 0.032f}, {0.017f, 0.63f, 0.058f}, iron); // poll
}

// Torch in its own system: grip at the origin, handle along +y, at the top a bundle of pitch-soaked linen with an iron
// ring. The flame (particles and light, game/TorchFire) sits at kTorchFlame
constexpr Vec3 kTorchFlame{0, 0.6f, 0};
void addTorch(MeshData& mesh, const Xform& t, const ItemDef& torch) {
    constexpr Ring kHandle[] = {
        {-0.16f, 0.0f, 0.0f}, {-0.155f, 0.015f, 0.015f}, {0.0f, 0.017f, 0.017f}, {0.42f, 0.021f, 0.021f}, {0.43f, 0.0f, 0.0f},
    };
    addLoft(mesh, t, kHandle, paint(torch.color, kLeather, 0.95f), 8);
    // Bundle: wound bulgingly (three layers), charred at the top
    constexpr Ring kWrap[] = {
        {0.40f, 0.024f, 0.024f}, {0.415f, 0.038f, 0.036f}, {0.45f, 0.034f, 0.033f}, {0.475f, 0.041f, 0.039f},
        {0.51f, 0.036f, 0.035f}, {0.535f, 0.039f, 0.038f}, {0.565f, 0.03f, 0.03f},  {0.58f, 0.0f, 0.0f},
    };
    addLoft(mesh, t, kWrap, paint(0x3A2C20, kCloth), 10);
    constexpr Ring kChar[] = {{0.53f, 0.0395f, 0.0385f}, {0.565f, 0.031f, 0.031f}, {0.585f, 0.0f, 0.0f}};
    addLoft(mesh, t, kChar, paint(0x15110E, kCloth), 10);
    constexpr Ring kBand[] = {{0.395f, 0.027f, 0.027f}, {0.41f, 0.027f, 0.027f}};
    addLoft(mesh, t, kBand, paint(0x5A5F66, kMetal), 10);
}

// Pickaxe in its own system like the axe: handle along +y, at the top a curved head across it with two points (pointed
// towards -z, a wider adze towards +z). Stone or iron depending on the item
void addPickaxe(MeshData& mesh, const Xform& t, const ItemDef& pick) {
    constexpr Ring kHandle[] = {
        {-0.125f, 0.0f, 0.0f}, {-0.12f, 0.017f, 0.022f}, {-0.095f, 0.019f, 0.025f}, {0.6f, 0.015f, 0.02f},
        {0.66f, 0.0f, 0.0f},
    };
    addLoft(mesh, t, kHandle, paint(pick.color, kLeather, 0.95f), 10);
    constexpr Ring kWrap[] = {{-0.09f, 0.0205f, 0.026f}, {0.03f, 0.018f, 0.023f}};
    addLoft(mesh, t, kWrap, paint(0x4A3020, kLeather), 10);
    const bool metal = pick.material == ItemMaterial::Metal;
    const Vec3 head = metal ? paint(pick.accent, kMetal, 0.75f) : paint(pick.accent, kCloth, 0.9f);
    // Head in five segments along z, thinner towards the outside and bent down a little
    const float zs[] = {-0.2f, -0.11f, 0.0f, 0.1f, 0.17f};
    const float hs[] = {0.004f, 0.022f, 0.034f, 0.026f, 0.012f}; // half height
    const float ws[] = {0.003f, 0.016f, 0.022f, 0.02f, 0.03f};   // half width (adze wider at the front)
    for (int i = 0; i + 1 < 5; ++i) {
        const float y0 = 0.6f - 0.25f * zs[i] * zs[i], y1 = 0.6f - 0.25f * zs[i + 1] * zs[i + 1];
        const Vec3 c[8] = {{-ws[i], y0 - hs[i], zs[i]},         {ws[i], y0 - hs[i], zs[i]},
                           {-ws[i], y0 + hs[i], zs[i]},         {ws[i], y0 + hs[i], zs[i]},
                           {-ws[i + 1], y1 - hs[i + 1], zs[i + 1]}, {ws[i + 1], y1 - hs[i + 1], zs[i + 1]},
                           {-ws[i + 1], y1 + hs[i + 1], zs[i + 1]}, {ws[i + 1], y1 + hs[i + 1], zs[i + 1]}};
        addHexa(mesh, t, c, head);
    }
    if (!metal) {
        constexpr Ring kLashing[] = {{0.55f, 0.022f, 0.028f}, {0.65f, 0.022f, 0.028f}};
        addLoft(mesh, t, kLashing, paint(0x5A3E28, kLeather), 8);
    }
}

// Crowbar like the axe: grip at the origin, the bar along +y, at the top the hook bent towards -z, at the bottom the
// flat claw towards +z. Painted in the main color, worn to bare steel (second color) at both ends
void addCrowbar(MeshData& mesh, const Xform& t, const ItemDef& bar) {
    const Vec3 paintColor = paint(bar.color, kMetal, 0.85f), steel = paint(bar.accent, kMetal, 0.8f);
    constexpr Ring kBar[] = {{-0.17f, 0.011f, 0.011f}, {0.6f, 0.011f, 0.011f}};
    addLoft(mesh, t, kBar, paintColor, 6);
    addBox(mesh, t, {-0.011f, 0.6f, -0.011f}, {0.011f, 0.67f, 0.011f}, steel);  // bend
    addBox(mesh, t, {-0.011f, 0.645f, -0.085f}, {0.011f, 0.67f, -0.011f}, steel); // hook over the top
    addBox(mesh, t, {-0.012f, 0.6f, -0.1f}, {0.012f, 0.66f, -0.075f}, steel);   // its split tip
    const Vec3 claw[8] = {{-0.011f, -0.17f, -0.011f}, {0.011f, -0.17f, -0.011f}, {-0.011f, -0.14f, -0.011f},
                          {0.011f, -0.14f, -0.011f},  {-0.017f, -0.215f, 0.03f}, {0.017f, -0.215f, 0.03f},
                          {-0.017f, -0.2f, 0.035f},   {0.017f, -0.2f, 0.035f}};
    addHexa(mesh, t, claw, steel);
}

// Guns and the flashlight in their own system: the grip in the fist at the origin, up along +y, the barrel (the beam)
// towards -z; held along the forearm (heldForward). Main color = the metal, second color = grip, stock and handguard
void addPistol(MeshData& mesh, const Xform& t, const ItemDef& gun) {
    const Vec3 metal = paint(gun.color, kMetal, 0.7f), grip = paint(gun.accent, kLeather, 0.9f);
    addBox(mesh, t, {-0.014f, 0.035f, -0.16f}, {0.014f, 0.078f, 0.04f}, metal); // slide
    addBox(mesh, t, {-0.012f, 0.02f, -0.13f}, {0.012f, 0.036f, 0.03f}, metal);  // frame under it
    const Vec3 handle[8] = {{-0.015f, -0.075f, 0.01f}, {0.015f, -0.075f, 0.01f}, {-0.015f, 0.025f, -0.015f},
                            {0.015f, 0.025f, -0.015f}, {-0.015f, -0.075f, 0.055f}, {0.015f, -0.075f, 0.055f},
                            {-0.015f, 0.025f, 0.035f}, {0.015f, 0.025f, 0.035f}};
    addHexa(mesh, t, handle, grip);
    addBox(mesh, t, {-0.004f, -0.012f, -0.05f}, {0.004f, 0.02f, -0.042f}, metal); // trigger guard
    addBox(mesh, t, {-0.004f, -0.014f, -0.05f}, {0.004f, -0.006f, -0.012f}, metal);
    addBox(mesh, t, {-0.003f, 0.078f, -0.155f}, {0.003f, 0.088f, -0.145f}, metal); // front sight
}

void addRifle(MeshData& mesh, const Xform& t, const ItemDef& gun) {
    const Vec3 metal = paint(gun.color, kMetal, 0.65f), wood = paint(gun.accent, kLeather, 0.9f);
    addBox(mesh, t, {-0.02f, 0.02f, -0.24f}, {0.02f, 0.08f, 0.04f}, metal); // receiver
    constexpr Ring kBarrel[] = {{0.0f, 0.011f, 0.011f}, {0.42f, 0.009f, 0.009f}};
    addLoft(mesh, t.child({0, 0.06f, -0.24f}, rotX(-kPi * 0.5f)), kBarrel, metal, 8); // along -z
    addBox(mesh, t, {-0.018f, 0.015f, -0.46f}, {0.018f, 0.055f, -0.24f}, wood);  // handguard
    addBox(mesh, t, {-0.003f, 0.07f, -0.64f}, {0.003f, 0.085f, -0.63f}, metal);   // front sight
    addBox(mesh, t, {-0.014f, -0.07f, -0.17f}, {0.014f, 0.02f, -0.11f}, metal);  // magazine
    const Vec3 handle[8] = {{-0.016f, -0.07f, 0.02f}, {0.016f, -0.07f, 0.02f}, {-0.016f, 0.02f, -0.005f},
                            {0.016f, 0.02f, -0.005f}, {-0.016f, -0.07f, 0.06f}, {0.016f, -0.07f, 0.06f},
                            {-0.016f, 0.02f, 0.045f}, {0.016f, 0.02f, 0.045f}};
    addHexa(mesh, t, handle, wood);
    // stock: from the receiver backwards, deeper at the shoulder
    const Vec3 stock[8] = {{-0.02f, 0.0f, 0.04f},   {0.02f, 0.0f, 0.04f},   {-0.02f, 0.075f, 0.04f},
                           {0.02f, 0.075f, 0.04f},  {-0.022f, -0.07f, 0.32f}, {0.022f, -0.07f, 0.32f},
                           {-0.022f, 0.07f, 0.32f}, {0.022f, 0.07f, 0.32f}};
    addHexa(mesh, t, stock, wood);
    addBox(mesh, t, {-0.023f, -0.072f, 0.32f}, {0.023f, 0.072f, 0.335f}, metal); // butt plate
}

constexpr Vec3 kLampLens{0, 0.03f, -0.17f}; // where the light of a flashlight comes out (Game: the lamp's light)
void addFlashlight(MeshData& mesh, const Xform& t, const ItemDef& lamp) {
    constexpr Ring kTube[] = {{-0.07f, 0.0f, 0.0f},  {-0.068f, 0.017f, 0.017f}, {0.08f, 0.018f, 0.018f},
                              {0.12f, 0.026f, 0.026f}, {0.16f, 0.027f, 0.027f},   {0.161f, 0.0f, 0.0f}};
    const Xform tube = t.child({0, 0.03f, 0.07f}, rotX(-kPi * 0.5f)); // y of the tube along -z
    addLoft(mesh, tube, kTube, paint(lamp.color, kMetal, 0.7f), 10);
    constexpr Ring kGrip[] = {{0.0f, 0.0195f, 0.0195f}, {0.07f, 0.0195f, 0.0195f}};
    addLoft(mesh, tube, kGrip, paint(lamp.accent, kLeather, 0.8f), 10);
    addEllipsoid(mesh, tube, {0, 0.161f, 0}, {0.022f, 0.004f, 0.022f}, paint(0xFFF4D6, kGlossy), 10, 3); // lens
    addBox(mesh, t, {-0.005f, 0.045f, 0.0f}, {0.005f, 0.053f, 0.02f}, paint(lamp.accent, kGlossy)); // switch
}

// Held along the forearm and pointed forwards instead of swung: torch, guns, flashlight
bool heldForward(const ItemDef& tool) {
    return tool.style == ItemStyle::kTorch || tool.style == ItemStyle::kPistol || tool.style == ItemStyle::kRifle ||
           tool.style == ItemStyle::kFlashlight;
}
bool aimed(const ItemDef& tool) { return heldForward(tool) && tool.style != ItemStyle::kTorch; }

// Tool in the hand: axe, pickaxe, crowbar, torch, gun or flashlight (flame returns where a torch burns or a lamp
// shines, muzzle the mouth of a gun's barrel: there its shots come out and flash)
void addTool(MeshData& mesh, const Xform& t, const ItemDef& tool, Vec3* flame, std::vector<ModelInstance>* held,
             Vec3* muzzle) {
    if (muzzle && aimed(tool)) // (a model file of its own: a guess, 0.25 of its size ahead of the fist)
        *muzzle = t.point(tool.modelIndex >= 0 && held ? Vec3{0, 0.05f * tool.modelScale, -0.25f * tool.modelScale}
                          : tool.style == ItemStyle::kRifle ? Vec3{0, 0.06f, -0.67f}
                          : tool.style == ItemStyle::kPistol ? Vec3{0, 0.055f, -0.165f}
                                                             : kLampLens);
    if (tool.modelIndex >= 0 && held) { // its own model file: an instance that follows the hand
        held->push_back({.model = (ModelId)tool.modelIndex, .position = t.o, .scale = tool.modelScale, .turn = quatOf(t.r)});
        if (flame && tool.light) *flame = t.point({0, 0.45f * tool.modelScale, 0});
        return;
    }
    switch (tool.style) {
    case ItemStyle::kPickaxe: addPickaxe(mesh, t, tool); return;
    case ItemStyle::kCrowbar: addCrowbar(mesh, t, tool); return;
    case ItemStyle::kPistol: // (with light: a lamp under the barrel)
        addPistol(mesh, t, tool);
        if (tool.light) addBox(mesh, t, {-0.012f, -0.004f, -0.15f}, {0.012f, 0.02f, -0.07f}, paint(0x2A2C2E, kMetal));
        if (flame) *flame = t.point({0, 0.008f, -0.152f});
        return;
    case ItemStyle::kRifle:
        addRifle(mesh, t, tool);
        if (tool.light) addBox(mesh, t, {-0.014f, -0.012f, -0.5f}, {0.014f, 0.016f, -0.4f}, paint(0x2A2C2E, kMetal));
        if (flame) *flame = t.point({0, 0.002f, -0.502f});
        return;
    case ItemStyle::kFlashlight:
        addFlashlight(mesh, t, tool);
        if (flame) *flame = t.point(kLampLens);
        return;
    case ItemStyle::kTorch:
        addTorch(mesh, t, tool);
        if (flame) *flame = t.point(kTorchFlame);
        return;
    default: addAxe(mesh, t, tool); return;
    }
}

// ---------------------------------------------------------------------------
// Body shapes (cross-sections in the respective joint system)
// ---------------------------------------------------------------------------
constexpr float kHipHeight = 0.93f;  // center of the pelvis above the ground
constexpr float kThighLength = 0.42f;
constexpr float kShinLength = 0.40f;
constexpr float kUpperArmLength = 0.28f;
constexpr float kForearmLength = 0.255f;

constexpr Ring kPelvis[] = {
    {-0.125f, 0.0f, 0.0f},          {-0.118f, 0.045f, 0.045f},      {-0.095f, 0.115f, 0.085f},
    {-0.04f, 0.16f, 0.102f, 0, 0.005f}, {0.04f, 0.162f, 0.102f}, {0.12f, 0.148f, 0.095f, 0, -0.005f},
    {0.17f, 0.14f, 0.09f, 0, -0.005f},
};
// Chest, origin 0.12 m above the pelvis
constexpr Ring kTorso[] = {
    {-0.03f, 0.142f, 0.092f, 0, -0.005f}, {0.05f, 0.148f, 0.097f, 0, -0.008f}, {0.15f, 0.163f, 0.106f, 0, -0.014f},
    {0.25f, 0.178f, 0.112f, 0, -0.018f},  {0.33f, 0.19f, 0.108f, 0, -0.014f},  {0.40f, 0.192f, 0.094f, 0, -0.004f},
    {0.445f, 0.15f, 0.072f},               {0.47f, 0.07f, 0.052f, 0, 0.005f},   {0.475f, 0.0f, 0.0f, 0, 0.005f},
};
constexpr Ring kNeck[] = {{0.42f, 0.06f, 0.058f, 0, 0.008f}, {0.48f, 0.054f, 0.055f, 0, 0.01f}, {0.54f, 0.05f, 0.052f, 0, 0.012f}};
// Head, origin below the chin
constexpr Ring kHead[] = {
    {0.000f, 0.000f, 0.000f, 0, -0.030f}, {0.010f, 0.040f, 0.050f, 0, -0.030f}, {0.035f, 0.068f, 0.085f, 0, -0.010f},
    {0.075f, 0.084f, 0.100f, 0, 0.000f},  {0.125f, 0.091f, 0.106f, 0, 0.004f},  {0.175f, 0.093f, 0.108f, 0, 0.008f},
    {0.215f, 0.087f, 0.103f, 0, 0.010f},  {0.250f, 0.068f, 0.084f, 0, 0.012f},  {0.272f, 0.038f, 0.048f, 0, 0.012f},
    {0.282f, 0.000f, 0.000f, 0, 0.012f},
};
constexpr Ring kNose[] = {
    {0.150f, 0.010f, 0.010f, 0, -0.098f}, {0.120f, 0.013f, 0.014f, 0, -0.106f}, {0.098f, 0.018f, 0.016f, 0, -0.112f},
    {0.088f, 0.016f, 0.012f, 0, -0.108f}, {0.084f, 0.0f, 0.0f, 0, -0.104f},
};
// Wider and flatter
constexpr Ring kWideNose[] = {
    {0.150f, 0.012f, 0.010f, 0, -0.097f}, {0.122f, 0.018f, 0.013f, 0, -0.103f}, {0.100f, 0.027f, 0.016f, 0, -0.108f},
    {0.088f, 0.024f, 0.012f, 0, -0.104f}, {0.083f, 0.0f, 0.0f, 0, -0.100f},
};
constexpr Ring kUpperArm[] = {
    {0.035f, 0.0f, 0.0f},      {0.03f, 0.04f, 0.044f},   {0.0f, 0.056f, 0.058f},  {-0.05f, 0.055f, 0.057f},
    {-0.14f, 0.047f, 0.05f},   {-0.24f, 0.041f, 0.043f}, {-0.29f, 0.04f, 0.042f}, {-0.30f, 0.0f, 0.0f},
};
constexpr Ring kForearm[] = {
    {0.03f, 0.0f, 0.0f},  {0.02f, 0.04f, 0.042f}, {-0.05f, 0.043f, 0.045f, 0, 0.004f}, {-0.13f, 0.037f, 0.038f},
    {-0.22f, 0.028f, 0.026f}, {-0.255f, 0.027f, 0.024f}, {-0.265f, 0.0f, 0.0f},
};
// Hand: palm towards the body (x = thickness, z = width)
constexpr Ring kHand[] = {
    {0.01f, 0.022f, 0.03f},  {-0.02f, 0.024f, 0.042f, 0, -0.004f}, {-0.07f, 0.022f, 0.046f, 0, -0.006f},
    {-0.11f, 0.018f, 0.042f, 0, -0.006f}, {-0.15f, 0.013f, 0.03f, 0, -0.004f}, {-0.165f, 0.0f, 0.0f, 0, -0.002f},
};
constexpr Ring kThigh[] = {
    {0.08f, 0.0f, 0.0f}, {0.07f, 0.075f, 0.08f}, {0.0f, 0.09f, 0.092f}, {-0.10f, 0.082f, 0.086f, 0, -0.005f},
    {-0.24f, 0.068f, 0.072f, 0, -0.004f}, {-0.36f, 0.055f, 0.058f}, {-0.42f, 0.05f, 0.052f}, {-0.44f, 0.0f, 0.0f},
};
constexpr Ring kShin[] = {
    {0.04f, 0.0f, 0.0f}, {0.03f, 0.05f, 0.052f}, {-0.04f, 0.05f, 0.055f, 0, 0.006f}, {-0.12f, 0.052f, 0.058f, 0, 0.012f},
    {-0.24f, 0.04f, 0.044f, 0, 0.006f}, {-0.36f, 0.031f, 0.033f}, {-0.40f, 0.032f, 0.034f}, {-0.41f, 0.0f, 0.0f},
};
// Foot: y points forwards, z up (origin at the ankle)
constexpr Ring kFoot[] = {
    {-0.075f, 0.0f, 0.0f, 0, -0.02f},   {-0.07f, 0.03f, 0.03f, 0, -0.025f}, {-0.045f, 0.04f, 0.042f, 0, -0.015f},
    {0.0f, 0.044f, 0.045f, 0, -0.01f},  {0.06f, 0.046f, 0.032f, 0, -0.022f}, {0.12f, 0.044f, 0.024f, 0, -0.03f},
    {0.165f, 0.032f, 0.018f, 0, -0.035f}, {0.18f, 0.0f, 0.0f, 0, -0.037f},
};


// Front surface of the chest (for the necklace)
Vec3 torsoSurfaceFront(float y, float x, float lift) {
    Ring r = ringAt(kTorso, y);
    float u = std::clamp(x / std::max(r.rx, 1e-3f), -0.98f, 0.98f);
    return {x, y, r.cz - (r.rz + lift) * std::sqrt(1.0f - u * u)};
}

// ---------------------------------------------------------------------------
// Building blocks of the head (in its system: origin below the chin, eyes at 0.135 m)
// ---------------------------------------------------------------------------
// Eyebrow and ear of one half of the face (sign: -1 left, +1 right)
void addFaceSides(MeshData& mesh, const Xform& head, const FigureShape& look, float sign, const Vec3& skin, const Vec3& hair) {
    const float x = 0.036f * sign;
    switch (look.brows) {
    case FigureBrows::None: break;
    case FigureBrows::Straight:
        addBox(mesh, head, {x - 0.022f, 0.156f, -0.104f}, {x + 0.022f, 0.164f, -0.094f}, hair);
        break;
    case FigureBrows::Fine: { // rising towards the outside
        const Xform brow = head.child({x, 0.16f, -0.099f}, rotZ(0.2f * sign));
        addBox(mesh, brow, {-0.021f, -0.0025f, -0.004f}, {0.021f, 0.0025f, 0.004f}, hair);
        break;
    }
    case FigureBrows::Heavy: { // a brow ridge, lower on the inside (grim look), short, dense brows on it
        const Xform brow = head.child({x, 0.155f, -0.097f}, rotZ(0.3f * sign));
        addEllipsoid(mesh, brow, {0, 0, 0}, {0.03f, 0.011f, 0.014f}, skin, 10, 5);
        addBox(mesh, brow, {-0.024f, 0.006f, -0.012f}, {0.024f, 0.012f, -0.002f}, hair);
        break;
    }
    case FigureBrows::Ridge: { // short and strong, a bit higher on the outside (alert, open look), no hair
        const Xform brow = head.child({x, 0.158f, -0.095f}, rotZ(0.1f * sign));
        addEllipsoid(mesh, brow, {0, 0, 0}, {0.022f, 0.007f, 0.011f}, paint(look.hornColor, kSkin), 8, 4);
        break;
    }
    }
    const Mat3 size = scaled({look.earSize, look.earSize, look.earSize}); // (about the place where the ear grows)
    switch (look.ears) {
    case FigureEars::None: break;
    case FigureEars::Round:
        addEllipsoid(mesh, head.child({0.091f * sign, 0.125f, 0.008f}, size), {0, 0, 0}, {0.012f, 0.028f, 0.02f}, skin, 8, 4);
        break;
    case FigureEars::Long: { // long and flat with a tip: slanting outwards, up and back
        const Xform ear = head.child({0.088f * sign, 0.118f, 0.014f}, rotZ(-0.6f * sign) * rotX(0.5f) * size);
        constexpr Ring kLongEar[] = {{-0.022f, 0.0f, 0.0f},    {-0.012f, 0.008f, 0.02f}, {0.02f, 0.009f, 0.024f},
                                     {0.06f, 0.006f, 0.014f},  {0.088f, 0.003f, 0.005f}, {0.096f, 0.0f, 0.0f}};
        addLoft(mesh, ear, kLongEar, skin, 8);
        break;
    }
    case FigureEars::Pointed: { // small with a tip, sticking out far
        const Xform ear = head.child({0.09f * sign, 0.12f, 0.01f}, rotZ(-1.0f * sign) * rotX(0.35f) * size);
        constexpr Ring kPointedEar[] = {{-0.018f, 0.0f, 0.0f}, {-0.008f, 0.01f, 0.022f}, {0.02f, 0.009f, 0.02f},
                                        {0.045f, 0.004f, 0.007f}, {0.052f, 0.0f, 0.0f}};
        addLoft(mesh, ear, kPointedEar, skin, 8);
        break;
    }
    case FigureEars::Flat: { // round, sticking out sideways like small bracket fungi (from under a hood too)
        const Xform ear = head.child({0.094f * sign, 0.12f, 0.012f}, rotZ(-1.25f * sign) * size);
        addEllipsoid(mesh, ear, {0, 0.012f, 0}, {0.026f, 0.016f, 0.02f}, skin, 10, 5);
        break;
    }
    }
}

// What sits on the head: of an item, or of the figure itself (FigureHeadgear)
struct Headwear {
    int      style; // ItemStyle: kCap, kHat, otherwise a helmet
    uint32_t color, accent;
    Material material;
    bool     own = false; // of the figure itself: a helmet that fits closely, not the heavy one of an item
};

void addHeadwear(MeshData& mesh, const Xform& head, const Headwear& wear) {
    const Vec3 c = paint(wear.color, wear.material);
    const Vec3 accent = paint(wear.accent, wear.material == kMetal ? kMetal : kCloth);
    if (wear.style == ItemStyle::kCap) {
        const Xform capFrame = head.child({0, 0.16f, 0.008f}, rotX(0.25f));
        addEllipsoid(mesh, capFrame, {0, 0, 0}, {0.106f, 0.142f, 0.122f}, c, 18, 7, 0.05f);
        const Xform visor = head.child({0, 0.2f, -0.12f}, rotX(-0.25f));
        addEllipsoid(mesh, visor, {0, 0, -0.03f}, {0.085f, 0.01f, 0.06f}, paint(wear.accent, kLeather), 14, 4);
    } else if (wear.style == ItemStyle::kHat) {
        addEllipsoid(mesh, head, {0, 0.215f, 0.01f}, {0.27f, 0.012f, 0.28f}, c, 24, 4); // brim
        const Ring crown[] = {{0.21f, 0.108f, 0.118f, 0, 0.01f}, {0.30f, 0.102f, 0.11f, 0, 0.014f},
                              {0.335f, 0.088f, 0.095f, 0, 0.016f}, {0.345f, 0.0f, 0.0f, 0, 0.016f}};
        addLoft(mesh, head, crown, c, 18);
        const Ring band[] = {{0.222f, 0.111f, 0.121f, 0, 0.01f}, {0.252f, 0.109f, 0.118f, 0, 0.011f}};
        addLoft(mesh, head, band, paint(wear.accent, kCloth), 18);
    } else if (wear.own) { // helmet close to the head: cheek guards along the jaw, a narrow nose guard, a band
        const Xform shellFrame = head.child({0, 0.152f, 0.008f}, rotX(0.42f));
        addEllipsoid(mesh, shellFrame, {0, 0, 0}, {0.112f, 0.156f, 0.132f}, c, 20, 9, -0.2f);
        for (int side = -1; side <= 1; side += 2)
            addEllipsoid(mesh, head.child({0.084f * (float)side, 0.1f, -0.022f}, rotX(0.2f) * rotZ(0.14f * (float)side)), {0, 0, 0},
                         {0.014f, 0.062f, 0.036f}, c, 10, 6);
        const Ring band[] = {{-0.036f, 0.1125f, 0.1325f}, {-0.004f, 0.1155f, 0.1355f}};
        addLoft(mesh, shellFrame, band, accent, 20);
        addBox(mesh, head, {-0.008f, 0.108f, -0.134f}, {0.008f, 0.19f, -0.118f}, accent);
        addEllipsoid(mesh, shellFrame, {0, 0.156f, 0}, {0.016f, 0.022f, 0.016f}, accent, 8, 5);
    } else { // helmet with face opening, cheek and nose guard, crest
        const Xform shellFrame = head.child({0, 0.15f, 0.008f}, rotX(0.5f));
        addEllipsoid(mesh, shellFrame, {0, 0, 0}, {0.108f, 0.155f, 0.126f}, c, 20, 9, -0.35f);
        for (int side = -1; side <= 1; side += 2) {
            const Xform cheek = head.child({0.094f * (float)side, 0.1f, -0.03f}, rotY(0.25f * (float)side));
            addBox(mesh, cheek, {-0.008f, -0.05f, -0.045f}, {0.008f, 0.06f, 0.04f}, c);
        }
        addBox(mesh, head, {-0.012f, 0.1f, -0.13f}, {0.012f, 0.205f, -0.112f}, accent);
        addEllipsoid(mesh, shellFrame, {0, 0.15f, 0}, {0.016f, 0.035f, 0.115f}, accent, 10, 5);
    }
}

// Hair and horns; under headwear only what would peek out from below
void addHair(MeshData& mesh, const Xform& head, const FigureShape& look, const Headwear* wear, const Vec3& hair) {
    const bool helmet = wear && wear->style != ItemStyle::kCap && wear->style != ItemStyle::kHat;
    switch (look.hair) {
    case FigureHair::None: break;
    case FigureHair::Short:
    case FigureHair::Thin:
    case FigureHair::Ponytail:
    case FigureHair::Long: {
        // Cap over the back of the head, at the front up to the hairline (tilted); long hair has a lower hairline.
        // The cap of thin hair is as large as the head: the skin shows through at the crown and the forehead. Under
        // a cap or hat all short hair is that flat, otherwise it would poke through
        const bool longHair = look.hair == FigureHair::Long, thin = look.hair == FigureHair::Thin || wear;
        if (!helmet) {
            const Xform cap = longHair ? head.child({0, 0.15f, 0.01f}, rotX(0.22f))
                              : thin   ? head.child({0, 0.15f, 0.01f}, rotX(0.45f))
                                       : head.child({0, 0.152f, 0.008f}, rotX(0.42f));
            const Vec3 radii = longHair ? Vec3{0.104f, 0.146f, 0.122f}
                               : thin   ? Vec3{0.099f, 0.142f, 0.118f}
                                        : Vec3{0.107f, 0.149f, 0.127f};
            addEllipsoid(mesh, cap, {0, 0, 0}, radii, hair, 18, 8, -0.08f);
        }
        if (longHair) {
            // Over the back, also peeks out from under helmet and hat
            constexpr Ring kLongHair[] = {{0.21f, 0.0f, 0.0f, 0, 0.06f},       {0.2f, 0.07f, 0.04f, 0, 0.065f},
                                          {0.1f, 0.096f, 0.058f, 0, 0.072f},   {0.0f, 0.09f, 0.052f, 0, 0.082f},
                                          {-0.1f, 0.078f, 0.038f, 0, 0.092f},  {-0.17f, 0.058f, 0.022f, 0, 0.096f},
                                          {-0.19f, 0.0f, 0.0f, 0, 0.096f}};
            addLoft(mesh, head, kLongHair, hair, 14);
        } else if (look.hair == FigureHair::Ponytail && !helmet) {
            // Tied together at the back of the head (a ring in the color of the shoes would be lost at this size), it
            // swings out and falls between the shoulders
            constexpr Ring kTie[] = {{0.205f, 0.0f, 0.0f, 0, 0.115f}, {0.2f, 0.024f, 0.02f, 0, 0.122f},
                                     {0.175f, 0.03f, 0.027f, 0, 0.143f}, {0.12f, 0.034f, 0.03f, 0, 0.156f},
                                     {0.03f, 0.031f, 0.026f, 0, 0.154f}, {-0.05f, 0.02f, 0.017f, 0, 0.144f},
                                     {-0.095f, 0.0f, 0.0f, 0, 0.138f}};
            addLoft(mesh, head, kTie, hair, 10);
        }
        break;
    }
    case FigureHair::Crest: {
        if (wear) break; // crest and braid would poke through cap, hat and helmet
        // From the forehead to the neck, sides bald
        const Xform crest = head.child({0, 0.15f, 0.012f}, rotX(0.15f));
        addEllipsoid(mesh, crest, {0, 0.112f, 0}, {0.02f, 0.05f, 0.118f}, hair, 10, 6);
        // short braid at the back of the head
        constexpr Ring kTail[] = {{0.17f, 0.0f, 0.0f, 0, 0.1f},          {0.16f, 0.022f, 0.022f, 0, 0.108f},
                                  {0.1f, 0.018f, 0.016f, 0, 0.12f},       {0.03f, 0.012f, 0.01f, 0, 0.124f},
                                  {0.0f, 0.0f, 0.0f, 0, 0.122f}};
        addLoft(mesh, head, kTail, hair, 8);
        break;
    }
    case FigureHair::Hood: {
        if (wear) break; // cap, hat and helmet sit directly on the head
        // Encloses forehead, crown, sides down to below the ears and the back of the head, the face stays free (tilted
        // strongly backwards: at the front it ends above the brows, at the back it reaches the neck); at the back it
        // falls down as a soft tip
        const Xform hood = head.child({0, 0.16f, 0.03f}, rotX(0.75f));
        addEllipsoid(mesh, hood, {0, 0, 0}, {0.118f, 0.168f, 0.148f}, hair, 20, 9, -0.55f);
        constexpr Ring kHoodTail[] = {{0.17f, 0.0f, 0.0f, 0, 0.085f},     {0.15f, 0.06f, 0.035f, 0, 0.098f},
                                      {0.07f, 0.055f, 0.03f, 0, 0.112f},   {-0.01f, 0.038f, 0.022f, 0, 0.122f},
                                      {-0.05f, 0.0f, 0.0f, 0, 0.126f}};
        addLoft(mesh, head, kHoodTail, hair, 12);
        break;
    }
    }
    if (wear || look.horns == FigureHorns::None) return;
    const Vec3 horn = paint(look.hornColor, kLeather);
    for (int side = -1; side <= 1; side += 2) {
        const float sign = (float)side;
        if (look.horns == FigureHorns::Twigs) { // two branching twigs, slanting backwards and outwards
            constexpr Ring kBranch[] = {{-0.01f, 0.0f, 0.0f}, {0.0f, 0.011f, 0.011f}, {0.06f, 0.008f, 0.008f},
                                        {0.11f, 0.005f, 0.005f}, {0.125f, 0.0f, 0.0f}};
            constexpr Ring kSprig[] = {{-0.005f, 0.0f, 0.0f}, {0.0f, 0.005f, 0.005f}, {0.045f, 0.0035f, 0.0035f},
                                       {0.055f, 0.0f, 0.0f}};
            const Xform branch = head.child({0.05f * sign, 0.255f, 0.02f}, rotZ(-0.45f * sign) * rotX(0.35f));
            addLoft(mesh, branch, kBranch, horn, 6);
            addLoft(mesh, branch.child({0, 0.055f, 0}, rotZ(0.7f * sign) * rotX(-0.3f)), kSprig, horn, 6);
            addLoft(mesh, branch.child({0, 0.085f, 0}, rotZ(-0.6f * sign) * rotX(0.4f)), kSprig, horn, 6);
        } else { // from the temples outwards, then curved up and forwards to a point
            constexpr Ring kHorn[] = {{-0.02f, 0.0f, 0.0f},                {-0.01f, 0.02f, 0.02f},
                                      {0.025f, 0.018f, 0.018f, 0, 0.0f},    {0.06f, 0.0145f, 0.0145f, 0, -0.012f},
                                      {0.095f, 0.0095f, 0.0095f, 0, -0.034f}, {0.12f, 0.004f, 0.004f, 0, -0.056f},
                                      {0.128f, 0.0f, 0.0f, 0, -0.064f}};
            addLoft(mesh, head.child({0.066f * sign, 0.215f, -0.012f}, rotZ(-0.75f * sign)), kHorn, horn, 8);
        }
    }
}

// Beard around the jaw, open at the lips (the mouth lies in front of it)
void addBeard(MeshData& mesh, const Xform& head, const FigureShape& look, const Vec3& hair) {
    if (look.beard == FigureBeard::None) return;
    // Over chin and jaw up to the ears: the cross-sections of the head (kHead), a little larger and leaning forwards
    constexpr Ring kJaw[] = {{-0.016f, 0.0f, 0.0f, 0, -0.045f},  {-0.01f, 0.036f, 0.04f, 0, -0.045f},
                             {0.012f, 0.06f, 0.068f, 0, -0.033f}, {0.038f, 0.076f, 0.09f, 0, -0.0145f},
                             {0.052f, 0.081f, 0.0935f, 0, -0.0075f}};
    addLoft(mesh, head, kJaw, hair, 18);
    // Sideburns up to the ears, a moustache above the lips
    for (int side = -1; side <= 1; side += 2) {
        const float sign = (float)side;
        addEllipsoid(mesh, head.child({0.079f * sign, 0.077f, -0.018f}, rotX(0.25f)), {0, 0, 0}, {0.013f, 0.042f, 0.03f}, hair, 8, 5);
        addEllipsoid(mesh, head.child({0.0145f * sign, 0.0755f, -0.1005f}, rotZ(-0.32f * sign)), {0, 0, 0}, {0.0185f, 0.0055f, 0.007f},
                     hair, 8, 4);
    }
    if (look.beard == FigureBeard::Long) { // falls onto the chest and ends in a tip
        constexpr Ring kLongBeard[] = {{0.03f, 0.0f, 0.0f, 0, -0.07f},     {0.02f, 0.05f, 0.03f, 0, -0.077f},
                                       {-0.03f, 0.056f, 0.03f, 0, -0.092f}, {-0.09f, 0.048f, 0.026f, 0, -0.104f},
                                       {-0.15f, 0.03f, 0.02f, 0, -0.114f},  {-0.195f, 0.0f, 0.0f, 0, -0.12f}};
        addLoft(mesh, head, kLongBeard, hair, 12);
    }
}

// ---------------------------------------------------------------------------
// Pose from the animation
// ---------------------------------------------------------------------------
struct LegPose {
    float thigh, knee, foot, spread;
};
struct ArmPose {
    float swing, roll, elbow;
};
struct BodyPose {
    float   bob, pelvisTwist, pelvisRoll, lean, chestTwist, breath, neckPitch, headPitch;
    LegPose legs[2];  // 0 = left, 1 = right
    ArmPose arms[2];
    float   axeTurn, axeTilt; // axe in the right hand: rotation about the handle, tilt forwards
    float   torchTilt;        // torch: tilt in the hand (radians about x; -π/2 = upright with a horizontal forearm)
};

float mix(float a, float b, float t) { return a + (b - a) * t; }
ArmPose mix(const ArmPose& a, const ArmPose& b, float t) {
    return {mix(a.swing, b.swing, t), mix(a.roll, b.roll, t), mix(a.elbow, b.elbow, t)};
}

// Axe blow: wind up (right arm high over the shoulder, upper body turned to the right), then pull through diagonally
// forwards and down. weight = how strongly the blow pose applies, strike = 0 wound up .. 1 hits (there the axe is
// exactly at kChopImpact). After melee guides (anticipation, impact, follow-through): first a bit further back
// (tension), then accelerating until the impact – do not slow down before it, otherwise no impact is visible.
// Afterwards the axe briefly bounces back on a hit (connected; the game also holds it for a moment, hitstop), into
// empty air it swings on through.
struct ChopPhase {
    float weight, strike;
};
ChopPhase chopPhase(float t, bool connected) {
    if (t < 0) return {0, 0};
    constexpr float kStrikeTime = 0.13f; // s from wind-up to impact
    constexpr float kCoil = 0.15f;       // this far back beyond the wound-up pose
    const float weight = smoothstep(0.0f, 0.12f, t) * (1.0f - smoothstep(kChopInterval - 0.24f, kChopInterval, t));
    const float start = kChopImpact - kStrikeTime;
    float strike;
    if (t < start) {
        strike = -kCoil * smoothstep(0.04f, start, t);
    } else if (t < kChopImpact) {
        const float x = (t - start) / kStrikeTime;
        strike = -kCoil + (1.0f + kCoil) * x * x; // accelerating
    } else {
        const float after = t - kChopImpact;
        strike = connected ? 1.0f - 0.08f * std::sin(kPi * std::min(after / 0.16f, 1.0f)) // bounce off
                           : 1.0f + 0.3f * smoothstep(0.0f, 0.12f, after);                 // swing through
    }
    return {weight, strike};
}

// At the wheel of a kart: leaning back into the seat, thighs nearly level and the shins down to the pedals (knees a
// little apart around the steering column), both hands forwards on the wheel – turning it raises one and lowers the
// other
BodyPose seatedPose(const PlayerPose& pose) {
    BodyPose b{};
    b.lean = 0.26f;                 // back (positive = backwards)
    b.neckPitch = -0.2f;            // the head upright again, looking ahead
    b.headPitch = -0.05f;
    b.breath = std::sin(pose.animation.time * 1.7f) * 0.5f;
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.0f : 1.0f; // 0 = left
        LegPose& leg = b.legs[side];
        leg.thigh = 1.42f;
        leg.knee = 0.45f;
        leg.foot = -0.35f;
        leg.spread = 0.12f;
        ArmPose& arm = b.arms[side];
        const float turn = -sign * 0.3f * pose.steer; // to the right: the left hand rises
        arm.swing = 0.82f + turn;
        arm.roll = -sign * 0.05f;
        arm.elbow = 0.45f - turn * 0.5f;
    }
    b.axeTilt = 0.75f;
    return b;
}

BodyPose solvePose(const PlayerPose& pose) {
    if (pose.seated) return seatedPose(pose);
    const PlayerAnimation& a = pose.animation;
    const float m = pose.rig >= 0 ? a.motion.move * (1 - a.motion.air) : a.move * (1 - a.air);
    const float r = pose.rig >= 0 ? 0.44f * a.motion.jog + 0.56f * a.motion.sprint : a.run;
    const float p = pose.rig >= 0 ? -a.motion.phase : a.phase;
    BodyPose b{};

    // Pelvis: when walking highest point during the swing, when running lowest
    b.bob = m * (0.012f + 0.03f * r) * std::cos(2.0f * p) * (1.0f - 2.0f * r) - 0.025f * m * r - 0.04f * a.air;
    b.pelvisTwist = 0.11f * std::sin(p) * m;
    b.pelvisRoll = 0.035f * std::cos(p) * m * (1.0f - r);
    b.lean = -(0.04f * m + 0.16f * r * m) + 0.06f * a.air;
    b.chestTwist = -0.2f * std::sin(p) * m;
    b.breath = std::sin(a.time * 1.7f) * (1.0f - m);
    b.neckPitch = pose.pitch * 0.3f - b.lean * 0.6f;
    b.headPitch = pose.pitch * 0.5f;

    for (int side = 0; side < 2; ++side) {
        const float legPhase = p + (side == 1 ? kPi : 0.0f);
        LegPose& leg = b.legs[side];
        leg.thigh = std::sin(legPhase) * (0.42f + 0.3f * r) * m;
        float lift = std::max(0.0f, std::cos(legPhase + 0.3f));
        leg.knee = m * (0.1f + (0.8f + 0.6f * r) * lift * lift);
        // in the air: one leg pulled up in front, the other hangs loosely
        leg.thigh += (side == 0 ? 0.75f : 0.2f) * a.air - leg.thigh * a.air;
        leg.knee += (side == 0 ? 1.2f : 0.55f) * a.air - leg.knee * a.air;
        leg.foot = std::clamp(-(leg.thigh - leg.knee) * 0.8f - 0.25f * lift * m, -0.6f, 0.6f);
        leg.spread = 0.03f;

        // Arms opposite to the legs
        const float armPhase = p + (side == 0 ? kPi : 0.0f);
        ArmPose& arm = b.arms[side];
        const float sign = side == 0 ? -1.0f : 1.0f;
        arm.swing = std::sin(armPhase) * (0.35f + 0.45f * r) * m + std::sin(a.time * 1.1f + (float)side) * 0.015f * (1 - m);
        arm.roll = sign * (0.07f + 0.05f * r + 0.004f * b.breath);
        arm.elbow = 0.15f + 0.12f * m + 1.0f * r * m + std::max(0.0f, arm.swing) * 0.6f;
        arm.swing += (0.45f - arm.swing) * a.air;
        arm.roll += (sign * 0.55f - arm.roll) * a.air;
        arm.elbow += (0.5f - arm.elbow) * a.air;
    }

    // Axe: hangs in the right hand, edge forwards; during the blow it turns into the hit direction
    b.axeTurn = 0;
    b.axeTilt = 0.75f; // slanted forwards, otherwise the head drags on the ground
    // Torch: forearm bent forwards, the flame in front of the shoulder above head height of the arm; when walking it
    // sways only a little (it is carried calmly)
    // Guns and the flashlight the same way, pointing straight along the forearm
    const ItemDef* held = findItem(pose.equipment[kSlotTool]);
    const bool forward = held && heldForward(*held), aiming = held && aimed(*held);
    b.torchTilt = aiming ? -kPi * 0.5f : -kPi * 0.5f - 0.25f;
    if (forward) {
        b.arms[1].swing = 0.3f + 0.25f * (b.arms[1].swing - 0.3f) * (1.0f - a.air);
        b.arms[1].elbow = 1.3f;
        b.arms[1].roll = 0.12f;
    }
    const ChopPhase c = chopPhase(a.chop, a.chopConnected);
    if (c.weight > 0 && aiming) { // a shot (or a blow with a gun): only a kick back of the forearm
        const float kick = c.weight * std::sin(kPi * c.strike);
        b.arms[1].elbow -= 0.35f * kick;
        b.torchTilt -= 0.25f * kick;
    } else if (c.weight > 0) {
        const float w = c.weight, s = c.strike;
        b.arms[1] = mix(b.arms[1], mix(ArmPose{2.75f, 0.42f, 1.15f}, ArmPose{1.25f, -0.32f, 0.12f}, s), w);
        b.arms[0] = mix(b.arms[0], ArmPose{mix(0.5f, 0.75f, s), -0.22f, 1.0f}, w);
        b.chestTwist = mix(b.chestTwist, mix(-0.45f, 0.4f, s), w);
        b.pelvisTwist = mix(b.pelvisTwist, mix(-0.12f, 0.12f, s), w);
        b.lean = mix(b.lean, mix(0.06f, -0.32f, s), w);
        b.bob = mix(b.bob, -0.05f * s, w);
        b.neckPitch = mix(b.neckPitch, mix(-0.05f, 0.25f, s), w);
        b.axeTurn = mix(0.0f, mix(1.25f, 1.0f, s), w);
        b.axeTilt = mix(0.75f, mix(0.6f, 0.15f, s), w);
        b.torchTilt = mix(b.torchTilt, mix(-kPi + 0.6f, -kPi + 0.15f, s), w); // swung like a club
    }

    // Hit: upper body and head flinch back briefly and turn away slightly (curve 0 -> 1 -> 0)
    if (a.hurt >= 0) {
        const float k = std::sin(kPi * std::clamp(a.hurt / kHurtSeconds, 0.0f, 1.0f));
        b.lean += 0.2f * k;
        b.neckPitch -= 0.25f * k;
        b.chestTwist += 0.15f * k;
        b.arms[0].roll -= 0.25f * k;
    }

    if (pose.stoop > 0) {
        b.lean -= 0.45f * pose.stoop;
        b.neckPitch += 0.3f * pose.stoop; // the head stays up
        for (ArmPose& arm : b.arms) {
            arm.swing += 0.55f * pose.stoop;
            arm.elbow += 0.2f * pose.stoop;
        }
    }
    if (const float w = pose.strikeWeight; w > 0) { // a blow with the bare arms, the right one leads
        b.arms[1] = mix(b.arms[1], ArmPose{pose.strikeArm, 0.2f, 0.45f}, w);
        b.arms[0] = mix(b.arms[0], ArmPose{pose.strikeArm * 0.6f, -0.2f, 0.7f}, w);
        b.lean += pose.strikeLean * w;
        b.neckPitch -= 0.7f * pose.strikeLean * w;
    }

    // Crouching (side view): knees bent, the pelvis as low as the bent legs bring it, the upper body forwards and the
    // head up again
    if (a.crouch > 0.001f) {
        constexpr float kThigh = 1.2f, kKnee = 2.1f; // radians from hanging straight down
        const float c = a.crouch;
        for (LegPose& leg : b.legs) {
            leg.thigh = mix(leg.thigh, kThigh, c);
            leg.knee = mix(leg.knee, kKnee, c);
            leg.foot = mix(leg.foot, kKnee - kThigh, c);
        }
        const float drop = kThighLength + kShinLength - kThighLength * std::cos(kThigh) - kShinLength * std::cos(kThigh - kKnee);
        b.bob -= drop * c;
        b.lean -= 0.35f * c;
        b.neckPitch += 0.3f * c;
    }
    return b;
}

const ItemDef* worn(const PlayerPose& pose, int slot) { return findItem(pose.equipment[(size_t)slot]); }

} // namespace

// ---------------------------------------------------------------------------
// Animation
// ---------------------------------------------------------------------------
void PlayerAnimation::update(const PlayerState& state, float frameTime, bool articulated,
                             const HumanoidMotion::Ground& ground) {
    const float dt = std::clamp(frameTime, 0.0f, 0.1f);
    const float speed = state.horizontalSpeed();
    const float k = 1.0f - std::exp(-10.0f * dt);

    move += (std::clamp(speed / 2.5f, 0.0f, 1.0f) - move) * k;
    run += (std::clamp((speed - 5.5f) / 3.0f, 0.0f, 1.0f) - run) * k;
    air += ((state.onGround ? 0.0f : 1.0f) - air) * (1.0f - std::exp(-12.0f * dt));
    time = std::fmod(time + dt, 1000.0f);
    if (chop >= 0 && (chop += dt * chopSpeed) >= kChopInterval) chop = -1;
    if (hurt >= 0 && (hurt += dt) >= kHurtSeconds) hurt = -1;
    crouch += (((state.sideFlags & kSideCrouched) ? 1.0f : 0.0f) - crouch) * (1.0f - std::exp(-16.0f * dt));

    if (articulated) motion.update(state, dt, crouch, ground);
    else motion = {}; // no stale contacts when switching back from a different figure

    // The step length grows with the speed; walking backwards plays the cycle backwards
    if (state.onGround) {
        const float cycle = 2.3f + 1.0f * run; // meters per two steps
        const float direction = state.velForward < -0.3f && -state.velForward > std::abs(state.velRight) ? -1.0f : 1.0f;
        phase = std::remainder(phase + direction * speed * dt / cycle * 2.0f * kPi, 2.0f * kPi);
    }
}

// ---------------------------------------------------------------------------
// Figure
// ---------------------------------------------------------------------------
int PlayerRigs::forPlayer(const PlayerState& state) const {
    return isVehicleFigure(state.figure) || state.figure == kFigureSprout ? -1 : find(state.pick);
}

// Bind rigid parts by name, independently of node/material order. All parts share the
// source texture references. Reject partial rigs so a broken file never draws half a body.
int appendPlayerRig(std::vector<ModelData>& models, size_t source) {
    static constexpr std::array<std::string_view, kPlayerJoints> names{
        "Pelvis", "Chest", "Head", "UpperArm.L", "Forearm.L", "Hand.L", "Thigh.L", "Shin.L", "Foot.L",
        "UpperArm.R", "Forearm.R", "Hand.R", "Thigh.R", "Shin.R", "Foot.R"};
    if (source >= models.size()) return -1;
    const ModelData& mesh = models[source];
    std::array<ModelData, kPlayerJoints> bones;
    for (const auto& node : mesh.nodes) {
        const auto it = std::ranges::find(names, node.name);
        if (it == names.end() || node.indices == 0) continue;
        auto& dst = bones[(size_t)(it - names.begin())];
        dst.appendNode(mesh, node, node.pivot);
    }
    for (const auto& bone : bones)
        if (bone.empty()) return -1;
    const int first = (int)ModelId::Count + (int)models.size();
    for (auto& bone : bones) models.push_back(std::move(bone));
    return first;
}

namespace {
void placeJoint(std::vector<ModelInstance>& parts, int index, const Xform& frame) {
    parts.push_back({.model = (ModelId)index, .position = frame.o, .turn = quatOf(frame.r)});
}

// Solve a two-link chain in the plane of the target and the preferred bend direction.
// Return the reachable end point too, so no gaps open at full extension.
struct Limb { Vec3 joint, end; };
Limb bend(Vec3 start, Vec3 target, Vec3 pole, float upper, float lower) {
    const Vec3 delta = target - start;
    const float d = std::clamp(length(delta), std::abs(upper - lower) + 0.001f, upper + lower - 0.001f);
    const Vec3 axis = normalize(delta);
    const float along = (upper * upper - lower * lower + d * d) / (2 * d);
    const Vec3 outward = normalize(pole - axis * dot(axis, pole));
    return {start + axis * along + outward * std::sqrt(std::max(0.0f, upper * upper - along * along)), start + axis * d};
}

constexpr Vec3 kGripWrist[2]{{-0.049f, -0.028f, 0.026f}, {0.004f, 0, 0.085f}};

// Centre of a two-handed grip. Pull it towards the shoulders if either wrist
// would be out of reach, so both hands stay attached even at steep aim angles.
Xform gripPose(const Xform& body, const Xform& chest, float pitch, const HumanoidMotion& m) {
    const Mat3 sight = body.r * rotX(pitch + 0.235f * m.recoil);
    // Most of the muzzle rise happens at the wrist, not the shoulder.
    const Vec3 reachAxis = (body.r * rotX(pitch + 0.063f * m.recoil)).z;
    const Vec3 origin = chest.point({0.048f, 0.374f - 0.035f * (1 - m.aim) + 0.014f * m.recoil, 0});
    float reach = 0.495f - 0.059f * m.recoil - 0.018f * m.landing;
    for (int i = 0; i < 2; ++i) {
        const Vec3 shoulder = chest.point({i ? 0.185f : -0.185f, 0.405f, 0});
        const Vec3 wrist = origin + sight * kGripWrist[i] - shoulder;
        constexpr float radius = kUpperArmLength + kForearmLength - 0.012f;
        const float along = dot(wrist, reachAxis);
        reach = std::min(reach, along + std::sqrt(std::max(0.0f, radius * radius - dot(wrist, wrist) + along * along)));
    }
    return {sight, origin - reachAxis * reach};
}

void drawRig(MeshData& mesh, const PlayerPose& pose, BodyPose b, const Xform& body,
             std::vector<ModelInstance>& parts, Vec3* flame, Vec3* muzzle) {
    const auto& a = pose.animation;
    const auto& m = a.motion;
    const ItemDef* tool = worn(pose, kSlotTool);
    const bool aim = tool && aimed(*tool) && !pose.lying;
    const float gait = m.move * (1 - m.air) * (1 - 0.45f * a.crouch);
    const float pass = std::cos(m.phase);
    const float swing = -std::sin(m.phase) * gait;
    const float load = std::cos(2 * m.phase) * gait;
    const float strafe = m.lateral * gait;
    const float breathe = b.breath * (1 - m.air);
    const float raised = tool && tool->style == ItemStyle::kPistol ? m.ready : 1;
    const float brace = aim ? raised : 0;
    const float shift = -pass * gait * (0.029f - 0.014f * m.jog) + 0.007f * std::sin(a.time * 0.91f) * (1 - gait);
    const float twist = swing * m.forward * (0.12f + 0.07f * m.sprint) + 0.46f * strafe - 0.24f * m.turn;
    const float roll = -0.048f * pass * gait - 0.036f * strafe;
    const Mat3 hips = rotY(twist) * rotZ(roll);
    const float drop = 0.029f + 0.061f * gait + (0.016f + 0.028f * m.jog) * load +
                       0.152f * m.landing + 0.35f * a.crouch + 0.044f * m.air;
    Vec3 centre{shift, kHipHeight - drop, 0.065f * a.crouch + 0.038f * m.landing};
    // Lower the pelvis before solving either leg. A down-step or long stride
    // must not pull the sole of the supporting foot off the ground.
    constexpr float legReach = kThighLength + kShinLength - 0.004f;
    for (int i = 0; i < 2; ++i) {
        const Vec3 hip = centre + hips * Vec3{i ? 0.09f : -0.09f, -0.06f, 0};
        const Vec3 d = hip - m.feet[i].ankle;
        const float available = std::sqrt(std::max(0.0f, legReach * legReach - d.x * d.x - d.z * d.z));
        centre.y -= std::max(0.0f, d.y - available);
    }
    const Xform pelvis = body.child(centre, hips);

    // Counter-rotate the chest and keep the gaze steady. Shoulders lead during
    // a change of heading and absorb part of the kick and the landing.
    const float lean = b.lean + 0.014f * breathe - 0.135f * m.drive * (1 - m.air) - 0.19f * m.landing
                     - 0.17f * m.tuck * m.air - 0.082f * brace + 0.038f * m.recoil + gait * (0.021f - 0.066f * m.forward);
    const float bank = -0.094f * strafe - 0.128f * m.bank - 0.065f * m.turn * gait;
    const float shoulderTurn = b.chestTwist * (1 - 0.74f * brace) + 0.085f * strafe - 0.15f * brace;
    const Xform chest{body.r * rotZ(bank) * rotX(lean) * rotY(shoulderTurn),
                      pelvis.point({0, 0.12f + 0.004f * breathe, 0})};
    const float nod = 0.028f * load - 0.075f * m.landing;
    const Xform neck = chest.child({0, 0.42f, 0.008f}, rotX(b.neckPitch - 0.65f * (lean - b.lean)));
    const Xform head = neck.child({0, 0.095f, 0.004f},
        rotY(-shoulderTurn + 0.032f * std::sin(a.time * 0.9f) * (1 - brace)) * rotZ(-bank * 0.72f) * rotX(b.headPitch + nod));
    placeJoint(parts, pose.rig, pelvis);
    placeJoint(parts, pose.rig + 1, chest);
    placeJoint(parts, pose.rig + 2, head);

    const float pitch = std::clamp(pose.pitch, -1.05f, 1.05f) - 0.32f * (1 - m.aim) * brace;
    const Xform gun = aim ? gripPose(body, chest, pitch, m) : Xform{};
    for (int i = 0; i < 2; ++i) {
        const float side = i ? 1.0f : -1.0f;
        const int base = pose.rig + 3 + 6 * i;
        const auto& arm = b.arms[i];
        Xform upper = chest.child({side * 0.185f, 0.405f, 0}, rotZ(arm.roll + side * 0.09f) * rotX(arm.swing));
        Xform lower = upper.child({0, -kUpperArmLength, 0}, rotX(arm.elbow));
        Xform hand = lower.child({0, -kForearmLength, 0}, rotX(0.08f));
        if (aim) {
            // Let the free arm drive the run when the sidearm is lowered.
            const float pump = swing * side * (i ? 0.13f : 0.25f) * (0.55f + 0.45f * m.forward);
            const Vec3 carry = chest.point({side * (0.31f + 0.065f * m.air + 0.004f * breathe),
                -0.086f + 0.16f * gait + 0.085f * m.air + 0.31f * pump,
                -0.078f - 0.15f * gait - pump - 0.07f * m.air});
            const Vec3 wrist = carry + (gun.point(kGripWrist[i]) - carry) * raised;
            const Limb armIK = bend(upper.o, wrist, body.dir({side * 0.67f, -1, 0.32f}), kUpperArmLength, kForearmLength);
            upper = frameAlong(upper.o, upper.o - armIK.joint, body.r.x);
            lower = frameAlong(armIK.joint, armIK.joint - armIK.end, body.r.x);
            const float carryPitch = 0.26f + 0.66f * gait + pump * 1.25f + 0.2f * m.air;
            hand = {body.r * rotX(mix(carryPitch, kPi * 0.5f + pitch + m.recoil * 0.235f, raised)), armIK.end};
        }
        placeJoint(parts, base, upper);
        placeJoint(parts, base + 1, lower);
        placeJoint(parts, base + 2, hand);
        if (i && tool) {
            const Mat3 hold = heldForward(*tool) ? rotX(b.torchTilt) : rotX(b.axeTilt) * rotY(b.axeTurn) * rotZ(kPi);
            addTool(mesh, aim ? hand.child({-0.004f, -0.085f, 0}, rotX(-kPi * 0.5f))
                              : hand.child({-0.004f, -0.085f, 0}, hold), *tool, flame, &parts, muzzle);
        }

        const auto& foot = m.feet[i];
        const Vec3 hip = pelvis.point({side * 0.09f, -0.06f, 0});
        const Mat3 facing = body.r * rotY(foot.yaw);
        const Limb leg = bend(hip, body.point(foot.ankle), facing * Vec3{side * 0.10f, 0, -1}, kThighLength, kShinLength);
        placeJoint(parts, base + 3, frameAlong(hip, hip - leg.joint, facing.x));
        placeJoint(parts, base + 4, frameAlong(leg.joint, leg.joint - leg.end, facing.x));
        placeJoint(parts, base + 5, {facing * rotX(foot.pitch), leg.end});
    }
}
} // namespace

void appendPlayerModel(MeshData& mesh, const PlayerPose& pose, Vec3* torchFlame, std::vector<ModelInstance>* held,
                       Vec3* muzzle) {
    const FigureShape& look = pose.rig >= 0 ? neutralFigure() : shapeOf(pose);
    BodyPose b = solvePose(pose);
    b.lean -= look.hunch;               // upper body forwards (negative = forwards) ...
    b.neckPitch += look.hunch * 0.8f;   // ... the head rises again, the gaze stays straight ahead
    const ItemDef* head = worn(pose, kSlotHead);
    const ItemDef* necklace = worn(pose, kSlotNecklace);
    const ItemDef* chest = worn(pose, kSlotChest);
    const ItemDef* hands = worn(pose, kSlotHands);
    const ItemDef* legs = worn(pose, kSlotLegs);
    const ItemDef* feet = worn(pose, kSlotFeet);

    const uint32_t skinTone = look.skin.pick(pose.look);
    const uint32_t hairTone = look.hairColor.pick(pose.look * 3u + 1u);
    const Vec3 skin = paint(skinTone, kSkin);
    const Vec3 hair = paint(hairTone, kHair);
    auto itemColor = [](const ItemDef* item, float shade = 1.0f) { return paint(item->color, materialOf(*item), shade); };
    auto itemAccent = [](const ItemDef* item, Material m) { return paint(item->accent, m); };

    // --- Skeleton ---
    // Lying: the whole figure tipped about the feet – rotX(π/2) lays it on its back (face up, head towards +z), rotY(π)
    // turns the head forwards (-z), i.e. in direction yaw; a bit less than flat so the head lies on the pillow
    // (kLyingTilt), and raised by kLyingLift (the back lies on the mattress)
    const Mat3 turn = pose.lying    ? rotY(pose.yaw) * rotY(kPi) * rotX(kPi * 0.5f - kLyingTilt)
                      : pose.seated ? rotY(pose.yaw) * rotX(pose.seatPitch) * rotZ(-pose.seatRoll)
                                    : rotY(pose.yaw) * rotX(-pose.topple);
    // Shorter legs: the pelvis sinks by what thigh and shin are shorter
    const float hipHeight = kHipHeight - (kThighLength + kShinLength) * (1.0f - look.legLength);
    // Seated: feet names the pelvis on the seat, so the body starts that far below it
    const Vec3  origin = pose.seated  ? pose.feet - (turn * scaled(look.body)) * Vec3{0, hipHeight, 0}
                         : pose.lying ? pose.feet + Vec3{0, kLyingLift, 0}
                                      : pose.feet;
    const Vec3  size{look.body.x * pose.stretch.x, look.body.y * pose.stretch.y, look.body.z * pose.stretch.z};
    const Xform body{turn * scaled(size), origin};
    if (pose.rig >= 0 && held && !pose.seated)
        return drawRig(mesh, pose, b, body, *held, torchFlame, muzzle);
    const Xform pelvis = body.child({0, hipHeight + b.bob, 0}, rotY(b.pelvisTwist) * rotZ(b.pelvisRoll));
    const Xform chestFrame = pelvis.child({0, 0.12f, 0}, rotX(b.lean) * rotY(b.chestTwist - b.pelvisTwist * 0.5f));
    const Xform neckFrame = chestFrame.child({0, 0.42f, 0.008f}, rotX(b.neckPitch));
    const Xform headFrame = neckFrame.child({0, 0.095f, 0.004f}, rotX(b.headPitch) * scaled(look.head));

    // --- Torso ---
    // Shirt in the player color, without a chest piece; otherwise the chest piece
    const Vec3 torsoColor = chest ? itemColor(chest) : paint(pose.shirtColor, kCloth);
    std::vector<Ring> torso(std::begin(kTorso), std::end(kTorso));
    for (Ring& r : torso) r.rz *= 1.0f + 0.015f * b.breath; // breathing
    addLoft(mesh, chestFrame, torso, torsoColor, 16);

    const Vec3 pantsColor = legs ? itemColor(legs) : paint(look.trousers, kCloth);
    addLoft(mesh, pelvis, kPelvis, pantsColor, 16);

    // Skirt/hem over the pelvis, above it a belt with a buckle: of a chest piece (belt in the player color) or of a tunic
    // (the cloth of a tunic goes on up below the chest: leaning forwards nothing of the trousers shows above the belt)
    auto addSkirt = [&](const Vec3& color, const Vec3& beltColor, bool tunic) {
        // slightly flared so the thighs do not poke through sideways
        const Ring skirt[] = {{0.19f, 0.15f, 0.101f, 0, -0.006f}, {0.13f, 0.166f, 0.112f, 0, -0.005f}, {0.06f, 0.178f, 0.12f}, {0.0f, 0.192f, 0.126f},
                              {-0.06f, 0.206f, 0.132f}, {-0.105f, 0.214f, 0.136f}};
        addLoft(mesh, pelvis, std::span(skirt).subspan(tunic ? 0 : 1), color, 20);
        // Belt just above the skirt (skirt at this height: rx 0.17-0.18, rz 0.116-0.12)
        const Ring belt[] = {{0.112f, 0.18f, 0.124f, 0, -0.003f}, {0.072f, 0.188f, 0.128f, 0, -0.002f}};
        addLoft(mesh, pelvis, belt, beltColor, 20);
        addBox(mesh, pelvis, {-0.026f, 0.07f, -0.14f}, {0.026f, 0.114f, -0.126f}, paint(kBuckle, kMetal));
    };
    if (chest) addSkirt(itemColor(chest, chest->style == ItemStyle::kArmor ? 0.85f : 0.92f), paint(pose.shirtColor, kLeather, 0.85f), false);
    else if (look.clothes == FigureClothes::Tunic) addSkirt(paint(pose.shirtColor, kCloth, 0.92f), paint(look.shoes, kLeather), true);

    // Necklace: beads along a curve on the chest, pendant in the second color
    if (necklace) {
        const Vec3 chain = itemColor(necklace, 0.9f);
        constexpr int kBeads = 9;
        for (int i = 0; i <= kBeads * 2; ++i) {
            float t = (float)i / (float)(kBeads * 2) * 2.0f - 1.0f; // -1..1 from shoulder to shoulder
            float x = t * 0.075f;
            float y = 0.445f - 0.1f * (1.0f - t * t);
            Vec3 at = torsoSurfaceFront(y, x, 0.004f);
            addEllipsoid(mesh, chestFrame, at, {0.006f, 0.006f, 0.006f}, chain, 6, 3);
        }
        Vec3 pendant = torsoSurfaceFront(0.315f, 0, 0.012f);
        addEllipsoid(mesh, chestFrame, pendant, {0.016f, 0.024f, 0.009f}, itemAccent(necklace, kGlossy), 10, 5);
    }

    // --- Neck and head ---
    addLoft(mesh, chestFrame, kNeck, skin, 12);
    addLoft(mesh, headFrame, kHead, skin, 18);
    switch (look.nose) {
    case FigureNose::Knob: // small and round, like a branch knot
        addEllipsoid(mesh, headFrame, {0, 0.1f, -0.104f}, {0.017f, 0.014f, 0.014f}, paint(skinTone, kSkin, 0.82f), 10, 5);
        break;
    case FigureNose::Wide: addLoft(mesh, headFrame, kWideNose, skin, 8); break;
    case FigureNose::Narrow: addLoft(mesh, headFrame, kNose, skin, 8); break;
    }
    const uint32_t eyeTone = look.eyes.pick(pose.look / 2u);
    const Vec3 iris = paint(eyeTone, kGlossy, 0.8f);
    // Glowing eyes (material 8 of character.frag, "glow": unlit; the red channel below 1 also carries the material)
    Vec3 glowing = linearColorFromHex(eyeTone) * 0.95f;
    glowing.x = std::min(glowing.x, 0.99f) + 16.0f;
    const bool glows = look.glowingEyes;
    const Vec3 lips = look.skinLips ? paint(skinTone, kSkin, 0.6f) : paint(look.lipColor, kSkin);
    for (int side = -1; side <= 1; side += 2) {
        const float sign = (float)side;
        const float x = 0.036f * sign;
        const float e = look.eyeSize;
        addEllipsoid(mesh, headFrame, {x * e, 0.135f, -0.088f}, Vec3{0.017f, 0.0115f, 0.012f} * e,
                     glows ? glowing : paint(kEyeWhite, kGlossy), 10, 5);
        if (!glows)
            addEllipsoid(mesh, headFrame, {x * e, 0.135f, -0.088f - 0.0105f * e}, Vec3{0.0085f, 0.0085f, 0.0035f} * e, iris, 8, 4);
        addFaceSides(mesh, headFrame, look, sign, skin, hair);
    }
    if (look.mouth != FigureMouth::Straight) {
        // Wide mouth of two halves, its corners up (a smile) or down
        const float corners = look.mouth == FigureMouth::Smile ? 0.3f : -0.3f;
        for (int side = -1; side <= 1; side += 2) {
            const Xform half = headFrame.child({0.014f * (float)side, 0.064f, -0.095f}, rotZ(corners * (float)side));
            addEllipsoid(mesh, half, {0, 0, 0}, {0.016f, 0.0045f, 0.006f}, lips, 10, 3);
        }
    } else {
        addEllipsoid(mesh, headFrame, {0, 0.062f, -0.094f}, {0.022f, 0.005f, 0.006f}, lips, 10, 3);
    }
    if (look.teeth == FigureTeeth::Tusks) {
        // From the lower jaw next to the lips upwards, tips slightly forwards and outwards
        for (int side = -1; side <= 1; side += 2) {
            const Xform tusk = headFrame.child({0.031f * (float)side, 0.046f, -0.09f}, rotZ(-0.22f * (float)side) * rotX(-0.25f));
            constexpr Ring kTuskShape[] = {{-0.005f, 0.0f, 0.0f}, {0.0f, 0.0085f, 0.0085f}, {0.022f, 0.0065f, 0.0065f},
                                           {0.038f, 0.003f, 0.003f}, {0.044f, 0.0f, 0.0f}};
            addLoft(mesh, tusk, kTuskShape, paint(kTeeth, kGlossy, 0.92f), 8);
        }
    }

    // What sits on the head: an item, otherwise what the figure wears by itself
    std::optional<Headwear> headwear;
    if (head) headwear = Headwear{head->style, head->color, head->accent, materialOf(*head)};
    else if (look.headgear != FigureHeadgear::None)
        headwear = Headwear{look.headgear == FigureHeadgear::Cap   ? ItemStyle::kCap
                            : look.headgear == FigureHeadgear::Hat ? ItemStyle::kHat
                                                                   : ItemStyle::kHelmet,
                            look.hatColor, look.hatAccent, look.headgear == FigureHeadgear::Helmet ? kMetal : kCloth, true};
    addBeard(mesh, headFrame, look, hair);
    addHair(mesh, headFrame, look, headwear ? &*headwear : nullptr, hair);
    if (headwear) addHeadwear(mesh, headFrame, *headwear);

    // --- Arms ---
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.0f : 1.0f;
        const ArmPose& a = b.arms[side];
        // Joints at the distance of the bones (shortened by the shape); drawn in a frame compressed along the bone
        // (upperArm, lowerArm), the hand itself stays unchanged
        const Mat3 armSquash = scaled({1, look.armLength, 1});
        const Xform shoulder = chestFrame.child({0.185f * sign, 0.405f, 0}, rotZ(a.roll) * rotX(a.swing));
        const Xform forearm = shoulder.child({0, -kUpperArmLength * look.armLength, 0}, rotX(a.elbow));
        const Xform hand = forearm.child({0, -kForearmLength * look.armLength, 0}, rotX(0.08f) * rotZ(-0.04f * sign));
        const Xform upperArm = shoulder.child({}, armSquash), lowerArm = forearm.child({}, armSquash);

        // Short sleeve (shirt in the player color) or long sleeve to just before the wrist (chest piece)
        if (chest) {
            const Vec3 sleeve = itemColor(chest, 0.9f);
            addLoft(mesh, upperArm, grown(kUpperArm, 0.006f), sleeve, 12);
            addSplitLoft(mesh, lowerArm, kForearm, -0.2f, itemColor(chest, 0.86f), skin, 0.007f);
            if (chest->style == ItemStyle::kArmor) // shoulder plate
                addEllipsoid(mesh, upperArm, {0.012f * sign, 0.01f, 0}, {0.085f, 0.075f, 0.088f},
                             itemAccent(chest, kMetal), 14, 6, -0.25f);
        } else {
            addSplitLoft(mesh, upperArm, kUpperArm, -0.12f, torsoColor, skin, 0.006f);
            addLoft(mesh, lowerArm, kForearm, skin, 12);
        }

        // Hand with thumb, possibly a glove with a cuff
        const Vec3 handColor = hands ? itemColor(hands) : skin;
        addLoft(mesh, hand, hands ? grown(kHand, 0.004f) : std::vector<Ring>(std::begin(kHand), std::end(kHand)), handColor, 10);
        const Xform thumb = hand.child({0.006f * sign, -0.035f, -0.04f}, rotX(0.5f));
        addEllipsoid(mesh, thumb, {0, -0.025f, 0}, {0.012f, 0.032f, 0.012f}, handColor, 8, 4);
        if (hands) addShell(mesh, lowerArm, kForearm, -0.255f, -0.19f, 0.012f, itemAccent(hands, materialOf(*hands)), 12, 2);

        // Axe in the right hand: the handle continues the arm (head down), edge forwards first.
        // Torch: across the hand upwards (torchTilt)
        if (const ItemDef* tool = worn(pose, kSlotTool); tool && side == 1) {
            const Mat3 hold = heldForward(*tool) ? rotX(b.torchTilt) : rotX(b.axeTilt) * rotY(b.axeTurn) * rotZ(kPi);
            addTool(mesh, hand.child({-0.004f, -0.085f, -0.004f}, hold), *tool, torchFlame, held, muzzle);
        }
    }

    // --- Legs ---
    const bool dressed = look.clothes != FigureClothes::Underwear;
    for (int side = 0; side < 2; ++side) {
        const float sign = side == 0 ? -1.0f : 1.0f;
        const LegPose& l = b.legs[side];
        // like the arms: joints at the shortened distance, drawn compressed (upperLeg, lowerLeg), feet unchanged
        const Mat3 legSquash = scaled({1, look.legLength, 1});
        const Xform thighJoint = pelvis.child({0.09f * sign, -0.06f, 0}, rotZ(l.spread * sign) * rotX(l.thigh));
        const Xform shinJoint = thighJoint.child({0, -kThighLength * look.legLength, 0}, rotX(-l.knee));
        const Xform ankle = shinJoint.child({0, -kShinLength * look.legLength, 0}, rotZ(-l.spread * sign) * rotX(l.foot));
        const Xform foot = ankle.child({}, rotX(-kPi * 0.5f)); // foot loft: y forwards, z up
        const Xform thigh = thighJoint.child({}, legSquash), shin = shinJoint.child({}, legSquash);

        if (legs || dressed) {
            addLoft(mesh, thigh, kThigh, pantsColor, 12);
            addLoft(mesh, shin, kShin, pantsColor, 12);
            if (legs && legs->style == ItemStyle::kPlated) // kneecap
                addEllipsoid(mesh, shin, {0, 0.0f, -0.05f}, {0.055f, 0.06f, 0.03f}, itemAccent(legs, kMetal), 12, 5);
        } else {
            addSplitLoft(mesh, thigh, kThigh, -0.1f, pantsColor, skin, 0.004f); // underpants
            addLoft(mesh, shin, kShin, skin, 12);
        }

        if (!feet) {
            if (dressed) addLoft(mesh, foot, grown(kFoot, 0.008f, 1.06f, 0.002f), paint(look.shoes, kLeather), 12);
            else addLoft(mesh, foot, kFoot, skin, 10);
            continue;
        }
        const Material shoeMaterial = materialOf(*feet);
        addLoft(mesh, foot, grown(kFoot, 0.008f, 1.06f, 0.002f), itemColor(feet), 12);
        std::vector<Ring> sole = grown(kFoot, 0.01f, 1.08f);
        for (Ring& r : sole) {
            r.rz = std::min(r.rz, 0.008f);
            r.cz = -0.052f;
        }
        addLoft(mesh, foot, sole, itemAccent(feet, shoeMaterial == kMetal ? kMetal : kLeather), 12);
        if (feet->style == ItemStyle::kBoots) {
            addShell(mesh, shin, kShin, -0.41f, -0.17f, 0.012f, itemColor(feet), 12, 4);
            addShell(mesh, shin, kShin, -0.19f, -0.15f, 0.018f, itemAccent(feet, shoeMaterial), 12, 2);
        }
    }
}

// ---------------------------------------------------------------------------
// First person
// ---------------------------------------------------------------------------
namespace {
// Position of the axe in front of the camera (camera system: x right, y up, z backwards)
struct ViewAxe {
    Vec3 grip, handle, blade; // grip point, direction to the head, direction of the edge
};
ViewAxe mix(const ViewAxe& a, const ViewAxe& b, float t) {
    return {a.grip + (b.grip - a.grip) * t, a.handle + (b.handle - a.handle) * t, a.blade + (b.blade - a.blade) * t};
}
// At rest as in most first-person games with hand weapons: bottom right in the fist, the handle almost vertical, tilted
// slightly forwards and to the right at the top (the head always lies somewhat right of the hand), the head at the top.
// The edge points forwards, away from the player towards the target (you see the poll of the axe, not its flat side)
constexpr ViewAxe kViewRest{{0.28f, -0.36f, -0.55f}, {0.12f, 0.94f, -0.33f}, {-0.1f, 0.3f, -1.0f}};
// Overhead blow: the hand comes from the top right above the head (wound up, the axe head behind over the shoulder, the
// edge forwards and up) and goes diagonally forwards and down towards the target. At the impact the arms are stretched
// forwards, the fist just below the center of the picture; the head is farther away at target height, so in the picture
// above the fist at the crosshair (only a short piece of handle in between). The edge sticks forwards and down in the
// target – you see the poll of the axe. As at rest the head always lies somewhat right of the hand.
// Game::axeImpactPoint takes the position of the head for flash and sparks
constexpr ViewAxe kViewRaised{{0.3f, 0.12f, -0.32f}, {0.15f, 0.6f, 0.8f}, {0.0f, 0.8f, -0.6f}};
constexpr ViewAxe kViewStruck{{-0.02f, -0.2f, -0.5f}, {0.08f, 0.35f, -0.93f}, {-0.2f, -0.9f, -0.37f}};
// Torch at rest: bottom right, almost upright and tilted slightly forwards, the flame at the right edge of the picture
// below the center (does not dazzle but lights the way ahead)
constexpr ViewAxe kViewTorch{{0.3f, -0.42f, -0.5f}, {-0.08f, 0.93f, -0.36f}, {-0.2f, 0.0f, -1.0f}};
// Guns and the flashlight: bottom right, upright, pointing ahead a little towards the middle (the rifle farther out, so
// its stock stays in front of the camera); a shot kicks the grip back and the muzzle up (kViewKick, added)
constexpr ViewAxe kViewPistol{{0.2f, -0.25f, -0.45f}, {0.0f, 1.0f, 0.0f}, {-0.08f, 0.02f, -1.0f}};
constexpr ViewAxe kViewRifle{{0.17f, -0.22f, -0.62f}, {0.0f, 1.0f, 0.0f}, {-0.05f, 0.02f, -1.0f}};
constexpr ViewAxe kViewLamp{{0.25f, -0.3f, -0.48f}, {0.0f, 1.0f, 0.0f}, {-0.1f, 0.0f, -1.0f}};
constexpr ViewAxe kViewKick{{0.0f, 0.02f, 0.06f}, {0.0f, 0.0f, 0.3f}, {0.0f, 0.3f, 0.0f}};
ViewAxe viewRestOf(const ItemDef& tool) {
    switch (tool.style) {
    case ItemStyle::kTorch: return kViewTorch;
    case ItemStyle::kPistol: return kViewPistol;
    case ItemStyle::kRifle: return kViewRifle;
    case ItemStyle::kFlashlight: return kViewLamp;
    default: return kViewRest;
    }
}
} // namespace

void appendFirstPersonTool(MeshData& mesh, const Camera& camera, const PlayerPose& pose, Vec3* torchFlame,
                           std::vector<ModelInstance>* held, Vec3* muzzle) {
    const ItemDef* tool = worn(pose, kSlotTool);
    if (!tool) return;
    const PlayerAnimation& a = pose.animation;

    // Camera system in world coordinates
    const Vec3 forward = forwardFromYawPitch(camera.yaw, camera.pitch);
    const Vec3 right{std::cos(camera.yaw), 0, std::sin(camera.yaw)};
    const Vec3 up = cross(right, forward);
    const Xform cam{{right, up, -forward}, camera.position};

    // Blow: wind up, then from top right to bottom left through the center of the picture; bob slightly when walking
    const ViewAxe rest = viewRestOf(*tool);
    ViewAxe v = rest;
    const ChopPhase c = chopPhase(a.chop, a.chopConnected);
    if (c.weight > 0 && aimed(*tool)) {
        const float kick = c.weight * std::sin(kPi * c.strike);
        v = {rest.grip + kViewKick.grip * kick, rest.handle + kViewKick.handle * kick, rest.blade + kViewKick.blade * kick};
    } else if (c.weight > 0) {
        v = mix(rest, mix(kViewRaised, kViewStruck, c.strike), c.weight);
    }
    if (pose.rig >= 0 && aimed(*tool)) {
        // Both wrists share the weapon's frame. Step, acceleration, recoil and
        // landing affect the view model only, never the camera or hit direction.
        const auto& m = a.motion;
        const float gait = m.move * (1 - m.air) * (1 - 0.7f * m.aim);
        const float sway = std::cos(m.phase) * gait;
        const float bob = std::cos(2 * m.phase - 0.45f) * gait;
        const float lower = m.sprint * gait;
        const float roll = 0.036f * sway - 0.085f * m.lateral * gait - 0.094f * m.turn - 0.19f * lower;
        const float pitch = 0.225f * m.recoil - 0.086f * m.landing - 0.14f * lower - 0.031f * m.drive;
        v.grip = v.grip + Vec3{0.017f * sway - 0.026f * m.turn - 0.02f * m.lateral * gait - 0.047f * lower,
            0.032f - 0.012f * bob + 0.003f * std::sin(a.time * 1.7f) - 0.056f * m.landing +
            0.021f * m.recoil - 0.035f * lower + 0.022f * m.air * (1 - 2 * m.tuck),
            0.045f + 0.052f * m.recoil + 0.022f * m.drive + 0.025f * lower};
        const Mat3 tilt = rotZ(roll) * rotX(pitch) * rotY(-0.043f * m.turn - 0.18f * lower);
        v.handle = tilt * v.handle;
        v.blade = tilt * v.blade;
    } else {
        const float walk = a.move * (1.0f - a.air);
        v.grip = v.grip + Vec3{std::sin(a.phase) * 0.012f, -std::abs(std::cos(a.phase)) * 0.018f, 0} * walk +
                 Vec3{0, std::sin(a.time * 1.7f) * 0.003f, 0};
    }
    // Axe: y along the handle, -z = edge
    const Vec3 handle = normalize(v.handle);
    const Vec3 bladeDir = normalize(v.blade - handle * dot(v.blade, handle));
    const Vec3 axeX = cross(handle, -bladeDir);
    const Xform axe{cam.r * Mat3{axeX, handle, -bladeDir}, cam.point(v.grip)};
    addTool(mesh, axe, *tool, torchFlame, held, muzzle);

    if (held && pose.rig >= 0 && aimed(*tool)) {
        for (int i = 0; i < 2; ++i) {
            const int base = pose.rig + 3 + i * 6;
            const Xform hand = axe.child(kGripWrist[i], rotX(kPi * 0.5f));
            const Vec3 elbow = hand.o + cam.dir(normalize(Vec3{i ? 0.42f : -0.95f, -0.6f, 0.95f})) * kForearmLength;
            placeJoint(*held, base + 1, frameAlong(elbow, elbow - hand.o, cam.r.x));
            placeJoint(*held, base + 2, hand);
        }
        return;
    }
    // Hand around the grip, forearm out of the picture towards the bottom right
    const ItemDef* hands = worn(pose, kSlotHands);
    const ItemDef* chest = worn(pose, kSlotChest);
    const Vec3 skin = paint((pose.rig >= 0 ? neutralFigure() : shapeOf(pose)).skin.pick(pose.look), kSkin);
    const Vec3 handColor = hands ? paint(hands->color, materialOf(*hands)) : skin;
    addEllipsoid(mesh, axe, {0.004f, -0.015f, 0.01f}, {0.034f, 0.05f, 0.038f}, handColor, 12, 6);
    const Vec3 elbow = v.grip + Vec3{0.2f, -0.42f, 0.3f};
    const Xform arm = frameAlong(cam.point(elbow), cam.dir(v.grip - elbow), cam.dir(Vec3{0, 0, 1}));
    const float len = length(v.grip - elbow);
    const Ring forearm[] = {{0.0f, 0.05f, 0.052f}, {len * 0.55f, 0.043f, 0.045f}, {len - 0.04f, 0.033f, 0.031f},
                            {len, 0.03f, 0.028f}};
    const Vec3 sleeve = chest ? paint(chest->color, materialOf(*chest), 0.9f) : paint(pose.shirtColor, kCloth);
    if (chest) {
        addLoft(mesh, arm, forearm, sleeve, 12);
        const Ring cuff[] = {{len - 0.075f, 0.037f, 0.036f}, {len - 0.05f, 0.036f, 0.034f}};
        addLoft(mesh, arm, cuff, hands ? paint(hands->accent, materialOf(*hands)) : skin, 12);
    } else {
        addLoft(mesh, arm, forearm, skin, 12);
    }
}

// ---------------------------------------------------------------------------
// Camp banner
// ---------------------------------------------------------------------------
void appendCampBanner(MeshData& mesh, const Vec3& base, float faceYaw, uint32_t color) {
    const Xform t{rotY(faceYaw), base};
    const Vec3 wood = paint(0x5E4128, kCloth);
    const Vec3 cloth = paint(color, kCloth);
    const Vec3 dark = paint(color, kCloth, 0.55f); // hem and back of the pattern
    const Vec3 gold = paint(0xC9A13A, kMetal);
    const Vec3 stone = paint(0x7C7A70, kCloth);

    // Stone circle around the foot of the pole
    for (int i = 0; i < 7; ++i) {
        const float a = (float)i / 7.0f * 2.0f * kPi + 0.3f;
        const float r = 0.16f + 0.03f * (float)(i % 3);
        addEllipsoid(mesh, t, {std::cos(a) * 0.55f, 0.03f, std::sin(a) * 0.55f}, {r, r * 0.6f, r * 0.85f}, stone, 8, 4);
    }
    // Pole with crossbar and golden tip (3.4 m: visible from afar above the heads)
    constexpr Ring kPole[] = {{-0.05f, 0.0f, 0.0f}, {0.0f, 0.065f, 0.065f}, {3.3f, 0.045f, 0.045f}, {3.4f, 0.0f, 0.0f}};
    addLoft(mesh, t, kPole, wood, 8);
    addBox(mesh, t, {-0.6f, 3.0f, -0.035f}, {0.6f, 3.08f, 0.035f}, wood);
    addEllipsoid(mesh, t, {0, 3.45f, 0}, {0.07f, 0.1f, 0.07f}, gold, 8, 5);

    // Cloth with a swallowtail at the bottom, golden hem and a diamond as a sign
    addBox(mesh, t, {-0.5f, 1.75f, 0.045f}, {0.5f, 3.0f, 0.065f}, cloth);
    const Vec3 tail[8] = {{-0.5f, 1.3f, 0.045f}, {0.5f, 1.3f, 0.045f}, {-0.5f, 1.75f, 0.045f}, {0.5f, 1.75f, 0.045f},
                          {-0.5f, 1.3f, 0.065f}, {0.5f, 1.3f, 0.065f}, {-0.5f, 1.75f, 0.065f}, {0.5f, 1.75f, 0.065f}};
    Vec3 left[8], right[8];
    for (int k = 0; k < 8; ++k) {
        left[k] = right[k] = tail[k];
        left[k].x = (k & 1) ? 0.0f : -0.5f;  // left half: 0..-0.5 m
        right[k].x = (k & 1) ? 0.5f : 0.0f;  // right half
        if (!(k & 2)) {                      // lower corners: tips outside, notch in the middle
            left[k].y = (k & 1) ? 1.55f : 1.3f;
            right[k].y = (k & 1) ? 1.3f : 1.55f;
        }
    }
    addHexa(mesh, t, left, cloth);
    addHexa(mesh, t, right, cloth);
    addBox(mesh, t, {-0.52f, 2.9f, 0.04f}, {0.52f, 2.96f, 0.07f}, gold);
    addBox(mesh, t, {-0.42f, 1.85f, 0.068f}, {0.42f, 1.89f, 0.072f}, dark);
    for (float side : {-1.0f, 1.0f}) { // diamond on both sides
        const float z0 = side < 0 ? 0.04f : 0.066f, z1 = side < 0 ? 0.044f : 0.071f;
        const Vec3 diamond[8] = {{0, 2.12f, z0}, {0.17f, 2.4f, z0}, {-0.17f, 2.4f, z0}, {0, 2.68f, z0},
                                 {0, 2.12f, z1}, {0.17f, 2.4f, z1}, {-0.17f, 2.4f, z1}, {0, 2.68f, z1}};
        addHexa(mesh, t, diamond, gold);
    }
}

namespace {
constexpr float kCarWheelX = 0.9f, kCarWheelZ = 1.35f; // m: the wheels beside and before/behind the middle
constexpr float kCarWheelRadius = 0.38f;               // m
constexpr float kKartWheelX = 0.62f, kKartWheelZ = 0.82f, kKartWheelRadius = 0.24f;
// Where the wheels of a vehicle figure sit: half the track, half the wheelbase, radius (m)
struct Wheels {
    float x, z, radius;
};
void addBoostFlame(MeshData& mesh, const Xform& frame, const Vec3& at, float boost, float time);
void addShieldRing(MeshData& mesh, const Vec3& feet, float yaw, const CarLook& look, float radius, float height);
Wheels wheelsOf(uint8_t figure) {
    return isKart(figure) ? Wheels{kKartWheelX, kKartWheelZ, kKartWheelRadius} : Wheels{kCarWheelX, kCarWheelZ, kCarWheelRadius};
}
} // namespace

Vec3 carWheelSpot(const PlayerState& state, int wheel) {
    const Wheels w = wheelsOf(state.figure);
    const float x = (wheel & 1) ? w.x : -w.x, z = wheel < 2 ? -w.z : w.z;
    const float sn = std::sin(state.yaw), cs = std::cos(state.yaw); // local -z = front, +x = right
    return {state.feet.x + cs * x - sn * z, state.feet.y + 1.0f, state.feet.z + sn * x + cs * z};
}

void CarLook::update(const PlayerState& state, const float ground[4], float dt) {
    constexpr float kFollow = 12.0f; // 1/s: how fast the body follows what it should show
    const float front = (ground[0] + ground[1]) * 0.5f, rear = (ground[2] + ground[3]) * 0.5f;
    const float left = (ground[0] + ground[2]) * 0.5f, right = (ground[1] + ground[3]) * 0.5f;
    // How the heading and the speed change (per second): the bend it drives and how hard it pushes or brakes
    float turning = 0, pushing = 0;
    if (known_ && dt > 1e-4f) {
        turning = std::clamp(std::remainder(state.yaw - lastYaw_, 2.0f * kPi) / dt, -4.0f, 4.0f);
        pushing = std::clamp((state.velForward - lastSpeed_) / dt, -40.0f, 40.0f);
    }
    lastYaw_ = state.yaw;
    lastSpeed_ = state.velForward;
    const float blend = known_ ? 1.0f - std::exp(-kFollow * dt) : 1.0f;
    known_ = true;
    turning_ += (turning - turning_) * blend; // (the states of others arrive in steps: smoothed first)
    pushing_ += (pushing - pushing_) * blend;

    const Wheels wheels = wheelsOf(state.figure);
    float wantPitch = pitch, wantRoll = roll, wantLift = 0;
    if (state.onGround) { // on its wheels: the ground under them, plus what the driving does to the springs
        wantPitch = std::atan2(front - rear, 2.0f * wheels.z) + std::clamp(pushing_ * 0.0035f, -0.07f, 0.05f);
        wantRoll = std::atan2(left - right, 2.0f * wheels.x) -
                   std::clamp(turning_ * state.velForward * 0.0022f, -0.09f, 0.09f); // out of the bend
        wantLift = std::max(0.0f, (front + rear) * 0.5f - state.feet.y);
    } else { // in the air: it keeps its attitude and the nose sinks a little
        wantPitch = std::max(pitch - 0.4f * dt, -0.35f);
    }
    pitch += (wantPitch - pitch) * blend;
    roll += (wantRoll - roll) * blend;
    lift += (wantLift - lift) * blend;

    // Front wheels: the angle that drives this bend at this speed (v / wheelbase * tan(angle) = turning), a little
    // more so it reads, and towards where the car slides when it drifts
    const float speed = state.velForward;
    float wantSteer = 0;
    if (std::abs(speed) > 0.5f) wantSteer = 1.3f * std::atan(turning_ * 2.0f * wheels.z / speed);
    if (std::abs(speed) > 3.0f) wantSteer += 0.6f * std::atan2(state.velRight, std::abs(speed));
    steer += (std::clamp(wantSteer, -0.6f, 0.6f) - steer) * blend;
    spin = std::remainder(spin + speed * dt / wheels.radius, 2.0f * kPi);

    // Spinning out: around and around while the power lasts, then on to the end of the turn it is in
    constexpr float kWhirl = 11.0f; // rad/s
    if (state.powers & kPowerSpin) {
        whirl += kWhirl * dt;
    } else if (whirl > 0) {
        const float full = std::ceil(whirl / (2.0f * kPi)) * 2.0f * kPi;
        whirl = whirl + kWhirl * dt >= full ? 0.0f : whirl + kWhirl * dt;
    }
    boost += (((state.powers & kPowerBoost) ? 1.0f : 0.0f) - boost) * blend;
    shield += (((state.powers & kPowerShield) ? 1.0f : 0.0f) - shield) * (1.0f - std::exp(-6.0f * dt));
    time += dt;
}

void appendCarModel(MeshData& mesh, const Vec3& feet, float yaw, uint32_t color, const CarLook& look) {
    // local -z = front, +x = right; the body leans about the middle of the ground under it
    const Xform car{rotY(yaw + look.whirl) * rotX(look.pitch) * rotZ(-look.roll), feet + Vec3{0, look.lift, 0}};
    const Vec3 body = paint(color, kGlossy, 0.95f), dark = paint(0x24262A, kCloth), glass = paint(0x1A2630, kGlossy);
    const Vec3 rubber = paint(0x1C1C1E, kLeather), rim = paint(0xB8BCC2, kMetal);
    // Body: a lower box with a lip at the front and back, the cabin narrower on top with sloped front and rear windows
    addBox(mesh, car, {-0.95f, 0.32f, -2.1f}, {0.95f, 0.82f, 2.1f}, body);
    addBox(mesh, car, {-0.97f, 0.24f, -2.18f}, {0.97f, 0.42f, -1.9f}, dark); // front bumper
    addBox(mesh, car, {-0.97f, 0.24f, 1.9f}, {0.97f, 0.42f, 2.18f}, dark);   // rear bumper
    const Vec3 cabin[8] = {
        {-0.86f, 0.82f, -0.7f}, {0.86f, 0.82f, -0.7f}, {-0.7f, 1.42f, -0.15f}, {0.7f, 1.42f, -0.15f},
        {-0.86f, 0.82f, 1.35f}, {0.86f, 0.82f, 1.35f}, {-0.7f, 1.42f, 1.0f},   {0.7f, 1.42f, 1.0f},
    };
    addHexa(mesh, car, cabin, glass);
    addBox(mesh, car, {-0.72f, 1.42f, -0.17f}, {0.72f, 1.47f, 1.02f}, body); // roof
    addBox(mesh, car, {-0.9f, 0.82f, 1.85f}, {0.9f, 0.9f, 2.1f}, dark);      // spoiler lip
    addBox(mesh, car, {-0.12f, 0.82f, -2.05f}, {0.12f, 0.835f, 1.8f}, paint(0xF2EFE6, kGlossy)); // racing stripe
    // Lights: warm white at the front, red at the back (glow material of character.frag: unlit)
    for (float x : {-0.68f, 0.68f}) {
        addBox(mesh, car, {x - 0.2f, 0.58f, -2.13f}, {x + 0.2f, 0.72f, -2.08f}, paint(0xFFF1C8, (Material)8, 0.9f));
        addBox(mesh, car, {x - 0.2f, 0.6f, 2.08f}, {x + 0.2f, 0.72f, 2.13f}, paint(0xD8261E, (Material)8, 0.8f));
    }
    // Wheels: short cylinders across the car (the loft runs along y, turned onto x), a lighter rim on the outside with
    // two dark bars across it, so one sees them roll. The front ones turn with the steering
    const Ring tire[] = {{-0.15f, 0.0f, 0.0f}, {-0.15f, 0.36f, 0.36f}, {0.15f, 0.38f, 0.38f}, {0.15f, 0.0f, 0.0f}};
    const Ring hub[] = {{0.15f, 0.0f, 0.0f}, {0.15f, 0.22f, 0.22f}, {0.17f, 0.2f, 0.2f}, {0.17f, 0.0f, 0.0f}};
    for (float x : {-kCarWheelX, kCarWheelX})
        for (float z : {-kCarWheelZ, kCarWheelZ}) {
            const float out = x < 0 ? 1.0f : -1.0f; // local +y points outwards: the left wheel is turned the other way
            const Xform wheel = car.child({x, kCarWheelRadius, z}, rotY(z < 0 ? look.steer : 0.0f) * rotZ(out * kPi * 0.5f) *
                                                                       rotY(-out * look.spin));
            addLoft(mesh, wheel, tire, rubber, 14);
            addLoft(mesh, wheel, hub, rim, 10);
            addBox(mesh, wheel, {-0.2f, 0.165f, -0.035f}, {0.2f, 0.18f, 0.035f}, dark);
            addBox(mesh, wheel, {-0.035f, 0.165f, -0.2f}, {0.035f, 0.18f, 0.2f}, dark);
        }
    // Power "boost": two flames out of the back that flicker (glow material: unlit, they bloom); power "shield": a
    // ring of small lights that circles the car at the height of its windows
    if (look.boost > 0.02f)
        for (float x : {-0.45f, 0.45f}) addBoostFlame(mesh, car, {x, 0.36f, 2.16f}, look.boost, look.time);
    if (look.shield > 0.02f) addShieldRing(mesh, feet, yaw, look, 2.5f, 0.95f);
}

namespace {
// Power "boost": a flame out of an exhaust at `at` (local to the vehicle), pointing backwards (+z)
void addBoostFlame(MeshData& mesh, const Xform& frame, const Vec3& at, float boost, float time) {
    const float flicker = 0.75f + 0.25f * std::sin(time * 43.0f + at.x * 9.0f);
    const float reach = (0.5f + 0.9f * flicker) * boost, wide = 0.11f * (0.6f + 0.4f * boost);
    const Vec3 flame[8] = {
        {at.x - wide, at.y - wide, at.z}, {at.x + wide, at.y - wide, at.z}, {at.x - wide, at.y + wide, at.z},
        {at.x + wide, at.y + wide, at.z}, {at.x - 0.02f, at.y - 0.02f, at.z + reach}, {at.x + 0.02f, at.y - 0.02f, at.z + reach},
        {at.x - 0.02f, at.y + 0.02f, at.z + reach}, {at.x + 0.02f, at.y + 0.02f, at.z + reach},
    };
    addHexa(mesh, frame, flame, paint(0xFFB040, (Material)8, 1.6f));
    addBox(mesh, frame, {at.x - wide * 0.5f, at.y - wide * 0.5f, at.z - 0.02f},
           {at.x + wide * 0.5f, at.y + wide * 0.5f, at.z + 0.04f + reach * 0.4f}, paint(0xFFF2C0, (Material)8, 2.2f));
}

// Power "shield": a ring of small lights that circles the vehicle
void addShieldRing(MeshData& mesh, const Vec3& feet, float yaw, const CarLook& look, float radius, float height) {
    const Xform level{rotY(yaw), feet + Vec3{0, look.lift, 0}};
    for (int i = 0; i < 12; ++i) {
        const float angle = look.time * 2.4f + (float)i * (2.0f * kPi / 12.0f);
        const Vec3  at{std::sin(angle) * radius, height + 0.12f * std::sin(angle * 3.0f + look.time * 5.0f), std::cos(angle) * radius};
        const float size = 0.09f * look.shield;
        addBox(mesh, level, at - Vec3{size, size, size}, at + Vec3{size, size, size}, paint(0x7FD8FF, (Material)8, 1.8f));
    }
}

constexpr Vec3 kKartSeat{0, 0.31f, 0.2f}; // m: the middle of the driver's pelvis on the seat (local to the kart)

// The kart without its driver; returns its frame (local -z = front, +x = right, y up from the ground)
Xform appendKartBody(MeshData& mesh, const Vec3& feet, float yaw, uint32_t color, const CarLook& look) {
    const Xform kart{rotY(yaw + look.whirl) * rotX(look.pitch) * rotZ(-look.roll), feet + Vec3{0, look.lift, 0}};
    const Vec3 body = paint(color, kGlossy, 0.95f), dark = paint(0x24262A, kCloth), tube = paint(0x3A3D42, kMetal);
    const Vec3 rubber = paint(0x1C1C1E, kLeather), rim = paint(0xB8BCC2, kMetal), seat = paint(0x1E1F22, kLeather);
    const Vec3 white = paint(0xF2EFE6, kGlossy), engine = paint(0x8A8E94, kMetal, 0.8f);
    // Frame: two rails along it, a floor tray between them, the axles across
    for (float x : {-0.42f, 0.42f}) addBox(mesh, kart, {x - 0.035f, 0.08f, -1.15f}, {x + 0.035f, 0.15f, 1.05f}, tube);
    addBox(mesh, kart, {-0.4f, 0.07f, -0.95f}, {0.4f, 0.1f, 0.5f}, dark);
    addBox(mesh, kart, {-kKartWheelX, kKartWheelRadius - 0.03f, kKartWheelZ - 0.04f},
           {kKartWheelX, kKartWheelRadius + 0.03f, kKartWheelZ + 0.04f}, tube);
    addBox(mesh, kart, {-kKartWheelX, kKartWheelRadius - 0.03f, -kKartWheelZ - 0.04f},
           {kKartWheelX, kKartWheelRadius + 0.03f, -kKartWheelZ + 0.04f}, tube);
    // Nose: a fairing that rises towards the driver, a white number plate on it, a bumper bar in front
    const Vec3 nose[8] = {{-0.5f, 0.09f, -1.34f}, {0.5f, 0.09f, -1.34f}, {-0.44f, 0.24f, -1.3f}, {0.44f, 0.24f, -1.3f},
                          {-0.46f, 0.09f, -0.82f}, {0.46f, 0.09f, -0.82f}, {-0.3f, 0.36f, -0.84f}, {0.3f, 0.36f, -0.84f}};
    addHexa(mesh, kart, nose, body);
    const Vec3 plate[8] = {{-0.2f, 0.246f, -1.24f}, {0.2f, 0.246f, -1.24f}, {-0.2f, 0.262f, -1.24f}, {0.2f, 0.262f, -1.24f},
                           {-0.16f, 0.33f, -0.98f}, {0.16f, 0.33f, -0.98f}, {-0.16f, 0.346f, -0.98f}, {0.16f, 0.346f, -0.98f}};
    addHexa(mesh, kart, plate, white);
    addBox(mesh, kart, {-0.58f, 0.1f, -1.44f}, {0.58f, 0.2f, -1.36f}, dark);
    // Side pods between the wheels, with a white stripe
    for (float sign : {-1.0f, 1.0f}) {
        const float in = 0.44f * sign, out = 0.74f * sign;
        const Vec3 pod[8] = {{std::min(in, out), 0.09f, -0.46f}, {std::max(in, out), 0.09f, -0.46f},
                             {std::min(in, out), 0.22f, -0.42f}, {std::max(in, out), 0.22f, -0.42f},
                             {std::min(in, out), 0.09f, 0.52f},  {std::max(in, out), 0.09f, 0.52f},
                             {std::min(in, out), 0.3f, 0.5f},    {std::max(in, out), 0.3f, 0.5f}};
        addHexa(mesh, kart, pod, body);
        addBox(mesh, kart, {std::min(in, out) - 0.002f, 0.17f, -0.2f}, {std::max(in, out) + 0.002f, 0.21f, 0.4f}, white);
    }
    // Seat: a shell with a raised back
    addBox(mesh, kart, {-0.24f, 0.1f, 0.0f}, {0.24f, 0.2f, 0.44f}, seat);
    const Vec3 back[8] = {{-0.25f, 0.16f, 0.36f}, {0.25f, 0.16f, 0.36f}, {-0.23f, 0.74f, 0.52f}, {0.23f, 0.74f, 0.52f},
                          {-0.25f, 0.16f, 0.46f}, {0.25f, 0.16f, 0.46f}, {-0.23f, 0.74f, 0.62f}, {0.23f, 0.74f, 0.62f}};
    addHexa(mesh, kart, back, seat);
    // Engine on the right behind the seat, the exhaust out of the back; a bumper bar behind the rear wheels
    addBox(mesh, kart, {0.06f, 0.12f, 0.6f}, {0.42f, 0.42f, 0.98f}, engine);
    addBox(mesh, kart, {0.1f, 0.42f, 0.66f}, {0.38f, 0.5f, 0.92f}, dark);
    addBox(mesh, kart, {0.26f, 0.29f, 0.98f}, {0.34f, 0.37f, 1.26f}, tube);
    addBox(mesh, kart, {-0.74f, 0.12f, 1.16f}, {0.74f, 0.24f, 1.28f}, dark);
    // Steering column up to the wheel in front of the driver; the wheel (a ring of short pieces with a bar across)
    // turns with the front wheels
    const Vec3 column[8] = {{-0.022f, 0.2f, -0.8f}, {0.022f, 0.2f, -0.8f}, {-0.022f, 0.244f, -0.8f}, {0.022f, 0.244f, -0.8f},
                            {-0.022f, 0.5f, -0.2f}, {0.022f, 0.5f, -0.2f}, {-0.022f, 0.544f, -0.2f}, {0.022f, 0.544f, -0.2f}};
    addHexa(mesh, kart, column, tube);
    const Xform wheel = kart.child({0, 0.55f, -0.17f}, rotX(1.1f) * rotY(look.steer * 2.5f));
    constexpr float kRim = 0.16f;
    for (int k = 0; k < 10; ++k) {
        const float a = (float)k * kPi / 5.0f;
        const Xform piece = wheel.child({std::cos(a) * kRim, 0, std::sin(a) * kRim}, rotY(-a));
        addBox(mesh, piece, {-0.017f, -0.017f, -0.052f}, {0.017f, 0.017f, 0.052f}, dark);
    }
    addBox(mesh, wheel, {-kRim, -0.012f, -0.022f}, {kRim, 0.012f, 0.022f}, dark);
    addBox(mesh, wheel, {-0.045f, -0.02f, -0.045f}, {0.045f, 0.02f, 0.045f}, body);
    // Wheels: fat and small, the front ones narrower; they turn with the steering and roll
    for (float x : {-kKartWheelX, kKartWheelX})
        for (float z : {-kKartWheelZ, kKartWheelZ}) {
            const float out = x < 0 ? 1.0f : -1.0f, half = z < 0 ? 0.09f : 0.12f;
            const Ring tire[] = {{-half, 0.0f, 0.0f}, {-half, 0.22f, 0.22f}, {half, kKartWheelRadius, kKartWheelRadius}, {half, 0.0f, 0.0f}};
            const Ring hub[] = {{half, 0.0f, 0.0f}, {half, 0.13f, 0.13f}, {half + 0.02f, 0.11f, 0.11f}, {half + 0.02f, 0.0f, 0.0f}};
            const Xform turn = kart.child({x, kKartWheelRadius, z}, rotY(z < 0 ? look.steer : 0.0f) * rotZ(out * kPi * 0.5f) *
                                                                    rotY(-out * look.spin));
            addLoft(mesh, turn, tire, rubber, 14);
            addLoft(mesh, turn, hub, rim, 10);
            addBox(mesh, turn, {-0.12f, half + 0.012f, -0.025f}, {0.12f, half + 0.026f, 0.025f}, dark);
        }
    if (look.boost > 0.02f) addBoostFlame(mesh, kart, {0.3f, 0.33f, 1.26f}, look.boost, look.time);
    if (look.shield > 0.02f) addShieldRing(mesh, feet, yaw, look, 1.7f, 0.85f);
    return kart;
}
} // namespace

void appendVehicleModel(MeshData& mesh, MeshData* toon, uint8_t figure, const Vec3& feet, float yaw, uint32_t color,
                        const CarLook& look, const PlayerPose& driver) {
    if (!isKart(figure)) {
        appendCarModel(mesh, feet, yaw, color, look);
        return;
    }
    const Xform kart = appendKartBody(mesh, feet, yaw, color, look);
    const Vec3  seat = kart.point(kKartSeat);
    const uint8_t who = kartDriver(figure);
    if (who == kFigureSprout && toon) {
        appendSproutSeated(*toon, seat, yaw + look.whirl, look.pitch, look.roll, look.steer);
        return;
    }
    PlayerPose pose = driver;
    pose.feet = seat;
    pose.yaw = yaw + look.whirl;
    pose.pitch = 0;
    pose.lying = false;
    pose.seated = true;
    pose.seatPitch = look.pitch;
    pose.seatRoll = look.roll;
    pose.steer = look.steer;
    pose.equipment = {}; // (nothing in the hands: they hold the wheel)
    appendPlayerModel(mesh, pose);
}
