#include "platform/Gamepads.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <format>
#include <string>

#include "core/Log.h"
#include "core/System.h"

namespace {
constexpr uint64_t kBatteryEvery = 5000; // ms (SDL knows it from the reports of the device: asking costs nothing much)
constexpr uint64_t kBatteryUnknown = 500; // ... and so often until it is known: the first reports come without it
// Another gamepad takes over once the one in use has been left alone so long. Not at once: a tool that makes a gamepad of
// one kind out of another shows both, and every press would arrive twice
constexpr uint64_t kLeftAlone = 300; // ms
// ... and the one in use counts as left alone after this time even if a button is down: it may lie on it
constexpr uint64_t kForgotten = 10'000; // ms
constexpr uint64_t kTellAgain = 1000;   // ms: a vibration that goes on is told again so often (SDL ends each one by itself)
constexpr uint64_t kLookAfter = 300;    // ms: an unknown device has reported by then how its axes rest
constexpr float    kPushed = 0.5f;      // a stick or trigger pushed this far means it
constexpr float kTriggerFree = 0.1f; // a trigger below this has been let go

InputCode toPadCode(int button) { // 0 = ignore
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH: return input::kPadA;
    case SDL_GAMEPAD_BUTTON_EAST: return input::kPadB;
    case SDL_GAMEPAD_BUTTON_WEST: return input::kPadX;
    case SDL_GAMEPAD_BUTTON_NORTH: return input::kPadY;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return input::kPadLB;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return input::kPadRB;
    case SDL_GAMEPAD_BUTTON_BACK: return input::kPadBack;
    case SDL_GAMEPAD_BUTTON_TOUCHPAD: return input::kPadBack; // (easier to find than the small button)
    case SDL_GAMEPAD_BUTTON_START: return input::kPadStart;
    case SDL_GAMEPAD_BUTTON_LEFT_STICK: return input::kPadLeftStick;
    case SDL_GAMEPAD_BUTTON_RIGHT_STICK: return input::kPadRightStick;
    case SDL_GAMEPAD_BUTTON_DPAD_UP: return input::kPadUp;
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN: return input::kPadDown;
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT: return input::kPadLeft;
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT: return input::kPadRight;
    default: return input::kNone;
    }
}

constexpr int kAxisOf[] = { // by SDL_GamepadAxis
    input::kAxisLeftX, input::kAxisLeftY, input::kAxisRightX, input::kAxisRightY, input::kAxisLeftTrigger, input::kAxisRightTrigger,
};
static_assert(SDL_GAMEPAD_AXIS_LEFTX == 0 && SDL_GAMEPAD_AXIS_RIGHT_TRIGGER == 5);

// What a lamp has to shine with to look like a color of the screen. Its LEDs are linear, so the same numbers look nearly white
struct LampLight { Uint8 red, green, blue; };
LampLight lampLight(int32_t color) {
    const auto linear = [&](int shift) { return std::pow((float)(color >> shift & 0xFF) / 255.0f, 2.2f); };
    const float red = linear(16), green = linear(8), blue = linear(0);
    const float most = std::max({red, green, blue});
    if (most <= 0.0f) return {0, 0, 0};
    const auto level = [&](float part) { return (Uint8)std::lround(part / most * 255.0f); }; // (as bright as it can be)
    return {level(red), level(green), level(blue)};
}

float axisValue(Sint16 value) { return std::clamp((float)value / 32767.0f, -1.0f, 1.0f); }

input::PadBrand brandOf(SDL_Gamepad* pad) {
    switch (SDL_GetGamepadType(pad)) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return input::PadBrand::Xbox; // (also what calls itself one: most gamepads of other makers)
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return input::PadBrand::PlayStation;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR: return input::PadBrand::Nintendo;
    default: break;
    }
    // (for the others SDL assumes A B X Y unless it knows better)
    switch (SDL_GetGamepadButtonLabel(pad, SDL_GAMEPAD_BUTTON_SOUTH)) {
    case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return input::PadBrand::PlayStation;
    case SDL_GAMEPAD_BUTTON_LABEL_B: return input::PadBrand::Nintendo;
    default: return input::PadBrand::Generic;
    }
}

bool inUse(SDL_Gamepad* pad) { // a button is down or a stick or trigger pushed
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT; ++i)
        if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)i)) return true;
    for (int i = 0; i < SDL_GAMEPAD_AXIS_COUNT; ++i)
        if (std::abs(axisValue(SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)i))) > kPushed) return true;
    return false;
}
} // namespace

