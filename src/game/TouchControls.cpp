#include "game/TouchControls.h"

#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

namespace {
// Rotation when swiping: a swipe over the whole screen height rotates this far (radians) – independent of the
// resolution of the phone
constexpr float kLookRadiansPerHeight = 2.4f;
constexpr float kRadiansPerMouseCount = 0.002f; // like kMouseSens in Player.cpp: Input computes in mouse counts
constexpr float kStickDeadZone = 0.3f;          // share of the radius without movement (calm thumb)
constexpr float kStickDiagonal = 0.38f;         // ~sin 22.5°: from here the secondary direction counts (eight directions)
constexpr float kSprintBeyond = 1.25f;          // pulled this far beyond the ring = sprint
constexpr float kButtonGrab = 1.2f;             // buttons react a bit outside their circle (thick thumbs)
constexpr float kStickZone = 0.45f;             // left share of the width in which a thumb grabs the stick

// Colors: dark, semi-transparent areas with a bronze border like the rest of the UI (UiColor), lighter when pressed
constexpr uint32_t kFill = 0x14100C70;
constexpr uint32_t kFillPressed = 0x6E4424B0; // UiColor::kButtonHot, more transparent
constexpr uint32_t kRim = 0x5A4632C0;         // UiColor::kPanelBorder, more transparent
constexpr uint32_t kKnob = 0xF2EBDD90;        // UiColor::kText, transparent

// Circle or ring made of horizontal strips (the UI only knows rectangles)
void disc(Overlay& o, float cx, float cy, float r, uint32_t rgba) {
    const int strips = std::max(12, (int)(r / 2.0f));
    const float h = 2.0f * r / (float)strips;
    for (int i = 0; i < strips; ++i) {
        const float y = cy - r + (float)i * h, dy = y + 0.5f * h - cy;
        const float half = std::sqrt(std::max(r * r - dy * dy, 0.0f));
        o.rect(cx - half, y, 2.0f * half, h, rgba);
    }
}
void ring(Overlay& o, float cx, float cy, float r, float thickness, uint32_t rgba) {
    const int strips = std::max(12, (int)(r / 2.0f));
    const float h = 2.0f * r / (float)strips, inner = r - thickness;
    for (int i = 0; i < strips; ++i) {
        const float y = cy - r + (float)i * h, dy = y + 0.5f * h - cy;
        const float outer = std::sqrt(std::max(r * r - dy * dy, 0.0f));
        if (std::abs(dy) >= inner) {
            o.rect(cx - outer, y, 2.0f * outer, h, rgba);
            continue;
        }
        const float in = std::sqrt(inner * inner - dy * dy);
        o.rect(cx - outer, y, outer - in, h, rgba);
        o.rect(cx + in, y, outer - in, h, rgba);
    }
}
} // namespace

void TouchControls::layout(float width, float height, float s) {
    width_ = width;
    height_ = height;
    scale_ = s;
    stickRadius_ = 80 * s;
    stickHomeX_ = 200 * s;
    stickHomeY_ = height - 190 * s;
    // Right hand: the large attack button under the thumb, the others in an arc around it
    buttons_ = {{
        {Control::Attack, width - 140 * s, height - 170 * s, 66 * s, trKey("Attack"), 0},
        {Control::Jump, width - 285 * s, height - 105 * s, 46 * s, trKey("Jump"), 0x20},
        {Control::Use, width - 270 * s, height - 270 * s, 42 * s, trKey("Use"), 'E'},
        {Control::Menu, width * 0.5f - 52 * s, 42 * s, 30 * s, trKey("Menu"), 0x1B},
        {Control::Bag, width * 0.5f + 52 * s, 42 * s, 30 * s, trKey("Bag"), 'C'},
    }};
}

const TouchControls::Button* TouchControls::button(Control control) const {
    for (const Button& b : buttons_)
        if (b.control == control) return &b;
    return nullptr;
}

bool TouchControls::held(Control control) const {
    return std::ranges::any_of(fingers_, [&](const Finger& f) { return f.control == control; });
}

TouchControls::Control TouchControls::controlAt(float x, float y) const {
    for (const Button& b : buttons_) {
        const float dx = x - b.x, dy = y - b.y, grab = b.r * kButtonGrab;
        if (dx * dx + dy * dy <= grab * grab) return b.control;
    }
    // Left side: stick (a second finger there rotates the camera), otherwise camera
    if (x < width_ * kStickZone && !held(Control::Stick)) return Control::Stick;
    return Control::Look;
}

void TouchControls::releaseAll(Input& input) {
    for (size_t i = 0; i < kKeys.size(); ++i)
        if (sentKeys_[i]) input.injectKey(kKeys[i], false);
    if (sentMouse_) input.injectMouseButton(false);
    sentKeys_.fill(false);
    sentMouse_ = false;
    fingers_.clear();
    knobX_ = knobY_ = 0;
    sprinting_ = false;
}

