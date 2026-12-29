#include "rules/PlayStyle.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <unordered_set>

#include "core/Text.h"
#include "logic/LogicGraph.h"

namespace {
bool parseNumber(const std::string& word, float& value, float min, float max) {
    char* end = nullptr; // strtof instead of from_chars: libc++ (Android) cannot do that for floating-point numbers yet
    const float v = std::strtof(word.c_str(), &end);
    if (end == word.c_str() || !std::isfinite(v)) return false;
    value = std::clamp(v, min, max);
    return true;
}
} // namespace

int CharacterStyle::actionIndex(std::string_view wanted) const {
    for (size_t i = 0; i < actions.size(); ++i)
        if (actions[i].name == wanted) return (int)i;
    return -1;
}

void CameraStyle::resetFor(CameraView v) {
    view = v;
    fov = 0;
    switch (v) {
    case CameraView::FirstPerson: distance = 0, height = 0, lead = 0; break;
    case CameraView::ThirdPerson: distance = 4.5f, height = 0.6f, lead = 0; break;
    case CameraView::Side: distance = 26.0f, height = 1.0f, lead = 3.0f, fov = 30.0f; break;
    case CameraView::Screen: distance = 0, height = 0, lead = 0; break;
    }
}

std::span<const StyleField<CharacterStyle>> characterFields() {
    static const StyleField<CharacterStyle> fields[] = {
        {"speed", trKey("Walking speed"), &CharacterStyle::speed, 0.2f, 4.0f, "x",
         trKey("Factor on walking, sprinting and swimming speed.")},
        {"jump", trKey("Jump height##factor"), &CharacterStyle::jump, 0.0f, 6.0f, "x",
         trKey("Factor on the jump height (1 = about 1.2 m, 0 = no jumping).")},
        {"stamina", trKey("Stamina use"), &CharacterStyle::stamina, 0.0f, 4.0f, "x",
         trKey("Factor on what sprinting, jumping and the node \"Use stamina\" cost: 0 = endless stamina, 2 = twice as much.")},
        {"light", trKey("Carried light"), &CharacterStyle::light, 0.0f, 20.0f, "m",
         trKey("On a map in 2D: the figure holds a torch that lights the world around it this far. 0 = none.")},
    };
    return fields;
}

std::span<const StyleField<WalkRules>> walkFields() {
    static const StyleField<WalkRules> fields[] = {
        {"sprint", trKey("Sprinting speed"), &WalkRules::sprint, 0.1f, 6.0f, "x",
         trKey("Factor on the speed while sprinting (1 = 1.8 times as fast as walking).")},
        {"swim", trKey("Swimming speed"), &WalkRules::swim, 0.1f, 6.0f, "x", trKey("Factor on the speed in deep water.")},
        {"wading", trKey("Speed in shallow water"), &WalkRules::wading, 0.05f, 2.0f, "x",
         trKey("Factor on walking and sprinting where the water is not deep enough to swim (1 = water does not slow down).")},
        {"acceleration", trKey("Acceleration##factor"), &WalkRules::acceleration, 0.02f, 10.0f, "x",
         trKey("Factor on how fast the figure gets going, stops and turns. Little = it slides as on ice.")},
        {"gravity", trKey("Gravity"), &WalkRules::gravity, 0.05f, 5.0f, "x",
         trKey("Factor on falling. A jump stays as high as \"Jump height\" says, with little gravity it takes longer.")},
        {"step_height", trKey("Step height"), &WalkRules::stepUp, 0.15f, 1.5f, "m",
         trKey("Edges this high are walked onto without a jump (steps, trunks).")},
    };
    return fields;
}

