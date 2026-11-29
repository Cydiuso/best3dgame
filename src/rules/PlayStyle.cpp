#include "rules/PlayStyle.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>

#include "core/Text.h"
#include "logic/LogicGraph.h"

namespace {
constexpr std::string_view kFigureKeys[kSideFigures] = {"human", "elf", "orc", "mossling", "sprout"};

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
        {"fov", trKey("View angle"), &CameraStyle::fov, 0.0f, 110.0f, "°", trKey("Vertical, in degrees; 0 = as in the options of the game.")},
    };
    static const StyleField<CameraStyle> side[] = {
        {"distance", trKey("Distance"), &CameraStyle::distance, 5.0f, 80.0f, "m", trKey("How far in front of the play plane the camera is.")},
        {"height", trKey("Height##camera"), &CameraStyle::height, -5.0f, 15.0f, "m", trKey("Image center above the figure.")},
        {"lead", trKey("Lead"), &CameraStyle::lead, 0.0f, 10.0f, "m", trKey("How far it looks ahead in the running direction.")},
        {"fov", trKey("View angle"), &CameraStyle::fov, 0.0f, 110.0f, "°", trKey("Vertical, in degrees; 0 = as in the options of the game.")},
    };
    static const StyleField<CameraStyle> first[] = {
        {"fov", trKey("View angle"), &CameraStyle::fov, 0.0f, 110.0f, "°", trKey("Vertical, in degrees; 0 = as in the options of the game.")},
    };
    switch (view) {
    case CameraView::ThirdPerson: return third;
    case CameraView::Side: return side;
    case CameraView::FirstPerson: break;
    }
    return first;
}

std::string_view figureKey(uint8_t figure) {
    static constexpr std::string_view kKartKeys[kSideFigures] = {"kart-human", "kart-elf", "kart-orc", "kart-mossling",
                                                                 "kart-sprout"};
    if (figure == kFigureChoice) return "choice";
    if (figure == kFigureCar) return "car";
    if (isKart(figure)) return kKartKeys[kartDriver(figure)];
    return figure < kSideFigures ? kFigureKeys[figure] : "race";
}

uint8_t figureFromKey(std::string_view key) {
    if (key == "choice") return kFigureChoice;
    if (key == "car") return kFigureCar;
    for (uint8_t i = 0; i < kSideFigures; ++i) {
        if (key == kFigureKeys[i]) return i;
        if (key.starts_with("kart-") && key.substr(5) == kFigureKeys[i]) return (uint8_t)(kFigureKart + i);
    }
    return kNoFigure;
}

const char* figureName(uint8_t figure) {
    if (figure == kFigureChoice) return trKey("Chosen by the player");
    if (figure == kFigureCar) return trKey("Car");
    if (isKart(figure)) return trKey("Kart");
    if (figure < kSideFigures) return sideCharacter(figure).name;
    return trKey("Look of the race");
}

std::span<const uint8_t> figureChoices(const CharacterStyle& character) {
    static constexpr uint8_t kSide[] = {0, 1, 2, 3, 4};
    static constexpr uint8_t kDrive[] = {kFigureCar,      kFigureKart + 0, kFigureKart + 1,
                                         kFigureKart + 2, kFigureKart + 3, kFigureKart + 4};
    if (character.figure != kFigureChoice) return {};
    if (character.movement == Movement::Drive) return kDrive;
    return kSide; // (free movement too: the figure is the look)
}

uint8_t defaultFigure(const CharacterStyle& character) {
    if (character.figure != kFigureChoice) return character.figure;
    return character.movement == Movement::Drive ? kFigureCar : kNoFigure;
}

DriveRules vehicleRules(const DriveRules& rules, uint8_t figure) {
    if (!isKart(figure)) return rules;
    DriveRules kart = rules;
    // Its body: about 1.5 x 2.6 m (models/PlayerModel appendKartModel) – as a share of the car of the rune, so a
    // project that makes its cars larger gets larger karts too
    kart.bodyRadius = rules.bodyRadius * 0.8f;
    kart.bodyLength = rules.bodyLength * 0.63f;
    kart.mass = rules.mass * 0.7f; // (shoved further by a car)
    kart.topSpeed = rules.topSpeed * 0.96f;
    kart.acceleration = rules.acceleration * 1.12f;
    kart.steering = rules.steering * 1.12f;
    kart.grip = rules.grip * 1.1f;
    return kart;
}

