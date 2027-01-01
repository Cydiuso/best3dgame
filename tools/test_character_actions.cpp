#include "game/Bindings.h"
#include "game/Player.h"
#include "world/World.h"
#include "game/ScreenGraph.h"
#include "renderer/overlay/Overlay.h"
#include "net/Protocol.h"
#include "platform/Input.h"
#include "platform/PlayStationPad.h"
#include "rules/Combat.h"
#include "rules/PlayStyle.h"

#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {
void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

void shortTaps(const char* key, int code) {
    Input input;
    input.setCaptured(true);
    CharacterStyle style;
    parseCharacterLine({"action", "Select", key}, style);
    Bindings keys(input);
    keys.setActions(style.actions);
    WorldSettings settings;
    settings.empty = true;
    World world(42, settings);
    Player player;
    player.reset({}, true);
    player.setStyle(style);
    auto tap = [&] {
        input.onKey(code, true);
        input.onKey(code, false);
        input.beginFrame();
        player.update(input, keys, world, kTickDt * .2f);
        input.beginFrame();
    };
    tap();
    check(player.pendingCommands().empty(), "Tap fits between steps");
    player.update(input, keys, world, kTickDt * 2);
    const auto& commands = player.pendingCommands();
    check(commands.size() == 2 && commands[0].actions == 1 && commands[1].actions == 0, "Tap in one command only");
    tap();
    input.setCaptured(false);
    player.update(input, keys, world, kTickDt);
    check(commands.back().actions == 0, "Opening a menu discards pending taps");
    input.setCaptured(true);
    tap();
    player.reset({}, true);
    player.update(input, keys, world, kTickDt);
    check(commands.size() == 1 && commands.back().actions == 0, "Reset clears pending taps");
}