std::span<const StyleField<VitalRules>> vitalFields() {
    static const StyleField<VitalRules> fields[] = {
        {"health", trKey("Health"), &VitalRules::health, 1.0f, 30000.0f, "",
         trKey("Health points at most, without equipment.")},
        {"start_health", trKey("Health at the start"), &VitalRules::startHealth, 0.0f, 30000.0f, "",
         trKey("Health on joining and coming back. 0 = full.")},
        {"heal_delay", trKey("Heals after"), &VitalRules::healDelay, 0.0f, 600.0f, "s",
         trKey("Seconds without a hit until health comes back by itself.")},
        {"heal_per_second", trKey("Heals per second"), &VitalRules::healPerSecond, 0.0f, 1000.0f, "",
         trKey("Health points per second. 0 = it does not heal by itself.")},
        {"stamina", trKey("Stamina"), &VitalRules::stamina, 0.0f, 6000.0f, "",
         trKey("Points at most. For endless stamina set \"Stamina use\" to 0.")},
        {"sprint_cost", trKey("Sprinting costs"), &VitalRules::sprintCost, 0.0f, 1000.0f, "/s",
         trKey("Stamina per second of sprinting.")},
        {"jump_cost", trKey("A jump costs"), &VitalRules::jumpCost, 0.0f, 1000.0f, "",
         trKey("Stamina per jump.")},
        {"stamina_refill", trKey("Stamina refills"), &VitalRules::staminaRefill, 0.0f, 1000.0f, "/s",
         trKey("Stamina that comes back per second (the race may change it).")},
        {"sprint_from", trKey("Sprint again from"), &VitalRules::sprintFrom, 0.0f, 6000.0f, "",
         trKey("Stamina needed to start sprinting again.")},
        {"blow_damage", trKey("Bare hand damage"), &VitalRules::blowDamage, 0.0f, 10000.0f, "",
         trKey("Health a blow without a weapon takes. 0 = there is no such blow.")},
        {"blow_reach", trKey("Reach of a blow"), &VitalRules::blowReach, 0.5f, 20.0f, "m",
         trKey("From body to body, with and without a weapon.")},
        {"blow_seconds", trKey("Time of a blow"), &VitalRules::blowSeconds, 0.1f, 10.0f, "s",
         trKey("Between two blows and two strokes of felling, without dexterity.")},
        {"knockback", trKey("Knockback"), &VitalRules::knockback, 0.0f, 30.0f, "m/s",
         trKey("How hard a blow pushes a computer-controlled figure back.")},
        {"respawn", trKey("Back after"), &VitalRules::respawnSeconds, -1.0f, 3600.0f, "s",
         trKey("Defeated by an enemy, the rules or a fall: 0 = back at once, -1 = only the rules revive.")},
        {"respawn_melee", trKey("Back after a blow of a player"), &VitalRules::meleeRespawnSeconds, -1.0f, 3600.0f, "s",
         trKey("Defeated by the blow of another player: 0 = back at once, -1 = only the rules revive.")},
        {"protection", trKey("Safe after coming back"), &VitalRules::protectSeconds, 0.0f, 600.0f, "s",
         trKey("No hit counts for this long after coming back.")},
        {"spring_back", trKey("Jump spring back after"), &VitalRules::springSeconds, 0.0f, 3600.0f, "s",
         trKey("So long a jump spring of the map stays away after a player with this character took it.")},
        {"box_back", trKey("Item box back after"), &VitalRules::boxSeconds, 0.0f, 3600.0f, "s",
         trKey("So long an item box of the map stays away after a player with this character took it.")},
        {"health_per_stamina", trKey("Health per stamina point"), &VitalRules::healthPerStamina, 0.0f, 1000.0f, "",
         trKey("What a point of the attribute \"stamina\" of worn items adds.")},
        {"strength_percent", trKey("Damage per strength point"), &VitalRules::damagePerStrength, 0.0f, 1000.0f, "%",
         trKey("What a point of the attribute \"strength\" of worn items adds.")},
        {"dexterity_percent", trKey("Speed per dexterity point"), &VitalRules::speedPerDexterity, 0.0f, 1000.0f, "%",
         trKey("How much faster a point of dexterity of worn items makes blows.")},
        {"armor_half", trKey("Armor that halves damage"), &VitalRules::armorHalf, 1.0f, 100000.0f, "",
         trKey("With this much armor a hit does half the damage.")},
    };
    return fields;
}

std::span<const StyleField<DriveRules>> driveFields() {
    static const StyleField<DriveRules> fields[] = {
        {"top_speed", trKey("Top speed"), &DriveRules::topSpeed, 2.0f, 120.0f, "m/s", trKey("Forward, with gas held.")},
        {"reverse_speed", trKey("Reverse speed"), &DriveRules::reverseSpeed, 0.0f, 40.0f, "m/s", trKey("Backwards.")},
        {"acceleration", trKey("Acceleration"), &DriveRules::acceleration, 1.0f, 100.0f, "m/s²", trKey("How fast it picks up speed.")},
        {"braking", trKey("Braking"), &DriveRules::braking, 1.0f, 200.0f, "m/s²", trKey("With the key against the direction of travel.")},
        {"coasting", trKey("Rolling out"), &DriveRules::coasting, 0.0f, 50.0f, "m/s²", trKey("Slowing down without a key.")},
        {"steering", trKey("Steering"), &DriveRules::steering, 0.2f, 8.0f, "rad/s", trKey("How fast it turns at full steering.")},
        {"steer_speed", trKey("Full steering from"), &DriveRules::steerSpeed, 0.5f, 40.0f, "m/s",
         trKey("Below this speed it turns less; standing not at all.")},
        {"steer_in", trKey("Steering in"), &DriveRules::steerIn, 0.0f, 1.0f, "s",
         trKey("Time from straight ahead to full steering while a key is held: the steering moves there smoothly "
               "instead of jumping. 0 = at once.")},
        {"steer_out", trKey("Steering back"), &DriveRules::steerOut, 0.0f, 1.0f, "s",
         trKey("Time from full steering back to straight ahead when the key is let go or the other one is pressed. "
               "0 = at once.")},
        {"grip", trKey("Grip"), &DriveRules::grip, 0.0f, 40.0f, "1/s", trKey("How fast sliding sideways dies out. Low = drifts a lot.")},
        {"drift_grip", trKey("Grip with the handbrake"), &DriveRules::driftGrip, 0.0f, 40.0f, "1/s",
         trKey("The same while the jump key is held (handbrake): low = it drifts.")},
        {"wall_bounce", trKey("Bouncing off walls"), &DriveRules::wallBounce, 0.0f, 1.0f, "",
         trKey("Share of the speed into a wall that comes back.")},
        {"body_radius", trKey("Half width of the body"), &DriveRules::bodyRadius, 0.3f, 4.0f, "m",
         trKey("Half the width of the vehicle for collisions.")},
        {"body_length", trKey("Length of the body"), &DriveRules::bodyLength, 0.0f, 16.0f, "m",
         trKey("Length of the vehicle for collisions: a box along its heading with rounded corners. Not longer than "
               "wide: a circle.")},
        {"offroad", trKey("Speed off the road"), &DriveRules::offroad, 0.05f, 1.0f, "x",
         trKey("Factor on the top speed beside the roads of the map (grass, sand). A map without roads is all road.")},
        {"mass", trKey("Weight"), &DriveRules::mass, 0.1f, 10.0f, "x",
         trKey("Against other vehicles: the heavier one is shoved less and shoves the other further.")},
        {"bump", trKey("Bouncing off vehicles"), &DriveRules::bump, 0.0f, 1.0f, "",
         trKey("Share of the speed into another vehicle that comes back.")},
        {"boost_speed", trKey("Boost: top speed"), &DriveRules::boostSpeed, 1.0f, 3.0f, "x",
         trKey("Factor on the top speed while the vehicle has the power \"boost\" (node \"Give power\", 2) - off the road too.")},
        {"boost_push", trKey("Boost: push"), &DriveRules::boostPush, 0.0f, 100.0f, "m/s²",
         trKey("How hard the power \"boost\" pushes forward, on top of the gas.")},
        {"drift_boost", trKey("Kick after a drift"), &DriveRules::driftBoost, 0.0f, 20.0f, "m/s",
         trKey("Speed gained when the handbrake is let go after drifting for a good half second (0 = none).")},
    };
    return fields;
}

