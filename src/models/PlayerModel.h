#pragma once

#include <array>
#include <cstdint>

#include "rules/Equipment.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"
#include "renderer/Camera.h"
#include "math/Math.h"
#include "models/HumanoidMotion.h"
#include "renderer/MeshData.h"
#include "renderer/ModelData.h"

constexpr float kHurtSeconds = 0.3f; // duration of the flinch after a hit

// Animation state of a figure, carried along over the frames per figure and derived from the movement
struct PlayerAnimation {
    HumanoidMotion motion;
    void fire() { motion.fire(); }
    float phase = 0;     // step cycle (radians), one cycle = two steps
    float move = 0;      // 0 = standing, 1 = walking (smoothed)
    float run = 0;       // 0 = walking, 1 = sprinting
    float air = 0;       // 0 = on the ground, 1 = in the air
    float time = 0;      // seconds, for breathing and idling
    float chop = -1;     // seconds since the start of the axe blow (at the base pace kChopInterval), < 0: no blow
    float chopSpeed = 1; // speed of the current blow (dexterity makes it faster, see swingSeconds)
    float hurt = -1;     // seconds since a received hit (short flinch), < 0: none
    float crouch = 0;    // 0 = upright, 1 = crouching (side view, kSideCrouched; smoothed)
    bool  chopConnected = false; // the blow hit something: the axe bounces off instead of swinging through

    void update(const PlayerState& state, float frameTime, bool articulated = true,
                const HumanoidMotion::Ground& ground = {});
    void startChop(float speed = 1) {
        chop = 0;
        chopSpeed = speed;
    }
    bool chopping() const { return chop >= 0; }
    void startHurt() { hurt = 0; }
};

// One GPU mesh per joint. IDs are consecutive, starting after the project's static and grid models.
struct PlayerRigs {
    std::vector<int> byPick;
    int fallback = -1;
    int find(uint8_t pick) const { return pick < byPick.size() ? byPick[pick] : fallback; }
    int forPlayer(const PlayerState& state) const;
};
constexpr int kPlayerJoints = 15;
int appendPlayerRig(std::vector<ModelData>& models, size_t source);

// Colors of a figure that is not a player (an enemy with the look "upright figure"): they replace those of its race,
// and it wears plain clothes - shirtColor above, pants and shoes below (sRGB)
struct FigureTint {
    uint32_t skin = 0, hair = 0, eyes = 0, pants = 0, shoes = 0;
    bool     glowingEyes = false;
};

// Everything needed for the look of a figure in one frame
struct PlayerPose {
    Vec3            feet;
    float           yaw = 0, pitch = 0; // body turns with yaw, head follows the gaze (pitch)
    PlayerAnimation animation;
    uint32_t        shirtColor = 0;     // sRGB 0xRRGGBB, player color (shirt without chest piece, otherwise belt)
    uint8_t         look = 0;           // picks skin, hair and eye color (from the race's palette)
    EquipmentIds    equipment{};        // worn pieces (rings are too small to see)
    Race            race = Race::Human; // build, face, hair, colors
    // Lies (in bed, PlayerState::lying): on the back, the feet at feet, the head in direction yaw
    bool            lying = false;
    int             rig = -1; // first joint model, -1 draws the built-in figure
    // Sits at the wheel of a kart: feet is then the middle of the pelvis on the seat, the body tilted with the kart
    // (pitch nose up, roll right side down – CarLook), legs stretched forwards, hands on the wheel turned by steer
    bool            seated = false;
    float           seatPitch = 0, seatRoll = 0, steer = 0; // radians
    // What a figure of an enemy does beyond a player's (not for a rig and not seated)
    const FigureTint* tint = nullptr;
    Vec3            stretch{1, 1, 1}; // factors on the body: width, height, depth
    float           stoop = 0;        // 0 = upright .. 1 = bent forwards, the arms hanging in front
    float           strikeArm = 0;    // radians the right arm is raised forwards (0 hanging, about 2.7 over the head) ...
    float           strikeLean = 0;   // ... radians the upper body leans (negative = forwards) ...
    float           strikeWeight = 0; // ... and how much of that counts: 0 none .. 1 a blow
    float           topple = 0;       // radians the whole body has tipped forwards about its feet (it falls)
};

