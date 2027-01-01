// Gamepads of all makes without one on the desk: SDL pretends them (virtual joysticks with the numbers of real devices) and
// platform/Gamepads makes buttons, sticks, names and vibration of the one in use out of them.
#include "platform/Gamepads.h"

#include <SDL3/SDL.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s (SDL: %s)\n", message, SDL_GetError());
        std::exit(1);
    }
}

// One pretended device
struct Pretended {
    SDL_JoystickID id = 0;
    SDL_Joystick*  stick = nullptr;
    int            strong = -1, weak = -1; // what its motors were told last
    int            light = -1, player = -1; // ... and its lamps: 0xRRGGBB, the number it shows (from 0)
    Pretended(const char* name, Uint16 vendor, Uint16 product, SDL_JoystickType type = SDL_JOYSTICK_TYPE_GAMEPAD, Uint16 buttons = SDL_GAMEPAD_BUTTON_COUNT,
              Uint16 axes = SDL_GAMEPAD_AXIS_COUNT, Uint16 hats = 0) {
        SDL_VirtualJoystickDesc about;
        SDL_INIT_INTERFACE(&about);
        about.type = (Uint16)type;
        about.vendor_id = vendor, about.product_id = product;
        about.naxes = axes, about.nbuttons = buttons, about.nhats = hats;
        about.name = name;
        about.userdata = this;
        about.Rumble = [](void* self, Uint16 low, Uint16 high) {
            static_cast<Pretended*>(self)->strong = low, static_cast<Pretended*>(self)->weak = high;
            return true;
        };
        about.SetLED = [](void* self, Uint8 red, Uint8 green, Uint8 blue) {
            static_cast<Pretended*>(self)->light = red << 16 | green << 8 | blue;
            return true;
        };
        about.SetPlayerIndex = [](void* self, int player) { static_cast<Pretended*>(self)->player = player; };
        id = SDL_AttachVirtualJoystick(&about);
        check(id != 0, "a pretended device");
        stick = SDL_OpenJoystick(id);
    }
    void unplug() {
        SDL_CloseJoystick(stick);
        SDL_DetachVirtualJoystick(id);
        stick = nullptr;
    }
    void press(int button, bool down = true) { SDL_SetJoystickVirtualButton(stick, button, down); }
    void push(int axis, float value) { SDL_SetJoystickVirtualAxis(stick, axis, (Sint16)(value * 32767)); }
};

Gamepads pads;
Input    in;

void frame(bool focus = true) {
    SDL_UpdateJoysticks();
    SDL_Event event;
    while (SDL_PollEvent(&event)) pads.take(event, in, focus);
    pads.update(in, focus);
    in.beginFrame();
}
void wait(int ms) {
    for (const Uint64 until = SDL_GetTicks() + (Uint64)ms; SDL_GetTicks() < until; SDL_Delay(5)) frame();
}
bool named(std::string_view name) { return inputCodeLabel(input::kPadA, in.padBrand()) == name; }