std::span<const StyleField<CameraStyle>> cameraFields(CameraView view) {
    static const StyleField<CameraStyle> third[] = {
        {"distance", trKey("Distance"), &CameraStyle::distance, 1.0f, 30.0f, "m", trKey("How far behind the figure the camera is.")},
        {"height", trKey("Height##camera"), &CameraStyle::height, -1.0f, 10.0f, "m", trKey("How far above the head.")},
        {"shoulder", trKey("Over the shoulder"), &CameraStyle::shoulder, -3.0f, 3.0f, "m",
         trKey("How far to the right of the figure (negative: to the left): the figure stands beside the middle of the picture, the cross aims past it.")},
        {"fov", trKey("View angle"), &CameraStyle::fov, 0.0f, 110.0f, "°", trKey("Vertical, in degrees; 0 = as in the options of the game.")},
        {"pixels", trKey("Pixel look"), &CameraStyle::pixels, 0.0f, 16.0f, "",
         trKey("Window pixels per pixel of the picture: 4 shows the world in large, sharp pixels like an old game; 0 or 1 = smooth.")},
    };
    static const StyleField<CameraStyle> side[] = {
        {"distance", trKey("Distance"), &CameraStyle::distance, 5.0f, 80.0f, "m", trKey("How far in front of the play plane the camera is.")},
        {"height", trKey("Height##camera"), &CameraStyle::height, -5.0f, 15.0f, "m", trKey("Image center above the figure.")},
        {"lead", trKey("Lead"), &CameraStyle::lead, 0.0f, 10.0f, "m", trKey("How far it looks ahead in the running direction.")},
        {"fov", trKey("View angle"), &CameraStyle::fov, 0.0f, 110.0f, "°", trKey("Vertical, in degrees; 0 = as in the options of the game.")},
        {"pixels", trKey("Pixel look"), &CameraStyle::pixels, 0.0f, 16.0f, "",
         trKey("Window pixels per pixel of the picture: 4 shows the world in large, sharp pixels like an old game; 0 or 1 = smooth.")},
    };
    static const StyleField<CameraStyle> first[] = {
        {"fov", trKey("View angle"), &CameraStyle::fov, 0.0f, 110.0f, "°", trKey("Vertical, in degrees; 0 = as in the options of the game.")},
        {"pixels", trKey("Pixel look"), &CameraStyle::pixels, 0.0f, 16.0f, "",
         trKey("Window pixels per pixel of the picture: 4 shows the world in large, sharp pixels like an old game; 0 or 1 = smooth.")},
    };
    switch (view) {
    case CameraView::ThirdPerson: return third;
    case CameraView::Side: return side;
    case CameraView::Screen: return {}; // (no picture of the world: nothing to adjust)
    case CameraView::FirstPerson: break;
    }
    return first;
}

namespace {
// The figures a character rune or a template may name (tools and files: key; displayed: name)
struct FigureName {
    uint8_t          figure;
    std::string_view key;
    const char*      name;
};
constexpr FigureName kFigureNames[] = {
    {kNoFigure, "race", trKey("Look of the race")},     {kFigureChoice, "choice", trKey("Chosen by the player")},
    {kFigurePerson, "person", trKey("Neutral figure")}, {kFigureSprout, "sprout", trKey("Sprout")},
    {kFigureCar, "car", trKey("Car")},                  {kFigureKart, "kart", trKey("Kart")},
    {kFigureKart + kFigureSprout, "kart-sprout", trKey("Kart: sprout")},
};
} // namespace