const char* guessedPadLayout(const PadParts& parts) {
    // Flight sticks, wheels and pedals have axes that do not rest in the middle, arcade boards have no second stick
    const bool sticks = parts.axes >= 2 && std::abs(parts.rest[0]) < kPushed && std::abs(parts.rest[1]) < kPushed;
    if (!sticks || parts.buttons < 8 || parts.buttons > 20 || parts.hats > 1) return "";
    // The commonest arrangement by far in SDL's own list of gamepads for DirectInput: the buttons of the right hand count
    // from the left one over the lower and the right one to the upper, the triggers are buttons, the right stick has the
    // axes 2 and 3
#define B3D_BUTTONS "x:b0,a:b1,b:b2,y:b3,leftshoulder:b4,rightshoulder:b5,back:b8,start:b9,leftstick:b10,rightstick:b11," \
                    "dpup:h0.1,dpright:h0.2,dpdown:h0.4,dpleft:h0.8,leftx:a0,lefty:a1,"
    // An axis that rests at its end is a trigger or the throttle of a joystick, never the right stick: it would turn the
    // camera for ever
    const auto centered = [&](int x, int y) { return std::abs(parts.rest[(size_t)x]) < kPushed && std::abs(parts.rest[(size_t)y]) < kPushed; };
    if (parts.axes >= 6 && centered(2, 5)) return B3D_BUTTONS "rightx:a2,righty:a5,lefttrigger:b6,righttrigger:b7,";
    if (parts.axes >= 6 && centered(3, 4)) return B3D_BUTTONS "rightx:a3,righty:a4,lefttrigger:a2,righttrigger:a5,";
    if (parts.axes >= 4 && parts.axes < 6 && centered(2, 3)) return B3D_BUTTONS "rightx:a2,righty:a3,lefttrigger:b6,righttrigger:b7,";
    return B3D_BUTTONS "lefttrigger:b6,righttrigger:b7,";
#undef B3D_BUTTONS
}

void Gamepads::start() {
    if (running_) return;
#ifdef _WIN32
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");             // (the program has its own)
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); // (SDL has no window here whose focus it could ask for)
#endif
    // By Bluetooth a gamepad of the PlayStation tells its battery and vibrates only after it was asked for its long reports
    SDL_SetHint(SDL_HINT_JOYSTICK_ENHANCED_REPORTS, "1");
    if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD)) {
        logInfo("Gamepads are not available: {}", SDL_GetError());
        return;
    }
    running_ = true;
    // Gamepads SDL does not know: a player may put the list everybody shares for this beside the program or into the folder
    // of the settings
    for (const std::filesystem::path& folder : {executableDir(), programConfigDir()}) {
        const std::filesystem::path file = folder / "gamecontrollerdb.txt";
        std::error_code             ec;
        if (!std::filesystem::exists(file, ec)) continue;
        const std::u8string name = file.u8string();
        if (const int count = SDL_AddGamepadMappingsFromFile(reinterpret_cast<const char*>(name.c_str())); count >= 0)
            logInfo("Gamepads: {} described in gamecontrollerdb.txt", count);
        else logInfo("Gamepads: gamecontrollerdb.txt cannot be read: {}", SDL_GetError());
    }
}

void Gamepads::stop() {
    if (!running_) return;
    running_ = false;
    int count = 0;
    if (SDL_JoystickID* pads = SDL_GetGamepads(&count)) {
        for (int i = 0; i < count; ++i)
            if (SDL_Gamepad* pad = SDL_GetGamepadFromID(pads[i])) {
                if (pads[i] == used_ && vibrationLevel_) vibrate(pad, 0); // nothing goes on vibrating without the program
                SDL_CloseGamepad(pad);
            }
        SDL_free(pads);
    }
    SDL_QuitSubSystem(SDL_INIT_GAMEPAD);
    used_ = 0;
    vibrationLevel_ = 0;
    unknown_.clear();
    slots_ = {};
}

int Gamepads::numberOf(uint32_t id) const {
    for (size_t i = 0; i < slots_.size(); ++i)
        if (id && slots_[i].id == id) return (int)i + 1;
    return 0;
}

