#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "core/InputCode.h"

// A finger on the touchscreen (phone) in pixels. began/ended: touched down or lifted in this frame (a lifted finger
// stays in the list for exactly one more frame)
struct Touch {
    uint64_t id = 0;
    float    x = 0, y = 0;
    bool     began = false, ended = false;
};

// Keyboard, mouse and touch state. Filled by the window, read by the game.
// Game input (isKeyDown, mouse motion) only counts while the mouse is captured (game active). Menu input
// (wasKeyPressed, clicks, text) always applies.
class Input {
public:
    // Windows virtual key code, e.g. 'W', VK_SPACE, VK_SHIFT
    bool isKeyDown(int virtualKey) const { return captured_ && passes(virtualKey) && keys_[virtualKey & 0xFF]; }
    bool isMouseCaptured() const { return captured_; }
    // Pointer mode (Window::setMousePointer): the game is active but the mouse is an absolute pointer – its motion turns
    // nothing (mouseDeltaX/Y stay 0), the position counts (mouseX/Y)
    bool isPointer() const { return pointer_; }

    // Mouse motion in the current frame (raw input, unaccelerated)
    float mouseDeltaX() const { return frameDx_; }
    float mouseDeltaY() const { return frameDy_; }

    // --- Menus ---
    // Key was pressed in this frame (including key repeat)
    bool wasKeyPressed(int virtualKey) const { return passes(virtualKey) && framePressed_[virtualKey & 0xFF]; }
    // ... and that is the repeat of a key that is held, no press of its own (a list stops at its end then)
    bool wasKeyRepeated(int virtualKey) const { return wasKeyPressed(virtualKey) && frameRepeated_[virtualKey & 0xFF]; }
    bool isKeyHeld(int virtualKey) const { return passes(virtualKey) && keys_[virtualKey & 0xFF]; } // also without capture
    // Any key was pressed in this frame (editor: something may have changed)
    bool anyKeyPressed() const {
        for (bool pressed : framePressed_)
            if (pressed) return true;
        return false;
    }
    bool textFieldClicked() const { return frameClicked_; } // allow changing fields while text mode blocks gameplay
    bool wasMouseClicked() const { return !textMode_ && frameClicked_; }   // left button pressed
    bool wasMouseReleased() const { return frameReleased_; }               // left button released
    bool isMouseDown() const { return !textMode_ && !mouseHidden_ && frameDown_; } // left button held
    bool wasRightClicked() const { return !textMode_ && frameRightClicked_; }
    // (the middle button and the side buttons "back" and "forward" of a mouse are keys: wasKeyPressed(VK_MBUTTON /
    // VK_XBUTTON1 / VK_XBUTTON2))
    bool isRightMouseDown() const { return !textMode_ && !mouseHidden_ && rightDown_; } // right button held (editor camera)
    // Mouse wheel in the current frame: notches (positive = rotated away from the user)
    float wheel() const { return frameWheel_; }

