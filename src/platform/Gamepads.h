#pragma once

// Every gamepad that is plugged in or connected by Bluetooth, on all systems through SDL3: those of the Xbox and the
// PlayStation, the Switch Pro Controller and generic ones, with their motors and their battery. Under Windows SDL does only
// this (no window, no sound: Window.cpp). Buttons count by their place, whatever is printed on them: kPadA is the lower one.
// One at a time is the gamepad of the player. Any of them can take over by being used - unless the game wishes that only
// some count (Input::PadWishes: several people at one computer, each with a gamepad of their own).
#include <array>
#include <cstdint>
#include <string>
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
    void added(uint32_t id, Input& input);     // SDL_JoystickID
    void tryUnknown(uint32_t id, Input& input); // one SDL has no description for
    void use(uint32_t id, Input& input);     // from now on this is the gamepad of the player, 0 = none
    int  numberOf(uint32_t id) const;        // 1 .. kPadSlots, 0 = not there
    bool counts(uint32_t id, const Input& input) const;
    void obey(Input& input);                 // the wishes of the game: who counts, and the color of the lamps
    void askBatteries(Input& input, uint64_t now);
    bool mayTakeOver(uint32_t id, uint64_t now) const;
    void readAll(Input& input, bool sticksOnly = false); // the state of the one in use, without waiting for its next change
    void vibrate(SDL_Gamepad* pad, uint32_t level) const;

    struct Unknown {
        uint32_t id = 0;
        uint64_t at = 0; // ms: looked at then, when its axes have told where they rest
    };
    std::vector<Unknown> unknown_;
    struct Slot { // a gamepad by its number
        uint32_t    id = 0;         // 0 = not connected
        std::string serial;         // of the one that was here last: it gets its number back. Without one (many generic
        uint32_t    product = 0;    // ones) the same make: vendor << 16 | product
        bool        inHand = false; // when another one took its place its player had it in hand, not keyboard and mouse
        uint64_t    batteryNext = 0; // ms: ask for the battery again from then on
        int32_t     light = -1;     // what its lamp was told, 0xRRGGBB
    };
    std::array<Slot, Input::kPadSlots> slots_;
    bool     running_ = false;
    bool     focus_ = true;       // as of the last frame
    uint32_t used_ = 0;           // the gamepad in use, 0 = none. Only this one counts
    int      only_ = 0;           // the one that alone counted in the last frame (Input::PadWishes), 0 = all
    uint32_t heldTriggers_ = 0;   // bit per axis: held since before this gamepad counted, it must be let go first
    uint64_t usedAt_ = 0;         // ms (SDL_GetTicks): a button of it changed, a stick was pushed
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