// The bytes of a gamepad of the PlayStation -> buttons, sticks, triggers; and what the left stick does for the bindings
void playStationPad() {
    using namespace playstation;
    check(modelOf(0x054C, 0x0CE6) == Model::DualSense && modelOf(0x054C, 0x09CC) == Model::DualShock4 &&
              modelOf(0x045E, 0x0CE6) == Model::None, "Which device it is");
    State state;
    auto down = [&](InputCode code) { return state.buttons[code - input::kPadFirst]; };
    auto near = [](float a, float b) { return a > b - .01f && a < b + .01f; };
    // DualSense by Bluetooth, the short report (padded to the size of the long one): cross, R2 half, stick right, D-pad up
    std::array<uint8_t, 78> air{0x01, 255, 128, 128, 0, 0x20 | 0, 0x08, 0, 0, 128};
    check(read(Model::DualSense, air, state) && down(input::kPadA) && down(input::kPadUp) && !down(input::kPadB) &&
              near(state.axes[input::kAxisLeftX], 1) && near(state.axes[input::kAxisRightY], -1) &&
              near(state.axes[input::kAxisRightTrigger], .5f) && near(state.axes[input::kAxisLeftY], 0), "Short report");
    // The long one: circle and the touch pad
    std::array<uint8_t, 78> full{0x31, 0x10, 128, 255, 128, 128, 255, 0, 7, 0x48, 0x02, 0x02};
    check(read(Model::DualSense, full, state) && down(input::kPadB) && down(input::kPadRB) && down(input::kPadBack) &&
              !down(input::kPadUp) && near(state.axes[input::kAxisLeftY], 1) && near(state.axes[input::kAxisLeftTrigger], 1),
          "Long report by Bluetooth");
    // By cable
    std::array<uint8_t, 64> cable{0x01, 128, 128, 0, 128, 0, 255, 7, 0x80 | 5, 0x20, 0};
    check(read(Model::DualSense, cable, state) && down(input::kPadY) && down(input::kPadStart) && down(input::kPadDown) &&
              down(input::kPadLeft) && near(state.axes[input::kAxisRightX], -1) && near(state.axes[input::kAxisRightTrigger], 1),
          "By cable");
    std::array<uint8_t, 64> four{0x01, 128, 128, 128, 128, 0x18, 0x01, 0, 255, 0};
    check(read(Model::DualShock4, four, state) && down(input::kPadX) && down(input::kPadLB) &&
              near(state.axes[input::kAxisLeftTrigger], 1), "DualShock 4 by cable");
    check(!read(Model::DualSense, std::span(full).first(6), state) && !read(Model::None, air, state), "Nothing else is taken");

    // The battery: only the long reports tell it
    const auto battery = [&](Model model, auto report, size_t at, uint8_t status, int percent, bool charging) {
        report[at] = status;
        return read(model, report, state) && state.battery == percent && state.charging == charging;
    };
    check(battery(Model::DualSense, full, 54, 0x01, 15, false) && battery(Model::DualSense, cable, 53, 0x17, 75, true) &&
              battery(Model::DualSense, cable, 53, 0x2A, 100, false) && battery(Model::DualSense, full, 54, 0xB3, -1, false) &&
              battery(Model::DualSense, air, 54, 0x05, -1, false), "Battery of the DualSense");
    std::array<uint8_t, 78> fourAir{0x11, 0xC0, 0, 128, 128, 128, 128, 0x08};
    check(battery(Model::DualShock4, fourAir, 32, 0x02, 25, false) && battery(Model::DualShock4, four, 30, 0x14, 45, true) &&
              battery(Model::DualShock4, four, 30, 0x1B, 100, false) && battery(Model::DualShock4, four, 30, 0x1F, -1, false),
          "Battery of the DualShock 4");

    // The reports that let it vibrate. The checksum against another implementation of CRC-32
    const MotorReport cableMotors = motors(Model::DualSense, true, 200, 90, 3);
    check(cableMotors.size == 48 && cableMotors.bytes[0] == 0x02 && cableMotors.bytes[1] == 0x03 && cableMotors.bytes[3] == 90 &&
              cableMotors.bytes[4] == 200, "DualSense by cable vibrates");
    const MotorReport airMotors = motors(Model::DualSense, false, 200, 90, 3);
    check(airMotors.size == 78 && airMotors.bytes[0] == 0x31 && airMotors.bytes[1] == 0x30 && airMotors.bytes[5] == 90 &&
              airMotors.bytes[6] == 200, "DualSense by Bluetooth vibrates");
    uint32_t sum = 0;
    for (int i = 0; i < 4; ++i) sum |= (uint32_t)airMotors.bytes[74 + (size_t)i] << (8 * i);
    check(sum == checksum(std::span(airMotors.bytes).first(74)) && sum != checksum(std::span(cableMotors.bytes).first(74)),
          "The checksum lies at the end");
    const std::array<uint8_t, 9> digits{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    check(checksum(digits) == 0x63DA9F12u, "The checksum is CRC-32 with 0xA2 in front");
    const MotorReport fourMotors = motors(Model::DualShock4, false, 200, 90, 3);
    check(fourMotors.bytes[0] == 0x11 && fourMotors.bytes[3] == 0x01 && fourMotors.bytes[6] == 90 && fourMotors.bytes[7] == 200 &&
              motors(Model::DualShock4, true, 1, 2, 0).size == 32 && motors(Model::None, true, 1, 2, 0).size == 0,
          "DualShock 4 vibrates");

    Input input;
    input.vibrate(1, 1, 1);
    check(input.nextVibration(0).strong == 0, "No vibration for a player at the keyboard");
    input.onPadButton(input::kPadA, true);
    input.vibrate(.8f, .1f, .2f);
    input.vibrate(.2f, .5f, 1);
    Input::Vibration felt = input.nextVibration(.25f);
    check(near(felt.strong, .8f) && near(felt.weak, .5f), "The strongest effect is felt on each motor");
    felt = input.nextVibration(.25f);
    check(near(felt.strong, .2f) && near(felt.weak, .5f), "A short effect ends first");
    input.onPadGone();
    check(input.nextVibration(0).weak == 0, "Nothing vibrates any more without the gamepad");
    input = {};
    input.setCaptured(true);
    CharacterStyle style;
    parseCharacterLine({"action", "Right", "d", "right", "pad-right"}, style);
    parseCharacterLine({"action", "Jump", "w", "ctrl", "pad-up"}, style);
    Bindings keys(input);
    CommandUse use;
    use.walks = use.back = use.sprints = false;
    keys.setUse(use);
    keys.setActions(style.actions);
    input.onPadAxis(input::kAxisLeftX, .9f);
    input.onPadAxis(input::kAxisLeftY, -.8f);
    input.beginFrame();
    check(keys.actionHeld(0) && keys.actionPressed(0) && !keys.actionHeld(1), "A slanted stick walks and does not jump");
    input.onPadAxis(input::kAxisLeftX, .1f);
    input.onPadAxis(input::kAxisLeftY, -1);
    input.beginFrame();
    check(!keys.actionHeld(0) && keys.actionPressed(1), "Straight up is up");
    input.setPadBrand(input::PadBrand::PlayStation);
    input.onPadAxis(input::kAxisRightTrigger, .9f);
    check(input.isCodeHeld(input::kPadRT) && input.padActive() && inputCodeLabel(input::kPadA, input.padBrand()) == "Cross",
          "The trigger is a button, the buttons have their names");
    input.onCursor(2, 1);
    check(input.padActive(), "A shaken table is not the mouse");
    for (int x = 3; x < 12; ++x) input.onCursor((float)x, 1);
    check(!input.padActive(), "The mouse takes over, also when it moves slowly");
    input.onPadAxis(input::kAxisRightTrigger, .9f);
    input.onPadButton(input::kPadRT, true);
    check(!input.padActive(), "A gamepad that lies on its trigger does not keep the mouse out");
    input.onPadAxis(input::kAxisRightTrigger, 0);
    check(input.padActive(), "Letting go is using it");
    check(input.mouseResting(), "The gamepad puts the mouse to rest");
    input.onKey('W', true);
    check(!input.padActive() && input.mouseResting(), "A key does not wake it");
    input.onPadAxis(input::kAxisLeftX, .4f);
    check(input.padActive(), "After a key a stick that is pushed a little takes over");
    input.onKey('W', true);
    check(input.padActive(), "A key that is still held repeats itself: that is no use of it");
    input.onKey('W', false);
    input.onPadAxis(input::kAxisLeftX, 0);
    input.onPadButton(input::kPadB, true);
    input.onPadButton(input::kPadB, false);
    input.placeCursor(400, 300);
    input.onCursor(403, 300);
    check(input.mouseResting(), "Nor does a window that comes to the front under it, or a nudge");
    input.onCursor(408, 300);
    check(!input.mouseResting() && !input.padActive(), "A movement does");
    input.onPadGone();
    check(!input.padActive() && !input.isCodeHeld(input::kPadRT), "Without a gamepad nothing is held");
    input.onPadButton(input::kPadA, true);
    check(input.isCodeHeld(input::kPadA), "A button is held");
    input.spendPadPress(input::kPadA);
    check(!input.isCodeHeld(input::kPadA), "A press a menu has used is not held in the game behind it");
    input.onPadButton(input::kPadA, false);
    input.onPadButton(input::kPadA, true);
    check(input.isCodeHeld(input::kPadA), "The next press counts again");
    input.onWheel(1);
    check(!input.padActive(), "So does the wheel");
    // While a line is written the game sees no key and no button, the field its own
    input.setTextMode(true);
    input.onKey(0x11, true), input.onKey('V', true), input.onPadButton(input::kPadB, true);
    input.beginFrame();
    check(input.wasShortcutPressed('V') && !input.wasKeyPressed('V') && input.wasPadPressed(input::kPadB) &&
              !input.wasCodePressed(input::kPadB), "Keys of a text field");
    input.onKey(0x11, true), input.onKey(0x12, true), input.onKey('V', true);
    input.beginFrame();
    check(!input.wasShortcutPressed('V') && !input.holdsCtrl(), "AltGr writes letters");
    input.releaseAllKeys();
    input.setTextMode(false);
    use.walks = true; // now the stick is that of the walk commands
    keys.setUse(use);
    input.beginFrame();
    check(!keys.actionHeld(1), "A stick with a use of its own is not the directional pad");
}

void hudConfirmation() {
    ScreenStyle style;
    std::istringstream input(R"(node 1 screen.frame 0 0
node 2 screen.button 300 0
value 2 "name" "Select"
value 2 "number" 3
value 2 "hit_only" 1
value 2 "confirm" 1
flow 1 "out" 2
node 3 screen.button 600 0
value 3 "name" "Other"
value 3 "number" 4
value 3 "confirm" 1
flow 2 "out" 3
)");
    std::string line, error;
    while (std::getline(input, line))
        if (!style.graph.parseLine(splitLine(line), error)) check(false, error.c_str());
    ScreenGraph screen;
    screen.load(style);
    Overlay overlay;
    check(!screen.requestConfirm(), "No HUD drawn yet");
    screen.draw({}, overlay);
    check(screen.takePresses().empty() && screen.requestConfirm(), "Visible HUD requests Enter");
    screen.draw({}, overlay);
    const auto presses = screen.takePresses();
    check(presses.size() == 1 && presses[0].number == 3, "Enter triggers the first default button");
    screen.draw({}, overlay);
    check(screen.takePresses().empty(), "Confirm only once");
    screen.clear();
    check(!screen.requestConfirm(), "Unload releases Enter");
}
// Health, stamina and blows come from the character (VitalRules); without "vital" lines they are the standard
void vitalRules() {
    const EquipmentIds bare{};
    CharacterStyle standard;
    const VitalRules& s = standard.vitals;
    check(maxHealth(bare, s) == 100 && startHealth(bare, s) == 100 && attackDamage(bare, s) == 4, "Standard health");
    check(swingSeconds(bare, s) == 0.7f && s.respawnSeconds == 10 && s.meleeRespawnSeconds == 5 && s.healDelay == 8 &&
              s.healPerSecond == 3 && s.protectSeconds == 5,
          "Standard times");
    std::string text;
    appendCharacterText(standard, text);
    check(text.find("vital ") == std::string::npos, "A standard character writes no vital lines");

    CharacterStyle tank;
    for (const auto& line : {std::vector<std::string>{"vital", "health", "250"}, {"vital", "heal_per_second", "0"},
                             {"vital", "respawn", "2"}, {"vital", "respawn_melee", "-1"},
                             {"vital", "blow_damage", "0"}, {"vital", "stamina", "200"}})
        check(parseCharacterLine(line, tank), "Vital line");
    text.clear();
    appendCharacterText(tank, text);
    CharacterStyle again;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) parseCharacterLine(splitLine(line), again);
    check(again.vitals == tank.vitals, "Vital lines round trip");
    const VitalRules& v = tank.vitals;
    check(maxHealth(bare, v) == 250 && attackDamage(bare, v) == 0, "Tank health and no bare hand");

    Vitality life{.health = startHealth(bare, v)};
    applyHit(life, 40, 1, 0.0, v.respawnSeconds);
    for (int tick = 1; tick <= 60 * 30; ++tick)
        check(!updateVitality(life, v, 250, tick * (double)kTickDt, kTickDt), "Alive");
    check(life.health == 210, "No self-healing");
    check(applyHit(life, 1000, 1, 100.0, v.respawnSeconds), "Defeated");
    check(!updateVitality(life, v, 250, 101.9, kTickDt) && updateVitality(life, v, 250, 102.0, kTickDt), "Back after 2 s");
    respawn(life, v, startHealth(bare, v), 102.0);
    check(applyHit(life, 1000, 1, 200.0, v.meleeRespawnSeconds) && !updateVitality(life, v, 250, 1e12, kTickDt),
          "Never back by itself");
    Vitality other{.health = 100};
    applyHit(other, 30, 1, 0.0, 10);
    for (int tick = 1; tick <= 60 * 10; ++tick) updateVitality(other, s, 100, tick * (double)kTickDt, kTickDt);
    check(other.health >= 75 && other.health <= 76, "Standard healing: 3 per second after 8 s");

    // Sprinting: the standard costs 12 points per second; a character without a limit ("stamina 0") never tires
    WorldSettings settings;
    settings.empty = true;
    World world(42, settings);
    auto sprint = [&](const CharacterStyle& style, int seconds) {
        PlayerState state = spawnPlayerState(world, 0, 0, 0);
        const MoveObstacles obstacles{.staminaFactor = style.stamina, .vitals = &style.vitals};
        for (uint32_t i = 1; i <= (uint32_t)(seconds * kTickRate); ++i)
            simulatePlayer(state, {.sequence = i, .buttons = kButtonForward | kButtonSprint}, world, Race::None, obstacles);
        return (int)state.stamina;
    };
    check(sprint(standard, 2) == 760, "Standard sprint cost");
    check(sprint(tank, 2) == 1760, "More stamina");
    CharacterStyle endless;
    endless.stamina = 0;
    check(sprint(endless, 20) == 1000, "No stamina limit");
    CharacterStyle slow = standard;
    slow.vitals.sprintCost = 7; // not a whole number of tenths per step
    check(sprint(slow, 10) == 1000 - 70 * 10, "Uneven rates add up");
}

