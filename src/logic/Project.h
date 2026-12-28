#pragma once

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/Text.h"
#include "logic/LogicGraph.h"
#include "logic/LogicProgram.h"
#include "renderer/GroundLook.h" // GroundZone
#include "rules/Crafting.h"
#include "rules/Match.h"
#include "rules/Resources.h"
#include "rules/PlayStyle.h"
#include "rules/Faction.h"
#include "rules/Race.h"
#include "rules/SideScroller.h"
#include "world/Details.h"
#include "world/Plants.h"
#include "world/WorldSettings.h"

// Project: what is developed in the editor without C++ – templates (assets with properties), the phases of the game
// mode and runes: graphs of visual logic (LogicGraph.h) with variables and rules. Shared code: editor, game and server
// read the same files.
//
// Folder per project (userDataDir()/best3dgame/projects/NAME):
//   project.txt             name of the project, map ("map NAME": scene from the editor, scene/Scene.h), game mode
//                           ("mode NAME", "phase NAME KIND"), the settings of its worlds ("setting NAME STANDARD
//                           OPTIONS" – ProjectSetting), the runes every match runs ("rune PATH", in order), the
//                           default character and camera ("character PATH", "camera PATH": runes of these kinds) and
//                           the assets of the project in their folders ("assets 1", "asset PATH KEY [DATA]",
//                           "template-folder NAME FOLDER", "scene-folder NAME FOLDER" – ProjectAsset)
//                           Without a map its landscape is what a world is made of ("landscape NAME": a template of
//                           the base type "landscape", "landscape none": no world)
//   scenes/NAME/            the scenes of the project (scene/Scene.h; one of them is its map)
//   templates.txt           templates: "template NAME BASETYPE", below it per property "property KEY VALUE"
//   models/FILE.glb         custom models of the templates (property "model", from Blender as glTF binary)
//   runes/FOLDER/NAME.rune  runes (Rune), the folders as directories (also empty ones)
//   runes/FOLDER/NAME.luau  scripts (Rune::script): rules written as text instead of a graph (logic/Script.h)
//   runes/FOLDER/NAME.prefab prefabs: objects saved as an asset (the text of a small scene, ProjectAsset::data)
// Older projects had the graph of the game mode in mode.txt: loading makes it a rune of the project (saving removes
// the file); their play style ("play side", "rule KEY VALUE") becomes the runes "Character" and "SideCamera".
//
// The example project "Verteidigung" (assets/projects/verteidigung) is embedded into the program: the game mode that
// used to be hard-coded in C++ (docs/CONCEPT.md) as a graph. If a project of the same name lies in the user's folder,
// that one applies (that is how you edit the example: the editor saves its copy there).
//
// Status: a project has exactly one game mode (its phases). The defense used to be the engine and has been moved out
// into what any project builds from – runes and templates (enemies, structures, items, recipes, gathering spots). An
// empty project (Project::empty) has none of it. No project is ever replaced by an example: one that is missing or
// broken runs as an empty one and says so (Project::problem), a rune with errors does not run.
// --- Templates ---
// A property the base type knows (the engine uses it); every template can have custom properties in addition – only the
// logic reads those (node "Eigenschaft der Vorlage")
// Color: color 0xRRGGBB (file: "#RRGGBB", editor: color field); Model: name of a model file in the project's "models"
// folder (text instead of a number, TemplateProperty::text)
// Rune: path of a logic rune of the project (text too) – the behavior of the enemies of a template
// Choice: one of the options of the property (value = its index; file: its key), Flag: yes or no (1 or 0),
// Text: free text (TemplateProperty::text). With options it names templates of these types, alone or as a list with
// counts ("Holz 4, Stein 3", "Eiche 7 | Fichte"): renaming one and packages know them by that
// Image: name of an image file in the project's "images" folder (text too) – a map of a material
// Sound: name of a sound as the nodes take it (a WAV file of the folder "sounds" without its ending, or one of the game)
// Template: name of another template (text too); its options name the types it may have (none = any)
// Colors: one or more colors as text ("#F2CBA8 #E3B08A")
enum class PropertyKind : uint8_t { Number, Color, Model, Rune, Choice, Flag, Text, Image, Sound, Template, Colors, Scene };
constexpr bool propertyHasText(PropertyKind kind) {
    return kind == PropertyKind::Model || kind == PropertyKind::Rune || kind == PropertyKind::Text ||
           kind == PropertyKind::Image || kind == PropertyKind::Sound || kind == PropertyKind::Template ||
           kind == PropertyKind::Colors || kind == PropertyKind::Scene;
}
// The colors of such a text (at most 8, "#" and commas are not needed; none: the standard) and the text of colors
FigureColors figureColorsOf(std::string_view text, const FigureColors& standard = {});
std::string  figureColorsText(const FigureColors& colors);
struct PropertyOption {
    std::string key;  // in the file
    std::string name; // displayed
};
struct PropertyDef {
    std::string  key;      // in the file, e.g. "health"
    std::string  name;     // displayed
    double       value;    // default
    double       min, max;
    std::string  unit;     // for display, e.g. "m"
    std::string  help;
    PropertyKind kind = PropertyKind::Number;
    bool         look = false; // belongs to the look (the editor shows these next to the preview)
    std::vector<PropertyOption> options; // PropertyKind::Choice, Template and Text (see there)
    std::string  section = {}; // heading the editor shows above it: a group of values begins here
    std::string  when = {};    // "KEY=OPTION|OPTION": only means something (and is only shown) with these options of a choice
    std::string  standard = {}; // the text a new template begins with (propertyHasText)
};
struct BaseTypeDef {
    std::string              key;  // in the file
    std::string              name; // displayed
    std::vector<PropertyDef> properties;
    bool                     placed = false; // of the project: its things stand on maps (AssetKind::Marker), drawn as their
                                             // first image and as large as their numbers "width" and "height" say (m)
    std::string              package = {}; // a type a package brings (its name); empty = the engine's or the project's
};
// A type of the project itself (a weapon, a vehicle, a level): the engine knows nothing of it, only the runes and
// scripts of the project read its templates (nodes of the category "Templates"). It says which values such a thing has,
// and the editor makes a form and a table of that. templates.txt, in front of the templates:
//   type KEY NAME [placed]                          (placed: its things can be put on maps)
//   field KEY KIND STANDARD MIN MAX UNIT NAME HELP   (kind: number, color, flag, text, image, choice, sound,
//                                                    model, template, scene)
//   option KEY NAME                                  (of the choice in front of it)
using TemplateType = std::shared_ptr<const BaseTypeDef>; // (its templates share it; a change puts a new one in place)
const char* propertyKindKey(PropertyKind kind);  // in the file
const char* propertyKindName(PropertyKind kind); // displayed
inline constexpr PropertyKind kFieldKinds[] = {PropertyKind::Number, PropertyKind::Flag, PropertyKind::Choice,
                                               PropertyKind::Text, PropertyKind::Image, PropertyKind::Color,
                                               PropertyKind::Sound, PropertyKind::Model, PropertyKind::Template,
                                               PropertyKind::Scene};