std::string_view figureKey(uint8_t figure) {
    const auto* entry = std::ranges::find(kFigureNames, figure, &FigureName::figure);
    return entry != std::end(kFigureNames) ? entry->key : kFigureNames[0].key;
}

uint8_t figureFromKey(std::string_view key) {
    const auto* entry = std::ranges::find(kFigureNames, key, &FigureName::key);
    return entry != std::end(kFigureNames) ? entry->figure : kFigureNamed;
}

const char* figureName(uint8_t figure) {
    const auto* entry = std::ranges::find(kFigureNames, figure, &FigureName::figure);
    return entry != std::end(kFigureNames) ? entry->name : kFigureNames[0].name;
}

std::span<const uint8_t> figureChoices(const CharacterStyle& character) {
    const FigureCatalog* catalog = figureCatalog();
    if (character.figure != kFigureChoice || !catalog) return {};
    // (free movement too: the figure is the look)
    return character.movement == Movement::Drive ? std::span(catalog->driving) : std::span(catalog->walking);
}

uint8_t defaultPick(const CharacterStyle& character) {
    if (character.figure == kFigureNamed && figureCatalog()) {
        const std::vector<FigureDef>& figures = figureCatalog()->figures;
        const auto named = std::ranges::find(figures, character.figureName, &FigureDef::name);
        return named != figures.end() ? (uint8_t)(named - figures.begin()) : kNoPick;
    }
    const std::span<const uint8_t> offered = figureChoices(character);
    return character.movement == Movement::Drive && !offered.empty() ? offered.front() : kNoPick;
}

uint8_t defaultFigure(const CharacterStyle& character) {
    if (character.figure != kFigureChoice && character.figure != kFigureNamed) return character.figure;
    if (const uint8_t pick = defaultPick(character); pick != kNoPick) return figureDef(pick).look;
    return character.movement == Movement::Drive ? kFigureCar : kNoFigure;
}

DriveRules vehicleRules(const DriveRules& rules, uint8_t figure) {
    if (!isKart(figure)) return rules;
    // The body of a kart fits its model (about 1.5 x 2.6 m, models/PlayerModel appendKartModel) - as a share of the
    // car of the rune, so a project that makes its cars larger gets larger karts too. It drives like the car
    DriveRules kart = rules;
    kart.bodyRadius = rules.bodyRadius * 0.8f;
    kart.bodyLength = rules.bodyLength * 0.63f;
    return kart;
}

std::string_view movementKey(Movement movement) {
    return movement == Movement::Side ? "side" : movement == Movement::Drive ? "drive" : "free";
}

std::string_view cameraViewKey(CameraView view) {
    switch (view) {
    case CameraView::ThirdPerson: return "third";
    case CameraView::Side: return "side";
    case CameraView::Screen: return "screen";
    case CameraView::FirstPerson: break;
    }
    return "first";
}

const char* cameraViewName(CameraView view) {
    switch (view) {
    case CameraView::ThirdPerson: return trKey("Third person");
    case CameraView::Side: return trKey("From the side");
    case CameraView::Screen: return trKey("Only the screen (2D)");
    case CameraView::FirstPerson: break;
    }
    return trKey("First person");
}

namespace {
constexpr InputCode kShift = 0x10, kSpace = 0x20, kTab = 0x09, kArrowLeft = 0x25, kArrowUp = 0x26, kArrowRight = 0x27,
                    kArrowDown = 0x28;
using namespace input;
// In the order of enum Command (game/Bindings.h)
constexpr CommandDef kCommands[] = {
    {"forward", trKey("Walk forward"), {'W', kArrowUp, kPadLeftStickUp}},
    {"back", trKey("Walk back"), {'S', kArrowDown, kPadLeftStickDown}},
    {"left", trKey("Walk left"), {'A', kArrowLeft, kPadLeftStickLeft}},
    {"right", trKey("Walk right"), {'D', kArrowRight, kPadLeftStickRight}},
    {"jump", trKey("Jump##command"), {kSpace, 0, kPadA}},
    {"sprint", trKey("Sprint"), {kShift, 0, kPadLeftStick}},
    {"attack", trKey("Primary action"), {kMouseLeft, 'J', kPadRT}},
    {"use", trKey("Use##command"), {'E', 0, kPadX}},
    {"character", trKey("Character and bag"), {'C', 0, kPadY}},
    {"players", trKey("Player list (online)"), {kTab, 0, kPadBack}},
    {"hotbar1", trKey("Slot 1"), {'1', 0, 0}},
    {"hotbar2", trKey("Slot 2"), {'2', 0, 0}},
    {"hotbar3", trKey("Slot 3"), {'3', 0, 0}},
    {"hotbar4", trKey("Slot 4"), {'4', 0, 0}},
    {"hotbar5", trKey("Slot 5"), {'5', 0, 0}},
    {"hotbar6", trKey("Slot 6"), {'6', 0, 0}},
    {"build", trKey("Build mode on / off"), {'G', 0, kPadUp}},
    {"build-next", trKey("Build mode: next structure"), {kTab, 0, kPadRB}},
    {"build-turn", trKey("Build mode: turn"), {'R', 0, kPadLB}},
    {"build-remove", trKey("Build mode: tear down"), {kMouseRight, 0, kPadB}},
};
// The keys of a line "... KEY ALT PAD" from words[first] on - each in its place: a gamepad button named as a key would
// never be offered for change in the options (their third column is the gamepad's)
void parseKeys(const std::vector<std::string>& w, size_t first, std::array<InputCode, kActionKeys>& keys) {
    for (size_t i = 0; i < (size_t)kActionKeys && i + first < w.size(); ++i) {
        const InputCode code = inputCodeFromKey(w[i + first]);
        if (code && input::isPad(code) == (i == 2)) keys[i] = code;
    }
}
} // namespace

