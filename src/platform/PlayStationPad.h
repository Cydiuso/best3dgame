#pragma once

// Reads the reports of Sony's gamepads: DualSense (PS5) and DualShock 4 (PS4), by cable and by Bluetooth, and writes the
// ones that let them vibrate. Windows does not map them onto XInput and only hands on their raw bytes
// (Window::handleMessage, WM_INPUT); under Linux and Android SDL does this. No system functions here, so tools/test_character_actions.cpp can check it with recorded bytes.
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
    int  battery = -1;     // percent in steps of ten (5, 15 ... 95, 100), -1 = not told: the short report does not
    bool charging = false; // on a cable and not full yet
};

inline void readBattery(Model model, std::span<const uint8_t> sticks, State& state);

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
    if (report[0] != 0x01 || report.size() == kUsbSize) readBattery(model, report.subspan(at), state);
    return true;
}

// The battery in a long report (sticks: where its common part begins). Places and values as in the Linux driver
// (hid-playstation.c): the lower four bits are tenths, above them what the power does
inline void readBattery(Model model, std::span<const uint8_t> sticks, State& state) {
    const size_t at = model == Model::DualSense ? 52 : 29;
    if (sticks.size() <= at) return;
    const int level = sticks[at] & 0x0F, power = sticks[at] >> 4;
    const int percent = level < 10 ? level * 10 + 5 : 100;
    if (model == Model::DualSense) { // 0 runs on it, 1 charges, 2 full; the others: a fault
        if (power > 2) return;
        state.battery = power == 2 ? 100 : percent;
        state.charging = power == 1;
    } else {
        const bool cable = (power & 1) != 0; // (on a cable: below 10 charging, 10 and 11 full, above a fault)
        if (cable && level > 11) return;
        state.battery = percent;
        state.charging = cable && level < 10;
    }
}

// By cable a report has exactly this many bytes; every other size came through the air
constexpr bool byCable(size_t reportSize) { return reportSize == 64; }

// The checksum the gamepad wants under a report sent by Bluetooth: CRC-32 over the byte 0xA2 (not sent) and the report
inline uint32_t checksum(std::span<const uint8_t> report) {
    uint32_t sum = 0xFFFFFFFFu;
    auto add = [&](uint8_t byte) {
        sum ^= byte;
        for (int bit = 0; bit < 8; ++bit) sum = (sum >> 1) ^ (0xEDB88320u & (0u - (sum & 1)));
    };
    add(0xA2);
    for (uint8_t byte : report) add(byte);
    return ~sum;
}

struct MotorReport {
    std::array<uint8_t, 78> bytes{};
    size_t                  size = 0; // 0: not a gamepad of this kind
};
// The report that sets the two motors: strong = the heavy one in the left grip (a deep rumble), weak = the light one in
// the right grip (a fine buzz), 0..255; they run until the next report. counter: one more with every report. Only the
// motors are marked as valid, so the light bar and the triggers stay as they are
inline MotorReport motors(Model model, bool cable, uint8_t strong, uint8_t weak, uint8_t counter) {
    MotorReport report;
    auto& b = report.bytes;
    if (model == Model::DualSense) {
        size_t at = 1; // where the part begins that is the same both ways
        if (cable) b[0] = 0x02, report.size = 48;
        else b[0] = 0x31, b[1] = (uint8_t)(counter << 4), b[2] = 0x10, at = 3, report.size = 78;
        b[at] = 0x03; // the motors, driven like those of the older gamepads instead of by a sound
        b[at + 2] = weak;
        b[at + 3] = strong;
    } else if (model == Model::DualShock4) {
        size_t at = 1;
        if (cable) b[0] = 0x05, report.size = 32;
        else b[0] = 0x11, b[1] = 0xC4, at = 3, report.size = 78;
        b[at] = 0x01;
        b[at + 3] = weak;
        b[at + 4] = strong;
    }
    if (report.size == 78) {
        const uint32_t sum = checksum(std::span(b).first(74));
        for (int i = 0; i < 4; ++i) b[74 + (size_t)i] = (uint8_t)(sum >> (8 * i));
    }
    return report;
}
} // namespace playstation