std::span<const BaseTypeDef> baseTypes();
const BaseTypeDef*           findBaseType(std::string_view key);

struct TemplateProperty {
    std::string name; // PropertyDef::key for those of the base type, otherwise as typed
    double      value = 0;
    std::string text; // only properties with text (PropertyKind::Model)
};
struct AssetTemplate {
    std::string                   name;            // of a package: "@PACKAGE/NAME" (Project::packages)
    std::string                   base = "enemy"; // BaseTypeDef::key
    std::vector<TemplateProperty> properties;      // those of the base type (all) and custom ones
    std::string                   folder;          // folder the asset browser shows it in (like Rune::folder; empty = top)
    TemplateType                  type;            // of a type of the project (base = its key), otherwise empty
    // "@PACKAGE/NAME": it stands in for this template of a package (file: the line `replaces "@PACKAGE/NAME"`, in the
    // editor "Make it my own"). What it does not say itself it has from that one - its lines in the file are only what
    // differs -, and whoever names the one of the package, the package itself included, gets this one
    std::string                          replaces;
    std::shared_ptr<const AssetTemplate> theirs;   // ... as the package has it (Project::loadPackages), empty: missing
    std::vector<std::string>             given;    // ... the properties the file said itself
    bool ofPackage() const { return name.starts_with(kPackageMark); }

    const BaseTypeDef* def() const { return type ? type.get() : findBaseType(base); } // what it is (nullptr: unknown)

    // Key of a property: that of the base type if it is named by its displayed name, otherwise unchanged
    std::string_view        keyOf(std::string_view property) const;
    const TemplateProperty* find(std::string_view property) const;
    double value(std::string_view property, double fallback = 0) const;
    void   set(std::string_view property, double value); // creates it if new
    std::string text(std::string_view property) const;   // text of a property (empty if it does not exist)
    void   setText(std::string_view property, std::string_view text);
    void   fillDefaults();                               // add missing properties of the base type
};

// A value of a template that is another one now, while a match runs with these templates (played in the editor, or set by
// the server API "template"): the match takes it over without a restart (Server::changeTemplates). Which template there
// are, their types, fields and order stay as the match began with them
struct TemplateChange {
    std::string name;     // of the template
    std::string property; // its key (TemplateProperty::name)
    double      value = 0;
    std::string text;     // of a property with text
    bool operator==(const TemplateChange&) const = default;
};
inline constexpr size_t kMaxChangedText = 1000; // bytes: a longer text waits for the next start (it goes in one packet)
// Whether a running match takes over this value: everything is read when it is used, but what is built or handed out
// once at the start - the land, what grows, lies and stands on it, the box of a structure, the camps, the behavior of
// enemies - stays as it is
bool changesWhileRunning(const AssetTemplate& t, std::string_view property);
// What differs between the templates a match runs with and those of now. left: how many differences are none a running
// match can take over (a new, removed, renamed or moved template, another type, other fields, one of the values above)
std::vector<TemplateChange> templateChanges(std::span<const AssetTemplate> running, std::span<const AssetTemplate> now, int& left);
// Puts the values in; what is not there is left out. false: none has changed
bool applyTemplateChanges(std::vector<AssetTemplate>& templates, std::span<const TemplateChange> changes);

// A material of the project (a template of the base type "material"): what a shape of a map is covered with instead
// of one of the built-in looks (SceneEntity::material names it). Its images are files of the folder "images" and
// repeat every `tile` metres; any of them may be missing. Only to look at - rules and collision know nothing of it,
// the server only sends its images. models/Materials.h loads it for the renderer
struct MaterialDef {
    std::string name;
    std::string color;     // the picture of the surface (sRGB)
    std::string normal;    // normal map (tangent space, +Y up as in glTF; its alpha is the height if "height" is empty)
    std::string height;    // height (white = the surface, black = deepest): the relief, and the normals without a map
    std::string roughness; // green channel (a grey image: any) - so one packed image "occlusion, roughness, metal"
    std::string occlusion; // red channel                         as glTF has it can be named for all three
    std::string metal;     // blue channel
    float       tile = 2;              // m one repeat of the images covers
    uint32_t    tint = 0xFFFFFF;       // times the picture (0xRRGGBB); the colour of a material without one
    float       roughnessValue = 0.8f; // 0 smooth .. 1 rough, where there is no image for it
    float       metalValue = 0;        // 0 or 1 likewise
    float       relief = 0;            // m the height reaches into the surface (0 = flat; the picture only shifts)
    bool        glow = false;          // glows by itself: its colours as they are, no light or shadow on it
    std::vector<std::string> images() const; // the files it names (each once)
    bool operator==(const MaterialDef&) const = default;
};

// What the ground of a landscape looks like (properties of a template of the base type "landscape"): per place - by where
// it lies, GroundZone - a material of the project, or the standard picture and colors of the engine, a temperate valley;
// then the grass and the water. Only to look at: the clients read it from the templates they get, the server only sends
// the images. models/Materials.h loadGround makes it for the renderer
struct GroundDef {
    // Standards of the colors (linear in renderer/GroundLook.h): a color left at them keeps all shades of the standard
    static constexpr uint32_t kGrassColor = 0x54793C, kFarPlantsColor = 0x304835, kWaterColor = 0x3A4A3E;
    std::array<MaterialDef, kGroundZones> places; // without a name = the standard of the place
    float    highFrom = 1150;                      // m above the valley: the high ground begins
    bool     grass = true;                         // it grows here (a landscape without: its flat ground all over)
    bool     flowers = true;                       // some stand in it
    uint32_t grassColor = kGrassColor;
    float    grassLength = 1, grassDensity = 1;    // factors
    bool     farPlants = true;                     // the slopes of the mountains show patches in the color of plants
    uint32_t farPlantsColor = kFarPlantsColor;
    uint32_t waterColor = kWaterColor;
    std::vector<std::string> images() const;       // the image files of its materials (each once)
    bool operator==(const GroundDef&) const = default;
};
const char* groundZoneKey(GroundZone place); // the property that names its material: "ground_flat" ...

