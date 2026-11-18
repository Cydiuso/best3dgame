#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

// Ein Finger auf dem Touchscreen (Handy) in Pixeln. began/ended: in diesem Frame aufgesetzt bzw. abgehoben
// (ein abgehobener Finger steht genau noch ein Frame in der Liste)
struct Touch {
    uint64_t id = 0;
    float    x = 0, y = 0;
    bool     began = false, ended = false;
};

// Tastatur-, Maus- und Touchzustand. Wird vom Fenster befüllt, vom Spiel gelesen.
// Spiel-Eingaben (isKeyDown, Mausbewegung) zählen nur, solange die Maus gefangen ist (Spiel aktiv).
// Menü-Eingaben (wasKeyPressed, Klicks, Text) gelten immer.
class Input {
public:
    // Windows Virtual-Key-Code, z. B. 'W', VK_SPACE, VK_SHIFT
    bool isKeyDown(int virtualKey) const { return captured_ && passes(virtualKey) && keys_[virtualKey & 0xFF]; }
    bool isMouseCaptured() const { return captured_; }

    // Mausbewegung im aktuellen Frame (Raw Input, unbeschleunigt)
    float mouseDeltaX() const { return frameDx_; }
    float mouseDeltaY() const { return frameDy_; }

    // --- Menüs ---
    // Taste wurde in diesem Frame gedrückt (inkl. Tastenwiederholung)
    bool wasKeyPressed(int virtualKey) const { return passes(virtualKey) && framePressed_[virtualKey & 0xFF]; }
    bool isKeyHeld(int virtualKey) const { return passes(virtualKey) && keys_[virtualKey & 0xFF]; } // auch ohne Fang
    bool wasMouseClicked() const { return !textMode_ && frameClicked_; }   // linke Taste gedrückt
    bool wasMouseReleased() const { return frameReleased_; }               // linke Taste losgelassen
    bool isMouseDown() const { return !textMode_ && mouseDown_; }          // linke Taste gehalten
    bool wasRightClicked() const { return !textMode_ && frameRightClicked_; }
    bool isRightMouseDown() const { return !textMode_ && rightDown_; }     // rechte Taste gehalten (Editor-Kamera)
    // Mausrad im aktuellen Frame: Rasten (positiv = vom Nutzer weg gedreht)
    float wheel() const { return frameWheel_; }

    // Textmodus (Chat im Spiel): Tasten und Klicks gehen nur an das Eingabefeld – das Spiel sieht nur Enter, Esc und
    // die Rücktaste (sonst liefe man beim Tippen von "W" los). Getippter Text kommt über typedText
    void setTextMode(bool on) { textMode_ = on; }
    bool textMode() const { return textMode_; }
    float mouseX() const { return mouseX_; } // Pixel im Fenster
    float mouseY() const { return mouseY_; }
    // In diesem Frame getippter Text (UTF-8, ohne Steuerzeichen)
    const std::string& typedText() const { return frameText_; }

    // --- Touch (Handy) ---
    // Finger dieses Frames. In Menüs tippt man wie mit der Maus (SDL macht aus dem ersten Finger Mausklicks); im Spiel
    // wertet game/TouchControls sie aus und speist daraus Tasten, Blick und Klick ein (inject*)
    const std::vector<Touch>& touches() const { return frameTouches_; }
    bool                      touchUsed() const { return touchUsed_; } // je ein Finger gesehen (Handy, Tablet)

    // Wie gedrückte bzw. losgelassene Tasten, Mausbewegung (in Mauszählern) und linke Maustaste – von TouchControls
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
        return !textMode_ || k == 0x0D || k == 0x1B || k == 0x08 || k == 0x11; // Enter, Esc, Rücktaste, Strg
    }

    // --- vom Fenster aufgerufen ---
    void beginFrame() {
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
        // Finger: alle aktuellen (auch in diesem Frame abgehobene), danach Abgehobene entfernen und "neu" zurücksetzen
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
