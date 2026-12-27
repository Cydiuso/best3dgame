#pragma once

#include <array>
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
    bool isMouseDown() const { return !textMode_ && !mouseHidden_ && mouseDown_; } // left button held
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
        if (input::isPad(code)) return !textMode_ && !swallowed_ && pad_[code - input::kPadFirst];
        return code > 0 && code < 256 && passes(code) && keys_[code];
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
    // The gamepad is what the player uses right now: its last button came after the last key or click (hints name
    // its buttons then)
    bool  padActive() const { return padActive_; }

    // Text mode (chat in the game): keys and clicks only go to the input field – the game only sees Enter, Esc and
    // Backspace (otherwise typing "W" would make you walk). Typed text arrives through typedText
    void setTextMode(bool on) { textMode_ = on; }
    bool textMode() const { return textMode_; }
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
        swallowed_ = true;
        swallowMouse();
        framePressed_.fill(false);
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
    void injectPress(int virtualKey) { framePressed_[virtualKey & 0xFF] = true; }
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
        mouseDown_ = down;
    }

    bool passes(int virtualKey) const {
        const int k = virtualKey & 0xFF;
        return !textMode_ || k == 0x0D || k == 0x1B || k == 0x08 || k == 0x11; // Enter, Esc, Backspace, Ctrl
    }

    // --- called by the window ---
    void beginFrame() {
        swallowed_ = mouseHidden_ = false;
        frameDx_ = pendingDx_;
        frameDy_ = pendingDy_;
        pendingDx_ = pendingDy_ = 0;
        framePressed_ = pendingPressed_;
        pendingPressed_.fill(false);
        framePadPressed_ = pendingPadPressed_;
        pendingPadPressed_.fill(false);
        frameClicked_ = pendingClicked_;
        frameReleased_ = pendingReleased_;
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
        keys_[virtualKey & 0xFF] = down;
        if (down) pendingPressed_[virtualKey & 0xFF] = true;
        if (down) padActive_ = false;
    }
    void onMouseMove(float dx, float dy) {
        if (!captured_ || pointer_) return;
        pendingDx_ += dx;
        pendingDy_ += dy;
    }
    void onCursor(float x, float y) {
        mouseX_ = x;
        mouseY_ = y;
    }
    void onClick(float x, float y) {
        onCursor(x, y);
        pendingClicked_ = true;
        mouseDown_ = true;
        padActive_ = false;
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
    }
    void onRightRelease() { rightDown_ = false; }
    void onWheel(float steps) { pendingWheel_ += steps; }
    // Gamepad: a button (input::kPadA ...) and a stick axis (value -1..1 as the device reports it). The directions
    // of the sticks become buttons of their own from here: pushed beyond kStickOn, released below kStickOff
    void onPadButton(InputCode code, bool down) {
        if (!input::isPad(code)) return;
        const int i = code - input::kPadFirst;
        if (down && !pad_[i]) pendingPadPressed_[i] = true;
        if (down) padActive_ = true;
        pad_[i] = down;
    }
    void onPadAxis(int axis, float value) {
        if (axis < 0 || axis >= input::kAxisCount) return;
        // Dead zone: a resting stick is never exactly 0; beyond it the value starts at 0 again (no jump)
        const float size = value < 0 ? -value : value;
        const float live = size <= kStickDead ? 0.0f : (size - kStickDead) / (1.0f - kStickDead);
        padAxis_[axis] = value < 0 ? -live : live;
        static constexpr InputCode kDirections[input::kAxisCount][2] = { // negative, positive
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
    }
    void onPadGone() { // unplugged: nothing stays held
        pad_.fill(false);
        padAxis_.fill(0);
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
        pad_.fill(false);
        padAxis_.fill(0);
        if (mouseDown_) pendingReleased_ = true;
        mouseDown_ = false;
        rightDown_ = false;
    }

private:
    std::array<bool, 256> keys_{};
    std::array<bool, 256> pendingPressed_{}, framePressed_{};
    bool        captured_ = false;
    bool        pointer_ = false;
    bool        textMode_ = false;
    bool        swallowed_ = false; // swallowFrame: until the next frame
    bool        mouseHidden_ = false; // ... and swallowMouse
    float       pendingDx_ = 0, pendingDy_ = 0;
    float       frameDx_ = 0, frameDy_ = 0;
    float       mouseX_ = -1, mouseY_ = -1;
    float       originX_ = 0, originY_ = 0; // setOrigin
    bool        pendingClicked_ = false, frameClicked_ = false;
    bool        pendingReleased_ = false, frameReleased_ = false;
    bool        pendingRightClicked_ = false, frameRightClicked_ = false;
    bool        mouseDown_ = false;
    bool        rightDown_ = false;
    float       pendingWheel_ = 0, frameWheel_ = 0;
    std::string pendingText_, frameText_;
    std::vector<Touch> pendingTouches_, frameTouches_;
    bool        touchUsed_ = false;
    // Gamepad: buttons and stick directions by code - kPadFirst, the sticks themselves
    static constexpr float kStickDead = 0.18f, kStickOn = 0.5f, kStickOff = 0.35f;
    std::array<bool, input::kPadCodes>     pad_{}, pendingPadPressed_{}, framePadPressed_{};
    std::array<float, input::kAxisCount>   padAxis_{};
    bool        padActive_ = false;
};
