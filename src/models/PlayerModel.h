#pragma once

#include <cstdint>

#include "rules/Equipment.h"
#include "rules/PlayerMovement.h"
#include "rules/Race.h"
#include "renderer/Camera.h"
#include "math/Math.h"
#include "renderer/MeshData.h"

constexpr float kHurtSeconds = 0.3f; // duration of the flinch after a hit

// Animation state of a figure, carried along over the frames per figure and derived from the movement
struct PlayerAnimation {
    float phase = 0;     // step cycle (radians), one cycle = two steps
    float move = 0;      // 0 = standing, 1 = walking (smoothed)
    float run = 0;       // 0 = walking, 1 = sprinting
    float air = 0;       // 0 = on the ground, 1 = in the air
    float time = 0;      // seconds, for breathing and idling
    float chop = -1;     // seconds since the start of the axe blow (at the base pace kChopInterval), < 0: no blow
    float chopSpeed = 1; // speed of the current blow (dexterity makes it faster, see swingSeconds)
    float hurt = -1;     // seconds since a received hit (short flinch), < 0: none
    bool  chopConnected = false; // the blow hit something: the axe bounces off instead of swinging through

    void update(const PlayerState& state, float frameTime);
    void startChop(float speed = 1) {
        chop = 0;
        chopSpeed = speed;
    }
    bool chopping() const { return chop >= 0; }
    void startHurt() { hurt = 0; }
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
};

// Appends a figure in world coordinates to mesh: skeleton with round, smoothly shaded body parts, face, hair, clothing
// and equipment. For character.frag the material is encoded in the color.
// If it holds a torch, torchFlame contains the position of the flame afterwards (world coordinates), otherwise it stays
// unchanged.
void appendPlayerModel(MeshData& mesh, const PlayerPose& pose, Vec3* torchFlame = nullptr);

// First person: right forearm with the axe in front of the camera (blow by pose.animation.chop, bobbing when walking).
// Sleeve, glove and skin as on the figure. Only if the axe is in the hand.
void appendFirstPersonTool(MeshData& mesh, const Camera& camera, const PlayerPose& pose, Vec3* torchFlame = nullptr);

// Figure "car" (rules/SideScroller.h kFigureCar, the look for the movement Drive): a small arcade car of boxes – body
// in the color of the player, cabin with dark windows, four wheels, head and tail lights. feet = middle of the ground
// under it, yaw like the view direction (the front points there). About 4.2 x 1.9 x 1.45 m
void appendCarModel(MeshData& mesh, const Vec3& feet, float yaw, uint32_t color);

// Camp of a faction: banner pole with a cloth in the faction color, stone circle at the foot.
// base = foot point on the terrain, faceYaw = direction the cloth points to
void appendCampBanner(MeshData& mesh, const Vec3& base, float faceYaw, uint32_t color);

// Height above the feet at which the name tag floats (just above the head, depending on the race)
inline float nameTagHeight(Race race) { return raceDef(race).eyeHeight + 0.45f; }
