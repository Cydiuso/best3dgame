#include "game/Player.h"

#include "platform/Keys.h" // VK_SHIFT, VK_SPACE

#include <algorithm>
#include <cctype>
#include <cmath>

#include "world/World.h"
#include "game/Bindings.h"
#include "platform/Input.h"
#include "rules/SideScroller.h"
#include "world/PixelGround.h"

namespace {
constexpr float  kMouseSens = 0.002f;    // rad per mouse count
constexpr int    kMaxStepsPerFrame = 8;  // do not catch up forever after hitches
constexpr size_t kMaxPending = 3 * kTickRate;
constexpr float  kCorrectionDecay = 12.0f; // 1/s
constexpr float  kSnapDistance = 3.0f;     // larger corrections jump immediately

// a comes after b (with wraparound)
bool sequenceAfter(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }

// The keys come from the bindings of the player (game/Bindings.h), never from fixed keys
uint8_t buttonsFrom(const Input& input, const Bindings& keys, bool flying) {
    uint8_t b = flying ? kButtonFly : 0;
    if (flying && input.isKeyDown('Q')) b |= kButtonDown; // (floating is a debug tool: its key is fixed)
    if (keys.held(Command::Forward)) b |= kButtonForward;
    if (keys.held(Command::Back)) b |= kButtonBack;
    if (keys.held(Command::Left)) b |= kButtonLeft;
    if (keys.held(Command::Right)) b |= kButtonRight;
    if (keys.held(Command::Sprint)) b |= kButtonSprint;
    if (keys.held(Command::Jump)) b |= kButtonJump;
    return b;
}

// Side view: left/right, jump and crouch – a jump-and-run needs no more keys ("forward" jumps too: W, arrow up;
// "back" crouches: S, arrow down, the stick down)
uint8_t sideButtonsFrom(const Bindings& keys) {
    uint8_t b = 0;
    if (keys.held(Command::Back)) b |= kButtonDown;
    if (keys.held(Command::Left)) b |= kButtonLeft;
    if (keys.held(Command::Right)) b |= kButtonRight;
    if (keys.held(Command::Jump) || keys.held(Command::Forward)) b |= kButtonJump;
    return b;
}

// Looking around with the right stick of a gamepad: radians per second at full deflection; the square of the
// deflection, so small movements aim finely
constexpr float kPadTurnSpeed = 3.4f, kPadPitchSpeed = 2.2f;
float stickCurve(float v) { return v * std::abs(v); }

Vec3 lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
} // namespace

// Test runner for the side view (--bot): runs to the right. It jumps when the ground ends in front of it, a block is in
// the way or another figure (enemy) is close in front of it, and holds the key while rising (full height).
// This way you can check whether a level can be completed
uint8_t Player::sideBotButtons() const {
    uint8_t b = kButtonRight;
    const Vec3& feet = current_.feet;
    // What lies a bit ahead: a step or wall at body height, or no ground (deeper than drop below the feet)
    auto blocked = [&](float ahead, float drop) {
        const float x = feet.x + ahead;
        float below = -1e9f;
        bool wall = false;
        for (const BoxCollider& box : obstacleBoxes_) {
            if (x < box.minX || x > box.maxX || side_->laneZ < box.minZ || side_->laneZ > box.maxZ) continue;
            wall |= box.top > feet.y + 0.35f && box.bottom < feet.y + 1.8f;
            if (box.top <= feet.y + 0.35f) below = std::max(below, box.top);
        }
        if (const PixelGround* g = obstacleGround_) { // a ground of pixels: a slope steeper than a step, or a chasm
            wall |= g->overlaps(x - 0.05f, feet.y + 0.35f, x + 0.05f, feet.y + 1.8f);
            below = std::max(below, g->surfaceBelow(x - 0.05f, x + 0.05f, feet.y + 0.35f, 1e4f));
        }
        return wall || below < feet.y - drop;
    };
    if (!current_.onGround) {
        if (current_.velY > 0) return (uint8_t)(b | kButtonJump); // hold while rising: full height
        // At the apex with double jump: once more if there is a wall in front or nothing below carries (new press:
        // release for one tick first)
        const bool can = (current_.powers & kPowerDoubleJump) && !(current_.sideFlags & kSideAirJumped);
        if (can && (blocked(0.9f, 5.0f) || blocked(2.5f, 5.0f)) && !(current_.sideFlags & kSideJumpHeld))
            return (uint8_t)(b | kButtonJump);
        return b;
    }
    if (nextSequence_ % 2 == 0) return b; // release the key in between: every jump needs a new press
    // Gap only shortly before the edge (otherwise the jump of short jumpers does not reach across), steps a bit earlier
    bool jump = blocked(0.9f, 0.6f) || blocked(1.6f, 1e9f);
    for (const Vec3& other : obstaclePlayers_) // enemy ahead: over it (or onto it)
        if (other.x > feet.x && other.x - feet.x < 3.2f && std::abs(other.y - feet.y) < 1.5f) jump = true;
    return jump ? (uint8_t)(b | kButtonJump) : b;
}

