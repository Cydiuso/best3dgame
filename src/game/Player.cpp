#include "game/Player.h"

#include "platform/Keys.h" // VK_SHIFT, VK_SPACE

#include <algorithm>
#include <cmath>

#include "world/World.h"
#include "platform/Input.h"

namespace {
constexpr float  kMouseSens = 0.002f;    // rad pro Mauszähler
constexpr int    kMaxStepsPerFrame = 8;  // nach Hängern nicht ewig nachholen
constexpr size_t kMaxPending = 3 * kTickRate;
constexpr float  kCorrectionDecay = 12.0f; // 1/s
constexpr float  kSnapDistance = 3.0f;     // größere Korrekturen springen sofort

// a liegt nach b (mit Überlauf)
bool sequenceAfter(uint32_t a, uint32_t b) { return a != b && a - b < 0x80000000u; }

uint8_t buttonsFrom(const Input& input, bool flying) {
    uint8_t b = flying ? kButtonFly : 0;
    if (flying && input.isKeyDown('Q')) b |= kButtonDown;
    if (input.isKeyDown('W')) b |= kButtonForward;
    if (input.isKeyDown('S')) b |= kButtonBack;
    if (input.isKeyDown('A')) b |= kButtonLeft;
    if (input.isKeyDown('D')) b |= kButtonRight;
    if (input.isKeyDown(VK_SHIFT)) b |= kButtonSprint;
    if (input.isKeyDown(VK_SPACE)) b |= kButtonJump;
    return b;
}

Vec3 lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
} // namespace

void Player::reset(const PlayerState& state, bool online) {
    previous_ = current_ = state;
    yaw_ = state.yaw;
    pitch_ = state.pitch;
    accumulator_ = 0;
    nextSequence_ = 1;
    lastAck_ = 0;
    online_ = online;
    pending_.clear();
    correction_ = {};
    maxCorrection_ = 0;
}

int Player::update(const Input& input, const World& world, float frameTime) {
    // Umsehen
    yaw_ += input.mouseDeltaX() * kMouseSens + (bot_ ? 0.6f * frameTime : 0.0f);
    pitch_ = std::clamp(pitch_ - input.mouseDeltaY() * kMouseSens, -kPlayerMaxPitch, kPlayerMaxPitch);
    yaw_ = std::remainder(yaw_, 2.0f * kPi);

    correction_ = correction_ * std::exp(-kCorrectionDecay * frameTime);

    accumulator_ = std::min(accumulator_ + frameTime, kTickDt * kMaxStepsPerFrame);
    int steps = 0;
    while (accumulator_ >= kTickDt) {
        accumulator_ -= kTickDt;
        PlayerCommand cmd{
            .sequence = nextSequence_++,
            .yaw = yaw_,
            .pitch = pitch_,
            .buttons = buttonsFrom(input, flying_),
        };
        if (bot_) {
            cmd.buttons = kButtonForward | ((nextSequence_ / 90) % 3 == 0 ? kButtonSprint : 0) |
                          (nextSequence_ % 150 < 3 ? kButtonJump : 0);
        }
        if (walk_) cmd.buttons = kButtonForward;
        if (flying_) cmd.buttons |= kButtonFly; // auch mit --walk/--bot (Tests)
        if (frozen_) cmd.buttons = 0;
        previous_ = current_;
        simulatePlayer(current_, cmd, world, race_, obstacles());
        if (online_) {
            pending_.push_back(cmd);
            if (pending_.size() > kMaxPending) pending_.pop_front();
        }
        ++steps;
    }
    return steps;
}

void Player::reconcile(const PlayerState& serverState, uint32_t ackSequence, const World& world, bool teleported) {
    if (!online_) return;
    if (lastAck_ != 0 && !sequenceAfter(ackSequence, lastAck_) && ackSequence != lastAck_) return; // veraltet
    lastAck_ = ackSequence;

    while (!pending_.empty() && !sequenceAfter(pending_.front().sequence, ackSequence)) pending_.pop_front();

    // Vom bestätigten Zustand aus alle offenen Befehle erneut anwenden
    PlayerState state = serverState, before = serverState;
    for (const PlayerCommand& cmd : pending_) {
        before = state;
        simulatePlayer(state, cmd, world, race_, obstacles());
    }

    Vec3 jump = current_.feet - state.feet;
    if (!teleported) maxCorrection_ = std::max(maxCorrection_, length(jump));
    if (teleported || length(jump + correction_) > kSnapDistance) correction_ = {};
    else correction_ = correction_ + jump;

    previous_ = before;
    current_ = state;
}

Camera Player::camera() const {
    float t = accumulator_ / kTickDt;
    Camera cam;
    cam.position = lerp(previous_.feet, current_.feet, t) + correction_ + Vec3{0, raceDef(race_).eyeHeight, 0};
    cam.yaw = yaw_;
    cam.pitch = pitch_;
    return cam;
}