void makes() {
    struct Make {
        const char*      name;
        Uint16           vendor, product;
        input::PadBrand  brand;
        std::string_view lower;
    };
    for (const Make& make : {Make{"Xbox 360 Controller", 0x045E, 0x028E, input::PadBrand::Xbox, "Pad A"},
                             Make{"Xbox Wireless Controller", 0x045E, 0x0B13, input::PadBrand::Xbox, "Pad A"},
                             Make{"DualSense Wireless Controller", 0x054C, 0x0CE6, input::PadBrand::PlayStation, "Cross"},
                             Make{"Wireless Controller", 0x054C, 0x09CC, input::PadBrand::PlayStation, "Cross"},
                             Make{"Nintendo Switch Pro Controller", 0x057E, 0x2009, input::PadBrand::Nintendo, "B"},
                             Make{"USB Gamepad", 0x1234, 0x0001, input::PadBrand::Generic, "Lower button"}}) {
        Pretended pad(make.name, make.vendor, make.product);
        frame();
        std::printf("%s: %s\n", make.name, inputCodeLabel(input::kPadA, in.padBrand()).c_str());
        check(in.padBrand() == make.brand && named(make.lower), make.name);
        pad.press(SDL_GAMEPAD_BUTTON_SOUTH);
        pad.press(SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        pad.push(SDL_GAMEPAD_AXIS_LEFTX, 1);
        pad.push(SDL_GAMEPAD_AXIS_RIGHTY, -1);
        pad.push(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1);
        frame();
        check(in.padActive() && in.wasPadPressed(input::kPadA) && in.isCodeHeld(input::kPadLeft) && !in.isCodeHeld(input::kPadB) &&
                  in.padAxis(input::kAxisLeftX) > 0.95f && in.padAxis(input::kAxisRightY) < -0.95f && in.isCodeHeld(input::kPadRT),
              "its buttons by their place, sticks and triggers");
        in.vibrate(1, 0.5f, 0.05f);
        frame();
        check(pad.strong > 60000 && pad.weak > 30000 && pad.weak < 35000, "it vibrates");
        wait(80);
        check(pad.strong == 0 && pad.weak == 0, "and stops");
        pad.unplug();
        frame();
        check(!in.padActive() && !in.isCodeHeld(input::kPadA) && in.padBattery() == -1, "unplugged: nothing stays held");
    }
}

// An engine that hums for as long as it runs: told again before SDL ends it
void hum() {
    Pretended pad("Xbox Wireless Controller", 0x045E, 0x0B13);
    frame();
    pad.press(SDL_GAMEPAD_BUTTON_SOUTH);
    frame();
    for (const Uint64 until = SDL_GetTicks() + 5500; SDL_GetTicks() < until; SDL_Delay(10)) { // (SDL gives each one 5 s)
        in.vibrate(0.5f, 0.5f, 0.1f);
        frame();
    }
    check(pad.strong > 30000, "it still hums");
    wait(250);
    pad.unplug();
    frame();
}

// Two at once: one counts, the other takes over when it is used after the first was left alone
void two() {
    Pretended first("Xbox Wireless Controller", 0x045E, 0x0B13), second("Nintendo Switch Pro Controller", 0x057E, 0x2009);
    frame();
    check(named("Pad A"), "the first one");
    first.press(SDL_GAMEPAD_BUTTON_SOUTH);
    second.press(SDL_GAMEPAD_BUTTON_SOUTH);
    second.push(SDL_GAMEPAD_AXIS_LEFTX, 0.2f);
    frame();
    check(named("Pad A") && in.isCodeHeld(input::kPadA), "the same press by a tool that doubles a gamepad counts once");
    first.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    second.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    frame();
    wait(350);
    second.push(SDL_GAMEPAD_AXIS_LEFTX, 0.3f);
    frame();
    check(named("Pad A") && in.padAxis(input::kAxisLeftX) == 0, "a trembling stick takes nothing over");
    second.press(SDL_GAMEPAD_BUTTON_EAST);
    frame();
    check(named("B") && in.wasPadPressed(input::kPadB), "handed on: its first press counts already");
    second.press(SDL_GAMEPAD_BUTTON_EAST, false);
    second.push(SDL_GAMEPAD_AXIS_LEFTX, 1);
    frame();
    frame(false);
    check(in.padAxis(input::kAxisLeftX) == 0, "another window in front: nothing is pushed");
    first.press(SDL_GAMEPAD_BUTTON_SOUTH);
    frame(false);
    check(!in.isCodeHeld(input::kPadA) && named("B"), "nor pressed");
    first.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    frame(false);
    frame();
    check(in.padAxis(input::kAxisLeftX) > 0.95f, "back: the stick still held goes on");
    second.unplug();
    frame();
    check(named("Pad A") && in.padAxis(input::kAxisLeftX) == 0, "unplugged: the other one is there");
    first.unplug();
    frame();
}

void unknown() {
    const auto layout = [](PadParts parts) { return std::string_view(guessedPadLayout(parts)); };
    const auto has = [&](PadParts parts, std::string_view part) { return layout(parts).find(part) != std::string_view::npos; };
    check(has({4, 12, 1}, "a:b1,b:b2") && has({4, 12, 1}, "righty:a3"), "the usual one");
    check(has({6, 14, 1}, "righty:a5"), "six axes: triggers are buttons");
    check(has({6, 12, 1, {0, 0, -1, 0, 0, -1}}, "lefttrigger:a2"), "axes that rest at their end are triggers");
    check(!has({4, 12, 1, {0, 0, 0, 1}}, "righty") && has({4, 12, 1, {0, 0, 0, 1}}, "a:b1") && !has({6, 12, 1, {0, 0, 0, 1, 0, 1}}, "rightx"),
          "a throttle is no right stick");
    check(layout({6, 12, 1, {-1, 0}}).empty() && layout({1, 12, 0}).empty() && layout({4, 4, 1}).empty() && layout({8, 64, 4}).empty(),
          "pedals, boards and cockpits are no gamepads");

    // A device without any description (nothing says it is a gamepad)
    Pretended pad("No-name, USB Joystick", 0x1235, 0x0002, SDL_JOYSTICK_TYPE_UNKNOWN, 12, 4, 1);
    frame();
    wait(400);
    check(in.padBrand() == input::PadBrand::Generic, "taken as a gamepad");
    pad.press(1);
    pad.push(1, -1);
    SDL_SetJoystickVirtualHat(pad.stick, 0, SDL_HAT_RIGHT);
    frame();
    check(in.isCodeHeld(input::kPadA) && in.isCodeHeld(input::kPadRight) && in.padAxis(input::kAxisLeftY) < -0.95f, "its buttons are guessed");
    pad.unplug();
    frame();
    Pretended wheel("Wheel", 0x1235, 0x0003, SDL_JOYSTICK_TYPE_WHEEL, 12, 4, 1);
    wait(400);
    wheel.press(1);
    frame();
    check(!in.padActive() && !in.isCodeHeld(input::kPadA), "a wheel is none");
    wheel.unplug();
    frame();
}
// Several people at one computer, each with a gamepad: numbers, whose turn it is, and the lamps
void several() {
    Pretended first("Xbox Wireless Controller", 0x045E, 0x0B13), second("DualSense Wireless Controller", 0x054C, 0x0CE6);
    frame();
    check(in.padSlot(1).connected && in.padSlot(2).connected && !in.padSlot(3).connected && in.padNumber() == 1, "two numbers");
    check(first.player == 0 && second.player == 1, "their lamps show them");
    first.press(SDL_GAMEPAD_BUTTON_SOUTH);
    frame();
    check(in.wasPadTouched(1) && !in.wasPadTouched(2), "who pressed");
    first.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    frame();
    // The turn of the second: theirs counts, and what its stick does already
    Input::PadWishes turn{.only = 2};
    turn.lights[1] = 0x3366CC;
    second.push(SDL_GAMEPAD_AXIS_LEFTX, 1);
    second.press(SDL_GAMEPAD_BUTTON_EAST);
    second.push(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1);
    frame();
    in.wishPads(turn);
    frame();
    check(in.padNumber() == 2 && in.padActive() && named("Cross"), "their turn");
    check(second.light == 0x0C37FF && first.light != second.light, "the lamp: the color for LEDs, as bright as it can be");
    check(in.padAxis(input::kAxisLeftX) > 0.95f && !in.isCodeHeld(input::kPadB), "a stick goes on, a button held since before does nothing");
    second.push(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 0.9f);
    frame();
    check(!in.isCodeHeld(input::kPadRT) && !in.wasPadPressed(input::kPadRT), "nor does a trigger that trembles");
    second.push(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1); // (at rest)
    frame();
    second.push(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, 1);
    frame();
    check(in.wasPadPressed(input::kPadRT), "pressed anew it does");
    second.push(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, -1); // (at rest)
    frame();
    wait(350);
    first.press(SDL_GAMEPAD_BUTTON_SOUTH);
    first.push(SDL_GAMEPAD_AXIS_LEFTX, -1);
    frame();
    check(in.padNumber() == 2 && !in.isCodeHeld(input::kPadA) && !in.wasPadPressed(input::kPadA) && in.padAxis(input::kAxisLeftX) > 0.95f && in.wasPadTouched(1),
          "the other one does nothing");
    first.press(SDL_GAMEPAD_BUTTON_START);
    frame();
    check(in.wasPadPressed(input::kPadStart) && in.padNumber() == 2, "but it opens the menu");
    first.press(SDL_GAMEPAD_BUTTON_START, false);
    first.press(SDL_GAMEPAD_BUTTON_SOUTH, false);
    first.push(SDL_GAMEPAD_AXIS_LEFTX, 0);
    frame();
    // The turn of the first: it had its gamepad in hand
    in.wishPads({.ignored = 1u << 1});
    frame();
    check(in.padNumber() == 1 && in.padActive() && named("Pad A") && in.padAxis(input::kAxisLeftX) == 0, "back to the first");
    // ... with the keyboard now: that stays so after a turn of the second
    in.onKey('A', true), in.onKey('A', false);
    in.wishPads({.only = 2});
    frame();
    check(in.padActive(), "the second again");
    in.wishPads({.ignored = 1u << 1});
    frame();
    check(in.padNumber() == 1 && !in.padActive(), "the first plays with the keyboard");
    // The last one used, but the mouse since: with the turn it is in use again
    in.wishPads({.only = 1});
    frame();
    check(in.padNumber() == 1 && in.padActive(), "in use with the turn");
    // Gone in their turn: all count. Without one that counts there is none
    in.wishPads({.only = 2});
    frame();
    second.unplug();
    frame();
    check(!in.padSlot(2).connected && in.padNumber() == 1, "the one that is left may help out");
    Pretended again("DualSense Wireless Controller", 0x054C, 0x0CE6);
    frame();
    check(in.padSlot(2).connected && in.padNumber() == 2, "back: its number and its turn");
    in.wishPads({.ignored = 3});
    frame();
    check(in.padNumber() == 0 && !in.padActive(), "nobody's turn");
    in.wishPads({});
    again.press(SDL_GAMEPAD_BUTTON_SOUTH);
    frame();
    check(in.padNumber() == 2 && in.wasPadPressed(input::kPadA), "all count again");
    // The first leaves, the second stays the second
    first.unplug();
    frame();
    check(!in.padSlot(1).connected && in.padNumber() == 2, "numbers do not move up");
    again.unplug();
    frame();
}

} // namespace

// --list: the real ones, for three seconds (what this computer makes of a gamepad somebody reports as not working)
static void list() {
    pads.start();
    for (const Uint64 until = SDL_GetTicks() + 3000; SDL_GetTicks() < until; SDL_Delay(5)) frame();
    std::printf("lower button: %s, battery %d %%%s\n", inputCodeLabel(input::kPadA, in.padBrand()).c_str(), in.padBattery(),
                in.padCharging() ? ", charging" : "");
    pads.stop();
}

int main(int count, char** words) {
    if (count > 1 && std::string_view(words[1]) == "--list") return list(), 0;
    // (only the pretended ones: what lies on the desk must not disturb)
    for (const char* hint : {SDL_HINT_JOYSTICK_HIDAPI, SDL_HINT_XINPUT_ENABLED, SDL_HINT_JOYSTICK_DIRECTINPUT, SDL_HINT_JOYSTICK_WGI, SDL_HINT_JOYSTICK_RAWINPUT})
        SDL_SetHint(hint, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    pads.start();
    check(pads.running(), "SDL starts");
    frame();
    makes();
    hum();
    two();
    several();
    unknown();
    pads.stop();
    std::puts("ok");
    return 0;
}