// --- Game mode ---
// Phase of a match. The kind determines what the engine allows in it (PhaseKind: setup and prepare; attack = no
// tearing down; won/lost = match over)
struct ModePhase {
    std::string  name;
    PhaseKind kind = PhaseKind::Setup;
};
const char* phaseKindKey(PhaseKind kind);  // in the file: setup, prepare, attack, won, lost
const char* phaseKindName(PhaseKind kind); // displayed

// The game mode: its name and phases. Its rules are runes (Project::projectRunes)
struct GameMode {
    std::string            name = "Game mode";
    std::vector<ModePhase> phases;
};

// A setting of the worlds of a project: what whoever creates a world chooses for its matches – how many rounds, how
// hard – among a few options. An option has the text the player reads and the number the rules get (node "Setting of
// the world"); the world keeps what was chosen by the name of the setting (world.txt, WorldSettings::match). The
// engine brings no such setting itself: the menu "New world" shows those of the chosen project, a server takes them
// as --setting NAME=NUMBER.
struct SettingOption {
    std::string label; // project text (translated by the title screen)
    double      value = 0;
};
struct ProjectSetting {
    std::string                name;         // unique in the project
    std::vector<SettingOption> options;      // at least one
    int                        standard = 0; // the option a new world starts with (index)
    // What the number is put into, without a rune: "TEMPLATE.field" (a property by its key) - the mountains of the
    // landscape, the health of an enemy, a price. The templates of a world have the chosen number there from the
    // start (Project::applySettings), at the server and at every client. Empty = only the rules read it
    // (project.txt: setting NAME STANDARD OPTIONS sets "TEMPLATE.field")
    std::string                sets;

    double standardValue() const;
    int    optionOf(double value) const; // index of the option with this number, -1 = none
    // The options as one line – the file, the editor and its scripts write them like that: "Easy = 0.75, Normal = 1"
    // (an option without "=" is a number that is its own text). setOptions keeps the standard by its number; false +
    // problem (English, core/Text.h trKey) if the text does not work, then nothing changes
    std::string optionsText() const;
    bool        setOptions(std::string_view text, std::string& problem);
};
inline constexpr size_t kMaxProjectSettings = 16, kMaxSettingOptions = 8; // (the page "New world" shows them all)
inline constexpr size_t kMaxSettingNameBytes = 24, kMaxSettingLabelBytes = 24;
// Valid name of a setting: not empty, no '=', ',', '"' or line break, at most kMaxSettingNameBytes
bool isSettingName(std::string_view name);

// Rune: what the editor develops instead of C++, in folders (the asset browser shows them like files). Four kinds:
// - Logic: a graph of visual logic – nodes, links and its own variables. The project names the runes every match runs
//   (Project::projectRunes, e.g. the rules of the game mode), a scene one more as its own (Scene::rune, like the level
//   blueprint of Unreal) for when it is the map. The server runs each as a program of its own and reports every event
//   to all of them.
//   A logic rune can also belong to one object of a scene (SceneEntity::rune: a door, a lift, a trap – one program
//   per object with its own variables) or to the enemies of a template (property "behavior": what they do).
// - Character: how a player moves and looks (rules/PlayStyle.h CharacterStyle: free or jump and run, figure, speed,
//   its own keys) – and a graph that runs per simulation step (rules/CharacterGraph.h).
// - Camera: how the picture follows the player (CameraStyle: first person, third person, from the side) – and a graph
//   that runs per frame (game/CameraGraph.h).
// - Hud: what the player sees on top of the picture – a graph that draws per frame (game/ScreenGraph.h).
// The project names a default character and camera, a scene can name its own for when it is the map, the logic switches
// them per player ("Set character", "Set camera"). File: projects/NAME/runes/FOLDER/NAME.rune ("rune 1 KIND", then the
// lines of the graph or of the style)
enum class RuneKind : uint8_t { Logic, Character, Camera, Screen };
std::string_view runeKindKey(RuneKind kind); // in the file: "logic", "character", "camera", "hud"
const char*      runeKindName(RuneKind kind); // displayed
struct Rune {
    std::string    path;  // "folder/subfolder/name" ('/' between the parts; without folder only the name)
    RuneKind       kind = RuneKind::Logic;
    // The graph of the rune. Logic: the rules; Camera: what the camera does per frame; Character: what the character
    // does per simulation step; Hud: what is drawn per frame (the graphs inside the styles below stay empty here –
    // Project::playStyles fills them for the match)
    LogicGraph     graph;
    // A script instead of the graph (kinds Logic and Screen, file NAME.luau, logic/Script.h): its text; empty = this is a rune.
    // Never both: the graph of a script stays empty. A rune and a script cannot have the same path
    std::string    script;
    bool           isScript() const { return !script.empty(); }
    void           readHead(); // of a script: what its first line says it is (kind Screen: "--!screen")
    // What the runes can call of it ("SCRIPT#FUNCTION"), read from the text `functionsOf` (Project::refreshParts)
    std::vector<RunePart> functions;
    std::string    functionsOf;
    CharacterStyle character; // kind Character (name = path when the server packs it)
    CameraStyle    camera;    // kind Camera: the view and its values
    ScreenStyle    screen;    // kind Screen
    // Runes of the same kind whose graphs belong to this one (file: "use PATH"): the program of the rune is made of
    // all of them (Project::graphOf) - their events run too, "Trigger custom event" reaches their custom events,
    // variables of the same name are shared. So a menu, a bar, a rule is built once and used in several runes. A path
    // "@PACKAGE/PATH" names a rune of a package the project uses (Project::packages)
    std::vector<std::string> uses;
    // A screen rune of an older file (version 1) had a switch for the built-in HUD: all of it too (the standard) or
    // only what every game got (messages, chat ...). Today the rune shows the parts it wants - the screen rune of a
    // project is given the rune of the package "Standard" that shows them when it is loaded (Project::finishRunes).
    // Only set between reading the file and that
    enum class OldHud : uint8_t { None, All, Basics };
    OldHud         oldHud = OldHud::None;
    // Which nodes its graph may use
    NodeDomain side() const {
        return kind == RuneKind::Camera      ? NodeDomain::Camera
               : kind == RuneKind::Character ? NodeDomain::Character
               : kind == RuneKind::Screen       ? NodeDomain::Screen
                                             : NodeDomain::Match;
    }
    std::string name() const;   // last part of the path
    std::string folder() const; // path without the name (empty = top level)
};
// An asset of the engine in the project (a tree, a model, a shape ...: scene/Scene.h assetCatalog). The assets belong to
// the project: the asset browser of the editor shows them in the folders of the project, under the name they have there
// – the user sorts, renames and removes them like the runes and templates. What gets placed is named by the key.
// Two keys are assets of the project itself instead of the engine's:
// - kPrefabKey: a prefab – objects of a scene saved as an asset (data = their text as a small scene, the format of
//   scene.txt; file runes/PATH.prefab). Placing it puts copies of the objects into the scene (they are not linked)
// - kModelFileKey: a model file of the project (data = its name in the folder "models", glTF binary) – placed as an
//   object that shows this model (SceneEntity::model)
struct ProjectAsset {
    std::string path; // "folder/name" like Rune::path
    std::string key;  // AssetDef::key, e.g. "shape.box"
    std::string data; // see above; empty for the assets of the engine
};
inline constexpr std::string_view kPrefabKey = "prefab", kModelFileKey = "model.file";
// Last part of such a path, and the path without it (empty = top level)
std::string pathName(std::string_view path);
std::string pathFolder(std::string_view path);

