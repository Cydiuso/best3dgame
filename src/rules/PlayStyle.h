#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/InputCode.h"
#include "core/Text.h"
#include "logic/LogicGraph.h"
#include "logic/Script.h"
#include "rules/Combat.h"
#include "rules/PlayerMovement.h"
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
    // The keys are digital, so the steering moves to where they point instead of jumping there – as racing games do it
    // for the keyboard (a steering speed; back to the middle and against the turn faster than into it). Otherwise a
    // tap of one step would turn the vehicle at once by a jolt (computer players steer by such taps). 0 = at once
    float steerIn = 0.15f;      // s from straight ahead to full steering
    float steerOut = 0.08f;     // s from full steering back to straight ahead (letting go, or the other key)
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
// The rules a vehicle of this look drives with (PlayerState::figure): those of the rune; a kart has a smaller body
// (it fits its model). Everything that asks for the body or the handling of a vehicle asks here – the movement on
// server and client alike, so both compute the same
DriveRules vehicleRules(const DriveRules& rules, uint8_t figure);
// Figure of the character (PlayerState::figure): a fixed one (rules/SideScroller.h), or one of these
constexpr uint8_t kFigureChoice = 254; // the player chooses at the start (figure choice; C changes it)
constexpr uint8_t kFigureNamed = 253;  // the template "figure" of this name (CharacterStyle::figureName)
// kNoFigure (255): the look of the player's race

// An action of a character: a name the logic knows and the keys that trigger it. Whether it is held goes to the
// server with every command (PlayerCommand::actions, bit = index here), so the graph of the character (per step,
// predicted) and the rules of the match (event "Player triggers an action") both see it.
// The keys here are the standard the project sets: a key, an alternative key and a button of the gamepad
// (core/InputCode.h, 0 = none; file "action NAME KEY [KEY2 [PAD]]" with the keys of inputCodes(), "-" = none). Every
// player can change them in the options of the game (game/Bindings.h) – so the logic never asks for a key, only for
// the action.
constexpr int kMaxCharacterActions = 32; // (a bit each: ActionBits)
constexpr int kActionKeys = 3; // key, alternative key, gamepad
// When a computer player presses an action of its character (never, unless the project says so: what an action does
// is its own - "ready" or "heal" alike). botValue: Near = an opponent in sight within so many m; Hurt = health below
// this share (0..1); Sometimes = about every so many seconds
enum class BotPress : uint8_t { Never, Near, Hurt, Sometimes };
const char* botPressKey(BotPress when);  // in files: never, near, hurt, sometimes
const char* botPressName(BotPress when); // displayed (English)
float       botPressStandard(BotPress when); // the value a new choice starts with
struct CharacterAction {
    std::string                        name;
    std::array<InputCode, kActionKeys> keys{(InputCode)'Q', 0, 0};
    BotPress                           bot = BotPress::Never;
    float                              botValue = 0;
    bool operator==(const CharacterAction&) const = default;
};

// The commands of the game the engine brings (game/Bindings.h has them in the order of its enum Command): the key in
// files and settings, the neutral name (English) and the standard keys. Which of them a match lists follows from what
// it has; a project may name them itself and give them other standard keys
struct CommandDef {
    const char*                        key;
    const char*                        name;
    std::array<InputCode, kActionKeys> keys;
};
std::span<const CommandDef> commandDefs();
bool isCommandKey(std::string_view key);
constexpr std::string_view kActionPrefix = "action "; // CommandStyle::command, Bindings::Row::key

// What a project says about one of them (project.txt and the packed styles: "key COMMAND "NAME" [KEY ALT PAD]"), or about
// an action of its characters: what the list of the keys calls it (key "action NAME" "SHOWN"; its keys stand in the rune)
struct CommandStyle {
    std::string                        command;     // CommandDef::key, or "action NAME"
    std::string                        name;        // what the project calls it (content of the project; empty = neutral)
    std::array<InputCode, kActionKeys> keys{};      // its standard keys ...
    bool                               ownKeys = false; // ... if it gives any
    // What the name is called in other languages (the language files of the project): language code, text. Packed only
    std::vector<std::pair<std::string, std::string>> names;
    bool operator==(const CommandStyle&) const = default;
};
// The line of such a command (without the translations), and reading it (false: not a command of this engine)
std::string commandLine(const CommandStyle& style);
bool        parseCommandLine(const std::vector<std::string>& words, CommandStyle& style);
// The same for a text of the engine the project says in its own words: text "ENGLISH" "OWN" (core/Text.h ProjectText)
std::string projectTextLine(const ProjectText& text);
bool        parseProjectTextLine(const std::vector<std::string>& words, ProjectText& text);