    // --- Everything that can be bound (core/InputCode.h): keys, buttons of the mouse, the gamepad ---
    // Held – for the game only while it is active (mouse captured), like isKeyDown
    bool isCodeDown(InputCode code) const { return captured_ && isCodeHeld(code); }
    bool isCodeHeld(InputCode code) const { // also without capture
        if (code == input::kMouseLeft) return isMouseDown();
        if (code == input::kMouseRight) return isRightMouseDown();
        if (input::isPad(code))
            return !textMode_ && !swallowed_ && pad_[code - input::kPadFirst] && !padSpent_[code - input::kPadFirst];
        return code > 0 && code < 256 && passes(code) && keys_[code];
    }
    // This press of a gamepad button has done its work (an entry of a menu): it counts as held only after it was let go,
    // so the button that closes a menu is no jump in the game behind it
    void spendPadPress(InputCode code) {
        if (input::isPad(code)) padSpent_[code - input::kPadFirst] = pad_[code - input::kPadFirst];
    }
    // Pressed in this frame (keys: including key repeat)
    bool wasCodePressed(InputCode code) const {
        if (code == input::kMouseLeft) return wasMouseClicked();
        if (code == input::kMouseRight) return wasRightClicked();
        if (input::isPad(code)) return !textMode_ && framePadPressed_[code - input::kPadFirst];
        return code > 0 && code < 256 && wasKeyPressed(code);
    }
    // The first code pressed in this frame, 0 = none (options: "press a key" for a binding)
    InputCode pressedCode() const {
        for (int i = 0; i < input::kPadCodes; ++i)
            if (framePadPressed_[i]) return (InputCode)(input::kPadFirst + i);
        for (int k = 3; k < 256; ++k)
            if (framePressed_[k]) return (InputCode)k;
        return frameClicked_ ? input::kMouseLeft : frameRightClicked_ ? input::kMouseRight : input::kNone;
    }
    // A stick of the gamepad: -1..1, 0 inside the dead zone (input::PadAxis; right and down positive)
    float padAxis(int axis) const { return textMode_ || swallowed_ ? 0.0f : padAxis_[axis]; }
    // The left stick used like the directional pad: one direction at a time (kPadUp, kPadDown, kPadLeft, kPadRight), the
    // sideways ones over the wider angle, so walking never becomes a jump by accident (Bindings: stickSteers_)
    bool isStickDown(InputCode direction) const {
        return captured_ && !textMode_ && !swallowed_ && stickWay_ == direction;
    }
    bool wasStickPressed(InputCode direction) const {
        return !textMode_ && direction >= input::kPadUp && direction <= input::kPadRight &&
               frameStickPressed_[direction - input::kPadUp];
    }
    // The gamepad is what the player uses right now: its last button came after the last key, click or movement of the
    // mouse (hints name its buttons then)
    bool  padActive() const { return padActive_; }
    // The mouse lies untouched since the gamepad was used: its pointer is not shown (Window::setPointerHidden) and points at
    // nothing. Unlike padActive a key does not end this, only the mouse itself: moved, clicked or its wheel turned
    bool  mouseResting() const { return mouseResting_; }
    // What is printed on its buttons: what the device says it is, unless the player chose the pictures (0 = as the device
    // says, else 1 + PadBrand)
    input::PadBrand padBrand() const { return padPictures_ ? (input::PadBrand)(padPictures_ - 1) : padBrand_; }
    void  setPadBrand(input::PadBrand brand) { padBrand_ = brand; }
    int   padPictures() const { return padPictures_; }
    void  choosePadPictures(int choice) { padPictures_ = std::clamp(choice, 0, input::kPadBrands); }
    // The battery of the gamepad: percent, -1 = not known (none there, on a cable without one, or it does not tell). How
    // fine it is depends on the device: steps of ten for those of the PlayStation, four levels for those of the Xbox
    int   padBattery() const { return padBattery_; }
    bool  padCharging() const { return padCharging_; }
    void  setPadBattery(int percent, bool charging = false) { padBattery_ = percent, padCharging_ = charging && percent >= 0; }

    // --- Several gamepads: each has a number (1 .. kPadSlots) that stays with it while it is there and when it comes back ---
    static constexpr int kPadSlots = 8;
    struct PadSlot {
        bool connected = false;
        int  battery = -1; // percent, as padBattery
        bool charging = false;
    };
    PadSlot padSlot(int number) const { return number >= 1 && number <= kPadSlots ? padSlots_[(size_t)number - 1] : PadSlot{}; }
    void    setPadSlot(int number, const PadSlot& state) { padSlots_[(size_t)number - 1] = state; }
    int     padNumber() const { return padNumber_; } // of the one in use, 0 = none
    void    setPadNumber(int number) { padNumber_ = number; }
    // A button of it was pressed or a stick pushed in this frame, also of one that does not count now (PadWishes)
    bool    wasPadTouched(int number) const { return number >= 1 && number <= kPadSlots && (framePadTouched_ >> (number - 1) & 1); }
    void    onPadTouched(int number) { pendingPadTouched_ |= 1u << (number - 1); }
    // Whose turn it is at a computer several people share: asked for anew in every frame, without a wish all of them count
    struct PadWishes {
        int      only = 0;    // just this one counts and is taken to be in use (all, while it is not connected)
        uint32_t ignored = 0; // bit number - 1: this one does not count
        std::array<int32_t, kPadSlots> lights{-1, -1, -1, -1, -1, -1, -1, -1}; // 0xRRGGBB for its lamp, -1 = as it is
    };
    const PadWishes& padWishes() const { return padWishes_; }
    void             wishPads(const PadWishes& wishes) { padWishes_ = wishes; }