// Valid name of a rune or folder: not empty, no '/', '\\', ':', '*', '?', '"', '<', '>', '|', not "." or ".."
bool isRuneName(std::string_view name);
// Folder and name to a path ("a/b" + "c" -> "a/b/c")
std::string runePath(std::string_view folder, std::string_view name);

struct Project {
    std::string                name = "Project";
    // Map of the match: name of a scene (scenesDir()/NAME). Empty = the landscape (below) from the seed of the world
    std::string                map;
    // Default character and camera of a match (paths of runes of these kinds; empty = free movement, first person)
    std::string                characterRune, cameraRune;
    std::string                screenRune; // HUD of a match (path of a rune of the kind Hud; empty = the built-in one alone)
    // What the project calls commands of the game in the list of the keys, and their standard keys (rules/PlayStyle.h;
    // project.txt "key COMMAND "NAME" [KEY ALT PAD]"). A command named here is listed in any case
    std::vector<CommandStyle>  commands;
    // Texts of the engine the project says in its own words while it is played, or not at all (core/Text.h ProjectText;
    // project.txt "text "ENGLISH" "OWN""): what a match says of deaths, plants, items ...
    std::vector<ProjectText>   texts;
    // Not saved: why this is not the project that was asked for (forName: missing, cannot be loaded) – English text
    // without values (core/Text.h trKey), empty = all is well. The server tells the players
    std::string                problem;
    std::vector<AssetTemplate> templates;
    std::vector<TemplateType>  types;        // its own types of templates (see TemplateType)
    TemplateType               findType(std::string_view key) const;
    // Whether a template names this scene (a field of the kind "scene"): the rules build something from it, so the editor
    // tries it out with the project instead of alone
    bool                       namesScene(std::string_view scene) const;
    // Puts a type in place of the one with this key (empty = a new one): its templates follow. Fields are the same by
    // their key: one that is gone takes its value along. False + problem (trKey) if it does not work
    bool setType(std::string_view key, BaseTypeDef type, std::string& problem);
    bool removeType(std::string_view key); // only one without templates
    GameMode                   mode;
    std::vector<ProjectSetting> settings;    // what the creator of a world chooses for its matches
    // The player area of a match: a circle around the middle of the world nobody leaves (enemy spawn points of a
    // landscape from the seed lie behind it, its gathering spots inside). Its radius in m (0 = no border) – or, if areaSetting names
    // one of the settings, the number chosen for that one. A map is never larger than it is. project.txt "area N" /
    // "area SETTING"
    int                        areaMeters = 250;
    std::string                areaSetting;
    // Factions: its templates of the base type "faction" (rules/Faction.h). With them everyone belongs to one (the
    // server puts a new player on the smallest side), starts and comes back at its camp, and the factions fight each
    // other. Without (the standard): all belong together and start where the map or the rules say
    bool hasFactions() const;
    // Computer opponents: so many computer players join with the first human (rules/NpcAi.h; they take a player
    // slot, at most 12) on a faction opposed to the first player; the rules may change their number afterwards (node
    // "Set computer players") and who fights whom (node "Set team of the player"). project.txt "opponents N"
    int                        opponents = 0;
    static constexpr int       kMaxOpponents = 12; // (the computer player slots of the server: Server::kMaxBots)
    // Where a player starts and comes back among the spawn points of the map: at random (the standard), or at the one
    // farthest from their opponents - the other players (of other factions, if it has them) and the living enemies,
    // the nearest of them counts (an arena: nobody comes back in front of a gun). project.txt "spawn far"
    bool                       spawnFar = false;
    // Who brings the map and the files of the project (models, images, sounds) to a player who joins a server: the
    // server sends them (true, the standard - nobody needs the project, but a download is limited: kMaxContentBytes,
    // kMaxModelFileBytes ...), or every player has the project in their projects folder (false): nothing of them is
    // sent, only what the server has (name, size, checksum - net/Content.h ContentPack::checks), and a player whose
    // copy is missing or differs is told so. Without a download the files may be as large as they like.
    // project.txt "content send|installed"
    bool                       sendContent = true;
    // The service over which friends find and join each other: name of its plugin beside the program and the number of
    // the game there (platform/Online.h, docs/online.md). Empty = only the own network and addresses.
    // project.txt "online steam 480"
    std::string                onlinePlugin, onlineApp;
    // What the editor writes into the game it exports (editor/GameExport.h, docs/export.md): what it is called (its program,
    // its window, the folder of its saves; empty = the name of the project), an image of the project as its icon (empty =
    // the picture the project is listed with), version and author for the properties of the file, and files of the project
    // that stay out: paths in its folder, "*" stands for any part of a name ("sounds/Draft*.wav", "images/old").
    // project.txt "game title|icon|version|author|without TEXT"
    struct GameInfo {
        std::string              title, icon, version, author;
        std::vector<std::string> without;
        bool operator==(const GameInfo&) const = default;
    };
    GameInfo                   game;
    const std::string&         gameTitle() const { return game.title.empty() ? name : game.title; }
    // How "Play" of the editor starts the game: a match on the map being edited (a new test world each time, the
    // standard), the game as a player starts it (the title of its screen rune, on a page of its menu: 0 = its first),
    // or a saved world of it, continued - leaving that match leads to the title, its "Quit" back to the editor.
    // project.txt "play map" / "play title [PAGE]" / "play save NAME"
    enum class PlayStart { Map, Title, Save };
    PlayStart                  playStart = PlayStart::Map;
    int                        playPage = 0;
    std::string                playSave;
    // ... for a world with these choices (WorldSettings::match): 0 or WorldSettings::kMinArea..kMaxArea
    int                        areaOf(const std::vector<MatchSetting>& chosen) const;
    // The landscape of its worlds: name of a template of the base type "landscape" (project.txt "landscape NAME";
    // empty = "landscape none"). Without a map a match plays in what that template makes of the seed of the world
    // (mountains, water, plants); on a map of its own it only gives weather and length of day - a map that is itself
    // made from a landscape and a seed names its own (Scene::landscape). Neither map nor landscape: no world at all
    // (an empty project, a game on the screen). A name the project has no template of: a flat bare ground
    std::string                landscape;
    const AssetTemplate*       findLandscape(std::string_view templateName) const; // nullptr: none of that name
    // Whether a match of this project has a world at all: a map or a landscape. Without one nothing of a world is
    // made or loaded (WorldSettings::empty) and the picture is only what the screen rune draws; the editor shows the
    // screen instead of scenes
    bool                       hasWorld() const { return !map.empty() || !landscape.empty(); }
    // What a world of this project is made of, besides the seed: its landscape (that of the map, if this is one made
    // from a landscape), the player area, camps of factions. `world` brings its mode and what was chosen for the
    // settings (applied to the templates before: applySettings). Server, game and editor all ask here
    WorldSettings              worldSettings(WorldSettings world, const class Scene* map = nullptr) const;
    // The landscape whose ground a match on this map (nullptr: without a map) shows, by its name; empty = none
    std::string                groundLandscape(const class Scene* map = nullptr) const;
    // Name of the first landscape template, empty = there is none (what a new scene from a seed takes)
    std::string                firstLandscape() const;
    // The seed of the world makes its landscape (no map, which has its own; not a flat bare ground)
    bool                       landscapeFromSeed() const { return map.empty() && findLandscape(landscape) != nullptr; }
    // Puts the numbers chosen for the settings (those not chosen: their standard) into the fields of the templates they
    // name (ProjectSetting::sets) - before anything reads the templates. A chosen name that is no setting but
    // "TEMPLATE.field" sets that field directly (tests, a server: --setting "Tal.mountains=3"). Returns what names no
    // field the project has (for the log)
    std::vector<std::string>   applySettings(const std::vector<MatchSetting>& chosen);
    // The field "TEMPLATE.field" names, if it takes a number: number, choice, flag or color of the template's type or
    // a custom property (def: nullptr then). False: there is none
    struct Field {
        AssetTemplate*     owner = nullptr;
        std::string        key;
        const PropertyDef* def = nullptr;
    };
    bool                       findField(std::string_view target, Field& field);
    // Keys of the fields of a template a setting may set
    static std::vector<std::string> settableFields(const AssetTemplate& t);
    // Whoever names a template after its name changed ("" = it is gone): the settings, the landscape, the other
    // templates and the nodes of the runes follow (the scenes of the project name theirs themselves)
    void                       renameTemplateReferences(std::string_view before, std::string_view after);
    // The number a world has for a setting: what was chosen for it, otherwise its standard (a world from when the
    // engine itself had rounds, difficulty, preparation time and area: the value its level meant, if the setting has
    // exactly the four values of then – whatever its name)
    static double              chosenValue(const ProjectSetting& setting, const std::vector<MatchSetting>& chosen);
    const ProjectSetting*      findSetting(std::string_view settingName) const;
    std::vector<Rune>          runes;        // sorted by path
    // All folders of the project (also empty ones), paths as Rune::path, sorted – runes, templates and assets lie in
    // them (saved as directories below runes/)
    std::vector<std::string>   runeFolders;
    std::vector<ProjectAsset>  assets;       // the engine's assets the project uses, sorted by path
    // project.txt lists the assets ("assets 1"). Without it (older projects, a new one) the editor fills in all assets
    // of the engine, sorted into folders
    bool                       assetsListed = false;
    // Folder the asset browser shows a scene of the project in (name of the scene, folder; the others: top level)
    std::vector<std::pair<std::string, std::string>> sceneFolders;
    std::string sceneFolder(std::string_view scene) const;
    void        setSceneFolder(std::string_view scene, std::string_view folder);
    std::vector<std::string>   projectRunes; // paths of the logic runes every match runs, in this order
    // Packages: collections of building blocks a project may use (project.txt "use NAME"): runes, templates (plants,
    // landscapes, enemies ... and types of its own), the images, models and sounds they name, words for them. A
    // package is no project - it has its own place (packagesDir()/NAME, or built into the program: "Standard" brings
    // the menus and their building blocks, "Natur" plants and landscapes) and nothing of a game: no mode, no map. A
    // project never uses another project.
    // All of it is loaded with the project (loadPackages; not saved with it) and named "@NAME/..." (kPackageMark):
    // its runes are packageRunes, its templates stand in `templates` behind those of the project (so catalogs, nodes
    // and the clients know them like any other), a file is "@NAME/FILE". Inside a package its own things are named
    // without the mark. A template of the project may stand in for one (AssetTemplate::replaces)
    std::vector<std::string>   packages;
    std::vector<Rune>          packageRunes;
    std::vector<std::string>   packageRuneTexts; // their files as loaded (savePackages writes those that differ now)
    // What texts of the screen rune are called in other languages: the files lang/CODE.txt of the project folder
    // (lines "English" = "Translation", as assets/lang) and those of its packages, the project's own first.
    // Loaded with the project, not written by the editor
    struct Language {
        std::string code; // "de"
        std::vector<std::pair<std::string, std::string>> texts;
        size_t own = 0; // the first `own` texts are the project's (lang/CODE.txt, save writes them); then its packages'
        bool emptied = false; // the editor took its last own text away: saving empties its file
    };
    std::vector<Language>      languages;
    // Image files a built-in example brings (name, bytes): a project on disk has them in its folder "images" -
    // projectImage reads both; saving writes these into that folder (a file that is there already stays)
    std::vector<std::pair<std::string, std::string>> images;
    // Views into static GLB data of built-in examples. Disk projects use their own files in models/.
    std::vector<std::pair<std::string, std::string_view>> embeddedModels;
    std::string_view embeddedModel(std::string_view file) const;
    void loadPackages(); // fills packageRunes, adds templates, files and languages (again: after a change in the editor)
    // Marked names ("@NAME/TEMPLATE") the project uses that no package of it has (it was renamed there, or the
    // package is missing): its landscape, settings, templates and nodes. For the messages of server and editor
    std::vector<std::string> missingTemplates() const;
    // A map names a template of a package the project has a stand-in for: it gets the name of that one (before its
    // world is made - at the server and wherever the game takes a map from the project)
    void takeStandIns(class Scene& scene) const;
    // After its runes were read: the screen rune of an older project gets what its switch "built-in HUD" meant as a
    // rune of the package "Standard" it uses (Rune::oldHud), and a package its runes name is one the project uses
    void finishRunes();
    // Tells every graph what the other runes of its kind look like as building blocks (LogicGraph::parts: the
    // variables they mark as input and output) - after loading and after every change of a rune (the editor)
    void refreshParts();
    // The nodes that trigger a custom event or give its values back take over what the event says of its values
    void refreshEvents();
    // The graph a rune runs with: its own and those of the runes it uses and runs (and theirs: at most kMaxRuneUses
    // in all). sources: which rune every node of it came from (node numbers above `offset` up to the next entry;
    // the number in its own rune = the number here - offset) - the first is the rune itself
    struct GraphSource {
        std::string path;
        uint32_t    offset = 0;
    };
    // scripts: those among them (they have no graph; without it they are left out)
    LogicGraph graphOf(const Rune& rune, std::vector<GraphSource>* sources = nullptr, std::vector<const Rune*>* scripts = nullptr) const;
    ScreenStyle screenStyle(const Rune& rune, std::vector<GraphSource>* sources) const;
    // The package of this name (runes, templates and language files, as a Project without a game): from packagesDir(),
    // or a built-in one. Its names have no mark yet
    static std::optional<Project> package(std::string_view name);
    static const Project& builtinStandard(); // the package "Standard" (assets/packages/standard): menus and their building blocks
    static const Project& builtinNature();   // the package "Natur" (assets/packages/natur): plants and landscapes
    // The packages there are: the built-in ones and every folder of packagesDir() with runes or templates
    static std::vector<std::string> installedPackages();
    static bool packageHasFolder(std::string_view name); // a package of the user (false: built in, or missing)
    // Writes the runes of the packages that were changed since they were loaded (the editor edits them like its
    // own) - only packages with a folder: what is built into the program cannot be changed
    bool savePackages(std::string& error);
    // A new package NAME from the runes and templates in this folder of the project ("" = all of them): into
    // packagesDir()/NAME (runes/ named without the folder, templates.txt, and the images, models and sounds they name);
    // what they use, run or name among themselves follows. Returns how many were written, -1 + error if nothing could
    // be. outside: runes and templates they need that are not in the folder
    int writePackage(std::string_view name, std::string_view folder, std::vector<std::string>& outside, std::string& error) const;