struct CharacterStyle {
    std::string name;                // path of the rune (the logic names it so)
    Movement    movement = Movement::Free;
    uint8_t     figure = kNoFigure;  // kFigureChoice, kFigureNamed, kNoFigure or a fixed figure
    std::string figureName;          // kFigureNamed: the template "figure" of the project everyone here looks like
    // A map in 2D (game/FlatView.h): an image of the project the figure is drawn as instead of the built-in one of its
    // figure - four frames side by side: standing, two steps of running, in the air (each looks to the right). Empty
    // = the built-in figure
    std::string picture;
    float       speed = 1.0f;        // factor on the walking speed (free movement)
    float       jump = 1.0f;         // factor on the jump height (free movement)
    float       stamina = 1.0f;      // factor on what sprinting, jumping and "Use stamina" cost; 0 = endless
    float       light = 0;           // m: a map in 2D - the figure carries a torch that lights this far; 0 = none
    // Line "choose race side": a player with this character may choose another race / side in a world (screen rune
    // nodes "Choose a race", "Choose a side"; the server checks it). Off: the race of the save state and the side the
    // server or the rules give stay
    bool        chooseRace = false, chooseSide = false;
    // Line "no fly": the debug key F4 (flying through everything, kButtonFly) is off for a player with this character -
    // in a race or a jump and run it would be a cheat; the server takes the button away, the client does not offer it
    bool        fly = true;
    WalkRules   walk;                // the rest of free movement (rules/PlayerMovement.h)
    VitalRules  vitals;              // health, stamina and blows (rules/Combat.h)
    SideRules   side;                // rules of the jump and run (movement Side)
    DriveRules  drive;               // rules of the vehicle (movement Drive)
    std::vector<CharacterAction> actions; // own keys of this character (at most kMaxCharacterActions)
    // Computer players with this character (Server::fightAsBot) attack from afar with this action (line "bot NAME
    // RANGE"): within the range they aim at the target and press it while they see it (closer than about half of it
    // they stop and step aside) - what it does is up to the rules (a shot: "Player triggers an action" -> "Shoot projectile"). Empty: they go close and strike
    std::string botAction;
    float       botRange = 30.0f; // m
    // Graph of the character rune (nodes of NodeDomain::Character): runs for every simulation step of a player with
    // this character, on the server and in the prediction (rules/CharacterGraph.h); empty = the values above alone
    LogicGraph  graph;
    const WalkRules*  walkRules() const { return movement == Movement::Free ? &walk : nullptr; }
    const SideRules*  sideRules() const { return movement == Movement::Side ? &side : nullptr; }
    const DriveRules* driveRules() const { return movement == Movement::Drive ? &drive : nullptr; }
    int actionIndex(std::string_view name) const; // -1 = none of that name
};

// --- Camera ---
enum class CameraView : uint8_t {
    FirstPerson, // through the eyes of the figure
    ThirdPerson, // behind and above the figure, it turns with the view
    Side,        // from the side onto the play plane, follows with a lead in the running direction
    // A game in 2D: no picture of the world at all, only what the screen rune draws (a board, cards, a menu). The figure
    // stays in the world unseen; the renderer clears the image and draws the HUD on it (Renderer: FrameData::screenOnly)
    Screen,
};
// When the names of the other players stand over them (with their health, if the camera shows it): always, only while
// the cross of the view points at them (faded in and out - an arena shooter: nobody sees through walls who is where),
// or never. File line of a camera rune "names always|aimed|never"
enum class NameTags : uint8_t { Always, Aimed, Never };

struct CameraStyle {
    std::string name;
    CameraView  view = CameraView::FirstPerson;
    float       distance = 4.5f; // m from the figure (third person: behind it; side: in front of the plane)
    float       height = 1.0f;   // m above the head (third person) or above the feet of the figure (side: + 2.5 m)
    float       fov = 0;         // degrees of the vertical view angle; 0 = as in the options of the game
    float       lead = 3.0f;     // m ahead in the running direction (side)
    float       shoulder = 0;    // m to the right of the figure (third person: over the shoulder; negative = left)
    float       pixels = 0;      // pixel look: window pixels per pixel of the picture (0/1 = off; Renderer::setPixelSize)
    NameTags    names = NameTags::Always; // the names over the other players (game/GameUi.cpp drawNameTags)
    bool        healthBars = true;        // their health under the name (file line "health 0" turns it off)
    // Graph of the camera rune (nodes of NodeDomain::Camera): runs per frame on the client and may set the camera
    // itself; empty = the view above alone
    LogicGraph  graph;
    void        resetFor(CameraView view); // the values that fit this view
};

