#include "core/InputCode.h"

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "core/Text.h"

namespace {
// Keys with a name of their own. Not here on purpose: Esc and the gamepad's Start (always the menu), Enter (chat),
// Backspace ("no key" where a key is chosen), function keys reserved by the engine (F5 is available during play).
constexpr InputCodeDef kNamed[] = {
    {0x20, "space", trKey("Space")},
    {0x10, "shift", trKey("Shift")},
    {0x11, "ctrl", trKey("Ctrl")},
    {0x12, "alt", trKey("Alt")},
    {0x09, "tab", trKey("Tab")},
    {0x74, "f5", "F5", true},
    {0x25, "left", trKey("Left arrow")},
    {0x27, "right", trKey("Right arrow")},
    {0x26, "up", trKey("Up arrow")},
    {0x28, "down", trKey("Down arrow")},
    {0x2D, "insert", trKey("Insert")},
    {0x2E, "delete", trKey("Delete##key")},
    {0x24, "home", trKey("Home")},
    {0x23, "end", trKey("End##key")},
    {0x21, "pageup", trKey("Page up")},
    {0x22, "pagedown", trKey("Page down")},
    {input::kMouseLeft, "mouse-left", trKey("Left click")},
    {input::kMouseRight, "mouse-right", trKey("Right click")},
    {input::kMouseMiddle, "mouse-middle", trKey("Middle click")},
    {input::kMouseBack, "mouse-back", trKey("Mouse 4")},
    {input::kMouseForward, "mouse-forward", trKey("Mouse 5")},
    {input::kPadA, "pad-a", trKey("Pad A")},
    {input::kPadB, "pad-b", trKey("Pad B")},
    {input::kPadX, "pad-x", trKey("Pad X")},
    {input::kPadY, "pad-y", trKey("Pad Y")},
    {input::kPadLB, "pad-lb", trKey("Pad LB")},
    {input::kPadRB, "pad-rb", trKey("Pad RB")},
    {input::kPadLT, "pad-lt", trKey("Pad LT")},
    {input::kPadRT, "pad-rt", trKey("Pad RT")},
    {input::kPadBack, "pad-back", trKey("Pad Back")},
    {input::kPadLeftStick, "pad-ls", trKey("Left stick (press)")},
    {input::kPadRightStick, "pad-rs", trKey("Right stick (press)")},
    {input::kPadUp, "pad-up", trKey("D-pad up")},
    {input::kPadDown, "pad-down", trKey("D-pad down")},
    {input::kPadLeft, "pad-left", trKey("D-pad left")},
    {input::kPadRight, "pad-right", trKey("D-pad right")},
    {input::kPadLeftStickUp, "pad-ls-up", trKey("Left stick up")},
    {input::kPadLeftStickDown, "pad-ls-down", trKey("Left stick down")},
    {input::kPadLeftStickLeft, "pad-ls-left", trKey("Left stick left")},
    {input::kPadLeftStickRight, "pad-ls-right", trKey("Left stick right")},
    {input::kPadRightStickUp, "pad-rs-up", trKey("Right stick up")},
    {input::kPadRightStickDown, "pad-rs-down", trKey("Right stick down")},
    {input::kPadRightStickLeft, "pad-rs-left", trKey("Right stick left")},
    {input::kPadRightStickRight, "pad-rs-right", trKey("Right stick right")},
};

// The same buttons as they are called on a gamepad of the PlayStation
constexpr std::pair<InputCode, const char*> kPlayStationNames[] = {
    {input::kPadA, trKey("Cross")},      {input::kPadB, trKey("Circle##button")}, {input::kPadX, trKey("Square##button")},
    {input::kPadY, trKey("Triangle##button")}, {input::kPadLB, "L1"},             {input::kPadRB, "R1"},
    {input::kPadLT, "L2"},               {input::kPadRT, "R2"},                   {input::kPadBack, trKey("Touch pad")},
    {input::kPadLeftStick, "L3"},        {input::kPadRightStick, "R3"},                   {input::kPadStart, trKey("Options##button")},
};

// The whole table: letters and digits (their name is the character itself), the number pad, then the named ones
struct Table {
    std::vector<InputCodeDef> defs;
    std::vector<std::string>  texts; // keys and names of the generated entries (kept alive here)
    Table() {
        texts.reserve(26 * 2 + 10 + 10 * 2);
        auto text = [&](std::string s) { return texts.emplace_back(std::move(s)).c_str(); };
        for (char c = 'A'; c <= 'Z'; ++c)
            defs.push_back({(InputCode)c, text(std::string(1, (char)(c - 'A' + 'a'))), text(std::string(1, c)), true});
        for (char c = '0'; c <= '9'; ++c) {
            const char* digit = text(std::string(1, c));
            defs.push_back({(InputCode)c, digit, digit, true});
        }
        for (int i = 0; i <= 9; ++i) // (0x60..0x69 = VK_NUMPAD0..9)
            defs.push_back({(InputCode)(0x60 + i), text("num" + std::to_string(i)), text("Num " + std::to_string(i)), true});
        defs.insert(defs.end(), std::begin(kNamed), std::end(kNamed));
    }
};
const Table& table() {
    static const Table t;
    return t;
}
} // namespace

std::span<const InputCodeDef> inputCodes() { return table().defs; }

const InputCodeDef* findInputCode(InputCode code) {
    if (code == input::kNone) return nullptr;
    for (const InputCodeDef& def : table().defs)
        if (def.code == code) return &def;
    return nullptr;
}

InputCode inputCodeFromKey(std::string_view key) {
    for (const InputCodeDef& def : table().defs)
        if (key == def.key) return def.code;
    return input::kNone;
}

const char* inputCodeKey(InputCode code) {
    const InputCodeDef* def = findInputCode(code);
    return def ? def->key : "-";
}

const char* inputCodeName(InputCode code) {
    const InputCodeDef* def = findInputCode(code);
    return def ? def->name : "";
}

std::string inputCodeLabel(InputCode code, input::PadBrand brand) {
    if (brand == input::PadBrand::PlayStation)
        for (const auto& [button, name] : kPlayStationNames)
            if (button == code) return std::string(tr(name));
    const InputCodeDef* def = findInputCode(code);
    return !def ? std::string() : def->literal ? std::string(def->name) : std::string(tr(def->name));
}