std::string_view movementKey(Movement movement) {
    return movement == Movement::Side ? "side" : movement == Movement::Drive ? "drive" : "free";
}

std::string_view cameraViewKey(CameraView view) {
    switch (view) {
    case CameraView::ThirdPerson: return "third";
    case CameraView::Side: return "side";
    case CameraView::FirstPerson: break;
    }
    return "first";
}

const char* cameraViewName(CameraView view) {
    switch (view) {
    case CameraView::ThirdPerson: return trKey("Third person");
    case CameraView::Side: return trKey("From the side");
    case CameraView::FirstPerson: break;
    }
    return trKey("First person");
}

void appendCharacterText(const CharacterStyle& style, std::string& out) {
    out += std::format("movement {}\nfigure {}\n", movementKey(style.movement), figureKey(style.figure));
    for (const auto& f : characterFields()) out += std::format("{} {}\n", f.key, numberText(style.*f.member));
    if (style.movement == Movement::Side)
        for (const SideField& f : sideFields()) out += std::format("rule {} {}\n", f.key, numberText(style.side.*f.member));
    if (style.movement == Movement::Drive)
        for (const auto& f : driveFields()) out += std::format("rule {} {}\n", f.key, numberText(style.drive.*f.member));
    for (const CharacterAction& a : style.actions)
        out += std::format("action {} {} {} {}\n", quoteText(a.name), inputCodeKey(a.keys[0]), inputCodeKey(a.keys[1]),
                           inputCodeKey(a.keys[2]));
    style.graph.appendText(out, false); // (comments stay in the editor)
}

void appendHudText(const HudStyle& style, std::string& out) {
    out += std::format("builtin {}\n", style.builtin ? 1 : 0);
    style.graph.appendText(out, false); // (comments stay in the editor)
}

bool parseHudLine(const std::vector<std::string>& w, HudStyle& style) {
    if (w.size() >= 2 && w[0] == "builtin") {
        style.builtin = w[1] != "0";
        return true;
    }
    std::string problem;
    return style.graph.parseLine(w, problem);
}

void appendCameraText(const CameraStyle& style, std::string& out) {
    out += std::format("view {}\n", cameraViewKey(style.view));
    for (const auto& f : cameraFields(CameraView::Side)) // all values (the side view uses every one of them)
        out += std::format("{} {}\n", f.key, numberText(style.*f.member));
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
        return true;
    }
    if (w[0] == "rule" && w.size() >= 3) { // (the rules of the movement named in the line "movement" before)
        if (style.movement == Movement::Drive) {
            for (const auto& f : driveFields())
                if (w[1] == f.key) parseNumber(w[2], style.drive.*f.member, f.min, f.max);
            return true;
        }
        for (const SideField& f : sideFields())
            if (w[1] == f.key) parseNumber(w[2], style.side.*f.member, f.min, f.max);
        return true; // unknown rule of a newer version: skip
    }
    if (w[0] == "action" && w.size() >= 3) {
        if (style.actions.size() < (size_t)kMaxCharacterActions && style.actionIndex(w[1]) < 0 && !w[1].empty()) {
            CharacterAction action{.name = w[1], .keys = {}};
            // Key, alternative key, gamepad – each in its place: a gamepad button named as a key would never be
            // offered for change in the options (their third column is the gamepad's)
            for (size_t i = 0; i < (size_t)kActionKeys && i + 2 < w.size(); ++i) {
                const InputCode code = inputCodeFromKey(w[i + 2]);
                if (code && input::isPad(code) == (i == 2)) action.keys[i] = code;
            }
            style.actions.push_back(std::move(action));
        }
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
        style.view = w[1] == "third" ? CameraView::ThirdPerson : w[1] == "side" ? CameraView::Side : CameraView::FirstPerson;
        return true;
    }
    for (const auto& f : cameraFields(CameraView::Side))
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