std::span<const CommandDef> commandDefs() { return kCommands; }

bool isCommandKey(std::string_view key) {
    return std::ranges::any_of(kCommands, [&](const CommandDef& c) { return key == c.key; });
}

std::string commandLine(const CommandStyle& style) {
    std::string out = std::format("key {} {}", isCommandKey(style.command) ? style.command : quoteText(style.command), quoteText(style.name));
    if (style.ownKeys)
        for (const InputCode code : style.keys) out += std::format(" {}", inputCodeKey(code));
    return out + "\n";
}

bool parseCommandLine(const std::vector<std::string>& w, CommandStyle& style) {
    if (w.size() < 3 || w[0] != "key" || (!isCommandKey(w[1]) && !w[1].starts_with(kActionPrefix))) return false;
    style = {.command = w[1], .name = w[2]};
    style.ownKeys = w.size() > 3;
    parseKeys(w, 3, style.keys);
    return true;
}

std::string projectTextLine(const ProjectText& text) {
    return std::format("text {} {}\n", quoteText(text.english), quoteText(text.text));
}

bool parseProjectTextLine(const std::vector<std::string>& w, ProjectText& text) {
    if (w.size() < 3 || w[0] != "text" || w[1].empty()) return false;
    text = {.english = w[1], .text = w[2]};
    return true;
}

namespace {
struct BotPressDef {
    const char* key;
    const char* name;
    float       standard, min, max;
};
constexpr BotPressDef kBotPresses[] = { // in the order of enum BotPress
    {"never", trKey("Never##computer"), 0, 0, 0},
    {"near", trKey("Opponent nearby"), 15, 1, 200},          // m
    {"hurt", trKey("Health low"), 0.5f, 0.05f, 1},           // share of the full health
    {"sometimes", trKey("Now and then"), 6, 0.5f, 600},      // s
};
} // namespace

const char* botPressKey(BotPress when) { return kBotPresses[(size_t)when].key; }
const char* botPressName(BotPress when) { return kBotPresses[(size_t)when].name; }
float       botPressStandard(BotPress when) { return kBotPresses[(size_t)when].standard; }

void appendCharacterText(const CharacterStyle& style, std::string& out) {
    out += std::format("movement {}\nfigure {}\n", movementKey(style.movement),
                       style.figure == kFigureNamed ? quoteText(style.figureName) : std::string(figureKey(style.figure)));
    if (!style.picture.empty()) out += std::format("picture {}\n", quoteText(style.picture));
    if (style.chooseRace || style.chooseSide)
        out += std::format("choose{}{}\n", style.chooseRace ? " race" : "", style.chooseSide ? " side" : "");
    if (!style.fly) out += "no fly\n";
    for (const auto& f : characterFields()) out += std::format("{} {}\n", f.key, numberText(style.*f.member));
    for (const auto& f : vitalFields()) // (only what differs from the standard)
        if (style.vitals.*f.member != kPlainVitals.*f.member)
            out += std::format("vital {} {}\n", f.key, numberText(style.vitals.*f.member));
    if (style.movement == Movement::Free)
        for (const auto& f : walkFields())
            if (style.walk.*f.member != kPlainWalk.*f.member) out += std::format("rule {} {}\n", f.key, numberText(style.walk.*f.member));
    if (style.movement == Movement::Side)
        for (const SideField& f : sideFields()) out += std::format("rule {} {}\n", f.key, numberText(style.side.*f.member));
    if (style.movement == Movement::Drive)
        for (const auto& f : driveFields()) out += std::format("rule {} {}\n", f.key, numberText(style.drive.*f.member));
    for (const CharacterAction& a : style.actions) {
        out += std::format("action {} {} {} {}", quoteText(a.name), inputCodeKey(a.keys[0]), inputCodeKey(a.keys[1]),
                           inputCodeKey(a.keys[2]));
        if (a.bot != BotPress::Never) out += std::format(" {} {}", botPressKey(a.bot), numberText(a.botValue));
        out += '\n';
    }
    if (!style.botAction.empty()) out += std::format("bot {} {}\n", quoteText(style.botAction), numberText(style.botRange));
    style.graph.appendText(out, false); // (comments stay in the editor)
}