    Rune*       findRune(std::string_view path);
    const Rune* findRune(std::string_view path) const;
    void        sortRunes(); // runes and assets by path; every folder something lies in is a folder
    bool        runsInProject(std::string_view path) const; // among projectRunes
    void        setRunsInProject(std::string_view path, bool runs);
    // The runes of a match in order: those of the project, then the rune of the map unless it is one of them (paths;
    // a path without a rune stays in the list – the server reports it)
    std::vector<std::string> matchRunes(std::string_view mapRune) const;
    // Characters and cameras of a match: first the default (that of the map if it names one, otherwise the project's),
    // then every rune of the kind (rules/PlayStyle.h; the server sends them to the clients)
    PlayStyles playStyles(std::string_view mapCharacter, std::string_view mapCamera) const;
    ScreenStyle screenStyle(const Rune& rune) const; // a screen rune as a match gets it (graph of all it uses, translations)
    std::vector<std::string> runesOfKind(RuneKind kind) const; // paths
    // ... and those of the packages too ("@NAME/PATH"), without one rune: what a rune of this kind can use
    std::vector<std::string> usableRunes(RuneKind kind, std::string_view except, bool scripts = false) const;
    // Compiled program of a rune; texts: those of the programs compiled before (LogicProgram::texts), so all programs
    // of a match know a timer or volume name by the same number
    LogicProgram compileRune(const Rune& rune, std::vector<LogicError>& errors, std::vector<std::string> texts = {}) const;
    // Paths of the logic runes the templates name as the behavior of their enemies (each once)
    std::vector<std::string> behaviorRunes() const;