    // Lets the gamepad vibrate while it is what the player uses. strong: the heavy motor (a deep rumble), weak: the
    // light one (a fine buzz), 0..1. Effects at the same time do not add up: each motor follows the strongest
    static constexpr float kLongestVibration = 5; // s
    void vibrate(float strong, float weak, float seconds) {
        auto share = [](float v) { return v > 0 ? (v < 1 ? v : 1.0f) : 0.0f; }; // (not a number: 0)
        const Vibration v{share(strong), share(weak), seconds < kLongestVibration ? seconds : kLongestVibration};
        if (!padActive_ || !(v.seconds > 0) || (v.strong <= 0 && v.weak <= 0)) return;
        if (vibrations_.size() < 16) vibrations_.push_back(v);
    }

    // Text mode (chat in the game): keys and clicks only go to the input field – the game only sees Enter, Esc and
    // Backspace (otherwise typing "W" would make you walk). Typed text arrives through typedText
    void setTextMode(bool on) { textMode_ = on; }
    bool textMode() const { return textMode_; }
    // For the field itself: Ctrl with this letter (AltGr is Ctrl + Alt under Windows: it types letters), and a button of
    // the gamepad pressed in this frame
    bool holdsCtrl() const { return keys_[0x11] && !keys_[0x12]; }
    bool wasShortcutPressed(char letter) const { return holdsCtrl() && framePressed_[(uint8_t)letter]; }
    bool wasAnyPadPressed() const { return std::ranges::find(framePadPressed_, true) != framePadPressed_.end(); } // (sticks pushed too)
    bool wasPadPressed(InputCode code) const { return input::isPad(code) && framePadPressed_[code - input::kPadFirst]; }
    float mouseX() const { return mouseHidden_ ? -100000.0f : mouseX_ - originX_; } // pixels in the window
    float mouseY() const { return mouseHidden_ ? -100000.0f : mouseY_ - originY_; }
    // The mouse counts from this corner of the window (the editor shows the game in a section of its window: for the
    // time the game reads the input, its mouse counts from the corner of that section). 0, 0 = the window
    void setOrigin(float x, float y) {
        originX_ = x;
        originY_ = y;
    }
    // An open menu lies above everything (editor): whoever asks after this call sees no mouse, no clicks, no wheel and
    // no pressed keys for the rest of the frame – so nothing below the menu reacts. The menu reads its input before.
    void swallowFrame() {
        swallowKeys();
        swallowMouse();
    }
    // Only keys, typed text and the gamepad: a field has the keyboard, while the mouse goes on elsewhere
    void swallowKeys() {
        swallowed_ = true;
        const bool middle = framePressed_[0x04], back = framePressed_[0x05], forward = framePressed_[0x06];
        framePressed_.fill(false);
        framePressed_[0x04] = middle, framePressed_[0x05] = back, framePressed_[0x06] = forward;
        frameText_.clear();
        framePadPressed_.fill(false);
    }
    // Only the mouse: something small lies above the rest where the pointer is, while the keyboard goes on below
    void swallowMouse() {
        mouseHidden_ = true;
        frameClicked_ = frameReleased_ = frameRightClicked_ = false;
        frameWheel_ = 0;
        framePressed_[0x04] = framePressed_[0x05] = framePressed_[0x06] = false; // middle and side buttons (VK_MBUTTON ...)
    }
    // Text typed in this frame (UTF-8, without control characters)
    const std::string& typedText() const { return frameText_; }

    // --- Touch (phone) ---
    // Fingers of this frame. In menus you tap as with the mouse (SDL turns the first finger into mouse clicks); in the
    // game game/TouchControls evaluates them and injects keys, look and click from them (inject*)
    const std::vector<Touch>& touches() const { return frameTouches_; }
    bool                      touchUsed() const { return touchUsed_; } // one finger seen each (phone, tablet)

    // Like pressed or released keys, mouse motion (in mouse counts) and the left mouse button – from TouchControls
    // One press of a key in this frame, without holding it (gamepad in menus: the directional pad as arrow keys)
    void injectPress(int virtualKey, bool repeated = false) {
        framePressed_[virtualKey & 0xFF] = true;
        frameRepeated_[virtualKey & 0xFF] = repeated;
    }
    void injectKey(int virtualKey, bool down) {
        const int k = virtualKey & 0xFF;
        if (down && !keys_[k]) framePressed_[k] = true;
        keys_[k] = down;
    }
    void injectLook(float dx, float dy) {
        if (!captured_ || pointer_) return;
        frameDx_ += dx;
        frameDy_ += dy;
    }
    void injectMouseButton(bool down) {
        if (down && !mouseDown_) frameClicked_ = true;
        if (!down && mouseDown_) frameReleased_ = true;
        mouseDown_ = frameDown_ = down;
    }

