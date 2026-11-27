#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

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
    bool wasMouseClicked() const { return !textMode_ && frameClicked_; }   // left button pressed
    bool wasMouseReleased() const { return frameReleased_; }               // left button released
    bool isMouseDown() const { return !textMode_ && !swallowed_ && mouseDown_; } // left button held
    bool wasRightClicked() const { return !textMode_ && frameRightClicked_; }
    // (the middle button and the side buttons "back" and "forward" of a mouse are keys: wasKeyPressed(VK_MBUTTON /
    // VK_XBUTTON1 / VK_XBUTTON2))
    bool isRightMouseDown() const { return !textMode_ && !swallowed_ && rightDown_; } // right button held (editor camera)
    // Mouse wheel in the current frame: notches (positive = rotated away from the user)
    float wheel() const { return frameWheel_; }

    // Text mode (chat in the game): keys and clicks only go to the input field – the game only sees Enter, Esc and
    // Backspace (otherwise typing "W" would make you walk). Typed text arrives through typedText
    void setTextMode(bool on) { textMode_ = on; }
    bool textMode() const { return textMode_; }
    float mouseX() const { return swallowed_ ? -100000.0f : mouseX_; } // pixels in the window
    float mouseY() const { return swallowed_ ? -100000.0f : mouseY_; }
    // An open menu lies above everything (editor): whoever asks after this call sees no mouse, no clicks, no wheel and
    // no pressed keys for the rest of the frame – so nothing below the menu reacts. The menu reads its input before.
    void swallowFrame() {
        swallowed_ = true;
        framePressed_.fill(false);
        frameClicked_ = frameReleased_ = frameRightClicked_ = false;
        frameWheel_ = 0;
        frameText_.clear();
    }
    // Text typed in this frame (UTF-8, without control characters)
    const std::string& typedText() const { return frameText_; }

    // --- Touch (phone) ---
    // Fingers of this frame. In menus you tap as with the mouse (SDL turns the first finger into mouse clicks); in the
    // game game/TouchControls evaluates them and injects keys, look and click from them (inject*)
    const std::vector<Touch>& touches() const { return frameTouches_; }
    bool                      touchUsed() const { return touchUsed_; } // one finger seen each (phone, tablet)

    // Like pressed or released keys, mouse motion (in mouse counts) and the left mouse button – from TouchControls
    void injectKey(int virtualKey, bool down) {
        const int k = virtualKey & 0xFF;
        if (down && !keys_[k]) framePressed_[k] = true;
        keys_[k] = down;
    }
    void injectLook(float dx, float dy) {
        if (!captured_) return;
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
        swallowed_ = false;
        frameDx_ = pendingDx_;
        frameDy_ = pendingDy_;
        pendingDx_ = pendingDy_ = 0;
        framePressed_ = pendingPressed_;
        pendingPressed_.fill(false);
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
    }
    void onMouseMove(float dx, float dy) {
        if (!captured_) return;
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
    void releaseAllKeys() {
        keys_.fill(false);
        if (mouseDown_) pendingReleased_ = true;
        mouseDown_ = false;
        rightDown_ = false;
    }

private:
    std::array<bool, 256> keys_{};
    std::array<bool, 256> pendingPressed_{}, framePressed_{};
    bool        captured_ = false;
    bool        textMode_ = false;
    bool        swallowed_ = false; // swallowFrame: until the next frame
    float       pendingDx_ = 0, pendingDy_ = 0;
    float       frameDx_ = 0, frameDy_ = 0;
    float       mouseX_ = -1, mouseY_ = -1;
    bool        pendingClicked_ = false, frameClicked_ = false;
    bool        pendingReleased_ = false, frameReleased_ = false;
    bool        pendingRightClicked_ = false, frameRightClicked_ = false;
    bool        mouseDown_ = false;
    bool        rightDown_ = false;
    float       pendingWheel_ = 0, frameWheel_ = 0;
    std::string pendingText_, frameText_;
    std::vector<Touch> pendingTouches_, frameTouches_;
    bool        touchUsed_ = false;
};