void Gamepads::added(uint32_t id, Input& input) {
    if (SDL_GetGamepadFromID(id)) return;
    SDL_Gamepad* pad = SDL_OpenGamepad(id);
    if (!pad) {
        logInfo("Gamepad: cannot be opened: {}", SDL_GetError());
        return;
    }
    const char*       told = SDL_GetGamepadSerial(pad);
    const std::string serial = told ? told : "";
    const uint32_t    product = (uint32_t)SDL_GetGamepadVendor(pad) << 16 | SDL_GetGamepadProduct(pad);
    // The number it had before, if that is free, else the lowest free one
    auto slot = std::ranges::find_if(slots_, [&](const Slot& s) { return !s.id && !serial.empty() && s.serial == serial; });
    if (slot == slots_.end() && serial.empty())
        slot = std::ranges::find_if(slots_, [&](const Slot& s) { return !s.id && s.product == product && s.serial.empty(); });
    if (slot == slots_.end()) slot = std::ranges::find(slots_, 0u, &Slot::id);
    if (slot == slots_.end()) {
        logInfo("Gamepad: more than {} are not used", slots_.size());
        SDL_CloseGamepad(pad);
        return;
    }
    *slot = {.id = id, .serial = serial, .product = product};
    const int number = (int)(slot - slots_.begin()) + 1;
    SDL_SetGamepadPlayerIndex(pad, number - 1); // (the small lamps of many gamepads show it)
    input.setPadSlot(number, {.connected = true});
    const char* name = SDL_GetGamepadName(pad);
    logInfo("Gamepad {}: {} ({:04x}:{:04x})", number, name ? name : "unknown", SDL_GetGamepadVendor(pad), SDL_GetGamepadProduct(pad));
    if (!used_) use(id, input);
}

// Under Windows that is every generic gamepad SDL's list does not name
void Gamepads::tryUnknown(uint32_t id, Input& input) {
    SDL_Joystick* stick = SDL_GetJoystickFromID(id);
    if (!stick) return; // (gone again)
    PadParts parts{SDL_GetNumJoystickAxes(stick), SDL_GetNumJoystickButtons(stick), SDL_GetNumJoystickHats(stick)};
    for (int i = 0; i < std::min(parts.axes, (int)parts.rest.size()); ++i)
        if (Sint16 at = 0; SDL_GetJoystickAxisInitialState(stick, i, &at)) parts.rest[(size_t)i] = axisValue(at);
    const std::string layout = guessedPadLayout(parts);
    char              guid[33]{};
    SDL_GUIDToString(SDL_GetJoystickGUID(stick), guid, sizeof guid);
    std::string name = SDL_GetJoystickName(stick) ? SDL_GetJoystickName(stick) : "unknown";
    SDL_CloseJoystick(stick);
    logInfo("Gamepad: {} ({} axes, {} buttons, {} hats) is not known{}", name, parts.axes, parts.buttons, parts.hats,
            layout.empty() ? " and not used" : ", its layout is guessed");
    if (layout.empty()) return;
    std::ranges::replace(name, ',', ' ');
    if (SDL_AddGamepadMapping((std::string(guid) + "," + name + "," + layout).c_str()) < 0) return;
    added(id, input); // (if SDL reports it too, it is open already)
}

void Gamepads::use(uint32_t id, Input& input) {
    if (used_ == id) return;
    if (used_) {
        if (SDL_Gamepad* before = SDL_GetGamepadFromID(used_); before && vibrationLevel_) vibrate(before, 0);
        if (const int before = numberOf(used_)) slots_[(size_t)before - 1].inHand = input.padActive();
        input.onPadGone(); // (what was held there is not held here)
    }
    vibrationLevel_ = 0;
    heldTriggers_ = 0;
    used_ = id;
    const int number = numberOf(id);
    input.setPadNumber(number);
    const Input::PadSlot known = input.padSlot(number);
    input.setPadBattery(known.battery, known.charging);
    if (SDL_Gamepad* pad = SDL_GetGamepadFromID(id)) input.setPadBrand(brandOf(pad));
}

bool Gamepads::counts(uint32_t id, const Input& input) const {
    const Input::PadWishes& wish = input.padWishes();
    const int               number = numberOf(id);
    if (!number) return false;
    if (input.padSlot(wish.only).connected) return number == wish.only;
    return !(wish.ignored >> (number - 1) & 1);
}

