#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Everything a command of the game can be bound to: a key of the keyboard, a button of the mouse, a button or a stick
// direction of a gamepad. One number for all of them, so a binding is a number and Input answers "is it down" for any
// (platform/Input.h: isCodeDown, wasCodePressed).
//   1..255   the Windows virtual key codes Input works with (platform/Keys.h: 'W', VK_SPACE ...); the buttons of the
//            mouse are among them (1 left, 2 right, 4 middle, 5 and 6 the side buttons)
//   0x100..  the gamepad: buttons, the directional pad, the triggers and the four directions of each stick (a stick
//            pushed more than halfway counts as held, like a key)
// 0 = nothing. Shared code (b3d_common): the rune of a character names its default keys with the file keys below.
using InputCode = uint16_t;

namespace input {
inline constexpr InputCode kNone = 0;
inline constexpr InputCode kMouseLeft = 0x01, kMouseRight = 0x02, kMouseMiddle = 0x04, kMouseBack = 0x05, kMouseForward = 0x06;
enum Pad : InputCode {
    kPadFirst = 0x100,
    kPadA = kPadFirst, // the lower button of the four (Xbox A, PlayStation cross)
    kPadB,             // right (B, circle)
    kPadX,             // left (X, square)
    kPadY,             // upper (Y, triangle)
    kPadLB,            // shoulder buttons
    kPadRB,
    kPadLT,            // triggers (pulled more than a third)
    kPadRT,
    kPadBack,          // the small button left of the middle (View, Share)
    kPadStart,         // ... right of it (Menu, Options): always the menu of the game, cannot be bound
    kPadLeftStick,     // a stick pressed down
    kPadRightStick,
    kPadUp,            // directional pad
    kPadDown,
    kPadLeft,
    kPadRight,
    kPadLeftStickUp,   // left stick pushed in a direction
    kPadLeftStickDown,
    kPadLeftStickLeft,
    kPadLeftStickRight,
    kPadRightStickUp,
    kPadRightStickDown,
    kPadRightStickLeft,
    kPadRightStickRight,
    kPadEnd,
};
inline constexpr int kPadCodes = kPadEnd - kPadFirst;
// The axes of a gamepad as numbers: sticks -1..1 (right and down positive, as the devices report them), triggers 0..1
enum PadAxis : uint8_t { kAxisLeftX, kAxisLeftY, kAxisRightX, kAxisRightY, kAxisLeftTrigger, kAxisRightTrigger, kAxisCount };
// Whose names stand on the buttons: "Pad A" or "Cross"
enum class PadBrand : uint8_t { Xbox, PlayStation };

inline bool isPad(InputCode code) { return code >= kPadFirst && code < kPadEnd; }
} // namespace input

// A code that can be bound: its key in files ("w", "space", "mouse-right", "pad-a") and its displayed name (English,
// translated when shown: tr(name))
struct InputCodeDef {
    InputCode   code;
    const char* key;
    const char* name;
    bool        literal = false; // the name is the same in every language ("W", "Num 4")
};
std::span<const InputCodeDef> inputCodes();                       // everything that can be bound
const InputCodeDef*           findInputCode(InputCode code);      // nullptr: cannot be bound (Esc, Enter, F1 ...)
InputCode                     inputCodeFromKey(std::string_view key); // 0 = unknown
const char*                   inputCodeKey(InputCode code);       // "-" for none or unknown
const char*                   inputCodeName(InputCode code);      // displayed, English; "" for none or unknown
// ... in the language of the user (client only); brand: of the gamepad in use (Input::padBrand)
std::string                   inputCodeLabel(InputCode code, input::PadBrand brand = input::PadBrand::Xbox);
