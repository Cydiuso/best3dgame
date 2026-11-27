#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "game/Bindings.h"
#include "platform/Input.h"

class Overlay;

// Touch controls for the phone, as usual in phone games:
//  - left half of the screen: analog stick that appears where the thumb touches down. The direction becomes W/A/S/D
//  (eight directions as with the keyboard – the network protocol only knows keys); pulled beyond the ring = sprint
//  - right half: swiping rotates the camera like the mouse
//  - buttons at the bottom right: attack (hold like the left mouse button; swiping on meanwhile rotates the camera
//  along), jump, use (E); at the top in the middle: menu (Esc) and bag (character view, C)
// It only appears once a finger has touched the screen, and holds the commands of the game as if their keys were
// down (Bindings::force – whatever keys the player chose): game, prediction and multiplayer stay unchanged. In menus
// you tap as with the mouse (SDL turns it into clicks).
class TouchControls {
public:
    // Call every frame. playing: game view (mouse captured, no character view, no chat) – otherwise everything pressed
    // is released. scale: HUD scale (Game::hudScale), all dimensions are multiples of it
    void update(Input& input, Bindings& keys, float width, float height, float scale, bool playing);
    void draw(Overlay& o) const; // stick and buttons, only when active
    bool active() const { return active_; }

private:
    enum class Control : uint8_t { None, Stick, Look, Attack, Jump, Use, Menu, Bag };
    struct Button {
        Control     control;
        float       x, y, r; // center and radius (pixels)
        const char* label;
    };
    struct Finger {
        uint64_t id;
        Control  control;
        float    lastX, lastY; // position in the last frame (swiping: difference = rotation)
    };
    // Commands the controls hold (index into sent_)
    static constexpr std::array<Command, 9> kCommands = {Command::Forward, Command::Left,  Command::Back,
                                                         Command::Right,   Command::Sprint, Command::Jump,
                                                         Command::Use,     Command::Character, Command::Attack};

    void          layout(float width, float height, float scale);
    Control       controlAt(float x, float y) const;
    const Button* button(Control control) const;
    bool          held(Control control) const; // a finger lies on it
    void          releaseAll(Input& input, Bindings& keys);

    std::array<Button, 5> buttons_{};
    std::vector<Finger>   fingers_;
    float                 width_ = 0, height_ = 0; // window (pixels)
    float                 scale_ = 1;
    float                 stickRadius_ = 0;          // pixels
    float                 stickHomeX_ = 0, stickHomeY_ = 0; // the stick rests there
    float                 stickX_ = 0, stickY_ = 0;  // center while a thumb lies on it
    float                 knobX_ = 0, knobY_ = 0;    // offset of the knob from the center (pixels, at most radius)
    bool                  sprinting_ = false;
    bool                  active_ = false;
    std::array<bool, kCommands.size()> sent_{}; // what is held right now
    bool                               sentMenu_ = false; // the menu button (Esc)
};