// Appends a figure in world coordinates to mesh: skeleton with round, smoothly shaded body parts, face, hair, clothing
// and equipment. For character.frag the material is encoded in the color.
// If it holds a torch, torchFlame contains the position of the flame afterwards (world coordinates), otherwise it stays
// unchanged.
// held: a tool whose item has a model file of its own (ItemDef::modelIndex) goes there as an instance at the hand
// instead of into the mesh; without the list the built-in tool of its look is drawn.
// muzzle: if it holds a gun (or a flashlight), the mouth of its barrel afterwards (world coordinates)
void appendPlayerModel(MeshData& mesh, const PlayerPose& pose, Vec3* torchFlame = nullptr,
                       std::vector<ModelInstance>* held = nullptr, Vec3* muzzle = nullptr);

// First person: right forearm with the axe in front of the camera (blow by pose.animation.chop, bobbing when walking).
// Sleeve, glove and skin as on the figure. Only if the axe is in the hand.
void appendFirstPersonTool(MeshData& mesh, const Camera& camera, const PlayerPose& pose, Vec3* torchFlame = nullptr,
                           std::vector<ModelInstance>* held = nullptr, Vec3* muzzle = nullptr);

// How a vehicle stands on the ground and what its wheels do – for the picture only. Every client computes it for
// every vehicle it shows from the states it has anyway (place, heading, motion, powers) and from the ground under
// the four wheels, so nothing of it travels over the network and all players see the same
struct CarLook {
    float pitch = 0;  // radians, nose up: the slope along the car, a little more with gas and less when braking
    float roll = 0;   // radians, right side down: the slope across, and leaning out of a bend
    float lift = 0;   // m the middle of the car lies above its feet (the ground under its wheels)
    float steer = 0;  // radians the front wheels point to the right (into the bend, against a slide)
    float spin = 0;   // radians the wheels have rolled
    float boost = 0;  // 0..1: flames at the exhaust (power kPowerBoost)
    float shield = 0; // 0..1: a ring of light around it (power kPowerShield)
    float whirl = 0;  // radians it is turned beyond its heading: spinning out (power kPowerSpin) – the heading itself
                      // stays, so the camera behind it and the way it drives on afterwards do not jump
    float time = 0;   // s it has been shown (flicker of the flames)

    // One picture later. ground: height of what carries the car under its wheels front left, front right, rear left,
    // rear right (carWheelSpot says where they are)
    void update(const PlayerState& state, const float ground[4], float dt);

private:
    float lastYaw_ = 0, lastSpeed_ = 0, turning_ = 0, pushing_ = 0;
    bool  known_ = false;
};
// Where wheel i (0..3: front left, front right, rear left, rear right) of a vehicle with this state touches the
// ground (x and z; y = a little above its feet, to ask what carries it there) – a kart has its wheels closer together
Vec3 carWheelSpot(const PlayerState& state, int wheel);

// Figure "car" (rules/SideScroller.h kFigureCar, the look for the movement Drive): a small arcade car of boxes – body
// in the color of the player, cabin with dark windows, four wheels, head and tail lights. feet = middle of the ground
// under it, yaw like the view direction (the front points there). About 4.2 x 1.9 x 1.45 m
void appendCarModel(MeshData& mesh, const Vec3& feet, float yaw, uint32_t color, const CarLook& look = {});

// Any vehicle figure (rules/SideScroller.h isVehicleFigure): the car, or a kart (about 2.6 x 1.5 m, open: a frame of
// tubes, side pods and nose in the color of the player, the engine beside the seat) with its driver at the wheel –
// one of the figures 0..3 in the look of driver (shirt color, look; race = the figure), or the sprout (cel shading:
// into toon, models/SproutModel; without toon the human sits there). The driver sits, steers with the front wheels and
// leans with the kart
void appendVehicleModel(MeshData& mesh, MeshData* toon, uint8_t figure, const Vec3& feet, float yaw, uint32_t color,
                        const CarLook& look, const PlayerPose& driver = {});

// Camp of a faction: banner pole with a cloth in the faction color, stone circle at the foot.
// base = foot point on the terrain, faceYaw = direction the cloth points to
void appendCampBanner(MeshData& mesh, const Vec3& base, float faceYaw, uint32_t color);

// Height above the feet at which the name tag floats (just above the head, depending on the race)
inline float nameTagHeight(Race race) { return raceDef(race).eyeHeight + 0.45f; }
