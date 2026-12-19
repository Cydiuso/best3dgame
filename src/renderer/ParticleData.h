#pragma once

#include <cstdint>

#include "math/Math.h"

// Particles of the ambience (src/effects/Ambience.h): fog banks, falling leaves, birds, insects, fireflies.
// Quads face the camera, lie on the ground or follow a struck surface. particle.frag draws the shape per kind.
enum class ParticleKind : uint8_t {
    Fog,        // soft fog bank (wide, faded out at the bottom)
    Leaf,       // falling leaf, tumbles (phase)
    LeafGround, // landed leaf, lies flat
    Bird,       // bird silhouette, wing beat (phase), flies in direction angle
    Firefly,    // firefly: glows (additive), alpha = brightness
    Gnat,       // midge: dark dot
    Butterfly,  // butterfly, wing beat (phase), flies in direction angle
    Beetle,     // beetle, crawls flat on the ground in direction angle
    Flame,      // flame tongue (torch): glows (additive), wide at the bottom, pointed at the top; phase = flicker
    Rain,       // rain drop: thin streak along its fall, slanted towards angle (as Bird) by phase (m sideways per m down)
    BulletHole, // surface decal: color = unit normal, angle = shot azimuth in its plane, phase = stretch
};

// Must match the inputs of shaders/particle.vert (48 bytes)
struct ParticleInstance {
    Vec3  position;  // center (m)
    float size;      // half edge length (m)
    Vec3  color;     // base color (linear)
    float alpha;     // opacity 0..1 (firefly: brightness)
    float kind;      // ParticleKind
    float angle;     // radians: leaf = rotation in the picture; bird/butterfly/beetle/lying leaf = direction about
                     // the vertical axis (0 = +z)
    float phase;     // animation 0..1 (wing beat, tumbling); rain: lean (m sideways per m down)
    float seed;      // random value 0..1 per particle (pattern)
};
static_assert(sizeof(ParticleInstance) == 48);

// A box of mist of the map (scene/Scene.h SceneFog), drawn after the water and before the particles; must match the
// inputs of shaders/fogvolume.vert (48 bytes)
struct FogVolumeInstance {
    Vec3  center;   // middle of the box (m)
    float yaw;      // radians about the vertical axis
    Vec3  half;     // half extents along its own axes (m)
    float density;  // optical depth straight down through the box
    Vec3  color;    // linear
    float unused = 0;
};
static_assert(sizeof(FogVolumeInstance) == 48);
