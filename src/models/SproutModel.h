#pragma once

#include "math/Math.h"
#include "models/PlayerModel.h" // PlayerAnimation
#include "renderer/MeshData.h"

// Figure in anime style after the user's concept image ("Sprössling"): girl with fluffy brown hair, green headband with
// two leaves, open brown jacket with a green hood and leaf patches, cream shirt, short brown trousers with a green
// belt, fingerless gloves and green-brown sneakers.
// Colors from the palette of the image (#99AF5D, #634334, #76503D, #EDDCC9). Own proportions (~1.52 m, large head, long
// legs), not adapted to the player figures. High resolution (many cross-sections) – meant for the model viewer, not for
// many figures at once.
//
// Drawn with toon.vert/toon.frag (cel shading, material in the red channel) and back-face culling; the mesh already
// contains its outline hull. Stands at feet and looks along -z at yaw = 0.
// Pose: angles in radians about the transverse axis, positive = forwards. Index 0 = right side of the figure (-x), 1 =
// left.
// Legs swing at the hip, knees bend backwards; arms swing at the shoulder, elbows bend forwards; lean tilts the whole
// body forwards about the feet, lift raises it (m). All 0 = the pose of the concept image
struct SproutPose {
    float leg[2] = {0, 0}, knee[2] = {0, 0};
    float arm[2] = {0, 0}, elbow[2] = {0, 0};
    float lean = 0, lift = 0;
};
void appendSproutModel(MeshData& mesh, const Vec3& feet, float yaw, const SproutPose& pose = {});

// Pose from the animation of a player figure (step cycle, running, jump – PlayerModel.h): legs and arms swing opposite
// to each other, in a jump it pulls up one knee and raises the arms
SproutPose sproutPoseFrom(const PlayerAnimation& animation);

// As a player figure (side view): rebuilt every frame in the pose of the animation (many cross-sections – costs some
// CPU per sprout in the picture)
void appendSproutFigure(MeshData& toon, const Vec3& feet, float yaw, const PlayerAnimation& animation);

// At the wheel of a kart: the middle of her hips on the seat, tilted with the kart (pitch nose up, roll right side
// down), legs stretched forwards, hands on the wheel turned by steer (radians)
void appendSproutSeated(MeshData& toon, const Vec3& seat, float yaw, float pitch, float roll, float steer);