void Gamepads::obey(Input& input) {
    const Input::PadWishes& wish = input.padWishes();
    for (size_t i = 0; i < slots_.size(); ++i) {
        const int32_t color = wish.lights[i];
        if (!slots_[i].id || color < 0 || color == slots_[i].light) continue;
        slots_[i].light = color; // (also if it has no lamp: once is enough)
        const LampLight light = lampLight(color);
        SDL_SetGamepadLED(SDL_GetGamepadFromID(slots_[i].id), light.red, light.green, light.blue);
    }
    const bool one = input.padSlot(wish.only).connected;
    const bool begins = one && wish.only != only_;
    only_ = one ? wish.only : 0;
    if (begins && numberOf(used_) == wish.only) input.usePad(); // (it was the last one used, before the mouse)
    if (one ? numberOf(used_) == wish.only : !used_ ? !wish.ignored : counts(used_, input)) return;
    const auto next = std::ranges::find_if(slots_, [&](const Slot& s) { return s.id && counts(s.id, input); });
    if (next == slots_.end()) {
        if (used_) use(0, input);
        return;
    }
    if (used_ == next->id) return;
    use(next->id, input);
    // Its player goes on with what they had in hand. A stick already pushed counts at once, a button only when pressed anew
    if (one || next->inHand) {
        readAll(input, true);
        SDL_Gamepad* pad = SDL_GetGamepadFromID(used_);
        for (int i = SDL_GAMEPAD_AXIS_LEFT_TRIGGER; i < (int)std::size(kAxisOf); ++i)
            if (axisValue(SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)i)) > kTriggerFree) heldTriggers_ |= 1u << i;
        input.usePad();
    }
}

bool Gamepads::mayTakeOver(uint32_t id, uint64_t now) const {
    if (id == used_ || !used_) return true;
    SDL_Gamepad* pad = SDL_GetGamepadFromID(used_);
    return !pad || now - usedAt_ > (inUse(pad) ? kForgotten : kLeftAlone);
}

void Gamepads::take(const SDL_Event& event, Input& input, bool focus) {
    const uint64_t now = SDL_GetTicks();
    switch (event.type) {
    case SDL_EVENT_JOYSTICK_ADDED: {
        const uint32_t id = event.jdevice.which;
        if (SDL_IsGamepad(id)) break; // (arrives as an event of its own)
        const SDL_JoystickType type = SDL_GetJoystickTypeForID(id);
        if (type != SDL_JOYSTICK_TYPE_UNKNOWN && type != SDL_JOYSTICK_TYPE_GAMEPAD) break; // (a wheel, a flight stick)
        if (SDL_OpenJoystick(id)) unknown_.push_back({id, now + kLookAfter});
        break;
    }
    case SDL_EVENT_GAMEPAD_ADDED: added(event.gdevice.which, input); break;
    case SDL_EVENT_GAMEPAD_REMAPPED: // (its make may be known only now)
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gdevice.which); pad && event.gdevice.which == used_) input.setPadBrand(brandOf(pad));
        break;
    case SDL_EVENT_GAMEPAD_REMOVED: {
        if (SDL_Gamepad* pad = SDL_GetGamepadFromID(event.gdevice.which)) SDL_CloseGamepad(pad);
        if (const int number = numberOf(event.gdevice.which)) {
            slots_[(size_t)number - 1].id = 0;
            input.setPadSlot(number, {});
            logInfo("Gamepad {} is gone", number);
        }
        if (event.gdevice.which != used_) break;
        used_ = 0;
        vibrationLevel_ = 0;
        input.onPadGone();
        input.setPadNumber(0);
        input.setPadBattery(-1);
        int count = 0; // another one that is still there
        if (SDL_JoystickID* pads = SDL_GetGamepads(&count)) {
            for (int i = 0; i < count && !used_; ++i)
                if (counts(pads[i], input)) use(pads[i], input);
            SDL_free(pads);
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        if (!focus) break;
        const uint32_t  id = event.gbutton.which;
        const InputCode code = toPadCode(event.gbutton.button);
        const int       number = numberOf(id);
        if (event.gbutton.down && number) input.onPadTouched(number);
        if (!counts(id, input)) { // (the menu everybody may open)
            if (code == input::kPadStart && event.gbutton.down && number) input.onPadButton(code, true), input.onPadButton(code, false);
            break;
        }
        if (id != used_) {
            if (!event.gbutton.down || !mayTakeOver(id, now)) break;
            use(id, input);
        }
        usedAt_ = now;
        input.onPadButton(code, event.gbutton.down);
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        if (!focus || event.gaxis.axis >= std::size(kAxisOf)) break;
        const uint32_t id = event.gaxis.which;
        const float    value = axisValue(event.gaxis.value);
        if (const int number = numberOf(id); number && std::abs(value) > kPushed) input.onPadTouched(number);
        if (!counts(id, input)) break;
        if (id != used_) { // (a stick at rest trembles a little: that takes nothing over)
            if (std::abs(value) < kPushed || !mayTakeOver(id, now)) break;
            use(id, input);
        }
        if (std::abs(value) > kPushed) usedAt_ = now;
        if (const uint32_t bit = 1u << event.gaxis.axis; heldTriggers_ & bit) { // (like a button: only when pressed anew)
            if (value > kTriggerFree) break;
            heldTriggers_ &= ~bit;
        }
        input.onPadAxis(kAxisOf[event.gaxis.axis], value);
        break;
    }
    default: break;
    }
}

