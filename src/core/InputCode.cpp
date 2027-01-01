#include "core/InputCode.h"

#include <array>
#include <span>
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

// The same buttons as they are called on the other makes
constexpr std::pair<InputCode, const char*> kPlayStationNames[] = {
    {input::kPadA, trKey("Cross")},      {input::kPadB, trKey("Circle##button")}, {input::kPadX, trKey("Square##button")},
    {input::kPadY, trKey("Triangle##button")}, {input::kPadLB, "L1"},             {input::kPadRB, "R1"},
    {input::kPadLT, "L2"},               {input::kPadRT, "R2"},                   {input::kPadBack, trKey("Touch pad")},
    {input::kPadLeftStick, "L3"},        {input::kPadRightStick, "R3"},                   {input::kPadStart, trKey("Options##button")},
};
constexpr std::pair<InputCode, const char*> kNintendoNames[] = {
    {input::kPadA, "B"},   {input::kPadB, "A"},   {input::kPadX, "Y"},   {input::kPadY, "X"},   {input::kPadLB, "L"},
    {input::kPadRB, "R"},  {input::kPadLT, "ZL"}, {input::kPadRT, "ZR"}, {input::kPadBack, trKey("Minus##button")},
    {input::kPadStart, trKey("Plus##button")},
};
constexpr std::pair<InputCode, const char*> kGenericNames[] = {
    {input::kPadA, trKey("Lower button")}, {input::kPadB, trKey("Right button")}, {input::kPadX, trKey("Left button")},
    {input::kPadY, trKey("Upper button")}, {input::kPadLB, "L1"},                 {input::kPadRB, "R1"},
    {input::kPadLT, "L2"},                 {input::kPadRT, "R2"},                 {input::kPadBack, "Select"},
    {input::kPadLeftStick, "L3"},          {input::kPadRightStick, "R3"},         {input::kPadStart, "Start"},
};
std::span<const std::pair<InputCode, const char*>> namesOf(input::PadBrand brand) {
    switch (brand) {
    case input::PadBrand::PlayStation: return kPlayStationNames;
    case input::PadBrand::Nintendo: return kNintendoNames;
    case input::PadBrand::Generic: return kGenericNames;
    default: return {}; // (those of the Xbox stand in the table)
    }
}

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

// Keys with a fixed meaning (menu, chat, tools): they have a name and a picture, but nobody can bind them
constexpr InputCodeDef kFixed[] = {
    {0x1B, "esc", "Esc", true},
    {0x0D, "enter", trKey("Enter##key")},
    {0x08, "backspace", trKey("Backspace##key")},
    {input::kPadStart, "pad-start", trKey("Pad Start")},
};
constexpr const char* kFunctionKeys[12] = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"};
constexpr InputCode   kFirstFunctionKey = 0x70; // VK_F1

InputCode anyInputCode(std::string_view key) {
    if (const InputCode code = inputCodeFromKey(key)) return code;
    for (const InputCodeDef& def : kFixed)
        if (key == def.key) return def.code;
    for (int i = 0; i < 12 && key.starts_with('f'); ++i)
        if (key.substr(1) == kFunctionKeys[i] + 1) return (InputCode)(kFirstFunctionKey + i);
    return input::kNone;
}

std::string keyPicture(InputCode code, input::PadBrand brand) {
    if (code == input::kNone || code > 0x1FF) return {};
    const unsigned c = 0xE000u + code + (input::isPad(code) ? 0x200u * (unsigned)brand : 0u);
    return {(char)(0xE0 | c >> 12), (char)(0x80 | (c >> 6 & 0x3F)), (char)(0x80 | (c & 0x3F))};
}

std::string keyWords(std::string_view text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        // (U+E001 .. U+E7FF: 0xEE and two bytes that follow)
        if ((unsigned char)text[i] == 0xEE && i + 2 < text.size()) {
            const char32_t c = 0xE000u | ((unsigned)text[i + 1] & 0x3F) << 6 | ((unsigned)text[i + 2] & 0x3F);
            if (const KeyPicture key = keyPictureOf(c); key.code) {
                std::string word = inputCodeLabel(key.code, key.brand);
                for (const InputCodeDef& def : kFixed)
                    if (word.empty() && def.code == key.code) word = def.literal ? def.name : std::string(tr(def.name));
                if (word.empty() && key.code >= kFirstFunctionKey && key.code < kFirstFunctionKey + 12)
                    word = kFunctionKeys[key.code - kFirstFunctionKey];
                out += word.empty() ? "?" : word;
                i += 2;
                continue;
            }
        }
        out += text[i];
    }
    return out;
}

std::string keyCapText(InputCode code) {
    static constexpr std::pair<InputCode, const char*> kCaps[] = {
        {0x20, trKey("Space##cap")}, {0x10, trKey("Shift##cap")}, {0x11, trKey("Ctrl##cap")}, {0x12, trKey("Alt##cap")},
        {0x09, trKey("Tab##cap")},   {0x2D, trKey("Ins##cap")},   {0x2E, trKey("Del##cap")},  {0x24, trKey("Home##cap")},
        {0x23, trKey("End##cap")},   {0x21, trKey("PgUp##cap")},  {0x22, trKey("PgDn##cap")}, {0x1B, trKey("Esc##cap")},
        {0x0D, trKey("Enter##cap")}, {0x08, trKey("Backspace##cap")},
    };
    for (const auto& [key, name] : kCaps)
        if (key == code) return std::string(tr(name));
    if (code >= 0x60 && code <= 0x69) return "Num " + std::string(1, (char)('0' + code - 0x60));
    if (code >= kFirstFunctionKey && code < kFirstFunctionKey + 12) return kFunctionKeys[code - kFirstFunctionKey];
    return (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9') ? std::string(1, (char)code) : std::string();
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
    for (const auto& [button, name] : namesOf(brand))
        if (button == code) return std::string(tr(name));
    const InputCodeDef* def = findInputCode(code);
    return !def ? std::string() : def->literal ? std::string(def->name) : std::string(tr(def->name));
}