void TouchControls::update(Input& input, float width, float height, float scale, bool playing) {
    const bool wasActive = active_;
    active_ = playing && input.touchUsed();
    if (!active_) {
        if (wasActive) releaseAll(input);
        return;
    }
    layout(width, height, scale);
    // Just switched into the game: a tap in the menu may have left the mouse button pressed (the release already came
    // in the game and was not passed on) – otherwise the first attack would give no click
    if (!wasActive) input.injectMouseButton(false);

    // Assign fingers: when touching down, the spot decides what it controls until lifted. Fingers that were already
    // down before the game (tapping "Weiterspielen") are ignored
    const float lookScale = kLookRadiansPerHeight / std::max(height, 1.0f) / kRadiansPerMouseCount;
    for (const Touch& t : input.touches()) {
        auto it = std::ranges::find(fingers_, t.id, &Finger::id);
        if (it == fingers_.end()) {
            if (!t.began) continue;
            const Control c = controlAt(t.x, t.y);
            if (c == Control::Stick) { // the stick appears under the thumb, fully on the screen
                stickX_ = std::clamp(t.x, stickRadius_ * 1.2f, width * kStickZone);
                stickY_ = std::clamp(t.y, height * 0.3f, height - stickRadius_ * 1.2f);
            }
            fingers_.push_back({t.id, c, t.x, t.y});
            it = fingers_.end() - 1;
        }
        Finger& f = *it;
        // Camera: swiping (also with the thumb on the attack button, as in shooters)
        if (f.control == Control::Look || f.control == Control::Attack)
            input.injectLook((t.x - f.lastX) * lookScale, (t.y - f.lastY) * lookScale);
        if (f.control == Control::Stick) {
            const float dx = t.x - stickX_, dy = t.y - stickY_;
            const float length = std::sqrt(dx * dx + dy * dy);
            const float shown = std::min(length, stickRadius_) / std::max(length, 1e-3f);
            knobX_ = dx * shown;
            knobY_ = dy * shown;
            sprinting_ = length > stickRadius_ * kSprintBeyond;
        }
        f.lastX = t.x;
        f.lastY = t.y;
    }
    // Requested keys: stick direction in eight directions, buttons while a finger lies on them – also a finger that has
    // already lifted again in this frame (short tap at few frames per second): the button then counts as pressed for
    // exactly one frame
    std::array<bool, kKeys.size()> want{};
    const float length = std::sqrt(knobX_ * knobX_ + knobY_ * knobY_);
    if (length > stickRadius_ * kStickDeadZone) {
        const float nx = knobX_ / length, ny = knobY_ / length;
        want[0] = ny < -kStickDiagonal; // W: up
        want[1] = nx < -kStickDiagonal; // A
        want[2] = ny > kStickDiagonal;  // S
        want[3] = nx > kStickDiagonal;  // D
        want[4] = sprinting_;           // Shift
    }
    want[5] = held(Control::Jump);
    want[6] = held(Control::Use);
    want[7] = held(Control::Menu);
    want[8] = held(Control::Bag);
    for (size_t i = 0; i < kKeys.size(); ++i)
        if (want[i] != sentKeys_[i]) input.injectKey(kKeys[i], want[i]);
    sentKeys_ = want;
    const bool attack = held(Control::Attack);
    if (attack != sentMouse_) input.injectMouseButton(attack);
    sentMouse_ = attack;

    // Remove lifted and vanished fingers (e.g. system gesture) for the next frame
    std::erase_if(fingers_, [&](const Finger& f) {
        const auto t = std::ranges::find(input.touches(), f.id, &Touch::id);
        return t == input.touches().end() || t->ended;
    });
    if (!held(Control::Stick)) { // knob back to the center (only becomes "no direction" in the next frame)
        knobX_ = knobY_ = 0;
        sprinting_ = false;
    }
}

void TouchControls::draw(Overlay& o) const {
    if (!active_) return;
    const float s = scale_;
    // Stick: rests at the bottom left, if a thumb lies on it, where it touched down
    const bool stick = held(Control::Stick);
    const float cx = stick ? stickX_ : stickHomeX_, cy = stick ? stickY_ : stickHomeY_;
    disc(o, cx, cy, stickRadius_, kFill);
    ring(o, cx, cy, stickRadius_, 3 * s, sprinting_ ? UiColor::kAccent : kRim);
    disc(o, cx + knobX_, cy + knobY_, stickRadius_ * 0.42f, sprinting_ ? UiColor::kAccent : kKnob);

    for (const Button& b : buttons_) {
        const bool pressed = held(b.control);
        disc(o, b.x, b.y, b.r, pressed ? kFillPressed : kFill);
        ring(o, b.x, b.y, b.r, 3 * s, pressed ? UiColor::kAccent : kRim);
        const float textScale = s * (b.r > 40 * s ? 1.0f : 0.8f);
        o.textCentered(b.x, b.y - Overlay::lineHeight(textScale) * 0.5f, tr(b.label), UiColor::kText, textScale, true,
                       FontStyle::Bold);
    }
}