// What was fixed in the engine once: the touch of enemies in the side view, pickups, how a figure walks in 3D. Without
// such a line everything is as it was; what differs goes through the lines of the rune (project file and content)
CharacterStyle readBack(const CharacterStyle& style) {
    std::string text;
    appendCharacterText(style, text);
    CharacterStyle again;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) parseCharacterLine(splitLine(line), again);
    return again;
}

void movementRules() {
    const SideRules side;
    check(side.stomp == 1 && side.stompBounce == 0.8f && side.touchProtect == 1.2f, "Standard touch of an enemy");
    check(kPlainVitals.springSeconds == 20 && kPlainVitals.boxSeconds == 5, "Standard pickups");
    CharacterStyle runner;
    for (const auto& line : {std::vector<std::string>{"movement", "side"}, {"rule", "stomp", "0"}, {"rule", "stomp_bounce", "1.5"},
                             {"rule", "touch_protection", "3"}, {"vital", "spring_back", "2"}, {"vital", "box_back", "9"}})
        check(parseCharacterLine(line, runner), "Side line");
    const CharacterStyle same = readBack(runner);
    check(same.side.stomp == 0 && same.side.stompBounce == 1.5f && same.side.touchProtect == 3 && same.vitals.springSeconds == 2 &&
              same.vitals.boxSeconds == 9, "Side rules round trip");
    check(!runner.walkRules() && runner.sideRules(), "Only the rules of its movement");

    CharacterStyle standard, light;
    std::string text;
    appendCharacterText(standard, text);
    check(text.find("rule ") == std::string::npos, "A standard character writes no rules");
    for (const auto& line : {std::vector<std::string>{"movement", "free"}, {"rule", "sprint", "2"}, {"rule", "gravity", "0.25"},
                             {"rule", "acceleration", "0.1"}, {"rule", "wading", "1"}, {"rule", "swim", "3"}, {"rule", "step_height", "1"}})
        check(parseCharacterLine(line, light), "Walk line");
    check(readBack(light).walk == light.walk && light.walk.stepUp == 1 && light.walk.swim == 3, "Walk rules round trip");

    WorldSettings settings;
    settings.empty = true;
    World world(42, settings);
    struct Run {
        float speed, top;
        int   airTicks;
    };
    // Sprinting for 3 s, then a jump: the speed reached, how high it went and how long it took
    const std::vector<ShapeCollider> step{{.z = -4, .halfWidth = 3, .halfLength = 1, .top = {0.8f, 0.8f, 0.8f, 0.8f}}};
    auto obstaclesOf = [](const CharacterStyle& style) { return MoveObstacles{.vitals = &style.vitals, .walk = style.walkRules()}; };
    auto run = [&](const CharacterStyle& style) {
        PlayerState s = spawnPlayerState(world, 0, 0, 0);
        const float ground = s.feet.y;
        uint32_t    at = 1;
        for (; at <= 180; ++at) simulatePlayer(s, {.sequence = at, .buttons = kButtonForward | kButtonSprint}, world, Race::None, obstaclesOf(style));
        Run r{s.horizontalSpeed(), 0, 0};
        simulatePlayer(s, {.sequence = at++, .buttons = kButtonJump}, world, Race::None, obstaclesOf(style));
        for (; !s.onGround && r.airTicks < 600; ++r.airTicks) {
            r.top = std::max(r.top, s.feet.y - ground);
            simulatePlayer(s, {.sequence = at++}, world, Race::None, obstaclesOf(style));
        }
        return r;
    };
    CharacterStyle fast = standard, moon = standard;
    fast.walk.sprint = 2;
    moon.walk.gravity = 0.25f;
    const Run plain = run(standard), quick = run(fast), slow = run(moon);
    check(std::abs(plain.speed - 9.0f) < 0.05f && std::abs(quick.speed - 18.0f) < 0.1f, "Factor on sprinting");
    check(std::abs(plain.top - 1.2f) < 0.1f && std::abs(slow.top - plain.top) < 0.1f, "Less gravity: a jump as high");
    check(slow.airTicks > plain.airTicks * 3 / 2, "... that takes longer");
    // An edge of 0.8 m: a wall for the standard, a step for a character that says so
    auto over = [&](const CharacterStyle& style) {
        PlayerState s = spawnPlayerState(world, 0, 0, 0);
        const float ground = s.feet.y;
        std::vector<ShapeCollider> shapes = step;
        shapes[0].bottom = ground;
        for (float& t : shapes[0].top) t += ground;
        MoveObstacles obstacles = obstaclesOf(style);
        obstacles.shapes = shapes;
        for (uint32_t i = 1; i <= 50; ++i) simulatePlayer(s, {.sequence = i, .buttons = kButtonForward}, world, Race::None, obstacles);
        return s.feet.y - ground;
    };
    CharacterStyle tall = standard;
    tall.walk.stepUp = 1;
    check(over(standard) < 0.1f && std::abs(over(tall) - 0.8f) < 0.05f, "Step height");
    // Falling onto a shape: it catches the feet however far they come down in one step, and it carries them afterwards
    auto dropped = [&](const CharacterStyle& style) {
        PlayerState s = spawnPlayerState(world, 0, 0, 0);
        const float ground = s.feet.y;
        const std::vector<ShapeCollider> table{{.halfWidth = 2, .halfLength = 2, .bottom = ground, .top = {ground + 1, ground + 1, ground + 1, ground + 1}}};
        MoveObstacles obstacles = obstaclesOf(style);
        obstacles.shapes = table;
        s.feet.y = ground + 12;
        s.onGround = false;
        for (uint32_t i = 1; i <= 240; ++i) simulatePlayer(s, {.sequence = i}, world, Race::None, obstacles);
        return s.feet.y - ground;
    };
    CharacterStyle heavy = standard;
    heavy.walk.gravity = 5;
    heavy.walk.stepUp = 0.15f;
    check(std::abs(dropped(standard) - 1) < 0.01f && std::abs(dropped(heavy) - 1) < 0.01f, "A shape catches who falls on it");
}

