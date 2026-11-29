#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/InputCode.h"
#include "logic/LogicGraph.h"
#include "rules/SideScroller.h"

// How a player plays: the character (movement and figure) and the camera. Both come from runes of the project
// (logic/Project.h, Rune of the kind Character or Camera): the project names one of each as the default, a scene can
// name its own for when it is the map, and the logic switches them per player during the match (nodes "Set character",
// "Set camera") – e.g. first person in the valley, then jump and run in a section of the map.
//
// The server packs every character and camera of the match into the content (net/Content.h); the player state only
// carries the numbers (PlayerState::character, ::camera), so prediction and server move with the same rules. The camera
// is drawn by the client alone (Game).
//
// A camera is free: its rune has a view with a few values for the usual cases (first person, third person, from the
// side) and a graph of visual logic that runs before every picture and sets position, angles and view angle as it
// likes – from the figure, the time, signals of the match (game/CameraGraph.h; e.g. shaking after a hit, a camera on
// rails, a view from above).

// --- Character ---
enum class Movement : uint8_t {
    Free, // walking freely in 3D (stamina, sprinting, swimming – rules/PlayerMovement)
    Side, // jump and run in the plane z = laneZ (rules/SideScroller.h)
    Drive, // a vehicle: gas, brake, steering, sliding sideways (DriveRules below)
};

// Movement "Drive": the figure is a vehicle as in arcade racing games – forward/back are gas and brake (and reverse),
// left/right steer (the more, the faster it rolls; standing it does not turn), the jump key is the handbrake: the grip
// sideways drops and it drifts. The body turns, the motion follows it by the grip – what is left slides. Hitting a
// wall takes the speed into it away and throws back a share. The view direction is the vehicle's (the mouse does not
// steer). All values come from the character rune ("rule KEY VALUE"), so a project makes a kart, a heavy truck or a
// hovercraft (little grip) out of it
struct DriveRules {
    float topSpeed = 30.0f;     // m/s forward (108 km/h)
    float reverseSpeed = 8.0f;  // m/s backwards
    float acceleration = 14.0f; // m/s² with gas
    float braking = 32.0f;      // m/s² with the key against the direction of travel
    float coasting = 4.0f;      // m/s² rolling out without a key
    float steering = 2.3f;      // rad/s turning at full steering
    float steerSpeed = 8.0f;    // m/s from which the full steering applies (slower: less)
    float grip = 9.0f;          // 1/s: how fast sliding sideways dies out
    float driftGrip = 1.2f;     // 1/s with the handbrake
    float wallBounce = 0.3f;    // share of the speed into a wall that comes back
    // Its outline for collisions: a box along its heading with rounded corners (rules/PlayerMovement.h VehicleOutline;
    // the standard fits the figure "car")
    float bodyRadius = 0.95f;   // m: half its width
    float bodyLength = 4.3f;    // m: its length (not longer than wide: a circle of the radius above)
    float offroad = 0.55f;      // factor on the top speed off every road of the map (no roads: all is road)
    float mass = 1.0f;          // weight against other vehicles: the heavier one is shoved less
    float bump = 0.4f;          // share of the speed into another vehicle that bounces back (0 = they stay together)
    // With the power "boost" (kPowerBoost, granted by the rules: a pickup, a strip on the road): the top speed times
    // boostSpeed – off the road too – and this much push forward on top of the gas
    float boostSpeed = 1.35f;   // factor on the top speed
    float boostPush = 24.0f;    // m/s²
    // Drifting (handbrake and steering at speed) for kDriftChargeTicks and then letting go gives this kick forward
    float driftBoost = 5.0f;    // m/s (0 = none)
};
constexpr int kDriftChargeTicks = 40; // simulation steps of drifting until the kick is earned
// The rules a vehicle of this figure drives with (PlayerState::figure; rules/SideScroller.h): the car as the rune says,
// a kart smaller (its body for collisions fits its model), lighter, a little slower on the straight but quicker off
// the line and around bends. Everything that asks for the body or the handling of a vehicle asks here – the movement
// on server and client alike, so both compute the same
DriveRules vehicleRules(const DriveRules& rules, uint8_t figure);
// Figure of the character (PlayerState::figure): fixed 0..kSideFigures-1, or one of these
constexpr uint8_t kFigureChoice = 254; // the player chooses at the start (figure choice; C changes it)
// kNoFigure (255): the look of the player's race