void Player::reset(const PlayerState& state, bool online) {
    previous_ = current_ = state;
    yaw_ = state.yaw;
    pitch_ = state.pitch;
    accumulator_ = 0;
    pendingTaps_ = 0;
    nextSequence_ = 1;
    lastAck_ = 0;
    online_ = online;
    pending_.clear();
    correction_ = {};
    maxCorrection_ = 0;
}

int Player::update(const Input& input, const Bindings& keys, const World& world, float frameTime) {
    // Looking around (in the side view the running direction determines the view, see below)
    const bool side = side_ && !flying_;
    const bool drive = drive_ && !flying_; // a vehicle: it turns by the steering keys, the mouse only tilts the view
    if (!side) {
        const bool active = input.isMouseCaptured();
        const float padX = active ? stickCurve(input.padAxis(input::kAxisRightX)) * kPadTurnSpeed * frameTime : 0.0f;
        const float padY = active ? stickCurve(input.padAxis(input::kAxisRightY)) * kPadPitchSpeed * frameTime : 0.0f;
        if (!drive) yaw_ += input.mouseDeltaX() * kMouseSens * mouseX_ + padX + (bot_ ? 0.6f * frameTime : 0.0f);
        pitch_ = std::clamp(pitch_ - input.mouseDeltaY() * kMouseSens * mouseY_ - padY, -kPlayerMaxPitch, kPlayerMaxPitch);
        yaw_ = std::remainder(yaw_, 2.0f * kPi);
    }

    correction_ = correction_ * std::exp(-kCorrectionDecay * frameTime);

    // A render frame can contain both edges of an action and no simulation
    // step. Keep that press for exactly the next command in the same context.
    if (!input.isMouseCaptured() || input.textMode() || frozen_) pendingTaps_ = 0;
    else {
        for (size_t a = 0; a < actionCount_ && a < kMaxCharacterActions; ++a)
            if (keys.actionPressed(a)) pendingTaps_ |= (uint16_t)(1u << a);
    }
    accumulator_ = std::min(accumulator_ + frameTime, kTickDt * kMaxStepsPerFrame);
    int steps = 0;
    while (accumulator_ >= kTickDt) {
        accumulator_ -= kTickDt;
        PlayerCommand cmd{
            .sequence = nextSequence_++,
            .yaw = yaw_,
            .pitch = pitch_,
            .buttons = side ? sideButtonsFrom(keys) : buttonsFrom(input, keys, flying_),
        };
        if (side) {
            if (bot_) cmd.buttons = sideBotButtons();
            if (walk_) cmd.buttons = kButtonRight;
        } else if (bot_) {
            cmd.buttons = kButtonForward | ((nextSequence_ / 90) % 3 == 0 ? kButtonSprint : 0) |
                          (nextSequence_ % 150 < 3 ? kButtonJump : 0);
        }
        if (walk_ && !side) cmd.buttons = kButtonForward;
        if (flying_) cmd.buttons |= kButtonFly; // also with --walk/--bot (tests)
        for (size_t a = 0; a < actionCount_ && a < kMaxCharacterActions; ++a) // the own keys of the character
            if (keys.actionHeld(a)) cmd.actions |= (uint16_t)(1u << a);
        cmd.actions |= pendingTaps_;
        pendingTaps_ = 0;
        if (testAction_ >= 0 && testAction_ < kMaxCharacterActions && nextSequence_ % kTickRate < 3)
            cmd.actions |= (uint16_t)(1u << testAction_);
        if (tapTicks_ > 0 && tapAction_ >= 0 && tapAction_ < kMaxCharacterActions && tapTicks_-- > 0)
            cmd.actions |= (uint16_t)(1u << tapAction_);
        if (frozen_) cmd.actions = cmd.buttons = 0;
        previous_ = current_;
        simulatePlayer(current_, cmd, world, race_, obstacles());
        if (online_) {
            pending_.push_back(cmd);
            if (pending_.size() > kMaxPending) pending_.pop_front();
        }
        ++steps;
    }
    if (side) { // view like the figure (to the left or right)
        yaw_ = current_.yaw;
        pitch_ = 0;
    }
    if (drive) { // view along the vehicle, between the last two steps like its position (smooth at any frame rate)
        const float t = accumulator_ / kTickDt;
        yaw_ = std::remainder(previous_.yaw + std::remainder(current_.yaw - previous_.yaw, 2.0f * kPi) * t, 2.0f * kPi);
    }
    return steps;
}