void appendScreenText(const ScreenStyle& style, std::string& out) {
    if (style.pointer) out += "pointer 1\n";
    if (style.fitsWindow) out += "fits 1\n";
    for (const ScreenStyle::Translation& t : style.translations)
        out += std::format("say {} {} {}\n", t.language, quoteText(t.english), quoteText(t.text));
    for (const std::string& path : style.scripts.runes) out += std::format("part {}\n", quoteText(path));
    for (const ScriptSet::Source& script : style.scripts.scripts) { // (line by line: a text in quotes has no line breaks)
        out += std::format("script {}\n", quoteText(script.path));
        for (size_t at = 0; at < script.text.size();) {
            const size_t end = std::min(script.text.find('\n', at), script.text.size());
            out += std::format("| {}\n", quoteText(std::string_view(script.text).substr(at, end - at)));
            at = end + 1;
        }
    }
    style.graph.appendText(out, false); // (comments stay in the editor)
}

void ScreenStyle::addScript(std::string path, std::string text) {
    std::unordered_set<std::string> known(scriptTexts.begin(), scriptTexts.end());
    for (std::string& one : ::scriptTexts(text))
        if (known.insert(one).second) scriptTexts.push_back(std::move(one));
    scripts.scripts.push_back({std::move(path), std::move(text)});
}

std::vector<std::string> screenButtonNames(const ScreenStyle& style) {
    std::vector<std::string> names;
    for (const LogicNode& node : style.graph.nodes) {
        if ((node.type != "screen.button" && node.type != "screen.send_button" && node.type != "screen.send_text" &&
             node.type != "screen.edit_text") || node.values.empty()) continue;
        const std::string& name = node.values[0].text; // (input 0: the name)
        if (name.empty()) continue; // (a button the screen rune itself reacts to: an entry of its menu)
        if (std::ranges::find(names, name) == names.end()) names.push_back(name);
    }
    std::unordered_set<std::string> known(names.begin(), names.end());
    for (const std::string& text : style.scriptTexts)
        if (!text.empty() && known.insert(text).second) names.push_back(text);
    return names;
}

// A name with the end of an image file
static bool isPicture(std::string_view name) {
    return name.size() > 4 && (name.ends_with(".png") || name.ends_with(".jpg") || name.ends_with(".pix") || name.ends_with(".jpeg"));
}

std::vector<std::string> screenModelNames(const ScreenStyle& style) {
    std::vector<std::string> names;
    auto add = [&](const std::string& name) {
        if (name.size() > 4 && name.find('#') == std::string::npos && (name.ends_with(".glb") || name.ends_with(".gltf")) && std::ranges::find(names, name) == names.end())
            names.push_back(name);
    };
    for (const std::string& text : style.scriptTexts) add(text);
    for (const LogicNode& node : style.graph.nodes)
        if ((node.type == "screen.model" || node.type == "screen.ground_scatter") && !node.values.empty()) add(node.values[0].text);
    return names;
}

bool screenShowsScenes(const ScreenStyle& style) {
    constexpr std::string_view kNodes[] = {"scene.count", "scene.object", "scene.ground", "screen.scene_model"};
    if (std::ranges::any_of(style.graph.nodes, [&](const LogicNode& node) { return std::ranges::find(kNodes, node.type) != std::end(kNodes); })) return true;
    for (const auto& script : style.scripts.scripts)
        if (script.text.find("scene_model") != std::string::npos || script.text.find("scene.") != std::string::npos) return true;
    return false;
}

std::vector<std::string> screenImageNames(const ScreenStyle& style) {
    const LogicGraph&        graph = style.graph;
    std::vector<std::string> names;
    auto add = [&](const std::string& name) {
        if (!name.empty() && std::ranges::find(names, name) == names.end()) names.push_back(name);
    };
    for (const std::string& text : style.scriptTexts) {
        if (isPicture(text)) add(text);
        if (graph.templates) // (a script asks for a property of a template by its name)
            for (const TemplateTable::Template& t : graph.templates->templates)
                if (const TemplateTable::Value* v = t.find(text); v && v->image) add(v->text);
    }
    for (const LogicNode& node : graph.nodes) {
        const bool fire = node.type == "screen.fire", model = node.type == "screen.model";
        if (!fire && !model && node.type != "screen.image" && node.type != "screen.image_frame") continue;
        const size_t input = fire ? 9 : model ? 12 : 0; // the file
        if (node.values.size() > input) add(node.values[input].text);
    }
    // ... and those its templates name, where a node asks for that property (its input 1)
    for (const LogicNode& node : graph.nodes)
        if (graph.templates && node.type == "template.text" && node.values.size() > 1)
            for (const TemplateTable::Template& t : graph.templates->templates)
                if (const TemplateTable::Value* v = t.find(node.values[1].text);
                    v && v->image && !v->text.empty() && std::ranges::find(names, v->text) == names.end())
                    names.push_back(v->text);
    return names;
}