// --- HUD ---
// What the player sees on top of the picture: the graph of a screen rune (nodes of NodeDomain::Screen) draws texts, bars and
// boxes for every picture on the client (game/ScreenGraph.h), from the own figure, values the rules publish and signals
struct ScreenStyle {
    std::string name;           // path of the rune; empty = none
    // The mouse shows a pointer while playing instead of turning the view: for the buttons of the HUD (node "Draw
    // button"; a board game, a menu of the rules). Esc still opens the pause menu
    bool        pointer = false;
    // It measures the window and scales what it draws itself: the setting "Interface size" would change nothing in it, so
    // the options do not offer it and the pages of the engine keep their usual size
    bool        fitsWindow = false;
    LogicGraph  graph;
    // What the texts of the graph are called in other languages (the language files of the project and of the
    // projects it uses: folder "lang", Project::languages) - only filled for a match (Project::playStyles), only the
    // texts the graph draws. The client shows a text in the language of the player (game/ScreenGraph.cpp)
    struct Translation {
        std::string language, english, text;
    };
    std::vector<Translation> translations;
    // The parts of it written as scripts (logic/Script.h; none: the graph is all) with the paths of the runes in the
    // graph, and every text written in them, each once
    ScriptSet                scripts;
    std::vector<std::string> scriptTexts;
    void addScript(std::string path, std::string text);
    bool empty() const { return graph.nodes.empty() && scripts.scripts.empty(); }
};
// The names of the buttons of a screen (nodes "Draw button" with a name), each once, in the order of the nodes: a click
// goes to the server as the number of its name in this list (PlayerAction::Kind::Button) - client and server have the
// same screen from the content, so they count the same. A script may hand a name through functions of its own: every
// text written in one can be a name, those of the nodes stand first
std::vector<std::string> screenButtonNames(const ScreenStyle& style);
// The image files a screen draws (nodes "Draw image", names of image files in scripts), each once: the server sends
// these files of the project to the clients with the content
std::vector<std::string> screenModelNames(const ScreenStyle& style); // model files it places in a ground in depth
bool                     screenShowsScenes(const ScreenStyle& style); // it reads or draws scenes of the project
std::vector<std::string> screenImageNames(const ScreenStyle& style);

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
std::span<const StyleField<WalkRules>>      walkFields();      // ... the rest of it ("rule KEY VALUE", only what differs)
std::span<const StyleField<DriveRules>>     driveFields();     // the vehicle ("rule KEY VALUE")
std::span<const StyleField<VitalRules>>     vitalFields();     // health, stamina, blows ("vital KEY VALUE")
std::span<const StyleField<CameraStyle>>    cameraFields(CameraView view); // those this view uses

// Keys of the figures in files: "choice", "race", "person", "sprout", "car", "kart", "kart-sprout"; any other word is
// the name of a template "figure" (kFigureNamed)
std::string_view figureKey(uint8_t figure);
uint8_t          figureFromKey(std::string_view key);
const char*      figureName(uint8_t figure);   // displayed (English, translate with tr)
// What a player of this character may choose from at the start (figure choice): places among the figures of the
// project (FigureDef, PlayerState::pick) - those with a look of a figure, or of a vehicle when it drives; empty = the
// character prescribes its look (or the project has no figures)
std::span<const uint8_t> figureChoices(const CharacterStyle& character);
// The figure a player of this character has without choosing (and if a choice does not fit): the one the character
// names; a driving character with a choice starts as the first vehicle of the project (it must have one), the others
// with none (the look of the race)
uint8_t                  defaultPick(const CharacterStyle& character);
uint8_t                  defaultFigure(const CharacterStyle& character); // its look
std::string_view movementKey(Movement movement); // "free", "side", "drive"
std::string_view cameraViewKey(CameraView view); // "first", "third", "side"
const char*      cameraViewName(CameraView view); // displayed

// As lines (rune files and content): "movement side", "figure choice", "speed 1", "jump 1", "rule KEY VALUE", "action
// NAME KEY" / "view third", "distance 4.5", "height 1", "fov 0", "lead 3" / "builtin 1", "pointer 1", each followed by
// the lines of the rune's graph (LogicGraph). Parse functions: false = the line is not theirs (also not one of the graph)
void appendCharacterText(const CharacterStyle& style, std::string& out);
void appendCameraText(const CameraStyle& style, std::string& out);
void appendScreenText(const ScreenStyle& style, std::string& out);
bool parseCharacterLine(const std::vector<std::string>& words, CharacterStyle& style);
bool parseCameraLine(const std::vector<std::string>& words, CameraStyle& style);
bool parseScreenLine(const std::vector<std::string>& words, ScreenStyle& style);

// Characters and cameras of a match; the first of each is the default (the map's, otherwise the project's, otherwise
// free movement in first person). Index = PlayerState::character / ::camera
struct PlayStyles {
    std::vector<CharacterStyle> characters{CharacterStyle{}};
    std::vector<CameraStyle>    cameras{CameraStyle{}};
    ScreenStyle                 screen; // the screen rune of the project
    std::vector<CommandStyle>   commands; // what the project calls the commands of the game (their keys)
    std::vector<ProjectText>    texts;    // ... and what it says instead of texts of the engine (core/Text.h)

    const CharacterStyle& character(uint8_t index) const { return index < characters.size() ? characters[index] : characters[0]; }
    const CameraStyle&    camera(uint8_t index) const { return index < cameras.size() ? cameras[index] : cameras[0]; }
    int  characterIndex(std::string_view name) const; // -1 = none of that name
    int  cameraIndex(std::string_view name) const;
    bool anySide() const; // a character plays jump and run
};
// As text for the content: blocks "character NAME" / "camera NAME" / "hud NAME", each followed by its lines
std::string playStylesText(const PlayStyles& styles);
// templates: what the templates of the content say (Project::templateTableOf), for the nodes that read them
PlayStyles  parsePlayStyles(std::string_view text, std::shared_ptr<const TemplateTable> templates = nullptr);
