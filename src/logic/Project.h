#pragma once

#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "logic/LogicGraph.h"
#include "logic/LogicProgram.h"
#include "rules/Defense.h"
#include "rules/SideScroller.h"

// Project: what is developed in the editor without C++ – templates (assets with properties) and a game mode made of
// phases, variables and rules (visual logic, LogicGraph.h). Shared code: editor, game and server read the same files.
//
// Folder per project (userDataDir()/best3dgame/projects/NAME):
//   project.txt             name of the project, map ("map NAME": scene from the editor, scene/Scene.h), play style
//                           ("play side" + "rule NAME VALUE": jump-and-run in side view, rules/SideScroller.h)
//   templates.txt           templates: "template NAME BASETYPE", below it per property "property KEY VALUE"
//   models/FILE.glb         custom models of the templates (property "model", from Blender as glTF binary)
//   mode.txt                game mode: phases ("phase NAME KIND"), variables, nodes and links
//   runes/FOLDER/NAME.rune  runes: further graphs (Rune), the folders as directories (also empty ones)
//
// The example project "Verteidigung" (assets/projects/verteidigung) is embedded into the program: the game mode that
// used to be hard-coded in C++ (docs/CONCEPT.md) as a graph. If a project of the same name lies in the user's folder,
// that one applies (that is how you edit the example: the editor saves its copy there).
//
// Status: a project has exactly one game mode; it builds on the building blocks of the defense (nexus, beds, enemies
// with pathfinding, building, gathering). More building blocks and base types come as nodes or templates.
// --- Templates ---
// A property the base type knows (the engine uses it); every template can have custom properties in addition – only the
// logic reads those (node "Eigenschaft der Vorlage")
// Color: color 0xRRGGBB (file: "#RRGGBB", editor: color field); Model: name of a model file in the project's "models"
// folder (text instead of a number, TemplateProperty::text)
enum class PropertyKind : uint8_t { Number, Color, Model };
struct PropertyDef {
    const char*  key;      // in the file, e.g. "health"
    const char*  name;     // displayed
    double       value;    // default
    double       min, max;
    const char*  unit;     // for display, e.g. "m"
    const char*  help;
    PropertyKind kind = PropertyKind::Number;
    bool         look = false; // belongs to the look (the editor shows these next to the preview)
};
struct BaseTypeDef {
    const char*              key;  // in the file
    const char*              name; // displayed
    std::vector<PropertyDef> properties;
};
std::span<const BaseTypeDef> baseTypes();
const BaseTypeDef*           findBaseType(std::string_view key);

struct TemplateProperty {
    std::string name; // PropertyDef::key for those of the base type, otherwise as typed
    double      value = 0;
    std::string text; // only properties with text (PropertyKind::Model)
};
struct AssetTemplate {
    std::string                   name;
    std::string                   base = "enemy"; // BaseTypeDef::key
    std::vector<TemplateProperty> properties;      // those of the base type (all) and custom ones

    // Key of a property: that of the base type if it is named by its displayed name, otherwise unchanged
    std::string_view        keyOf(std::string_view property) const;
    const TemplateProperty* find(std::string_view property) const;
    double value(std::string_view property, double fallback = 0) const;
    void   set(std::string_view property, double value); // creates it if new
    std::string text(std::string_view property) const;   // text of a property (empty if it does not exist)
    void   setText(std::string_view property, std::string_view text);
    void   fillDefaults();                               // add missing properties of the base type
};

// --- Game mode ---
// Phase of a match. The kind determines what the engine allows in it and how the HUD shows it (DefensePhase: setup = no
// time pressure, nexus can be moved; prepare; attack = no tearing down; won/lost = match over)
struct ModePhase {
    std::string  name;
    DefensePhase kind = DefensePhase::Setup;
};
const char* phaseKindKey(DefensePhase kind);  // in the file: setup, prepare, attack, won, lost
const char* phaseKindName(DefensePhase kind); // displayed

struct GameMode {
    std::string            name = "Game mode";
    std::vector<ModePhase> phases;
    LogicGraph             graph;
};