void Gamepads::readAll(Input& input, bool sticksOnly) {
    SDL_Gamepad* pad = used_ ? SDL_GetGamepadFromID(used_) : nullptr;
    if (!pad) return;
    for (int i = 0; i < SDL_GAMEPAD_BUTTON_COUNT && !sticksOnly; ++i)
        if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)i)) input.onPadButton(toPadCode(i), true);
    for (int i = 0; i < (sticksOnly ? (int)SDL_GAMEPAD_AXIS_LEFT_TRIGGER : (int)std::size(kAxisOf)); ++i)
        input.onPadAxis(kAxisOf[i], axisValue(SDL_GetGamepadAxis(pad, (SDL_GamepadAxis)i)));
}

void Gamepads::vibrate(SDL_Gamepad* pad, uint32_t level) const {
    SDL_RumbleGamepad(pad, (Uint16)(level >> 16), (Uint16)level, (Uint32)(Input::kLongestVibration * 1000));
}

// Of every gamepad: a menu may show those of the others too
void Gamepads::askBatteries(Input& input, uint64_t now) {
    for (size_t i = 0; i < slots_.size(); ++i) {
        Slot& slot = slots_[i];
        if (!slot.id || now < slot.batteryNext) continue;
        int                  percent = -1;
        const SDL_PowerState power = SDL_GetGamepadPowerInfo(SDL_GetGamepadFromID(slot.id), &percent);
        const bool           charging = power == SDL_POWERSTATE_CHARGING;
        if (power != SDL_POWERSTATE_ON_BATTERY && power != SDL_POWERSTATE_CHARGED && !charging) percent = -1;
        input.setPadSlot((int)i + 1, {.connected = true, .battery = percent, .charging = charging && percent >= 0});
        if (slot.id == used_) input.setPadBattery(percent, charging);
        slot.batteryNext = now + (percent < 0 ? kBatteryUnknown : kBatteryEvery);
    }
}

void Gamepads::update(Input& input, bool focus) {
    const uint64_t now = SDL_GetTicks();
    // (also without gamepads: effects that are over go)
    Input::Vibration wish = input.nextVibration(vibrationAt_ ? (float)(now - vibrationAt_) / 1000.0f : 0.0f);
    vibrationAt_ = now;
    if (!running_) return;
#ifdef _WIN32
    SDL_Event event; // (elsewhere they come with those of the window)
    while (SDL_PollEvent(&event)) take(event, input, focus);
#endif
    while (!unknown_.empty() && now >= unknown_.front().at) {
        const uint32_t id = unknown_.front().id;
        unknown_.erase(unknown_.begin());
        tryUnknown(id, input);
    }
    if (focus != focus_) {
        focus_ = focus;
        if (focus) readAll(input); // (a stick that is held already moves on)
        else if (used_) input.onPadGone();
    }
    obey(input);
    askBatteries(input, now);
    // Vibration: a change is sent at once, one that goes on now and then
    if (!focus) wish = {};
    const uint32_t level = (uint32_t)(wish.strong * 65535.0f) << 16 | (uint32_t)(wish.weak * 65535.0f);
    SDL_Gamepad*   pad = used_ ? SDL_GetGamepadFromID(used_) : nullptr;
    if (!pad) return;
    if (level != vibrationLevel_ || (level && now - vibrationTold_ > kTellAgain)) {
        vibrationLevel_ = level;
        vibrationTold_ = now;
        vibrate(pad, level);
    }
}