// An action of a character: a name the logic knows and the keys that trigger it. Whether it is held goes to the
// server with every command (PlayerCommand::actions, bit = index here), so the graph of the character (per step,
// predicted) and the rules of the match (event "Player triggers an action") both see it.
// The keys here are the standard the project sets: a key, an alternative key and a button of the gamepad
// (core/InputCode.h, 0 = none; file "action NAME KEY [KEY2 [PAD]]" with the keys of inputCodes(), "-" = none). Every
// player can change them in the options of the game (game/Bindings.h) – so the logic never asks for a key, only for
// the action.
constexpr int kMaxCharacterActions = 8;
constexpr int kActionKeys = 3; // key, alternative key, gamepad
struct CharacterAction {
    std::string                        name;
    std::array<InputCode, kActionKeys> keys{(InputCode)'Q', 0, 0};
    bool operator==(const CharacterAction&) const = default;
};

struct CharacterStyle {
    std::string name;                // path of the rune (the logic names it so)
    Movement    movement = Movement::Free;
    uint8_t     figure = kNoFigure;  // kFigureChoice, kNoFigure or a fixed figure
    float       speed = 1.0f;        // factor on the walking speed (free movement)
    float       jump = 1.0f;         // factor on the jump height (free movement)
    float       stamina = 1.0f;      // factor on what sprinting, jumping and "Use stamina" cost; 0 = endless
    SideRules   side;                // rules of the jump and run (movement Side)
    DriveRules  drive;               // rules of the vehicle (movement Drive)
    std::vector<CharacterAction> actions; // own keys of this character (at most kMaxCharacterActions)
    // Graph of the character rune (nodes of NodeDomain::Character): runs for every simulation step of a player with
    // this character, on the server and in the prediction (rules/CharacterGraph.h); empty = the values above alone
    LogicGraph  graph;
    const SideRules*  sideRules() const { return movement == Movement::Side ? &side : nullptr; }
    const DriveRules* driveRules() const { return movement == Movement::Drive ? &drive : nullptr; }
    int actionIndex(std::string_view name) const; // -1 = none of that name
};

// --- Camera ---
enum class CameraView : uint8_t {
    FirstPerson, // through the eyes of the figure
    ThirdPerson, // behind and above the figure, it turns with the view
    Side,        // from the side onto the play plane, follows with a lead in the running direction
};
struct CameraStyle {
    std::string name;
    CameraView  view = CameraView::FirstPerson;
    float       distance = 4.5f; // m from the figure (third person: behind it; side: in front of the plane)
    float       height = 1.0f;   // m above the head (third person) or above the feet of the figure (side: + 2.5 m)
    float       fov = 0;         // degrees of the vertical view angle; 0 = as in the options of the game
    float       lead = 3.0f;     // m ahead in the running direction (side)
    // Graph of the camera rune (nodes of NodeDomain::Camera): runs per frame on the client and may set the camera
    // itself; empty = the view above alone
    LogicGraph  graph;
    void        resetFor(CameraView view); // the values that fit this view
};

// --- HUD ---
// What the player sees on top of the picture: the graph of a HUD rune (nodes of NodeDomain::Hud) draws texts, bars and
// boxes for every picture on the client (game/HudGraph.h), from the own figure, values the rules publish and signals
struct HudStyle {
    std::string name;           // path of the rune; empty = none (the built-in HUD alone)
    bool        builtin = true; // the built-in HUD of the game is drawn too
    LogicGraph  graph;
};

// Adjustable values (editor: number fields; file: "KEY VALUE")
template <typename Style> struct StyleField {
    const char*  key;
    const char*  name;  // displayed
    float Style::* member;
    float        min, max;
    const char*  unit;
    const char*  help;
};
std::span<const StyleField<CharacterStyle>> characterFields(); // free movement
std::span<const StyleField<DriveRules>>     driveFields();     // the vehicle ("rule KEY VALUE")
std::span<const StyleField<CameraStyle>>    cameraFields(CameraView view); // those this view uses