    // The embedded example projects: "Verteidigung" and "Sprunglauf" (jump-and-run in side view with its own map,
    // assets/projects/sprunglauf + assets/scenes/sprunglauf)
    static Project builtinDefense();
    static Project builtinSideScroller();
    // Third example "Runen" (assets/projects/runen + assets/scenes/runen): what runes do beyond the rules – objects
    // of the map with their own runes, behavior of enemies, a character with a graph and own keys, a screen rune
    static Project builtinRunes();
    // Fourth example "Rennen" (assets/projects/rennen + assets/scenes/rennen): an arcade race on a figure-eight track –
    // a character with the movement Drive, laps counted by volumes in a rune, a screen rune
    static Project builtinRace();
    // Fifth example "TicTacToe" (assets/projects/tictactoe): a game in 2D - the camera view "Only the screen", a screen rune
    // with buttons and the mouse pointer, the board as a list variable of the rules
    static Project builtinTicTacToe();
    // Sixth example "Pixelsprung" (assets/projects/pixelsprung + assets/scenes/pixelsprung): a jump and run whose
    // camera draws the world in large pixels (CameraStyle::pixels), with loose crates as physics objects
    static Project builtinPixelJump();
    // Seventh example "Funkstille" (assets/projects/funkstille + assets/scenes/funkstille, tools/funkstille.py):
    // survival in the rain - a village of shapes in a landscape from a seed, infected that roam it, a pistol with a
    // lamp and a magazine the rules count, batteries to find and a radio tower to hold; a picture as the title screen
    static Project builtinFunkstille();
    // The one of this name (kBuiltinProjects), as it comes with the program; nullopt = no example is called so
    static std::optional<Project> builtin(std::string_view name);
    // What a world without a project plays (a server or a test run without one): a flat bare ground and nothing else -
    // no rules, no items, no sides; menu and HUD those of the package "Standard"
    static Project none();
    // A project with nothing in it: one phase, one logic rune "GameMode" without nodes, no building block of the
    // built-in game, no map and no landscape, free movement in first person. What a new project starts from
    static Project empty(std::string_view name);
    // Project of this name: from the user's folder, otherwise the embedded example of this name. One that is missing or
    // cannot be loaded is never replaced by an example: an empty project of that name comes back with Project::problem
    // set (message in note)
    static Project forName(std::string_view name, std::string& note);
    // ... as a world has it for which this was chosen: forName with applySettings. What a server, a game that shows its
    // landscape and the page of a world take
    static Project ofWorld(std::string_view name, const std::vector<MatchSetting>& chosen, std::string& note);
    // Playing in the editor: the project as the editor has it right now, unsaved – forName hands out a copy of it
    // under its name for the time it is set (the game's server runs in the editor's process). nullopt clears it.
    // Thread-safe (the server thread reads it)
    static void setInMemory(std::optional<Project> project);
    // ... its screen runes and translations as they are in this project now, the rest stays: the screen was changed while
    // it is played (Game::reloadScreen), and the next world of the same game shall begin with it
    static void setScreensInMemory(const Project& project);
    // ... likewise values of its templates, changed while it is played
    static void setTemplatesInMemory(std::span<const TemplateChange> changes);
    static std::optional<Project> load(const std::filesystem::path& dir, std::string& error);
    bool save(const std::filesystem::path& dir, std::string& error) const;
    // Everything that gets saved as one text (project.txt, templates, folders, every rune). The editor compares it to
    // notice that something has changed (undo)
    std::string text() const;
    // The templates as text (content of templates.txt) – this is how the server sends them to the clients
    // (net/Content.h)
    std::string templatesText() const;
    // ... as a match has them: also those of the packages, every value written out
    std::string matchTemplatesText() const;
    // What the templates say, for the nodes that read them (LogicGraph::templates)
    static std::shared_ptr<const TemplateTable> templateTableOf(std::span<const AssetTemplate> templates);
    static bool parseTemplates(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error);

