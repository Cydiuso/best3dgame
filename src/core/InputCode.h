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
    kPadA = kPadFirst, // the lower button of the four (Xbox A, PlayStation cross, Nintendo B)
    kPadB,             // right (B, circle, A)
    kPadX,             // left (X, square, Y)
    kPadY,             // upper (Y, triangle, X)
    kPadLB,            // shoulder buttons
    kPadRB,
    kPadLT,            // triggers (pulled more than a third)
    kPadRT,
    kPadBack,          // the small button left of the middle (View, Share, minus)
    kPadStart,         // ... right of it (Menu, Options, plus): always the menu of the game, cannot be bound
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
inline constexpr InputCode kBoltSign = 0x1FE; // no key: the lightning of "is charging", only as a picture (keyPicture)
inline constexpr int kPadCodes = kPadEnd - kPadFirst;
// The axes of a gamepad as numbers: sticks -1..1 (right and down positive, as the devices report them), triggers 0..1
enum PadAxis : uint8_t { kAxisLeftX, kAxisLeftY, kAxisRightX, kAxisRightY, kAxisLeftTrigger, kAxisRightTrigger, kAxisCount };
// What is printed on the buttons: "Pad A", "Cross" or "B". Generic: nobody knows, so they are named and drawn by their
// place. The codes above always mean the place, so the hands do the same on all of them
enum class PadBrand : uint8_t { Xbox, PlayStation, Nintendo, Generic };
inline constexpr int kPadBrands = 4;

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

// --- Pictures of keys in a text ---
// Players never read the word for a button ("Cross"), they see it. A picture is one character of its own in the text
// (private use area of Unicode); Overlay::text draws it (renderer/overlay/KeyPictures) and every measure of a text counts
// its width. Logs and test scripts read the words instead (keyWords). Any key has one, also those nobody can bind (Esc)
std::string keyPicture(InputCode code, input::PadBrand brand = input::PadBrand::Xbox);
// The text with the words of its pictures: "Cross: jump"
std::string keyWords(std::string_view text);
// The key by its name in files, also those that cannot be bound: "esc", "enter", "backspace", "f1" .. "f12", "pad-start"
InputCode   anyInputCode(std::string_view key);
// What stands on the cap of a key, short and in the language of the user ("" for what is drawn without letters)
std::string keyCapText(InputCode code);
struct KeyPicture {
    InputCode       code = input::kNone; // kNone: this character is no picture
    input::PadBrand brand = input::PadBrand::Xbox;
};
constexpr KeyPicture keyPictureOf(char32_t c) {
    if (c <= 0xE000 || c >= 0xE000 + 0x200 * input::kPadBrands) return {}; // (0x200 codes for every make)
    return {(InputCode)(c & 0x1FF), (input::PadBrand)((c - 0xE000) >> 9)};
}