// Keys of the figures in files: "choice", "race", "human", "elf", "orc", "mossling", "sprout", "car", "kart-human",
// "kart-elf", "kart-orc", "kart-mossling", "kart-sprout"
std::string_view figureKey(uint8_t figure);
uint8_t          figureFromKey(std::string_view key);
const char*      figureName(uint8_t figure);   // displayed (English, translate with tr; a kart: "Kart")
// What a player of this character may choose from at the start (figure choice): the five figures in jump and run,
// the car and the five karts when it drives; empty = the character prescribes its figure
std::span<const uint8_t> figureChoices(const CharacterStyle& character);
// The figure a player of this character has before choosing (and if a choice does not fit): a driving character with
// a choice starts as the car
uint8_t                  defaultFigure(const CharacterStyle& character);
std::string_view movementKey(Movement movement); // "free", "side", "drive"
std::string_view cameraViewKey(CameraView view); // "first", "third", "side"
const char*      cameraViewName(CameraView view); // displayed

// As lines (rune files and content): "movement side", "figure choice", "speed 1", "jump 1", "rule KEY VALUE", "action
// NAME KEY" / "view third", "distance 4.5", "height 1", "fov 0", "lead 3" / "builtin 1", each followed by the lines of
// the rune's graph (LogicGraph). Parse functions: false = the line is not theirs (also not one of the graph)
void appendCharacterText(const CharacterStyle& style, std::string& out);
void appendCameraText(const CameraStyle& style, std::string& out);
void appendHudText(const HudStyle& style, std::string& out);
bool parseCharacterLine(const std::vector<std::string>& words, CharacterStyle& style);
bool parseCameraLine(const std::vector<std::string>& words, CameraStyle& style);
bool parseHudLine(const std::vector<std::string>& words, HudStyle& style);

// --- What is left of the defense inside the engine ---
// The game mode "defense" used to be the engine. It is being moved out, system by system, into what any project can
// build from: runes, HUD runes, templates. Done: rounds, the "ready" vote and the messages of the phases – they are
// runes of the example "Verteidigung" now. Still C++ and therefore listed here until each has a general form:
//   nexus     -> an object with health that enemies can attack
//   beds, building -> objects players place from templates of the project
//   gathering, crafting -> items, recipes and gathering spots as data of the project
// A project names the ones its matches have (project.txt "features KEY ..."); no new project has any, and the editor
// only shows the list in a project that still uses one. Without one the server ignores its actions and the client has
// neither its keys nor its HUD. A project file without the line (older projects) has all of them, as before.
enum MatchFeature : uint8_t {
    kFeatureNexus = 1 << 0,     // a nexus stands on the map: enemies march to it and hurt it, the HUD shows its health
    kFeatureBeds = 1 << 1,      // every player sets up a bed: they come to there, lying in it heals
    kFeatureGathering = 1 << 3, // gathering spots: branches and stones to pick up, rocks and ore veins to mine
    kFeatureBuilding = 1 << 4,  // players place and tear down building pieces (build mode)
    kFeatureCrafting = 1 << 5,  // recipes: tools and equipment from resources
};
constexpr uint8_t kAllFeatures = kFeatureNexus | kFeatureBeds | kFeatureGathering | kFeatureBuilding | kFeatureCrafting;
constexpr uint8_t kNoFeatures = 0;
struct MatchFeatureDef {
    MatchFeature bit;
    const char*  key;  // in the file
    const char*  name; // displayed
    const char*  help;
};
std::span<const MatchFeatureDef> matchFeatures();
std::string featuresText(uint8_t features);                          // their keys, separated by spaces
uint8_t     parseFeatures(std::span<const std::string> keys);       // unknown keys are skipped (newer version)

// Characters and cameras of a match; the first of each is the default (the map's, otherwise the project's, otherwise
// free movement in first person). Index = PlayerState::character / ::camera
struct PlayStyles {
    std::vector<CharacterStyle> characters{CharacterStyle{}};
    std::vector<CameraStyle>    cameras{CameraStyle{}};
    HudStyle                    hud; // the HUD rune of the project
    uint8_t                     features = kAllFeatures; // MatchFeature bits: what of the built-in game the match has
    bool has(MatchFeature feature) const { return (features & feature) != 0; }

    const CharacterStyle& character(uint8_t index) const { return index < characters.size() ? characters[index] : characters[0]; }
    const CameraStyle&    camera(uint8_t index) const { return index < cameras.size() ? cameras[index] : cameras[0]; }
    int  characterIndex(std::string_view name) const; // -1 = none of that name
    int  cameraIndex(std::string_view name) const;
    bool anySide() const; // a character plays jump and run
};
// As text for the content: the line "features KEY ...", then blocks "character NAME" / "camera NAME" / "hud NAME",
// each followed by its lines
std::string playStylesText(const PlayStyles& styles);
PlayStyles  parsePlayStyles(std::string_view text);