bool parseScreenLine(const std::vector<std::string>& w, ScreenStyle& style) {
    // (older files: whether the built-in HUD was drawn too - today the rune shows its parts, Project::finishRunes)
    if (w.size() >= 2 && w[0] == "builtin") return true;
    if (w.size() >= 2 && w[0] == "pointer") {
        style.pointer = w[1] != "0";
        return true;
    }
    if (w.size() >= 2 && w[0] == "fits") {
        style.fitsWindow = w[1] != "0";
        return true;
    }
    if (w.size() >= 4 && w[0] == "say") {
        style.translations.push_back({w[1], w[2], w[3]});
        return true;
    }
    if (w.size() >= 2 && w[0] == "part") return style.scripts.runes.push_back(w[1]), true;
    if (w.size() >= 2 && w[0] == "script") return style.scripts.scripts.push_back({w[1], {}}), true;
    if (w.size() >= 2 && w[0] == "|" && !style.scripts.scripts.empty()) {
        (style.scripts.scripts.back().text += w[1]) += '\n';
        return true;
    }
    std::string problem;
    return style.graph.parseLine(w, problem);
}

void appendCameraText(const CameraStyle& style, std::string& out) {
    out += std::format("view {}\n", cameraViewKey(style.view));
    for (const auto& f : cameraFields(CameraView::Side)) // all values (the side view uses every one of them)
        if (f.member != &CameraStyle::pixels || style.pixels > 0) // (no pixel look: no line, as before it existed)
            out += std::format("{} {}\n", f.key, numberText(style.*f.member));
    if (style.shoulder != 0) out += std::format("shoulder {}\n", numberText(style.shoulder)); // (third person only)
    if (style.names != NameTags::Always) out += style.names == NameTags::Aimed ? "names aimed\n" : "names never\n";
    if (!style.healthBars) out += "health 0\n";
    style.graph.appendText(out, false); // (comments stay in the editor)
}

bool parseCharacterLine(const std::vector<std::string>& w, CharacterStyle& style) {
    if (w.size() < 2) return false;
    if (w[0] == "movement") {
        style.movement = w[1] == "side" ? Movement::Side : w[1] == "drive" ? Movement::Drive : Movement::Free;
        return true;
    }
    if (w[0] == "figure") {
        style.figure = figureFromKey(w[1]);
        style.figureName = style.figure == kFigureNamed ? w[1] : std::string();
        return true;
    }
    if (w[0] == "picture") {
        style.picture = w[1];
        return true;
    }
    if (w[0] == "no" && w.size() >= 2 && w[1] == "fly") {
        style.fly = false;
        return true;
    }
    if (w[0] == "choose") {
        for (size_t i = 1; i < w.size(); ++i) {
            if (w[i] == "race") style.chooseRace = true;
            if (w[i] == "side") style.chooseSide = true;
        }
        return true;
    }
    if (w[0] == "vital" && w.size() >= 3) {
        for (const auto& f : vitalFields())
            if (w[1] == f.key) parseNumber(w[2], style.vitals.*f.member, f.min, f.max);
        return true;
    }
    if (w[0] == "rule" && w.size() >= 3) { // (the rules of the movement named in the line "movement" before)
        if (style.movement == Movement::Drive) {
            for (const auto& f : driveFields())
                if (w[1] == f.key) parseNumber(w[2], style.drive.*f.member, f.min, f.max);
            return true;
        }
        if (style.movement == Movement::Free) {
            for (const auto& f : walkFields())
                if (w[1] == f.key) parseNumber(w[2], style.walk.*f.member, f.min, f.max);
            return true;
        }
        for (const SideField& f : sideFields())
            if (w[1] == f.key) parseNumber(w[2], style.side.*f.member, f.min, f.max);
        return true; // unknown rule of a newer version: skip
    }
    if (w[0] == "action" && w.size() >= 3) {
        if (style.actions.size() < (size_t)kMaxCharacterActions && style.actionIndex(w[1]) < 0 && !w[1].empty()) {
            CharacterAction action{.name = w[1], .keys = {}};
            parseKeys(w, 2, action.keys); // key, alternative key, gamepad
            // ... and when its computer players press it: "near 15", "hurt 0.5", "sometimes 6"
            for (size_t when = 1; w.size() > 6 && when < std::size(kBotPresses); ++when)
                if (const BotPressDef& def = kBotPresses[when]; w[5] == def.key) {
                    action.bot = (BotPress)when;
                    action.botValue = def.standard;
                    parseNumber(w[6], action.botValue, def.min, def.max);
                }
            style.actions.push_back(std::move(action));
        }
        return true;
    }
    if (w[0] == "bot") { // bot ACTION RANGE: how its computer players attack
        style.botAction = w[1];
        if (w.size() >= 3) parseNumber(w[2], style.botRange, 2.0f, 200.0f);
        return true;
    }
    for (const auto& f : characterFields())
        if (w[0] == f.key) return parseNumber(w[1], style.*f.member, f.min, f.max), true;
    std::string problem; // a line of the graph ("variable", "node", "value", "flow", "data")
    return style.graph.parseLine(w, problem);
}

