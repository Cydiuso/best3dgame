#include "game/PlayerMovement.h"

#include <algorithm>
#include <cmath>

#include "game/World.h"

namespace {
constexpr float kRadius      = 0.35f;  // Kollisionsradius
constexpr float kWalkSpeed   = 5.0f;   // m/s
constexpr float kSprintSpeed = 9.0f;   // m/s
constexpr float kWaterSlow   = 0.5f;   // Faktor beim Waten
constexpr float kAccel       = 12.0f;  // wie schnell die Zielgeschwindigkeit erreicht wird
constexpr float kGravity     = 20.0f;  // m/s² (etwas mehr als real, fühlt sich knackiger an)
constexpr float kJumpSpeed   = 7.0f;   // m/s -> Sprunghöhe v²/2g ≈ 1,2 m
constexpr float kGroundSnap  = 0.4f;   // bergab am Boden bleiben, solange der Abstand kleiner ist

float axis(uint8_t buttons, uint8_t positive, uint8_t negative) {
    return ((buttons & positive) ? 1.0f : 0.0f) - ((buttons & negative) ? 1.0f : 0.0f);
}
} // namespace

float PlayerState::horizontalSpeed() const { return std::sqrt(velForward * velForward + velRight * velRight); }

PlayerState spawnPlayerState(const World& world, float x, float z, float yaw, float pitch) {
    PlayerState s;
    x = std::clamp(x, -World::kPlayerLimit, World::kPlayerLimit);
    z = std::clamp(z, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet = {x, world.terrain().heightAt(x, z), z};
    s.yaw = yaw;
    s.pitch = std::clamp(pitch, -kPlayerMaxPitch, kPlayerMaxPitch);
    return s;
}

void simulatePlayer(PlayerState& s, const PlayerCommand& cmd, const World& world, Race race, float dt) {
    const Terrain& terrain = world.terrain();
    const RaceDef& traits = raceDef(race);

    // Blickrichtung kommt fertig vom Client (Maus wird dort pro Bild ausgewertet)
    s.yaw = std::isfinite(cmd.yaw) ? std::remainder(cmd.yaw, 2.0f * kPi) : s.yaw;
    s.pitch = std::isfinite(cmd.pitch) ? std::clamp(cmd.pitch, -kPlayerMaxPitch, kPlayerMaxPitch) : s.pitch;

    // Zielgeschwindigkeit aus WASD, diagonal nicht schneller
    float fwd = axis(cmd.buttons, kButtonForward, kButtonBack);
    float right = axis(cmd.buttons, kButtonRight, kButtonLeft);

    // Sprinten kostet Ausdauer; wer schon sprintet, darf bis 0 weiterlaufen, neu loslegen erst mit etwas Vorrat
    const bool wantsSprint = (cmd.buttons & kButtonSprint) && (fwd != 0 || right != 0);
    const bool alreadyFast = s.horizontalSpeed() > kWalkSpeed * traits.moveSpeed * 1.05f;
    const bool sprinting = wantsSprint && s.stamina > 0 && (alreadyFast || s.stamina >= kSprintStartStamina);
    if (sprinting) s.stamina = (uint16_t)std::max(0, (int)s.stamina - kSprintStaminaPerTick);
    else s.stamina = (uint16_t)std::min(kMaxStamina, (int)s.stamina + kStaminaRegenPerTick);

    float speed = (sprinting ? kSprintSpeed : kWalkSpeed) * traits.moveSpeed;
    if (s.onGround && terrain.isUnderWater(s.feet.x, s.feet.z)) speed *= kWaterSlow;
    float len = std::sqrt(fwd * fwd + right * right);
    if (len > 0) {
        fwd = fwd / len * speed;
        right = right / len * speed;
    }

    // sanftes Beschleunigen/Abbremsen
    float k = 1.0f - std::exp(-kAccel * dt);
    s.velForward += (fwd - s.velForward) * k;
    s.velRight += (right - s.velRight) * k;

    // Waagerecht bewegen, dann aus Baumstämmen herausschieben
    float sy = std::sin(s.yaw), cy = std::cos(s.yaw);
    s.feet.x += (sy * s.velForward + cy * s.velRight) * dt;
    s.feet.z += (-cy * s.velForward + sy * s.velRight) * dt;
    world.resolveCollision(s.feet, kRadius);
    s.feet.x = std::clamp(s.feet.x, -World::kPlayerLimit, World::kPlayerLimit);
    s.feet.z = std::clamp(s.feet.z, -World::kPlayerLimit, World::kPlayerLimit);

    // Springen und Schwerkraft
    if (s.onGround && (cmd.buttons & kButtonJump) && s.stamina >= kJumpStamina) {
        s.velY = kJumpSpeed * traits.jumpSpeed;
        s.onGround = false;
        s.stamina = (uint16_t)(s.stamina - kJumpStamina);
    }
    s.velY -= kGravity * dt;
    s.feet.y += s.velY * dt;

    float ground = terrain.heightAt(s.feet.x, s.feet.z);
    if (s.feet.y <= ground) {                                    // gelandet oder bergauf
        s.feet.y = ground;
        s.velY = 0;
        s.onGround = true;
    } else if (s.onGround && s.feet.y - ground < kGroundSnap) { // bergab: am Boden kleben
        s.feet.y = ground;
        s.velY = 0;
    } else {
        s.onGround = false;
    }
}