    // For the compiler: names of the phases, templates, items and settings
    LogicContext context() const;
    // The items of the project by name with their number (LogicContext::items): its templates of the base type "item",
    // in their order from 1
    std::vector<std::pair<std::string, int>> itemNames() const { return itemNamesOf(templates); }
    static std::vector<std::pair<std::string, int>> itemNamesOf(std::span<const AssetTemplate> templates);
    // ... and as the catalog a match computes with (rules/Equipment.h useItems)
    static std::shared_ptr<const ItemCatalog> itemCatalogOf(std::span<const AssetTemplate> templates);
    static ItemDef itemDefOf(const AssetTemplate& item); // (without its number and place in the pouch)
    // Its factions: templates of the base type "faction", in their order, at most four (rules/Faction.h useFactions)
    // (map: a spawn point named like a faction is its camp)
    static std::shared_ptr<const FactionCatalog> factionCatalogOf(std::span<const AssetTemplate> templates,
                                                                  const class Scene* map = nullptr);
    // Its races: templates of the base type "race" (rules/Race.h useRaces; none: nullptr)
    static std::shared_ptr<const RaceCatalog> raceCatalogOf(std::span<const AssetTemplate> templates);
    // Its figures to choose from: templates of the base type "figure" (rules/SideScroller.h useFigures; none: nullptr)
    static std::shared_ptr<const FigureCatalog> figureCatalogOf(std::span<const AssetTemplate> templates);
    // The template an item is (the editor: a new item like one of the standard items; older projects)
    static AssetTemplate itemTemplate(const ItemDef& item, std::string_view name);
    // The recipes: its templates of the base type "recipe", in their order (the number of a recipe in the network)
    static std::vector<Recipe> recipesOf(std::span<const AssetTemplate> templates);
    // Its plants: templates of the base type "plant", in their order, at most kMaxPlantKinds (world/Plants.h; none:
    // nullptr) - what grows in its worlds (World) and stands on its maps
    static std::shared_ptr<const PlantCatalog> plantCatalogOf(std::span<const AssetTemplate> templates);
    static PlantDef plantDefOf(const AssetTemplate& plant); // (without the number of its item)
    // (which of them grow by themselves in a landscape from the seed says the field "plants" of its template)
    // What lies on the ground of the landscape template of that name (world/Details.h): the details its field "details"
    // names, in that order, each with its number there as a factor on how many. None of that name: nothing
    static std::vector<DetailDef> detailsOf(std::span<const AssetTemplate> templates, std::string_view landscape);
    static DetailDef              detailDefOf(const AssetTemplate& detail);
    // ... and what lives in its air (none of that name: nothing)
    static LandscapeLife          lifeOf(std::span<const AssetTemplate> templates, std::string_view landscape);
    // Gathering spots (rules/Resources.h): one per template, with the same index; GatherDef::gather tells those of the
    // base type "gather"
    static std::vector<GatherDef> gatherDefsOf(std::span<const AssetTemplate> templates);
    // The materials of the project (its templates of the base type "material", in their order): what shapes of a
    // map name by name
    static std::vector<MaterialDef> materialDefsOf(std::span<const AssetTemplate> templates);
    // The ground of the landscape template of that name (none: the standard)
    static GroundDef           groundDefOf(std::span<const AssetTemplate> templates, std::string_view landscape);
    // Enemy kinds: one per template (index = MonsterKind = value of a template pin; a template of another base type
    // gives the values of a template without any)
    std::vector<MonsterDef> monsterDefs() const { return monsterDefsOf(templates); }
    static std::vector<MonsterDef> monsterDefsOf(std::span<const AssetTemplate> templates);
    // Structures (rules/Structure.h): one per template, with the same index; StructureDef::structure tells those of
    // the base type "structure"
    std::vector<StructureDef> structureDefs() const { return structureDefsOf(templates); }
    static std::vector<StructureDef> structureDefsOf(std::span<const AssetTemplate> templates);
    // A list of items with counts as a text property names them: "Holz 4, Stein 3" (the cost of a structure, what a
    // recipe needs; items by their names). At most `most` of them; problem: what is wrong with the text, if something
    static std::vector<Ingredient> parseIngredients(std::string_view text, std::span<const std::pair<std::string, int>> items,
                                                    size_t most, std::string* problem = nullptr);
    // A structure template with the values that fit a built-in look: a wall on an edge of the grid with its box and
    // cost, a bed one lies in and starts at ... (the editor offers them when a template is created)
    static AssetTemplate structurePreset(std::string_view name, StructureLook look);
    // Model files the templates name (each once, in template order)
    static std::vector<std::string> modelFilesOf(std::span<const AssetTemplate> templates);
    // The scenes they name (properties of the kind Scene), each once
    static std::vector<std::string> scenesOf(std::span<const AssetTemplate> templates);
    // Its place in `templates`, -1 = does not exist. "@PACKAGE/NAME" finds the stand-in of the project too
    int templateIndex(std::string_view name) const;
    int meantTemplate(std::string_view name) const; // ... as a person writes it (server API, --setting): also without the mark
};

inline constexpr std::string_view kDefaultProject = "Verteidigung";
inline constexpr std::string_view kSideProject = "Sprunglauf";
inline constexpr std::string_view kRunesProject = "Runen";
inline constexpr std::string_view kRaceProject = "Rennen";
inline constexpr std::string_view kTicTacToeProject = "TicTacToe";
inline constexpr std::string_view kPixelProject = "Pixelsprung";
inline constexpr std::string_view kFunkstilleProject = "Funkstille";
// Names of the built-in examples (they apply as long as no project of the same name lies in the user's folder)
// The project of a world: the one it was created with; none ("": Project::none) for a world of mode 0
inline std::string_view projectOfWorld(const WorldSettings& settings, std::string_view named) {
    return settings.isMatch() ? named : std::string_view();
}
// Runes of the package "Standard" that show the parts of the built-in HUD (node "Show a part of the built-in HUD"):
// all of them, or only what is no HUD of a figure - messages, chat, the list of the players, the death screen, the
// choice of a figure, names and crosshair
inline constexpr std::string_view kStandardHud = "@Standard/Hud", kStandardBasics = "@Standard/Basics";
inline constexpr std::string_view kBuiltinProjects[] = {kDefaultProject, kSideProject, kRunesProject, kRaceProject,
                                                        kTicTacToeProject, kPixelProject, kFunkstilleProject};