    bool passes(int virtualKey) const {
        const int k = virtualKey & 0xFF;
        return !textMode_ || k == 0x0D || k == 0x1B || k == 0x08 || k == 0x11; // Enter, Esc, Backspace, Ctrl
    }

    // --- called by the window ---
    struct Vibration {
        float strong = 0, weak = 0;
        float seconds = 0; // how much of it is left
    };
    // How the motors run now; dt: s since the last call
    Vibration nextVibration(float dt) {
        Vibration now;
        for (Vibration& v : vibrations_) {
            if (v.strong > now.strong) now.strong = v.strong;
            if (v.weak > now.weak) now.weak = v.weak;
            v.seconds -= dt;
        }
        std::erase_if(vibrations_, [](const Vibration& v) { return v.seconds <= 0; });
        return now;
    }
    void beginFrame() {
        swallowed_ = mouseHidden_ = false;
        frameDx_ = pendingDx_;
        frameDy_ = pendingDy_;
        pendingDx_ = pendingDy_ = 0;
        framePressed_ = pendingPressed_;
        pendingPressed_.fill(false);
        frameRepeated_ = pendingRepeated_;
        pendingRepeated_.fill(false);
        framePadPressed_ = pendingPadPressed_;
        pendingPadPressed_.fill(false);
        framePadTouched_ = pendingPadTouched_;
        pendingPadTouched_ = 0;
        frameStickPressed_ = pendingStickPressed_;
        pendingStickPressed_.fill(false);
        frameClicked_ = pendingClicked_;
        frameReleased_ = pendingReleased_;
        frameDown_ = mouseDown_; // (as of the same moment: a button that is up was released in this frame or before)
        frameRightClicked_ = pendingRightClicked_;
        pendingClicked_ = pendingReleased_ = pendingRightClicked_ = false;
        frameWheel_ = pendingWheel_;
        pendingWheel_ = 0;
        frameText_.swap(pendingText_);
        pendingText_.clear();
        // Fingers: all current ones (including those lifted in this frame), then remove the lifted ones and reset "new"
        frameTouches_ = pendingTouches_;
        std::erase_if(pendingTouches_, [](const Touch& t) { return t.ended; });
        for (Touch& t : pendingTouches_) t.began = false;
    }
    void onFinger(uint64_t id, float x, float y, bool down, bool up) {
        touchUsed_ = true;
        for (Touch& t : pendingTouches_) {
            if (t.id != id || t.ended) continue;
            t.x = x;
            t.y = y;
            if (up) t.ended = true;
            return;
        }
        if (down) pendingTouches_.push_back({id, x, y, true, up});
    }
    void onKey(int virtualKey, bool down) {
        if (down && !keys_[virtualKey & 0xFF]) padActive_ = false; // (not the repeats of one that is held)
        const int k = virtualKey & 0xFF;
        if (down) pendingRepeated_[k] = keys_[k] && (!pendingPressed_[k] || pendingRepeated_[k]);
        keys_[k] = down;
        if (down) pendingPressed_[k] = true;
    }
    void onMouseMove(float dx, float dy) {
        if (!captured_ || pointer_) return;
        pendingDx_ += dx;
        pendingDy_ += dy;
        // (its counts are finer than pixels; where the mouse turns the view there may be no other word of it)
        padMouseDx_ += dx;
        padMouseDy_ += dy;
        if (padMouseDx_ * padMouseDx_ + padMouseDy_ * padMouseDy_ > 40 * 40) padActive_ = mouseResting_ = false;
    }
    // Where the mouse is, without it having been moved there by the player (the window came to the front under it)
    void placeCursor(float x, float y) {
        padMouseX_ += x - mouseX_, padMouseY_ += y - mouseY_;
        mouseX_ = x, mouseY_ = y;
    }
    void onCursor(float x, float y) {
        // (a table that shakes moves the mouse by a pixel: that is not the player. Measured from where it lay when the
        // gamepad was used last, so a slow movement counts too)
        const float dx = x - padMouseX_, dy = y - padMouseY_;
        if (dx * dx + dy * dy > 36) padActive_ = mouseResting_ = false;
        mouseX_ = x;
        mouseY_ = y;
    }
    void onClick(float x, float y) {
        onCursor(x, y);
        pendingClicked_ = true;
        mouseDown_ = true;
        padActive_ = mouseResting_ = false;
    }
    void onRelease(float x, float y) {
        onCursor(x, y);
        if (mouseDown_) pendingReleased_ = true;
        mouseDown_ = false;
        rightDown_ = false;
    }
    void onRightClick(float x, float y) {
        onCursor(x, y);
        pendingRightClicked_ = true;
        rightDown_ = true;
        padActive_ = mouseResting_ = false;
    }
    void onRightRelease() { rightDown_ = false; }
    void onWheel(float steps) {
        pendingWheel_ += steps;
        padActive_ = mouseResting_ = false;
    }
    // Gamepad: a button (input::kPadA ...) and a stick axis (value -1..1 as the device reports it). The directions
    // of the sticks become buttons of their own from here: pushed beyond kStickOn, released below kStickOff
    void onPadButton(InputCode code, bool down) {
        if (!input::isPad(code)) return;
        const int i = code - input::kPadFirst;
        if (down && !pad_[i]) pendingPadPressed_[i] = true;
        // (Letting go is using it too. Only held is not: a gamepad that lies on one of its buttons must not keep the mouse out)
        if (down != pad_[i]) usePad();
        pad_[i] = down;
        if (!down) padSpent_[i] = false;
    }
    void onPadAxis(int axis, float value) {
        if (axis < 0 || axis >= input::kAxisCount) return;
        if (axis >= input::kAxisLeftTrigger) { // a trigger: also a button, held from a third of its way on
            constexpr float kTriggerOn = 0.33f, kTriggerRest = 0.05f;
            padAxis_[axis] = value < kTriggerRest ? 0.0f : value > 1 ? 1.0f : value;
            noteAxis(axis);
            onPadButton(axis == input::kAxisLeftTrigger ? input::kPadLT : input::kPadRT, value > kTriggerOn);
            return;
        }
        // Dead zone: a resting stick is never exactly 0; beyond it the value starts at 0 again (no jump)
        const float size = value < 0 ? -value : value;
        const float live = size <= kStickDead ? 0.0f : (size - kStickDead) / (1.0f - kStickDead);
        padAxis_[axis] = value < 0 ? -live : live;
        noteAxis(axis);
        static constexpr InputCode kDirections[4][2] = { // negative, positive
            {input::kPadLeftStickLeft, input::kPadLeftStickRight},
            {input::kPadLeftStickUp, input::kPadLeftStickDown},
            {input::kPadRightStickLeft, input::kPadRightStickRight},
            {input::kPadRightStickUp, input::kPadRightStickDown},
        };
        for (int side = 0; side < 2; ++side) {
            const InputCode code = kDirections[axis][side];
            const float toward = side == 0 ? -value : value;
            const bool  held = pad_[code - input::kPadFirst];
            if (!held && toward > kStickOn) onPadButton(code, true);
            else if (held && toward < kStickOff) onPadButton(code, false);
        }
        if (axis == input::kAxisLeftX || axis == input::kAxisLeftY) turnStick();
    }
    void onPadGone() { // unplugged, or the window lost the focus: nothing stays held
        padActive_ = mouseResting_ = false;
        pad_.fill(false);
        padSpent_.fill(false);
        padAxis_.fill(0);
        padSeen_.fill(0);
        stickWay_ = input::kNone;
        vibrations_.clear();
    }
    void onChar(char32_t c) {
        if (c < 0x20 || c == 0x7F) return;
        if (c < 0x80) {
            pendingText_ += (char)c;
        } else if (c < 0x800) {
            pendingText_ += (char)(0xC0 | (c >> 6));
            pendingText_ += (char)(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            pendingText_ += (char)(0xE0 | (c >> 12));
            pendingText_ += (char)(0x80 | ((c >> 6) & 0x3F));
            pendingText_ += (char)(0x80 | (c & 0x3F));
        }
    }
    void setCaptured(bool captured) {
        captured_ = captured;
        pendingDx_ = pendingDy_ = frameDx_ = frameDy_ = 0;
    }
    void setPointer(bool pointer) {
        pointer_ = pointer;
        pendingDx_ = pendingDy_ = frameDx_ = frameDy_ = 0;
    }
    void releaseAllKeys() {
        keys_.fill(false);
        onPadGone();
        if (mouseDown_) pendingReleased_ = true;
        mouseDown_ = false;
        rightDown_ = false;
    }

    void usePad() { // it is what the player uses from now on
        padActive_ = mouseResting_ = true;
        padMouseX_ = mouseX_;
        padMouseY_ = mouseY_;
        padMouseDx_ = padMouseDy_ = 0;
    }

private:
    // A stick or trigger in a hand is never quite still: each clear change says that the gamepad is in use. To take over
    // from keyboard and mouse it has to be a little more, but no push to the end
    void noteAxis(int axis) {
        const float change = std::abs(padAxis_[axis] - padSeen_[axis]);
        if (change < (padActive_ ? 0.12f : 0.25f)) return;
        padSeen_[axis] = padAxis_[axis];
        usePad();
    }
    void turnStick() { // which direction the left stick stands for (isStickDown)
        const float x = padAxis_[input::kAxisLeftX], y = padAxis_[input::kAxisLeftY];
        const float across = x < 0 ? -x : x, upright = y < 0 ? -y : y;
        InputCode way = input::kNone;
        if ((across > upright ? across : upright) > (stickWay_ ? 0.25f : 0.4f))
            way = upright > 1.7f * across ? (y < 0 ? input::kPadUp : input::kPadDown) : (x < 0 ? input::kPadLeft : input::kPadRight);
        if (way && way != stickWay_) pendingStickPressed_[way - input::kPadUp] = true;
        stickWay_ = way;
    }

    std::vector<Vibration> vibrations_;
    std::array<bool, 256> keys_{};
    std::array<bool, 256> pendingPressed_{}, framePressed_{};
    std::array<bool, 256> pendingRepeated_{}, frameRepeated_{}; // the press is the repeat of a held key
    bool        captured_ = false;
    bool        pointer_ = false;
    bool        textMode_ = false;
    bool        swallowed_ = false; // swallowFrame: until the next frame
    bool        mouseHidden_ = false; // ... and swallowMouse
    float       pendingDx_ = 0, pendingDy_ = 0;
    float       frameDx_ = 0, frameDy_ = 0;
    float       mouseX_ = -1, mouseY_ = -1;
    float       padMouseX_ = -1, padMouseY_ = -1; // where the mouse lay when the gamepad was used last
    float       padMouseDx_ = 0, padMouseDy_ = 0; // ... and how far it was moved since, in counts of the mouse
    float       originX_ = 0, originY_ = 0; // setOrigin
    bool        pendingClicked_ = false, frameClicked_ = false;
    bool        pendingReleased_ = false, frameReleased_ = false;
    bool        frameDown_ = false;
    bool        pendingRightClicked_ = false, frameRightClicked_ = false;
    bool        mouseDown_ = false;
    bool        rightDown_ = false;
    float       pendingWheel_ = 0, frameWheel_ = 0;
    std::string pendingText_, frameText_;
    std::vector<Touch> pendingTouches_, frameTouches_;
    bool        touchUsed_ = false;
    // Gamepad: buttons and stick directions by code - kPadFirst, the sticks themselves
    static constexpr float kStickDead = 0.18f, kStickOn = 0.5f, kStickOff = 0.35f;
    std::array<bool, input::kPadCodes>     pad_{}, pendingPadPressed_{}, framePadPressed_{}, padSpent_{};
    std::array<float, input::kAxisCount>   padAxis_{};
    std::array<float, input::kAxisCount>   padSeen_{}; // noteAxis: the values that last counted as use
    std::array<bool, 4> pendingStickPressed_{}, frameStickPressed_{}; // by code - kPadUp
    InputCode   stickWay_ = input::kNone;
    bool        padActive_ = false, mouseResting_ = false;
    input::PadBrand padBrand_ = input::PadBrand::Xbox;
    int         padPictures_ = 0;
    int         padBattery_ = -1;
    bool        padCharging_ = false;
    std::array<PadSlot, kPadSlots> padSlots_{};
    int         padNumber_ = 0;
    uint32_t    pendingPadTouched_ = 0, framePadTouched_ = 0; // bit number - 1
    PadWishes   padWishes_;
};