// Rune: a graph of visual logic of its own beside the game mode – the same nodes, its own variables. A scene names one
// as its rune (Scene::rune, like the level blueprint of Unreal): when the scene is the map of a match, the server runs
// it next to the game mode and reports every event to both. Runes lie in folders (the asset browser of the editor shows
// them like files). File: projects/NAME/runes/FOLDER/NAME.rune – the lines of the graph as in mode.txt
struct Rune {
    std::string path;  // "folder/subfolder/name" ('/' between the parts; without folder only the name)
    LogicGraph  graph;
    std::string name() const;   // last part of the path
    std::string folder() const; // path without the name (empty = top level)
};
// Valid name of a rune or folder: not empty, no '/', '\\', ':', '*', '?', '"', '<', '>', '|', not "." or ".."
bool isRuneName(std::string_view name);
// Folder and name to a path ("a/b" + "c" -> "a/b/c")
std::string runePath(std::string_view folder, std::string_view name);

struct Project {
    std::string                name = "Project";
    // Map of the match: name of a scene (scenesDir()/NAME). Empty = the valley from seed and world settings
    std::string                map;
    // Play style: how the figures move and how the camera looks (default: free in 3D, first-person view; side view:
    // jump-and-run). Goes to the clients with the content (net/Content.h)
    PlayRules                  play;
    std::vector<AssetTemplate> templates;
    GameMode                   mode;
    std::vector<Rune>          runes;       // sorted by path
    std::vector<std::string>   runeFolders; // all folders (also empty ones), paths as Rune::path, sorted

    Rune*       findRune(std::string_view path);
    const Rune* findRune(std::string_view path) const;
    void        sortRunes();
    // Compiled program of a rune; texts: those of the game mode (LogicProgram::texts), so both use the same numbers
    LogicProgram compileRune(const Rune& rune, std::vector<LogicError>& errors, std::vector<std::string> texts = {}) const {
        return compileLogic(rune.graph, context(), errors, std::move(texts));
    }

    // The embedded example projects: "Verteidigung" and "Sprunglauf" (jump-and-run in side view with its own map,
    // assets/projects/sprunglauf + assets/scenes/sprunglauf)
    static Project builtinDefense();
    static Project builtinSideScroller();
    // Project of this name: from the user's folder, otherwise the embedded example of this name or "Verteidigung"
    // (message in note)
    static Project forName(std::string_view name, std::string& note);
    static std::optional<Project> load(const std::filesystem::path& dir, std::string& error);
    bool save(const std::filesystem::path& dir, std::string& error) const;
    // The templates as text (content of templates.txt) – this is how the server sends them to the clients
    // (net/Content.h)
    std::string templatesText() const;
    static bool parseTemplates(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error);

    // For the compiler: names of the phases, templates and items
    LogicContext context() const;
    // Compiled program of the game mode
    LogicProgram compile(std::vector<LogicError>& errors) const { return compileLogic(mode.graph, context(), errors); }
    // Enemy kinds: one per template of base type "enemy" (index = MonsterKind = value of a template pin)
    std::vector<MonsterDef> monsterDefs() const { return monsterDefsOf(templates); }
    static std::vector<MonsterDef> monsterDefsOf(std::span<const AssetTemplate> templates);
    // Model files the templates name (each once, in template order)
    static std::vector<std::string> modelFilesOf(std::span<const AssetTemplate> templates);
    int templateIndex(std::string_view name) const; // -1 = does not exist
};

inline constexpr std::string_view kDefaultProject = "Verteidigung";
inline constexpr std::string_view kSideProject = "Sprunglauf";

std::filesystem::path    projectsDir(); // userDataDir()/best3dgame/projekte
std::vector<std::string> listProjects(); // names of the user's projects (alphabetical)
std::filesystem::path    projectDirFor(std::string_view name);
// Valid name of a model file: only a file name (no path) with the extension .glb
bool isModelFileName(std::string_view name);
constexpr size_t kMaxModelFileBytes = 6u << 20; // a model larger than this is not sent to the clients