constexpr bool isBuiltinProject(std::string_view name) {
    for (std::string_view builtin : kBuiltinProjects)
        if (name == builtin) return true;
    return false;
}

// Folder of the projects: userDataDir()/best3dgame/projects, or the folder the user chose in the project selection of
// the editor (setProjectsDir). The choice lies in userDataDir()/best3dgame/projects-folder.txt, so the game, the server
// and the editor all find the projects in the same place
inline constexpr std::string_view kStandardPackage = "Standard", kNaturePackage = "Natur"; // (built in)
inline constexpr int              kMaxRuneUses = 128;        // runes and scripts one rune is made of at most
std::filesystem::path    projectsDir();
std::filesystem::path    packagesDir(); // the packages the user installed: userDataDir()/best3dgame/packages/NAME
std::filesystem::path    standardProjectsDir();
void                     setProjectsDir(const std::filesystem::path& dir); // empty = the standard folder
std::vector<std::string> listProjects(); // names of the user's projects, the added ones too (alphabetical)
std::filesystem::path    projectDirFor(std::string_view name);
// The picture that stands for a project where it is listed (project selection of the editor, main menu of the game):
// preview.png/.jpg/.jpeg/.bmp in its folder, else the one the editor took of its scene or the game while it was played
// (autoProjectPicture, in the user's data), else the cover a built-in example comes with (assets/projects/FOLDER/cover.jpg, part of the program and
// not of the project: no player downloads it, no copy of the example gets it). projectPicture gives the content of the
// image file (decodeImageFile reads it), empty = it has none
inline constexpr const char* kPictureExtensions[] = {".png", ".jpg", ".jpeg", ".bmp"};
std::filesystem::path    ownProjectPicture(std::string_view name); // empty = none
std::filesystem::path    autoProjectPicture(std::string_view name); // where editor and game write it, there or not
std::vector<uint8_t>     projectPicture(std::string_view name);
// The name of a project as the name of a folder (characters a file system refuses become "_"): for what is kept per
// project elsewhere (test worlds, recovery) - the folder of an added project may be named otherwise than the project
std::string              projectFolderName(std::string_view name);
// Projects that lie outside that folder and stay there (a checkout of its own, another drive): the user adds their
// folders in the project selection of the editor. One path per line in userDataDir()/best3dgame/added-projects.txt, so
// game and server find them too. They go by the name in their project.txt, whatever their folder is called
struct AddedProject {
    std::string           name; // empty = not there right now (a drive that is not connected); it stays in the list
    std::filesystem::path dir;
};
std::vector<AddedProject> addedProjects();
bool                     isAddedProject(std::string_view name);
std::string              projectNameIn(const std::filesystem::path& dir); // by its project.txt; empty = no project there
// A project on the command line (--project): its name, or the path of its folder wherever that lies (a test project of a
// checkout) - then this process finds it there from now on (setOpenProject). Returns the name; a path without a project
// comes back as it is, and is reported as missing like any unknown name
std::string              projectFromArgument(const std::string& nameOrPath);
bool                     addProjectFolder(const std::filesystem::path& dir); // false = the list cannot be written
bool                     removeAddedProject(std::string_view name);          // only from the list, no file is deleted
// The project open in the editor lies in this folder, whatever it is called by now (it may have a new name that is not
// saved yet): goes before everything else in projectDirFor. An empty name = none is open
void                     setOpenProject(std::string_view name, const std::filesystem::path& dir);
// Where a file of a project lies: in its folder "models", "images" or "sounds" - or that of the package its name
// says ("@PACKAGE/FILE")
std::filesystem::path    projectFilePath(std::string_view project, const char* folder, std::string_view file);
// Valid name of a model file: only a file name (no path, but "@PACKAGE/" in front of one of a package) with the
// extension .glb
bool isModelFileName(std::string_view name);
constexpr size_t kMaxModelFileBytes = 6u << 20; // a model larger than this is not sent to the clients
// Valid name of an image file a screen rune draws (folder "images" of the project): only a file name with the
// extension .png, .jpg, .jpeg or .bmp
bool isImageFileName(std::string_view name);
constexpr size_t kMaxImageFileBytes = 2u << 20; // an image larger than this is not sent to the clients
// A sound of the project (folder "sounds", a WAV file: PCM 16/24/32 bit or float, mono or stereo): its name is what
// the node "Play sound" names (without ".wav"; a name of the engine's sounds - "hit", "jump" - replaces that one)
bool isSoundFileName(std::string_view name);
constexpr size_t kMaxSoundFileBytes = 2u << 20;  // a sound larger than this is not sent (about 20 s mono at 48 kHz)
constexpr size_t kMaxSoundBytes = 8u << 20;      // all sounds of a project together (every client downloads them)
std::vector<std::string> projectSoundNames(const Project& project); // the WAV files of its folder "sounds" (sorted)
// An image of the project: one the project brings (a built-in example: Project::images) or a file of its folder
// "images"; empty if there is none. And the names of all of them (sorted)
std::vector<uint8_t>     projectImage(const Project& project, std::string_view name);
// A model (.glb), image or sound (.wav) of the project by its file name: what a built-in example brings, otherwise the
// file of its folder "models", "images" or "sounds" (empty = missing or not such a name). What the server sends of them
std::vector<uint8_t>     projectFile(const Project& project, std::string_view name);
// Many of them, in the order of the names: several threads read, since opening a file is what takes long (a virus scanner looks
// at each one)
std::vector<std::vector<uint8_t>> projectFiles(const Project& project, std::span<const std::string> names);
std::vector<std::string> projectImageNames(const Project& project);
// The normal map of a picture of a map in 2D: "NAME_n.png" beside "NAME.png" (x right, y up, z towards the viewer as
// colours; game/FlatView lights the picture with it). A picture without one is lit as if flat
std::string normalMapOf(std::string_view picture);
// A pixel picture (*.pix) whose pixels are another image file (its line "image FILE", renderer/image/ImageFile.h):
// the name of that file; empty for any other
std::string pixelsImageOf(std::string_view name, std::span<const uint8_t> bytes);