void Player::reconcile(const PlayerState& serverState, uint32_t ackSequence, const World& world, bool teleported) {
    if (!online_) return;
    if (lastAck_ != 0 && !sequenceAfter(ackSequence, lastAck_) && ackSequence != lastAck_) return; // outdated
    lastAck_ = ackSequence;

    while (!pending_.empty() && !sequenceAfter(pending_.front().sequence, ackSequence)) pending_.pop_front();

    // Re-apply all open commands from the acknowledged state (a just-chosen figure already applies)
    PlayerState state = serverState, before = serverState;
    if (pendingPick_ != 255) {
        if (serverState.pick == pendingPick_) pendingPick_ = pendingFigure_ = 255;
        else {
            state.figure = before.figure = pendingFigure_;
            state.pick = before.pick = pendingPick_;
        }
    }
    for (const PlayerCommand& cmd : pending_) {
        before = state;
        simulatePlayer(state, cmd, world, race_, obstacles());
    }

    // Only the server puts you into bed (action LieDown) – the prediction does not predict that: jump like a revival,
    // and it is no prediction error
    if (state.lying != current_.lying) {
        teleported = true;
        if (state.lying) { // just lay down: view towards the foot end (otherwise you might look at the headboard)
            yaw_ = std::remainder(state.yaw + kPi, 2.0f * kPi);
            pitch_ = 0;
        }
    }
    Vec3 jump = current_.feet - state.feet;
    if (!teleported) maxCorrection_ = std::max(maxCorrection_, length(jump));
    if (teleported || length(jump + correction_) > kSnapDistance) correction_ = {};
    else correction_ = correction_ + jump;

    previous_ = before;
    current_ = state;
}

Vec3 Player::shownFeet() const {
    return lerp(previous_.feet, current_.feet, accumulator_ / kTickDt) + correction_;
}

Camera Player::camera() const {
    float t = accumulator_ / kTickDt;
    Camera cam;
    const float eye = raceDef(race_).eyeHeight;
    cam.position = lerp(previous_.feet, current_.feet, t) + correction_ + Vec3{0, eye, 0};
    if (current_.lying) { // lying like the figure (PlayerModel): head towards the bed, upper body raised
        const Vec3 headward{std::sin(current_.yaw), 0, -std::cos(current_.yaw)};
        const float up = eye * std::sin(kLyingTilt) + kLyingLift + 0.12f; // + eyes above the body axis
        cam.position = current_.feet + correction_ + headward * (eye * std::cos(kLyingTilt)) + Vec3{0, up, 0};
    }
    cam.yaw = yaw_;
    cam.pitch = pitch_;
    return cam;
}