// Sunrise and sunset by the clock: the welcome carries them, the light of the day stays that of the sun
void sunHours() {
    WorldClock clock;
    check(clockText(clockAtHours(6, 0.5f)) == "06:00" && clockAtHours(20, 0.5f).isNight() && !clockAtHours(19.9f, 0.5f).isNight(), "Standard day");
    WorldSettings world;
    world.sunrise = 4 * 60 + 30;
    world.sunset = 22 * 60;
    clock.setWorld(world);
    const WorldClock early = clockAtHours(5, 0.5f, clock), late = clockAtHours(23, 0.5f, clock), noon = clockAtHours(13.25f, 0.5f, clock);
    check(!early.isNight() && std::abs(early.hours() - 5) < 0.01f && early.sunHours() > 6, "Up at five");
    check(late.isNight() && std::abs(late.hours() - 23) < 0.01f && late.sunHours() > 20, "Night at eleven");
    check(std::abs(noon.sunHours() - 13) < 0.01f && std::abs(noon.sunAngle() - kPi * 0.5f) < 0.01f, "The middle of the day");
    check(std::abs(clockAtHours(2, 0.5f, clock).hours() - 2) < 0.01f, "After midnight");
    WelcomeMsg welcome;
    welcome.world = world;
    const auto got = decodeServerMessage(encode(ServerMessage{welcome}));
    check(got && std::holds_alternative<WelcomeMsg>(*got), "Welcome packet");
    const WorldSettings& there = std::get<WelcomeMsg>(*got).world;
    check(there.sunrise == world.sunrise && there.sunset == world.sunset, "The welcome carries them");
    world.sunrise = 23 * 60, world.sunset = 60;
    world.clamp();
    check(world.sunset == 24 * 60 && world.sunrise == 23 * 60, "The sun is up for an hour at least");
}
} // namespace