std::span<const MatchFeatureDef> matchFeatures() {
    static const MatchFeatureDef kFeatures[] = {
        {kFeatureNexus, "nexus", trKey("Nexus"),
         trKey("A nexus stands on the map: enemies march to it and hurt it, players start around it, the HUD shows its "
               "health. Without it enemies guard the place they appear at.")},
        {kFeatureBeds, "beds", trKey("Beds"),
         trKey("Every player sets up a bed: they come to there after a defeat, and lying in it heals.")},
        {kFeatureVote, "vote", trKey("Ready vote"),
         trKey("Players vote \"ready\" in phases of the kinds setup and preparation (event \"All players are ready\").")},
        {kFeatureGathering, "gathering", trKey("Gathering"),
         trKey("Gathering spots: branches and stones to pick up, rocks and ore veins to mine.")},
        {kFeatureBuilding, "building", trKey("Building"),
         trKey("Players place and tear down building pieces in the build mode. Pieces the map places stand either way.")},
        {kFeatureCrafting, "crafting", trKey("Crafting"), trKey("Recipes: tools and equipment from resources.")},
        {kFeatureRounds, "rounds", trKey("Rounds"),
         trKey("The built-in HUD names round and phase and announces preparation, attack, victory and defeat.")},
    };
    return kFeatures;
}

std::string featuresText(uint8_t features) {
    std::string out;
    for (const MatchFeatureDef& def : matchFeatures())
        if (features & def.bit) out += (out.empty() ? "" : " ") + std::string(def.key);
    return out;
}

uint8_t parseFeatures(std::span<const std::string> keys) {
    uint8_t features = 0;
    for (const std::string& key : keys)
        for (const MatchFeatureDef& def : matchFeatures())
            if (key == def.key) features |= def.bit;
    return features;
}

std::string playStylesText(const PlayStyles& styles) {
    std::string out = styles.features ? std::format("features {}\n", featuresText(styles.features)) : std::string("features\n");
    for (const CharacterStyle& c : styles.characters) {
        out += std::format("character {}\n", quoteText(c.name));
        appendCharacterText(c, out);
    }
    for (const CameraStyle& c : styles.cameras) {
        out += std::format("camera {}\n", quoteText(c.name));
        appendCameraText(c, out);
    }
    if (!styles.hud.name.empty()) {
        out += std::format("hud {}\n", quoteText(styles.hud.name));
        appendHudText(styles.hud, out);
    }
    return out;
}

PlayStyles parsePlayStyles(std::string_view text) {
    PlayStyles styles;
    styles.characters.clear();
    styles.cameras.clear();
    enum class Block { None, Character, Camera, Hud } block = Block::None;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::vector<std::string> w = splitLine(text.substr(pos, end - pos));
        pos = end + 1;
        if (w.empty()) continue;
        if (w[0] == "features" && block == Block::None) {
            styles.features = parseFeatures(std::span(w).subspan(1));
        } else if (w[0] == "character" && w.size() > 1 && styles.characters.size() < 250) {
            styles.characters.push_back({.name = w[1]});
            block = Block::Character;
        } else if (w[0] == "camera" && w.size() > 1 && styles.cameras.size() < 250) {
            styles.cameras.push_back({.name = w[1]});
            block = Block::Camera;
        } else if (w[0] == "hud" && w.size() > 1) {
            styles.hud = {.name = w[1]};
            block = Block::Hud;
        } else if (block == Block::Hud) {
            parseHudLine(w, styles.hud);
        } else if (block == Block::Character) {
            parseCharacterLine(w, styles.characters.back());
        } else if (block == Block::Camera) {
            parseCameraLine(w, styles.cameras.back());
        }
    }
    if (styles.characters.empty()) styles.characters.emplace_back();
    if (styles.cameras.empty()) styles.cameras.emplace_back();
    return styles;
}