bool parseCameraLine(const std::vector<std::string>& w, CameraStyle& style) {
    if (w.size() < 2) return false;
    if (w[0] == "view") {
        style.view = w[1] == "third"    ? CameraView::ThirdPerson
                     : w[1] == "side"   ? CameraView::Side
                     : w[1] == "screen" ? CameraView::Screen
                                        : CameraView::FirstPerson;
        return true;
    }
    if (w[0] == "names") {
        style.names = w[1] == "aimed" ? NameTags::Aimed : w[1] == "never" ? NameTags::Never : NameTags::Always;
        return true;
    }
    if (w[0] == "health") {
        style.healthBars = w[1] != "0";
        return true;
    }
    for (CameraView view : {CameraView::Side, CameraView::ThirdPerson})
        for (const auto& f : cameraFields(view))
            if (w[0] == f.key) return parseNumber(w[1], style.*f.member, f.min, f.max), true;
    std::string problem; // a line of the graph ("variable", "node", "value", "flow", "data")
    return style.graph.parseLine(w, problem);
}

int PlayStyles::characterIndex(std::string_view name) const {
    for (size_t i = 0; i < characters.size(); ++i)
        if (characters[i].name == name) return (int)i;
    return -1;
}

int PlayStyles::cameraIndex(std::string_view name) const {
    for (size_t i = 0; i < cameras.size(); ++i)
        if (cameras[i].name == name) return (int)i;
    return -1;
}

bool PlayStyles::anySide() const {
    return std::ranges::any_of(characters, [](const CharacterStyle& c) { return c.movement == Movement::Side; });
}

std::string playStylesText(const PlayStyles& styles) {
    std::string out;
    for (const CommandStyle& c : styles.commands) { // (in front of the blocks: parsePlayStyles)
        out += commandLine(c);
        for (const auto& [language, text] : c.names)
            out += std::format("keyname {} {} {}\n", quoteText(c.command), language, quoteText(text));
    }
    for (const ProjectText& t : styles.texts) {
        out += projectTextLine(t);
        for (const auto& [language, text] : t.names) out += std::format("textname {} {}\n", language, quoteText(text));
    }
    for (const CharacterStyle& c : styles.characters) {
        out += std::format("character {}\n", quoteText(c.name));
        appendCharacterText(c, out);
    }
    for (const CameraStyle& c : styles.cameras) {
        out += std::format("camera {}\n", quoteText(c.name));
        appendCameraText(c, out);
    }
    if (!styles.screen.name.empty()) {
        out += std::format("screen {}\n", quoteText(styles.screen.name));
        appendScreenText(styles.screen, out);
    }
    return out;
}

PlayStyles parsePlayStyles(std::string_view text, std::shared_ptr<const TemplateTable> templates) {
    PlayStyles styles;
    styles.characters.clear();
    styles.cameras.clear();
    enum class Block { None, Character, Camera, Screen } block = Block::None;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::vector<std::string> w = splitLine(text.substr(pos, end - pos));
        pos = end + 1;
        if (w.empty()) continue;
        if (CommandStyle command; block == Block::None && parseCommandLine(w, command)) {
            styles.commands.push_back(std::move(command));
        } else if (block == Block::None && w[0] == "keyname" && w.size() > 3) {
            for (CommandStyle& named : styles.commands)
                if (named.command == w[1]) named.names.emplace_back(w[2], w[3]);
        } else if (ProjectText own; block == Block::None && parseProjectTextLine(w, own)) {
            styles.texts.push_back(std::move(own));
        } else if (block == Block::None && w[0] == "textname" && w.size() > 2 && !styles.texts.empty()) {
            styles.texts.back().names.emplace_back(w[1], w[2]); // (of the text above it)
        } else if (w[0] == "character" && w.size() > 1 && styles.characters.size() < 250) {
            styles.characters.push_back({.name = w[1]});
            block = Block::Character;
        } else if (w[0] == "camera" && w.size() > 1 && styles.cameras.size() < 250) {
            styles.cameras.push_back({.name = w[1]});
            block = Block::Camera;
        } else if (w[0] == "screen" && w.size() > 1) {
            styles.screen = {.name = w[1]};
            block = Block::Screen;
        } else if (block == Block::Screen) {
            parseScreenLine(w, styles.screen);
        } else if (block == Block::Character) {
            parseCharacterLine(w, styles.characters.back());
        } else if (block == Block::Camera) {
            parseCameraLine(w, styles.cameras.back());
        }
    }
    if (styles.characters.empty()) styles.characters.emplace_back();
    if (styles.cameras.empty()) styles.cameras.emplace_back();
    for (CharacterStyle& style : styles.characters) style.graph.templates = templates;
    for (CameraStyle& style : styles.cameras) style.graph.templates = templates;
    styles.screen.graph.templates = std::move(templates);
    styles.screen.scripts.main = styles.screen.name;
    for (ScriptSet::Source& script : std::exchange(styles.screen.scripts.scripts, {}))
        styles.screen.addScript(std::move(script.path), std::move(script.text));
    return styles;
}