// A project calls the actions of its characters by a name of its own in the list of the keys, translated by its language
// files; two actions it gave the same key on purpose are no clash, one the player made is
void namedActions() {
    PlayStyles styles;
    CommandStyle command;
    check(parseCommandLine({"key", "action Cycle", "The next weapon"}, command) && command.command == "action Cycle", "The name of an action");
    check(!parseCommandLine({"key", "nonsense", "Name"}, command), "Neither a command nor an action");
    command = {.command = "action Cycle", .name = "The next weapon", .names = {{"xx", "Weiter"}}};
    styles.commands = {command};
    check(parsePlayStyles(playStylesText(styles)).commands == styles.commands, "The name reaches the players");

    CharacterStyle style;
    parseCharacterLine({"action", "Cycle", "r", "-", "pad-lb"}, style);
    parseCharacterLine({"action", "Use", "f", "-", "pad-lb"}, style);
    Input input;
    Bindings keys(input);
    keys.setActions(style.actions);
    keys.setProject(styles.commands);
    const size_t cycle = (size_t)Command::Count, use = cycle + 1;
    check(keys.rowName(cycle) == "The next weapon" && keys.rowName(use) == "Use", "Names in the list");
    check(!keys.clashes(cycle, kPadSlot) && !keys.clashes(use, kPadSlot), "Shared on purpose");
    keys.setUse({.walks = false, .back = false, .sprints = false, .strikes = false, .uses = false, .bag = false, .builds = false, .players = false});
    keys.set(use, 0, 'R');
    check(keys.clashes(use, 0) && keys.clashes(cycle, 0), "A key the player gave twice");
}

