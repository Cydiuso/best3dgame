#pragma once

// Reads the reports of Sony's gamepads: DualSense (PS5) and DualShock 4 (PS4), by cable and by Bluetooth. Windows does
// not map them onto XInput and only hands on their raw bytes (Window::handleMessage, WM_INPUT); under Linux and Android
// SDL does this. No system functions here, so tools/test_character_actions.cpp can check it with recorded bytes.
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

#include "core/InputCode.h"

namespace playstation {
enum class Model : uint8_t { None, DualShock4, DualSense };

// Vendor and product number of the device (the wireless adapter of the DualShock 4 counts as one)
constexpr Model modelOf(uint32_t vendor, uint32_t product) {
    if (vendor != 0x054C) return Model::None;
    switch (product) {
    case 0x05C4: case 0x09CC: case 0x0BA0: return Model::DualShock4;
    case 0x0CE6: case 0x0DF2: return Model::DualSense; // (the second one: DualSense Edge)
    default: return Model::None;
    }
}

struct State {
    std::array<bool, input::kPadCodes>   buttons{}; // by code - kPadFirst; without the triggers and the directions of the sticks
    std::array<float, input::kAxisCount> axes{};    // as Input::onPadAxis takes them
};

// One report as the system delivers it, the number of the report first. false: not one that tells the buttons
inline bool read(Model model, std::span<const uint8_t> report, State& state) {
    // Where the sticks begin. The short report (Bluetooth, until a program asks the device for more) has the same layout
    // on both models: the triggers behind the buttons. The long ones of the DualSense have them in front
    constexpr size_t kUsbSize = 64;
    size_t at = 1;
    bool   triggersFirst = false;
    if (report.size() < 10) return false;
    if (report[0] == 0x01) triggersFirst = model == Model::DualSense && report.size() == kUsbSize;
    else if (report[0] == 0x31 && model == Model::DualSense) at = 2, triggersFirst = true;
    else if (report[0] == 0x11 && model == Model::DualShock4) at = 3;
    else return false;
    if (model == Model::None || report.size() < at + 10) return false;
    const uint8_t* sticks = &report[at];
    const uint8_t* buttons = sticks + (triggersFirst ? 7 : 4);
    const uint8_t* triggers = sticks + (triggersFirst ? 4 : 7);

    state = {};
    auto press = [&](InputCode code, bool down) { state.buttons[code - input::kPadFirst] = down; };
    static constexpr std::pair<InputCode, uint16_t> kButtons[] = { // bits of the first two bytes
        {input::kPadX, 0x0010},         {input::kPadA, 0x0020},         {input::kPadB, 0x0040},
        {input::kPadY, 0x0080},         {input::kPadLB, 0x0100},        {input::kPadRB, 0x0200},
        {input::kPadBack, 0x1000},      {input::kPadStart, 0x2000},     {input::kPadLeftStick, 0x4000},
        {input::kPadRightStick, 0x8000},
    };
    const uint16_t bits = (uint16_t)(buttons[0] | buttons[1] << 8);
    for (const auto& [code, mask] : kButtons) press(code, (bits & mask) != 0);
    if (buttons[2] & 0x02) press(input::kPadBack, true); // the touch pad pressed down: easier to find than the small button
    const int hat = buttons[0] & 0x0F; // clockwise from up in eighths of a turn, 8 = not pressed
    press(input::kPadUp, hat == 7 || hat == 0 || hat == 1);
    press(input::kPadRight, hat >= 1 && hat <= 3);
    press(input::kPadDown, hat >= 3 && hat <= 5);
    press(input::kPadLeft, hat >= 5 && hat <= 7);
    for (int i = 0; i < 4; ++i) { // 0..255, right and down positive
        const float value = ((float)sticks[i] - 127.5f) / 127.5f;
        state.axes[(size_t)input::kAxisLeftX + (size_t)i] = value;
    }
    state.axes[input::kAxisLeftTrigger] = (float)triggers[0] / 255.0f;
    state.axes[input::kAxisRightTrigger] = (float)triggers[1] / 255.0f;
    return true;
}
} // namespace playstation
