#pragma once

// Every gamepad that is plugged in or connected by Bluetooth, on all systems through SDL3: those of the Xbox and the
// PlayStation, the Switch Pro Controller and generic ones, with their motors and their battery. Under Windows SDL does only
// this (no window, no sound: Window.cpp). Buttons count by their place, whatever is printed on them: kPadA is the lower one.
#include <array>
#include <cstdint>
#include <vector>

#include "platform/Input.h"

union SDL_Event;
struct SDL_Gamepad;

class Gamepads {
public:
    Gamepads() = default;
    Gamepads(const Gamepads&) = delete;
    Gamepads& operator=(const Gamepads&) = delete;
    ~Gamepads() { stop(); }

    void start(); // the game runs without them too
    void stop();
    bool running() const { return running_; }
    // An event SDL reported; those that are not about gamepads are ignored. focus: this program has the keyboard. Without it
    // nothing is held or pressed here
    void take(const SDL_Event& event, Input& input, bool focus);
    // Once per frame, after the events: what Input::vibrate asked for goes to the motors, the battery is read
    void update(Input& input, bool focus);

private:
    void added(uint32_t id, Input& input);   // SDL_JoystickID
    void tryUnknown(uint32_t id, Input& input); // one SDL has no description for
    void use(uint32_t id, Input& input);     // from now on this is the gamepad of the player
    bool mayTakeOver(uint32_t id, uint64_t now) const;
    void readAll(Input& input);              // the state of the one in use, without waiting for its next change
    void vibrate(SDL_Gamepad* pad, uint32_t level) const;

    struct Unknown {
        uint32_t id = 0;
        uint64_t at = 0; // ms: looked at then, when its axes have told where they rest
    };
    std::vector<Unknown> unknown_;
    bool     running_ = false;
    bool     focus_ = true;       // as of the last frame
    uint32_t used_ = 0;           // the gamepad in use, 0 = none. Only this one counts
    uint64_t usedAt_ = 0;         // ms (SDL_GetTicks): a button of it changed, a stick was pushed
    uint64_t batteryNext_ = 0;    // ms: ask for the battery again from then on
    uint64_t vibrationAt_ = 0;    // ms: the vibration was looked at last
    uint32_t vibrationLevel_ = 0; // what the motors were told: strong << 16 | weak
    uint64_t vibrationTold_ = 0;  // ms: ... and when
};

// A gamepad nobody has described: where its buttons and axes probably are, as a line SDL understands (without the name and
// the number of the device), "" = it does not look like a gamepad. rest: where its first axes stand untouched, -1..1
struct PadParts {
    int                  axes = 0, buttons = 0, hats = 0;
    std::array<float, 6> rest{};
};
const char* guessedPadLayout(const PadParts& parts);