int main() {
    vitalRules();
    movementRules();
    sunHours();
    playStationPad();
    namedActions();
    hudConfirmation();
    shortTaps("tab", 9);
    shortTaps("f5", 0x74);
    check(inputCodeFromKey("f4") == 0, "Reserved debug shortcut");
    CharacterStyle style;
    for (int i = 0; i <= kMaxCharacterActions; ++i)
        parseCharacterLine({"action", std::to_string(i), std::string(1, char('a' + i))}, style);
    check(style.actions.size() == (size_t)kMaxCharacterActions, "Character action count");
    Input input;
    input.setCaptured(true);
    Bindings keys(input);
    keys.setActions(style.actions);
    for (int key : {'A', 'I', 'P', 'X'}) input.onKey(key, true);
    ActionBits mask = 0;
    for (size_t i = 0; i < style.actions.size(); ++i)
        if (keys.actionHeld(i)) mask |= 1u << i;
    check(mask == 0x808101, "Lower and upper action bindings");

    InputMsg msg;
    msg.commands.push_back({.sequence = 1, .buttons = kButtonForward, .actions = mask});
    msg.commands.push_back({.sequence = 2, .actions = 0});
    const auto commands = decodeClientMessage(encode(ClientMessage{msg}));
    check(commands && std::holds_alternative<InputMsg>(*commands), "Input packet");
    const auto& steps = std::get<InputMsg>(*commands).commands;
    check(steps.size() == 2 && steps[0].buttons == kButtonForward && steps[0].actions == mask &&
              steps[1].sequence == 2 && steps[1].actions == 0, "Held and released actions");

    SnapshotMsg snapshot;
    snapshot.players.resize(2);
    PlayerState& state = snapshot.players[0].state;
    state.actionsHeld = mask;
    state.onGround = true;
    state.lying = true;
    state.memory[0] = -3;
    state.memory[kCharacterMemory - 1] = 17;
    snapshot.players[1].id = 7;
    const auto reply = decodeServerMessage(encode(ServerMessage{snapshot}));
    check(reply && std::holds_alternative<SnapshotMsg>(*reply), "Snapshot packet");
    const auto& players = std::get<SnapshotMsg>(*reply).players;
    check(players.size() == 2 && players[1].id == 7 && players[1].state.actionsHeld == 0, "Snapshot alignment");
    const PlayerState& copy = players[0].state;
    check(copy.actionsHeld == mask && copy.onGround && copy.lying, "Snapshot actions and flags");
    for (int i = 0; i < kCharacterMemory; ++i)
        check(copy.memory[i] == state.memory[i], "Character memory");
    std::puts("Character actions OK");
}
