#include "logic/Project.h"
#include "logic/FinishedGame.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstring>
#include <mutex>
#include <map>
#include <optional>
#include <format>
#include <fstream>
#include <functional>
#include <sstream>
#include <thread>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/Script.h"
#include "rules/Equipment.h"
#include "scene/Scene.h"

namespace fs = std::filesystem;

namespace {
// The example project (assets/projects/verteidigung), embedded by CMake as a string of its bytes (cmake/EmbedText.cmake)
const unsigned char kBuiltinProject[] = {
#include "project.txt.inc"
};
const unsigned char kBuiltinTemplates[] = {
#include "templates.txt.inc"
};
const unsigned char kBuiltinRune[] = { // runes/GameMode.rune: the rules of the game mode
#include "gamemode.rune.inc"
};
const unsigned char kBuiltinCamera[] = { // runes/ShakeCamera.rune: first person, shakes on the signal "shake"
#include "shakecamera.rune.inc"
};
const unsigned char kBuiltinCharacter[] = { // runes/Verteidiger.rune: the standard character plus the key of the vote
#include "verteidiger.rune.inc"
};
const unsigned char kBuiltinHud[] = { // runes/Hud.rune: round, phase, clock, vote and what it defends at the top of the picture
#include "verteidigung-hud.rune.inc"
};
// Second example (assets/projects/sprunglauf): jump-and-run in side view
const unsigned char kSideProjectText[] = {
#include "sprunglauf-project.txt.inc"
};
const unsigned char kSideTemplates[] = {
#include "sprunglauf-templates.txt.inc"
};
const unsigned char kSideRune[] = {
#include "sprunglauf-gamemode.rune.inc"
};
const unsigned char kSideCharacter[] = { // runes/Character.rune: jump and run, the figure chosen by the player
#include "sprunglauf-character.rune.inc"
};
const unsigned char kSideCamera[] = { // runes/SideCamera.rune: from the side
#include "sprunglauf-sidecamera.rune.inc"
};
const unsigned char kSideHud[] = { // runes/Hud.rune: the built-in HUD, and it uses the rune "Menu"
#include "sprunglauf-hud.rune.inc"
};
// The menus of the examples: each a screen rune "Menu" their screen rune uses (tools/menu_rules.py)
const unsigned char kDefenseMenu[] = {
#include "verteidigung-menu.rune.inc"
};
const unsigned char kDefenseGerman[] = { // lang/de.txt: the texts of its screen runes that are its own, in German
#include "verteidigung-lang-de.txt.inc"
};
const unsigned char kSideMenu[] = {
#include "sprunglauf-menu.rune.inc"
};
const unsigned char kRunesMenu[] = {
#include "runen-menu.rune.inc"
};
const unsigned char kRaceMenu[] = {
#include "rennen-menu.rune.inc"
};
const unsigned char kTicTacToeMenu[] = {
#include "tictactoe-menu.rune.inc"
};
// The package "Standard" (assets/packages/standard): the menu for a project that draws none and the screen of free
// play, with their German texts
const unsigned char kStandardMenu[] = {
#include "standard-menu.rune.inc"
};
const unsigned char kStandardHudRune[] = { // the parts of the built-in HUD: all of them / what is no HUD of a figure
#include "standard-hud.rune.inc"
};
const unsigned char kStandardBasicsRune[] = {
#include "standard-basics.rune.inc"
};
const unsigned char kStandardFigureChoice[] = { // the choice of a figure (Basics uses it)
#include "standard-figurechoice.rune.inc"
};
const unsigned char kStandardLines[] = { // the messages, the chat and the list of the players (Basics uses it)
#include "standard-lines.rune.inc"
};
const unsigned char kStandardDefeat[] = { // the death screen (Basics uses it)
#include "standard-defeat.rune.inc"
};
const unsigned char kStandardMarks[] = { // health bars and resting in a match in 3D (Hud uses it)
#include "standard-marks.rune.inc"
};
const unsigned char kStandardActions[] = { // the action bar of a match (Hud uses it)
#include "standard-actions.rune.inc"
};
const unsigned char kStandardVitals[] = { // health, stamina and the quick bar (Hud runs it)
#include "standard-vitals.rune.inc"
};
const unsigned char kStandardPouch[] = { // the pouch of resources (Hud runs it)
#include "standard-pouch.rune.inc"
};
const unsigned char kStandardAim[] = { // the cross in the middle (Basics uses it)
#include "standard-aim.rune.inc"
};
const unsigned char kStandardBuild[] = { // the panel of the build mode (Basics uses it)
#include "standard-build.rune.inc"
};
const unsigned char kStandardKeys[] = { // the page of the key bindings (a menu runs it)
#include "standard-keys.rune.inc"
};
const unsigned char kStandardCraft[] = { // the recipes in the character view (Basics uses it)
#include "standard-craft.rune.inc"
};
const unsigned char kStandardEntry[] = { // building blocks: a button of a menu, rows of settings, the connection
#include "standard-entry.rune.inc"
};
const unsigned char kStandardDisplay[] = {
#include "standard-displayoptions.rune.inc"
};
const unsigned char kStandardGraphics[] = {
#include "standard-graphicsoptions.rune.inc"
};
const unsigned char kStandardConnection[] = {
#include "standard-connection.rune.inc"
};
const unsigned char kStandardGerman[] = {
#include "standard-lang-de.txt.inc"
};
// Third example (assets/projects/runen): objects with runes, behavior, a character with a graph, a HUD
const unsigned char kRunesProject_[] = {
#include "runen-project.txt.inc"
};
const unsigned char kRunesTemplates[] = {
#include "runen-templates.txt.inc"
};
const unsigned char kRunesGameMode[] = {
#include "runen-gamemode.rune.inc"
};
const unsigned char kRunesHero[] = {
#include "runen-hero.rune.inc"
};
const unsigned char kRunesChaseCamera[] = {
#include "runen-chasecamera.rune.inc"
};
const unsigned char kRunesEyes[] = {
#include "runen-eyes.rune.inc"
};
const unsigned char kRunesOrbit[] = {
#include "runen-orbit.rune.inc"
};
const unsigned char kRunesTopDown[] = {
#include "runen-topdown.rune.inc"
};
const unsigned char kRunesHud[] = {
#include "runen-hud.rune.inc"
};
const unsigned char kRunesArcher[] = {
#include "runen-archer.rune.inc"
};
const unsigned char kRunesDoor[] = {
#include "runen-door.rune.inc"
};
const unsigned char kRunesLift[] = {
#include "runen-lift.rune.inc"
};
const unsigned char kRunesTrap[] = {
#include "runen-trap.rune.inc"
};
const unsigned char kRunesSundial[] = {
#include "runen-sundial.rune.inc"
};
// Fourth example (assets/projects/rennen): an arcade race – a character that drives (movement Drive), laps by volumes
const unsigned char kRaceProject_[] = {
#include "rennen-project.txt.inc"
};
const unsigned char kRaceTemplates[] = {
#include "rennen-templates.txt.inc"
};
const unsigned char kRaceGameMode[] = {
#include "rennen-gamemode.rune.inc"
};
const unsigned char kRaceCar[] = {
#include "rennen-auto.rune.inc"
};
const unsigned char kRaceCamera[] = {
#include "rennen-verfolger.rune.inc"
};
const unsigned char kRaceHud[] = {
#include "rennen-hud.rune.inc"
};
// Fifth example (assets/projects/tictactoe): a game in 2D - a camera without a world, a HUD of buttons, a list as the
// board
const unsigned char kTicTacToeProject_[] = {
#include "tictactoe-project.txt.inc"
};
const unsigned char kTicTacToeTemplates[] = {
#include "tictactoe-templates.txt.inc"
};
const unsigned char kTicTacToeGameMode[] = {
#include "tictactoe-gamemode.rune.inc"
};
const unsigned char kTicTacToeScreen[] = {
#include "tictactoe-screen.rune.inc"
};
const unsigned char kTicTacToeCamera[] = {
#include "tictactoe-brett.rune.inc"
};
// Sixth example (assets/projects/pixelsprung): a jump and run in pixel look with physics crates
const unsigned char kPixelProject_[] = {
#include "pixelsprung-project.txt.inc"
};
const unsigned char kPixelTemplates[] = {
#include "pixelsprung-templates.txt.inc"
};
const unsigned char kPixelGameMode[] = {
#include "pixelsprung-gamemode.rune.inc"
};
const unsigned char kPixelCharacter[] = {
#include "pixelsprung-character.rune.inc"
};
const unsigned char kPixelCamera[] = { // runes/PixelKamera.rune: from the side, almost flat, 4 x 4 pixels per pixel
#include "pixelsprung-pixelkamera.rune.inc"
};
const unsigned char kPixelHud[] = {
#include "pixelsprung-hud.rune.inc"
};
const unsigned char kPixelMenu[] = {
#include "pixelsprung-menu.rune.inc"
};
struct EmbeddedImage {
    const char*          name;
    const unsigned char* bytes;
    size_t               size; // (with the null EmbedText.cmake appends)
};
#include "pixelsprung-images.inc" // kPixelImages: the files of assets/projects/pixelsprung/images (CMakeLists.txt)
// Seventh example (assets/projects/funkstille, tools/funkstille.py): survival in the rain at a dead radio tower
const unsigned char kWohnhaus[] = {
#include "funkstille-wohnhaus.glb.inc"
};
const unsigned char kFunkstilleProject_[] = {
#include "funkstille-project.txt.inc"
};
const unsigned char kFunkstilleTemplates[] = {
#include "funkstille-templates.txt.inc"
};
const unsigned char kFunkstilleGameMode[] = {
#include "funkstille-gamemode.rune.inc"
};
const unsigned char kFunkstilleCharacter[] = { // runes/Überlebender.rune: on foot, the actions shoot and reload
#include "funkstille-character.rune.inc"
};
const unsigned char kFunkstilleCamera[] = { // runes/Schulter.rune: close behind the right shoulder
#include "funkstille-camera.rune.inc"
};
const unsigned char kFunkstilleHud[] = {
#include "funkstille-hud.rune.inc"
};
const unsigned char kFunkstilleMenu[] = {
#include "funkstille-menu.rune.inc"
};
const unsigned char kFunkstilleAmmo[] = {
#include "funkstille-ammo.rune.inc"
};
const unsigned char kFunkstilleLogbook[] = {
#include "funkstille-logbook.rune.inc"
};
#include "funkstille-images.inc" // kFunkstilleImages: its title picture (CMakeLists.txt)
#include "covers.inc" // kCovers: assets/projects/FOLDER/cover.jpg under the name of the example (tools/cover_pictures.py)
// The package "Natur" (assets/packages/natur, tools/plant_templates.py): plants and landscapes
const unsigned char kNatureTemplates[] = {
#include "natur-templates.txt.inc"
};
constexpr std::string_view kExampleRune = "GameMode"; // path of the rules rune of the examples

fs::path    pathOf(std::string_view utf8) { return fs::path(std::u8string(utf8.begin(), utf8.end())); }
std::string utf8Of(const fs::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

constexpr PhaseKind kPhaseKinds[] = {PhaseKind::Setup, PhaseKind::Prepare, PhaseKind::Attack,
                                        PhaseKind::Won, PhaseKind::Lost};

// Calls fn(words) for each line with content; aborts with the line number in the error if fn returns false
template <typename Fn>
bool forEachLine(std::string_view text, std::string_view file, std::string& error, Fn&& fn) {
    int number = 0;
    for (size_t pos = 0; pos < text.size();) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        const std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        ++number;
        const std::vector<std::string> words = splitLine(line);
        if (words.empty() || words[0].starts_with('#')) continue;
        std::string problem;
        if (!fn(words, problem)) {
            error = std::format("{} line {}: {}", file, number, problem);
            return false;
        }
    }
    return true;
}

// types: gets the types of the project (nullptr: the templates keep theirs, nobody else asks)
bool parseTemplateLines(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error,
                        std::vector<TemplateType>* typesOut = nullptr) {
    std::vector<BaseTypeDef>  open; // the types while their lines are read (they stand in front of the templates)
    std::vector<TemplateType> types;
    if (!forEachLine(text, "templates.txt", error, [&](const std::vector<std::string>& w, std::string& problem) {
            if (w[0] == "type" && w.size() >= 3) {
                if (!types.empty()) return problem = "a type stands in front of the templates", false;
                if (findBaseType(w[1]) || std::ranges::any_of(open, [&](const BaseTypeDef& d) { return d.key == w[1]; }))
                    return problem = std::format("type \"{}\" exists twice", w[1]), false;
                open.push_back({.key = w[1], .name = w[2], .properties = {}, .placed = w.size() > 3 && w[3] == "placed"});
                return true;
            }
            if (w[0] == "field" && w.size() >= 9 && !open.empty() && types.empty()) {
                PropertyDef def{w[1], w[7], 0, 0, 0, w[6], w[8]};
                const auto kind = std::ranges::find_if(kFieldKinds, [&](PropertyKind k) { return w[2] == propertyKindKey(k); });
                if (kind == std::end(kFieldKinds)) return problem = std::format("unknown kind \"{}\"", w[2]), false;
                def.kind = *kind;
                if (!parseNumberText(w[3], def.value) || !parseNumberText(w[4], def.min) || !parseNumberText(w[5], def.max) ||
                    def.max < def.min)
                    return problem = std::format("the numbers of the field \"{}\" do not work", w[1]), false;
                if (std::ranges::any_of(open.back().properties, [&](const PropertyDef& d) { return d.key == def.key; }))
                    return problem = std::format("field \"{}\" exists twice", w[1]), false;
                open.back().properties.push_back(std::move(def));
                return true;
            }
            if (w[0] == "option" && w.size() >= 3 && !open.empty() && types.empty() && !open.back().properties.empty() &&
                (open.back().properties.back().kind == PropertyKind::Choice || open.back().properties.back().kind == PropertyKind::Template)) {
                open.back().properties.back().options.push_back({w[1], w[2]});
                return true;
            }
            if (w[0] == "template" && w.size() >= 3) {
                if (types.empty())
                    for (BaseTypeDef& type : open)
                        for (PropertyDef& def : type.properties)
                            if (def.kind == PropertyKind::Choice) {
                                if (def.options.empty()) def.options.push_back({"standard", "Standard"});
                                def.min = 0, def.max = (double)def.options.size() - 1;
                            }
                if (types.empty())
                    for (BaseTypeDef& type : open) types.push_back(std::make_shared<const BaseTypeDef>(std::move(type)));
                const auto own = std::ranges::find_if(types, [&](const TemplateType& type) { return type->key == w[2]; });
                if (own == types.end() && !findBaseType(w[2])) return problem = std::format("unknown base type \"{}\"", w[2]), false;
                if (std::ranges::any_of(templates, [&](const AssetTemplate& t) { return t.name == w[1]; }))
                    return problem = std::format("template \"{}\" exists twice", w[1]), false;
                templates.push_back({.name = w[1], .base = w[2]});
                if (own != types.end()) templates.back().type = *own;
                return true;
            }
            if (w[0] == "replaces" && w.size() >= 2 && !templates.empty()) {
                templates.back().replaces = w[1];
                return true;
            }
            double value = 0;
            if (w[0] == "property" && w.size() >= 3 && !templates.empty()) {
                if (!templates.back().replaces.empty()) templates.back().given.push_back(w[1]);
                // Properties with text (model): the base type says which they are
                const BaseTypeDef* type = templates.back().def();
                for (const PropertyDef& def : type->properties) {
                    if (w[1] != def.key) continue;
                    if (propertyHasText(def.kind)) {
                        templates.back().setText(w[1], w[2]);
                        return true;
                    }
                    if (w[1] == "spread" && w[2] == "under_trees") { // (its older name)
                        templates.back().set(w[1], (double)GatherSpread::UnderPlants);
                        return true;
                    }
                    if (def.kind == PropertyKind::Choice) // by the key of the option (a number works too)
                        for (size_t option = 0; option < def.options.size(); ++option)
                            if (w[2] == def.options[option].key) {
                                templates.back().set(w[1], (double)option);
                                return true;
                            }
                }
                if (parseNumberText(w[2], value)) {
                    // (its name in older files)
                    templates.back().set(w[1] == "nexus_damage" ? "structure_damage" : w[1], value);
                    return true;
                }
            }
            return problem = "expected: template NAME BASE_TYPE or property NAME VALUE", false;
        }))
        return false;
    for (AssetTemplate& t : templates) t.fillDefaults();
    if (types.empty()) // (no templates at all)
        for (BaseTypeDef& type : open) types.push_back(std::make_shared<const BaseTypeDef>(std::move(type)));
    if (typesOut) *typesOut = std::move(types);
    return true;
}

// "phase NAME KIND" (project.txt, formerly mode.txt)
bool parsePhaseLine(const std::vector<std::string>& w, Project& p, std::string& problem) {
    for (PhaseKind kind : kPhaseKinds)
        if (w[2] == phaseKindKey(kind)) {
            p.mode.phases.push_back({w[1], kind});
            return true;
        }
    problem = std::format("unknown kind \"{}\" of a phase", w[2]);
    return false;
}

bool parseRune(std::string_view text, std::string_view file, Rune& rune, std::string& error) {
    return forEachLine(text, file, error, [&](const std::vector<std::string>& w, std::string& problem) {
        if (w[0] == "rune") { // "rune VERSION KIND": version and kind (without: logic)
            rune.kind = w.size() > 2 && w[2] == "character" ? RuneKind::Character
                        : w.size() > 2 && w[2] == "camera"  ? RuneKind::Camera
                        : w.size() > 2 && (w[2] == "screen" || w[2] == "hud") ? RuneKind::Screen
                                                            : RuneKind::Logic;
            if (rune.kind == RuneKind::Camera) rune.camera.resetFor(CameraView::FirstPerson);
            // (a screen rune of version 1 had the built-in HUD drawn too unless it said "builtin 0")
            if (rune.kind == RuneKind::Screen && w.size() > 1 && w[1] == "1") rune.oldHud = Rune::OldHud::All;
            return true;
        }
        if (rune.kind == RuneKind::Screen && w[0] == "builtin" && w.size() > 1) {
            if (rune.oldHud != Rune::OldHud::None) rune.oldHud = w[1] == "0" ? Rune::OldHud::Basics : Rune::OldHud::All;
            return true;
        }
        // The values of the kind, otherwise a line of the rune's graph
        if (rune.kind == RuneKind::Character) {
            for (const char* key : {"movement", "figure", "picture", "choose", "no", "rule", "vital", "action", "speed", "jump",
                                    "stamina", "light", "bot"})
                if (w[0] == key) return parseCharacterLine(w, rune.character) || true;
        }
        if (rune.kind == RuneKind::Camera) {
            for (const char* key : {"view", "distance", "height", "lead", "shoulder", "fov", "pixels", "names", "health"})
                if (w[0] == key) return parseCameraLine(w, rune.camera) || true;
        }
        if (rune.kind == RuneKind::Screen && w[0] == "pointer") return parseScreenLine(w, rune.screen) || true;
        if (w[0] == "use" && w.size() > 1) { // "use PATH": the graph of that rune belongs to this one
            if (std::ranges::find(rune.uses, w[1]) == rune.uses.end()) rune.uses.push_back(w[1]);
            return true;
        }
        return rune.graph.parseLine(w, problem);
    });
}

constexpr std::string_view kRuneFile = ".rune", kScriptFile = ".luau";

// A rune or a script from its file (relative to the folder "runes": path and extension)
bool isRuneFile(const fs::path& file) { return file.extension() == kRuneFile || file.extension() == kScriptFile; }
bool readRuneFile(std::string_view relative, std::string text, std::vector<Rune>& runes, std::string& error) {
    const bool script = relative.ends_with(kScriptFile);
    Rune rune;
    rune.path = relative.substr(0, relative.size() - 5); // without ".rune" or ".luau"
    if (std::ranges::any_of(runes, [&](const Rune& r) { return r.path == rune.path; })) {
        error = std::format("\"{}\" is a rune and a script at once: rename or delete one of the files", rune.path);
        return false;
    }
    if (script) {
        rune.script = text.empty() ? "\n" : std::move(text); // (an empty file is a script too)
        rune.readHead();
    }
    else if (!parseRune(text, relative, rune, error)) return false;
    runes.push_back(std::move(rune));
    return true;
}

// The three settings the engine itself used to bring for every world, for an older project whose runes still ask for
// them (LogicNodes.h oldSettingNode: its nodes became "Setting of the world" with these names) – with the options of
// then, so a world created then keeps what was chosen for it (Server::resolveSettings)
void addOldSettings(Project& p) {
    struct Old {
        const char *name, *options;
        double standard;
    };
    static constexpr Old kOld[] = {{"Rounds", "5 rounds = 5, 10 rounds = 10, 15 rounds = 15, 20 rounds = 20", 10},
                                   {"Difficulty", "Easy = 0.75, Normal = 1, Hard = 1.3, Very hard = 1.6", 1},
                                   {"Preparation time", "2 min = 120, 3 min = 180, 4 min = 240, 5 min = 300", 180}};
    for (const Old& old : kOld) {
        if (p.findSetting(old.name) || p.settings.size() >= kMaxProjectSettings) continue;
        const bool asked = std::ranges::any_of(p.runes, [&](const Rune& rune) {
            return std::ranges::any_of(rune.graph.nodes, [&](const LogicNode& node) {
                return node.type == "match.setting" && !node.values.empty() && node.values[0].text == old.name;
            });
        });
        if (!asked) continue;
        ProjectSetting setting{.name = old.name};
        std::string problem;
        setting.setOptions(old.options, problem);
        setting.standard = std::max(0, setting.optionOf(old.standard));
        p.settings.push_back(std::move(setting));
    }
}

// legacyGraph: the graph of an older mode.txt (empty if there was none) – the caller makes it a rune
// legacyPlay: the play style of an older project.txt ("play side", "rule KEY VALUE") – the caller makes it runes
bool parseProject(std::string_view projectText, std::string_view templatesText, std::string_view modeText, Project& p,
                  LogicGraph& legacyGraph, PlayRules& legacyPlay, std::string& error) {
    std::vector<std::pair<std::string, std::string>> templateFolders; // name of a template, its folder
    bool featuresNamed = false, oldBeds = false, oldBuilding = false, oldFactions = false;
    bool areaNamed = false;
    if (!forEachLine(projectText, "project.txt", error, [&](const std::vector<std::string>& w, std::string& problem) {
            if (w[0] == "name" && w.size() > 1) p.name = w[1];
            else if (w[0] == "map" && w.size() > 1) p.map = w[1];
            else if (w[0] == "mode" && w.size() > 1) p.mode.name = w[1];
            else if (w[0] == "phase" && w.size() >= 3) return parsePhaseLine(w, p, problem);
            else if (w[0] == "setting" && w.size() >= 4) { // setting NAME STANDARD OPTIONS [sets "TEMPLATE.field"]
                ProjectSetting setting{.name = w[1]};
                double standard = 0;
                if (!isSettingName(w[1]) || p.findSetting(w[1])) return problem = std::format("setting \"{}\": name twice or not valid", w[1]), false;
                if (p.settings.size() >= kMaxProjectSettings) return problem = "too many settings", false;
                if (!setting.setOptions(w[3], problem)) return false;
                if (parseNumberText(w[2], standard)) setting.standard = std::max(0, setting.optionOf(standard));
                if (w.size() > 5 && w[4] == "sets") setting.sets = w[5];
                p.settings.push_back(std::move(setting));
            }
            else if (w[0] == "area" && w.size() > 1) { // area METRES | SETTING
                double meters = 0;
                areaNamed = true;
                if (parseNumberText(w[1], meters)) p.areaMeters = (int)meters;
                else p.areaSetting = w[1];
            }
            else if (w[0] == "landscape" && w.size() > 1) p.landscape = w[1] == "none" ? std::string() : w[1];
            else if (w[0] == "sides" && w.size() > 1) oldFactions = w[1] == "factions"; // (older: see below)
            else if (w[0] == "content" && w.size() > 1) p.sendContent = w[1] != "installed"; // (else: send)
            else if (w[0] == "online" && w.size() > 1) { // online PLUGIN [NUMBER]
                p.onlinePlugin = w[1];
                p.onlineApp = w.size() > 2 ? w[2] : std::string();
            }
            else if (w[0] == "game" && w.size() > 2) { // game title | icon | version | author | without TEXT
                if (w[1] == "title") p.game.title = w[2];
                else if (w[1] == "icon") p.game.icon = w[2];
                else if (w[1] == "version") p.game.version = w[2];
                else if (w[1] == "author") p.game.author = w[2];
                else if (w[1] == "without") p.game.without.push_back(w[2]);
            }
            else if (w[0] == "play" && w.size() > 1) { // play map | title [PAGE] | save NAME
                double page = 0;
                p.playStart = w[1] == "title" ? Project::PlayStart::Title : w[1] == "save" ? Project::PlayStart::Save : Project::PlayStart::Map;
                if (p.playStart == Project::PlayStart::Title && w.size() > 2 && parseNumberText(w[2], page))
                    p.playPage = (int)std::clamp(page, 0.0, 99.0);
                if (p.playStart == Project::PlayStart::Save) p.playSave = w.size() > 2 ? w[2] : std::string();
            }
            else if (w[0] == "opponents" && w.size() > 1) {
                double count = 0;
                if (parseNumberText(w[1], count)) p.opponents = (int)std::clamp(count, 0.0, (double)Project::kMaxOpponents);
            }
            else if (w[0] == "spawn" && w.size() > 1) p.spawnFar = w[1] == "far"; // (else: random)
            else if (w[0] == "rune" && w.size() > 1) p.projectRunes.push_back(w[1]);
            else if (w[0] == "key") {
                if (CommandStyle command; parseCommandLine(w, command)) p.commands.push_back(std::move(command));
            }
            else if (w[0] == "text") {
                if (ProjectText text; parseProjectTextLine(w, text)) p.texts.push_back(std::move(text));
            }
            else if (w[0] == "use" && w.size() > 1) p.packages.push_back(w[1]); // a project whose runes this one uses
            else if (w[0] == "character" && w.size() > 1) p.characterRune = w[1];
            else if (w[0] == "camera" && w.size() > 1) p.cameraRune = w[1];
            else if ((w[0] == "screen" || w[0] == "hud") && w.size() > 1) p.screenRune = w[1]; // ("hud": its older name)
            else if (w[0] == "features") {
                // (older projects named here what their matches took from inside the engine; all of it is templates
                // now, and the line stays empty)
                featuresNamed = true;
                for (const std::string& key : std::span(w).subspan(1)) {
                    oldBeds |= key == "beds";
                    oldBuilding |= key == "building";
                }
            }
            else if (w[0] == "assets") p.assetsListed = true;
            else if (w[0] == "asset" && w.size() > 2) p.assets.push_back({w[1], w[2], w.size() > 3 ? w[3] : std::string()});
            else if (w[0] == "scene-folder" && w.size() > 2) p.sceneFolders.push_back({w[1], w[2]});
            else if (w[0] == "template-folder" && w.size() > 2) templateFolders.push_back({w[1], w[2]});
            else parsePlayRulesLine(w, legacyPlay);
            return true; // skip unknown things (newer version)
        }))
        return false;
    if (!parseTemplateLines(templatesText, p.templates, error, &p.types)) return false;
    for (const AssetTemplate& t : p.templates)
        if (t.ofPackage()) // (it would be lost at the next save)
            return error = std::format("templates.txt: \"{}\" - a name beginning with @ is one of a package", t.name), false;
    // ("landscape valley": its older word, when the engine had one landscape - the first template of the project)
    if (p.landscape == "valley" && !p.findLandscape("valley"))
        for (const AssetTemplate& t : p.templates)
            if (t.base == "landscape") {
                p.landscape = t.name;
                break;
            }
    // An older project: the size of the area was a setting of the engine for every world. One that plays in a
    // landscape gets it as a setting of its own (a map says how large it is)
    if (!areaNamed && p.map.empty() && !p.findSetting("Area") && p.settings.size() < kMaxProjectSettings) {
        ProjectSetting setting{.name = "Area"};
        std::string problem;
        setting.setOptions("Small = 150, Medium = 250, Large = 400, Huge = 600", problem);
        setting.standard = 1;
        p.settings.push_back(std::move(setting));
        p.areaSetting = "Area";
    }
    // An older project whose matches had the beds and the building of the engine: those are templates now – it gets
    // the structures the engine used to bring (with their English names). (Its items, gathering spots and recipes
    // came from the free play that was once built in; it has none now)
    if (!featuresNamed) oldBeds = oldBuilding = true;
    auto missing = [&](std::string_view name) {
        return std::ranges::none_of(p.templates, [&](const AssetTemplate& t) { return t.name == name; });
    };
    const bool builds = std::ranges::any_of(p.templates, [](const AssetTemplate& t) {
        return t.base == "structure" && t.value("placeable") != 0;
    });
    if (oldBuilding && !builds)
        for (const auto& [name, look] : std::initializer_list<std::pair<const char*, StructureLook>>{
                 {"Wooden floor", StructureLook::Floor}, {"Wooden wall", StructureLook::WoodWall},
                 {"Stone wall", StructureLook::StoneWall}, {"Door", StructureLook::Door},
                 {"Palisade", StructureLook::Palisade}, {"Workbench", StructureLook::Workbench}})
            if (missing(name)) p.templates.push_back(Project::structurePreset(name, look));
    if (oldBeds && !builds && missing("Bed")) p.templates.push_back(Project::structurePreset("Bed", StructureLook::Bed));
    // An older project with "sides factions": the engine had three factions with camps around the middle - they
    // become its templates (with their English names, colors and directions)
    if (oldFactions && !p.hasFactions())
        for (const auto& [name, color, degrees, where] : std::initializer_list<std::tuple<const char*, int, int, const char*>>{
                 {"Grove League", 0x4E8A46, 0, "Camp in the north"},
                 {"Iron Watch", 0x4F6F9A, 120, "Camp in the southeast"},
                 {"Ember Clan", 0xB5532E, 240, "Camp in the southwest"}}) {
            AssetTemplate t{.name = name, .base = "faction"};
            t.fillDefaults();
            t.set("color", color);
            t.set("direction", degrees);
            t.setText("description", where);
            p.templates.push_back(std::move(t));
        }
    for (const auto& [name, folder] : templateFolders)
        for (AssetTemplate& t : p.templates)
            if (t.name == name) t.folder = folder;
    return forEachLine(modeText, "mode.txt", error, [&](const std::vector<std::string>& w, std::string& problem) {
        if (w[0] == "name" && w.size() > 1) {
            p.mode.name = w[1];
            return true;
        }
        if (w[0] == "phase" && w.size() >= 3) return parsePhaseLine(w, p, problem);
        return legacyGraph.parseLine(w, problem);
    });
}

// An older project with "play side": its rules become the character rune "Character" and the camera rune "SideCamera"
void migratePlayStyle(Project& p, const PlayRules& legacyPlay) {
    if (!legacyPlay.sideView || !p.characterRune.empty()) return;
    auto freePath = [&](std::string base) {
        std::string path = base;
        for (int n = 2; p.findRune(path); ++n) path = std::format("{} {}", base, n);
        return path;
    };
    Rune character{.path = freePath("Character"), .kind = RuneKind::Character};
    character.character.movement = Movement::Side;
    character.character.figure = kFigureChoice;
    character.character.side = legacyPlay.side;
    p.characterRune = character.path;
    p.runes.push_back(std::move(character));
    Rune camera{.path = freePath("SideCamera"), .kind = RuneKind::Camera};
    camera.camera.resetFor(CameraView::Side);
    p.cameraRune = camera.path;
    p.runes.push_back(std::move(camera));
}

} // namespace
static Project::Language parseProjectLanguage(std::string_view code, std::string_view text); // (further below)
namespace {

// An example: project.txt, templates.txt, its runes (file name and text) and its language files (code and text)
Project parseExample(std::string_view projectText, std::string_view templatesText,
                     std::initializer_list<std::pair<std::string_view, std::string_view>> runeFiles, std::string_view name,
                     std::initializer_list<std::pair<std::string_view, std::string_view>> languageFiles = {}) {
    Project p;
    std::string error;
    LogicGraph none;
    PlayRules play;
    if (!parseProject(projectText, templatesText, {}, p, none, play, error))
        fatal("The built-in project {} is broken: {}", name, error);
    for (const auto& [path, text] : runeFiles) {
        if (path.ends_with(kScriptFile)) { // (a script says so by its extension)
            if (!readRuneFile(path, std::string(text), p.runes, error)) fatal("The built-in project {} is broken: {}", name, error);
            continue;
        }
        Rune rune{.path = std::string(path)};
        if (!parseRune(text, path, rune, error)) fatal("The built-in project {} is broken: {}", name, error);
        p.runes.push_back(std::move(rune));
    }
    migratePlayStyle(p, play);
    for (const auto& [code, text] : languageFiles) p.languages.push_back(parseProjectLanguage(code, text));
    p.sortRunes();
    p.finishRunes();
    p.loadPackages(); // (after its own languages: those come first)
    return p;
}

std::string readFile(const fs::path& path, bool& ok) {
    std::ifstream in(path, std::ios::binary);
    ok = (bool)in;
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

bool writeAtomic(const fs::path& path, const std::string& text, std::string& error) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        out << text;
        if (!out) {
            error = std::format("Cannot write {}", utf8Of(tmp));
            return false;
        }
    }
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) error = std::format("Cannot replace {}: {}", utf8Of(path), ec.message());
    return !ec;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Templates
// ---------------------------------------------------------------------------------------------------------------------
namespace {
// The looks of items as the options of the property "look"
std::vector<PropertyOption> itemLookOptions() {
    std::vector<PropertyOption> options;
    for (const ItemLook& look : itemLooks()) options.push_back({look.key, look.name});
    return options;
}

// The values of a plant (world/Plants.h PlantDef; the standards are those of a plain broadleaf tree). In groups, and
// what only one way of growing reads is only shown with that one
std::vector<PropertyDef> plantProperties() {
    std::vector<PropertyDef> list;
    std::string section, when;
    const PlantDef d;
    auto add = [&](PropertyDef def) {
        def.section = std::exchange(section, std::string());
        def.when = when;
        list.push_back(std::move(def));
    };
    auto number = [&](const char* key, const char* name, double value, double min, double max, const char* unit, const char* help) {
        // (a float as it is meant: 0.32, not 0.319999992)
        add({key, name, std::round(value * 10000) / 10000, min, max, unit, help});
    };
    auto flag = [&](const char* key, const char* name, bool value, const char* help) {
        add({key, name, value ? 1.0 : 0.0, 0, 1, "", help, PropertyKind::Flag});
    };
    auto color = [&](const char* key, const char* name, uint32_t value, const char* help) {
        add({key, name, (double)value, 0, 0xFFFFFF, "", help, PropertyKind::Color, true});
    };
    constexpr const char* kForking = "growth=forking";
    constexpr const char* kTiers = "growth=tiers";

    add({"growth", trKey("Way of growing"), 0, 0, 1, "",
         trKey("Forking: a crown of branches that fork into thinner ones. Tiers: a straight trunk up to the tip with rings of "
               "branches around it, like a conifer"),
         PropertyKind::Choice, false, {{"forking", trKey("Forking")}, {"tiers", trKey("Tiers")}}});
    number("shapes", trKey("Different shapes"), d.shapes, 1, kMaxPlantShapes, "",
           trKey("So many models are grown from these values; which one a plant has is fixed per plant"));
    number("shape_seed", trKey("Shape number"), d.shapeSeed, 0, 9999, "", trKey("Another number grows other shapes from the same values"));

    section = trKey("Trunk");
    number("trunk_min", trKey("Length from"), 4, 0.1, 30, "m",
           trKey("At size 1. With tiers the trunk reaches up to the tip: the height of the plant"));
    number("trunk_max", trKey("Length to"), 5, 0.1, 30, "m", trKey("At size 1: the longest of its shapes"));
    number("trunk_radius", trKey("Radius"), d.trunkRadius, 0.03, 2, "m", trKey("At the foot, at size 1. What players and vehicles bump into"));
    number("trunk_tip", trKey("Radius at the end"), d.trunkTip, 0, 1, "", trKey("Share of the radius at the foot: 0 = it runs out to a point"));
    number("lean", trKey("Lean"), d.lean, 0, 30, "°", trKey("It leans by at most this much, to any side"));
    number("crooked", trKey("Crooked"), d.crooked, 0, 0.6, "", trKey("0 = straight as a pole"));
    number("roots", trKey("Wider at the foot"), d.roots, 0, 2, "", trKey("How much the foot widens into roots; 0 = it goes straight into the ground"));
    flag("round_tips", trKey("Round ends"), d.roundTips, trKey("Trunk and branches end round instead of in a point: a fleshy plant"));
    number("stems", trKey("Stems"), d.stems, 1, 8, "",
           trKey("So many come out of the ground: a bush, a clump. The plant still is one: the stem in the middle is what one bumps "
                 "into and what is felled"));
    number("stem_spread", trKey("Stems lean out"), d.stemSpread, 0, 80, "°", trKey("With several stems: all but the one in the middle, by up to this much"));
    flag("blocks", trKey("In the way"), d.blocks, trKey("One bumps into its trunk. Off: one walks and drives through it, like through a bush"));

    section = trKey("Crown");
    number("crown_start", trKey("Starts at"), d.crownStart, 0.02, 0.95, "", trKey("Share of the trunk below the first branches"));
    when = kTiers;
    number("crown_spread", trKey("Varies by"), d.crownSpread, 0, 0.5, "", trKey("The first branches start by up to this share higher"));
    number("tier_spacing", trKey("Distance of the tiers"), d.tierSpacing, 0.15, 5, "m", trKey("From one ring of branches to the next"));
    flag("even_tiers", trKey("Even rings"), d.evenTiers,
         trKey("The branches of a ring stand evenly around the trunk; otherwise they are scattered"));
    when.clear();
    number("branches", trKey("Branches"), d.branches, 0, 16, "",
           trKey("Out of the trunk; with tiers: in every ring. 0 = none, the leaves sit at the end of the trunk"));
    number("branch_angle", trKey("Angle at the bottom"), d.branchAngle, 0, 150, "°",
           trKey("Of the lowest branches to the trunk: 0 = along it, 90 = level, more = they hang"));
    number("branch_angle_top", trKey("Angle at the top"), d.branchAngleTop, 0, 150, "°", trKey("... and of the topmost ones"));
    number("branch_length", trKey("Length"), d.branchLength, 0.02, 1.5, "", trKey("Of the lowest branches, as a share of the trunk"));
    number("taper", trKey("Shorter upwards"), d.taper, 0, 1, "", trKey("0 = all branches are as long as the lowest, 1 = they shrink to nothing"));
    when = kTiers;
    number("crown_curve", trKey("Outline"), d.crownCurve, 0.2, 3, "", trKey("1 = a straight cone, less = rounder, more = a narrow tip"));
    when.clear();
    number("branch_thickness", trKey("Thickness"), d.branchThickness, 0.05, 1, "", trKey("Of the branches, as a share of what they grow from"));
    number("branch_tip", trKey("Thickness at the end"), d.branchTip, 0.05, 1, "", trKey("Share of the thickness at their start: 1 = as thick as there"));
    number("gnarl", trKey("Gnarled"), d.gnarl, 0, 0.6, "", trKey("How crooked the branches are"));
    number("rise", trKey("Bend up"), d.rise, -0.3, 0.3, "", trKey("The branches bend upwards on their way out (less than 0: downwards)"));
    number("droop", trKey("Sag"), d.droop, 0, 1, "", trKey("They sag, the thin or lower ones the most: a weeping crown"));
    number("turn_up", trKey("Turn upwards"), d.turnUp, 0, 1, "", trKey("Soon after they leave the trunk the branches turn upwards: 1 = like the arms of a candelabra"));
    when = kTiers;
    number("tips_up", trKey("Tips turn up"), d.tipsUp, 0, 1, "", trKey("The ends of the branches turn up again"));
    number("stubs", trKey("Dead stubs"), d.stubs, 0, 20, "", trKey("Broken branches on the trunk below the crown"));
    when.clear();

    section = trKey("Side branches");
    number("side_branches", trKey("Count"), d.sideBranches, 0, 8, "", trKey("Out of every branch (0 = the leaves sit on the branches)"));
    number("side_angle", trKey("Angle"), d.sideAngle, 0, 120, "°", trKey("To the branch they grow from"));
    number("side_length", trKey("Length"), d.sideLength, 0.05, 1.5, "", trKey("Share of the branch they grow from"));
    number("side_start", trKey("Starts at"), d.sideStart, 0, 0.9, "", trKey("Share of the branch without side branches"));
    when = kForking;
    section = trKey("Twigs");
    number("twigs", trKey("Count"), d.twigs, 0, 6, "", trKey("Out of every side branch"));
    number("twig_angle", trKey("Angle"), d.twigAngle, 0, 120, "°", trKey("To the side branch"));
    number("twig_length", trKey("Length"), d.twigLength, 0.05, 1.5, "", trKey("Share of the side branch"));
    number("twig_start", trKey("Starts at"), d.twigStart, 0, 0.9, "", trKey("Share of the side branch without twigs"));
    when.clear();

    section = trKey("Leaves");
    add({"leaf", trKey("Leaves"), 0, 0, 5, "",
         trKey("What is painted on the clusters of leaves. Fronds: long feather leaves in a rosette that arch and hang with \"Sag\""),
         PropertyKind::Choice, true,
         {{"broad", trKey("Broad leaves")}, {"small", trKey("Small leaves")}, {"twigs", trKey("Flat needle twigs")},
          {"tufts", trKey("Needle tufts")}, {"fronds", trKey("Fronds")}, {"none", trKey("None (a bare plant)")}}});
    color("leaf_color", trKey("Leaf color"), d.leafColor, trKey("Every leaf varies a little around it"));
    color("through_color", trKey("Lit from behind"), d.throughColor, trKey("The color of the sun that shines through a leaf from behind"));
    number("leaf_size", trKey("Size of a cluster"), d.leafSize, 0.1, 4, "m",
           trKey("Leaves sit in clusters at the ends of the twigs (flat needle twigs: a factor on their width; fronds: their length)"));
    number("leaf_cards", trKey("Density of a cluster"), d.leafCards, 1, 12, "",
           trKey("So many painted cards make up one (fronds: so many pairs); more = denser and slower to draw"));
    flag("leaf_top", trKey("Leaves on the tip"), d.leafTop, trKey("Leaves at the end of the trunk as well"));
    flag("drops_leaves", trKey("Loses leaves"), d.dropsLeaves, trKey("Now and then a leaf falls, more of them in the wind"));

    add({"bark", trKey("Bark"), 0, 0, 4, "", trKey("The pattern of trunk and branches"), PropertyKind::Choice, true,
         {{"furrows", trKey("Furrows")}, {"bands", trKey("Crosswise bands")}, {"plates", trKey("Plates")}, {"scales", trKey("Scales")},
          {"ribs", trKey("Lengthwise ribs")}}});
    color("bark_color", trKey("Bark color"), d.barkColor, trKey("Trunk and branches"));
    color("furrow_color", trKey("Furrow color"), d.furrowColor, trKey("The furrows, bands and gaps in the bark"));
    color("bark_top_color", trKey("Bark farther up"), d.barkTopColor, trKey("The trunk takes this color higher up (see \"Farther up from\")"));
    color("wood_color", trKey("Inside"), d.woodColor, trKey("The cut face, the chips and the pieces of a felled trunk"));
    section = trKey("Bark");
    number("bark_top_from", trKey("Farther up from"), d.barkTopFrom, 0, 50, "m",
           trKey("At this height the trunk takes the color \"Bark farther up\"; 0 = nowhere"));
    flag("moss", trKey("Moss"), d.moss, trKey("On one side of the foot"));
    when = "bark=ribs";
    flag("spines", trKey("Spines"), d.spines, trKey("Small light spines along the ribs"));
    when.clear();

    section = trKey("In a landscape");
    number("size_min", trKey("Size from"), d.sizeMin, 0.2, 4, "", trKey("Where it grows by itself: factor on all its lengths at least"));
    number("size_max", trKey("Size to"), d.sizeMax, 0.2, 4, "", trKey("... and at most"));
    number("shade", trKey("Shade"), d.shade, 0, 12, "m", trKey("Around the trunk less grass grows, the ground is darker"));

    section = trKey("Felling");
    flag("fellable", trKey("Can be felled"), d.fellable, trKey("With a tool that has work points; its trunk falls and takes others along"));
    number("work", trKey("Work"), d.work, 1, 250, "",
           trKey("Points until it falls, at size 1 (an item says how many one blow of it does)"));
    add({"item", trKey("Item"), 0, 0, 0, "", trKey("The item it gives (its name); empty = nothing"), PropertyKind::Text, false, {{"item", {}}}});
    number("yield", trKey("Amount for felling"), d.yield, 0, 999, "", trKey("So many of the item for who fells it"));
    number("pieces", trKey("Pieces"), d.pieces, 0, kMaxPlantPieces, "",
           trKey("The chopped trunk falls into this many pieces to pick up, at size 1; 0 = it just disappears"));
    number("piece_yield", trKey("Amount per piece"), d.pieceYield, 0, 999, "", trKey("So many of the item for picking up a piece"));
    number("regrow", trKey("Back after"), d.regrow, 0, 86400, "s", trKey("Until a felled one stands there again; 0 = never"));
    return list;
}

// The properties of a detail (world/Details.h); the standards are those of a DetailDef
std::vector<PropertyDef> detailProperties() {
    const DetailDef d;
    const auto color = [](const char* key, const char* name, uint32_t value, const char* help) {
        return PropertyDef{key, name, (double)value, 0, 0xFFFFFF, "", help, PropertyKind::Color, true};
    };
    return {
        {"look", trKey("Look"), 0, 0, kDetailLooks - 1, "", trKey("The built-in shape"), PropertyKind::Choice, true,
         {{"stone", trKey("Stone")}, {"boulder", trKey("Boulder")}, {"fern", trKey("Fern")}, {"branch", trKey("Branch")},
          {"reed", trKey("Reed")}}},
        color("color", trKey("Color"), d.color, trKey("The base of a leaf or stalk, one of the two tones of a stone or a branch")),
        color("second_color", trKey("Second color"), d.secondColor, trKey("The tip of a leaf or stalk, the other tone of a stone or a branch")),
        color("top_color", trKey("Color on top"), d.topColor, trKey("Lies on stones and boulders like moss or snow. Reed: its spikes")),
        {"top_share", trKey("Share with it"), d.topShare, 0, 1, "", trKey("So many of the stones have the color on top (reed: how often spikes stand in it)"),
         PropertyKind::Number, true},
        {"model", trKey("Model"), 0, 0, 0, "",
         trKey("custom model instead of the built-in shape: .glb from Blender in the folder \"models\" of the project. Simple "
               "ones: it is painted with the colors at its corners"),
         PropertyKind::Model, true},
        {"size_min", trKey("Size from"), 0.15, 0.02, 5, "m",
         trKey("Radius of a stone, length of a fern leaf or a branch, height of a reed, longest side of a model")},
        {"size_max", trKey("Size to"), 0.5, 0.02, 5, "m", trKey("The largest; most stones are small ones")},
        {"wind", trKey("Bends in the wind"), d.sway, 0, 3, "", trKey("Fern, reed and models: 1 = as usual, 0 = stiff"),
         PropertyKind::Number, false, {}, trKey("In the wind")},
        {"scattered", trKey("Scattered"), 1, 0, 11, "/100 m²",
         trKey("So many anywhere on open ground, per 100 m². All details of a landscape together come to 11 at most"),
         PropertyKind::Number, false, {}, trKey("How many and where")},
        {"under_plants", trKey("Under plants"), 0, 0, 11, "/100 m²", trKey("So many more in the shade of crowns, per 100 m²")},
        {"slopes", trKey("On slopes"), 0, 0, 11, "/100 m²", trKey("So many more where it is steep, per 100 m²")},
        {"shore", trKey("At the shore"), 0, 0, 14, "/10 m", trKey("So many per 10 m of the shore of the pond")},
        {"groups", trKey("In groups"), 0, 0, 1, "", trKey("They stand together in patches with gaps in between"), PropertyKind::Flag},
        {"sources", trKey("At the sources of rivers"), 0, 0, 1, "",
         trKey("Stones and boulders: the rocks around a spring, a cave, a waterfall are made of them"), PropertyKind::Flag},
    };
}

// What an upright figure looks like (rules/Race.h FigureShape; the standards are those of the neutral figure): the
// properties of the base types "race" and "figure". when: only shown with this option of a choice
std::vector<PropertyDef> figureProperties(const char* when = "") {
    std::vector<PropertyDef> list;
    std::string section;
    const FigureShape& d = neutralFigure();
    auto add = [&](PropertyDef def) {
        def.section = std::exchange(section, std::string());
        def.when = when;
        list.push_back(std::move(def));
    };
    auto number = [&](const char* key, const char* name, double value, double min, double max, const char* unit, const char* help) {
        add({key, name, std::round(value * 10000) / 10000, min, max, unit, help});
    };
    auto choice = [&](const char* key, const char* name, int value, const char* help, std::vector<PropertyOption> options) {
        const double last = (double)options.size() - 1;
        add({key, name, (double)value, 0, last, "", help, PropertyKind::Choice, false, std::move(options)});
    };
    auto color = [&](const char* key, const char* name, uint32_t value, const char* help) {
        add({key, name, (double)value, 0, 0xFFFFFF, "", help, PropertyKind::Color, true});
    };
    auto colors = [&](const char* key, const char* name, const FigureColors& value, const char* help) {
        PropertyDef def{key, name, 0, 0, 0, "", help, PropertyKind::Colors, true};
        def.standard = figureColorsText(value);
        add(std::move(def));
    };

    section = trKey("Build##figure");
    number("height", trKey("Height"), d.body.y, 0.4, 1.8, "", trKey("Factor on the whole figure; 1 = about 1.80 m"));
    number("width", trKey("Width"), d.body.x, 0.5, 2, "", trKey("Below 1 slim, above it broad"));
    number("depth", trKey("Depth"), d.body.z, 0.5, 2, "", trKey("From the chest to the back"));
    number("legs", trKey("Leg length"), d.legLength, 0.4, 1.4, "", trKey("Thigh and shin; the feet stay"));
    number("arms", trKey("Arm length"), d.armLength, 0.5, 1.4, "", trKey("Upper and lower arm; the hands stay"));
    number("hunch", trKey("Stoop"), d.hunch, -0.2, 0.6, "", trKey("0 = upright, more = bent forwards, less than 0 = leaning back a little"));
    number("eye_height", trKey("Eye height"), 0, 0, 3, "m",
           trKey("Where the view through its eyes is, above the feet; 0 = where the eyes of this build are"));

    section = trKey("Head");
    number("head_height", trKey("Height"), d.head.y, 0.5, 2, "", trKey("Factor on the head alone"));
    number("head_width", trKey("Width"), d.head.x, 0.5, 2, "", trKey("Factor on the head alone"));
    number("head_depth", trKey("Depth"), d.head.z, 0.5, 2, "", trKey("Factor on the head alone"));
    number("eye_size", trKey("Eye size"), d.eyeSize, 0.5, 2, "", trKey("Larger eyes look friendlier and can be read from afar"));
    choice("ears", trKey("Ears"), (int)d.ears, "",
           {{"none", trKey("None##ears")}, {"round", trKey("Round##ears")}, {"long", trKey("Long with a tip")},
            {"pointed", trKey("Short with a tip")}, {"flat", trKey("Sticking out")}});
    number("ear_size", trKey("Ear size"), d.earSize, 0.3, 2.5, "", "");
    choice("brows", trKey("Brows"), (int)d.brows, trKey("Heavy: a grim ridge above the eyes. Ridge: without hair, in the color of the horns"),
           {{"none", trKey("None##brows")}, {"straight", trKey("Straight")}, {"fine", trKey("Fine")}, {"heavy", trKey("Heavy")},
            {"ridge", trKey("Ridge")}});
    choice("nose", trKey("Nose"), (int)d.nose, "",
           {{"narrow", trKey("Narrow")}, {"wide", trKey("Wide")}, {"knob", trKey("Knob")}});
    choice("mouth", trKey("Mouth"), (int)d.mouth, "", {{"straight", trKey("Straight")}, {"smile", trKey("Smile")}, {"pout", trKey("Pout")}});
    choice("teeth", trKey("Teeth"), (int)d.teeth, trKey("Tusks grow from the lower jaw"),
           {{"none", trKey("Not to be seen")}, {"tusks", trKey("Tusks")}});
    choice("hair", trKey("Hair"), (int)d.hair, trKey("A hood has the colors of the hair: of cloth, fur or moss"),
           {{"none", trKey("None##hair")}, {"short", trKey("Short##hair")}, {"long", trKey("Long##hair")},
            {"ponytail", trKey("Ponytail")}, {"crest", trKey("Crest with a braid")}, {"hood", trKey("Hood")}, {"thin", trKey("Thin on top")}});
    choice("beard", trKey("Beard"), (int)d.beard, "",
           {{"none", trKey("None##beard")}, {"short", trKey("Short##hair")}, {"long", trKey("Long##hair")}});
    choice("horns", trKey("Horns"), (int)d.horns, trKey("Not under a cap, hat or helmet"),
           {{"none", trKey("None##horns")}, {"twigs", trKey("Twigs")}, {"horns", trKey("Horns")}});

    section = trKey("Clothes");
    choice("clothes", trKey("Clothes"), (int)d.clothes,
           trKey("What it wears where no item covers it; the shirt has the color of the player"),
           {{"underwear", trKey("Shirt and underpants")}, {"plain", trKey("Shirt, trousers, shoes")}, {"tunic", trKey("Tunic with a belt")}});
    choice("headgear", trKey("On the head"), (int)d.headgear, trKey("Until it wears an item there"),
           {{"none", trKey("Nothing")}, {"cap", trKey("Cap")}, {"hat", trKey("Hat")}, {"helmet", trKey("Helmet")}});
    add({"glowing_eyes", trKey("Glowing eyes"), 0, 0, 1, "", "", PropertyKind::Flag, false});

    colors("skin_colors", trKey("Skin"), d.skin,
           trKey("One or more colors (at most 8, e.g. #F2CBA8 #6F4A32): which one a player has follows from their number"));
    colors("hair_colors", trKey("Hair"), d.hairColor, trKey("One or more colors, for hair, brows, beard or hood"));
    colors("eye_colors", trKey("Eyes"), d.eyes, trKey("One or more colors"));
    color("lip_color", trKey("Lips"), d.lipColor, "");
    color("horn_color", trKey("Horns"), d.hornColor, trKey("Horns, twigs and brows without hair"));
    color("trousers_color", trKey("Trousers"), d.trousers, trKey("Or the underpants"));
    color("shoes_color", trKey("Shoes"), d.shoes, trKey("And the belt of a tunic"));
    color("hat_color", trKey("On the head"), d.hatColor, trKey("Cap, hat or helmet"));
    color("hat_accent_color", trKey("Band, visor"), d.hatAccent, trKey("Of the cap, hat or helmet"));
    return list;
}
// The figure of a template with these properties
FigureShape figureShapeOf(const AssetTemplate& t) {
    static const std::vector<PropertyDef> properties = figureProperties();
    const FigureShape& d = neutralFigure();
    auto value = [&](const char* key) {
        for (const PropertyDef& def : properties)
            if (def.key == key) return std::clamp(t.value(def.key, def.value), def.min, def.max);
        return 0.0;
    };
    auto factor = [&](const char* key) { return (float)value(key); };
    FigureShape f;
    f.body = {factor("width"), factor("height"), factor("depth")};
    f.head = {factor("head_width"), factor("head_height"), factor("head_depth")};
    f.legLength = factor("legs");
    f.armLength = factor("arms");
    f.hunch = factor("hunch");
    f.eyeSize = factor("eye_size");
    f.earSize = factor("ear_size");
    f.ears = (FigureEars)value("ears");
    f.brows = (FigureBrows)value("brows");
    f.nose = (FigureNose)value("nose");
    f.mouth = (FigureMouth)value("mouth");
    f.teeth = (FigureTeeth)value("teeth");
    f.hair = (FigureHair)value("hair");
    f.beard = (FigureBeard)value("beard");
    f.horns = (FigureHorns)value("horns");
    f.clothes = (FigureClothes)value("clothes");
    f.headgear = (FigureHeadgear)value("headgear");
    f.glowingEyes = value("glowing_eyes") != 0;
    f.skin = figureColorsOf(t.text("skin_colors"), d.skin);
    f.hairColor = figureColorsOf(t.text("hair_colors"), d.hairColor);
    f.eyes = figureColorsOf(t.text("eye_colors"), d.eyes);
    f.lipColor = (uint32_t)value("lip_color");
    f.hornColor = (uint32_t)value("horn_color");
    f.trousers = (uint32_t)value("trousers_color");
    f.shoes = (uint32_t)value("shoes_color");
    f.hatColor = (uint32_t)value("hat_color");
    f.hatAccent = (uint32_t)value("hat_accent_color");
    f.eyeHeight = factor("eye_height") > 0.2f ? factor("eye_height") : standingEyeHeight(f);
    return f;
}
} // namespace

// Colors as a template names them ("#F2CBA8 #E3B08A"); what is no color is left out, none at all = the standard
FigureColors figureColorsOf(std::string_view text, const FigureColors& standard) {
    FigureColors colors{};
    for (size_t at = text.find_first_not_of(" ,;"); at != std::string_view::npos; at = text.find_first_not_of(" ,;", at)) {
        const size_t end = std::min(text.find_first_of(" ,;", at), text.size());
        const std::string word = (text[at] == '#' ? "" : "#") + std::string(text.substr(at, end - at));
        double value = 0;
        if (colors.count < colors.colors.size() && word.size() == 7 && parseNumberText(word, value))
            colors.colors[colors.count++] = (uint32_t)std::clamp(value, 0.0, 16777215.0);
        at = end;
    }
    return colors.count > 0 ? colors : standard;
}
std::string figureColorsText(const FigureColors& colors) {
    std::string text;
    for (int i = 0; i < colors.count; ++i) text += (i > 0 ? " " : "") + colorText(colors.colors[(size_t)i]);
    return text;
}

std::span<const BaseTypeDef> baseTypes() {
    // (the values of a race, or what a figure is, first; then what it looks like)
    auto withLook = [](std::vector<PropertyDef> list, const char* when = "") {
        for (PropertyDef& def : figureProperties(when)) list.push_back(std::move(def));
        return list;
    };
    static const std::vector<BaseTypeDef> types = {
        {"enemy", trKey("Enemy"),
         {
             {"health", trKey("Health"), 55, 1, 60000, "", trKey("Health points when appearing")},
             {"damage", trKey("Damage"), 7, 0, 10000, "", trKey("per blow against players; structures in its way take one and a half times as much")},
             {"structure_damage", trKey("Damage to structures"), 3, 0, 1000, "",
              trKey("per blow against a structure it has the order to attack")},
             {"speed", trKey("Speed"), 0.45, 0.05, 2, "", trKey("Share of the walking speed of the players (1 = 5 m/s)")},
             {"swing_pause", trKey("Swing pause"), 2.0, 1.0, 20, "s", trKey("Time between two blows (the wind-up takes 0.95 s)")},
             {"reach", trKey("Reach"), 2.0, 0.5, 10, "m", trKey("Distance of the body centers from which it hits")},
             {"attention", trKey("Attention"), 9.0, 0, 200, "m", trKey("Players this close distract it from what it does")},
             {"body_radius", trKey("Body radius"), 0.4, 0.2, 3, "m", trKey("Collision and hits")},
             {"height", trKey("Height"), 1.85, 0.5, 10, "m", trKey("for the health bar and name tag")},
             {"strikes_2d", trKey("Strikes in 2D"), 0, 0, 1, "",
              trKey("on a map in 2D: it winds up for 0.95 s and then strikes a player ahead within its reach "
                    "(state \"attack\" of its picture). Off: it only hurts by touch"),
              PropertyKind::Flag},
             {"behavior", trKey("Behavior"), 0, 0, 0, "",
              trKey("a rune with the rules of these enemies (events \"Enemy thinks\", \"Enemy notices a player\" and orders); "
                    "it only hears of the enemies of templates that name it. Empty = as usual: it guards the spot it appeared at"),
              PropertyKind::Rune},
             // Look (models/MonsterModel, MonsterStyle): visual only except for the size
             {"look", trKey("Look"), 0, 0, kEnemyLooks - 1, "",
              trKey("The built-in figure. Upright figure: a human-like one in plain clothes. Brute: a stooped creature "
                    "with long arms, moss and antlers"),
              PropertyKind::Choice, true, {{"figure", trKey("Upright figure")}, {"brute", trKey("Brute")}}},
             {"size", trKey("Size"), 1.0, 0.4, 3.0, "", trKey("Factor on the model, also on body radius and height"), PropertyKind::Number, true},
             {"width", trKey("Width"), 1.0, 0.6, 1.8, "", trKey("below 1 slim and wiry, above it bulky"), PropertyKind::Number, true},
             {"antlers", trKey("Antlers"), 1.0, 0.0, 2.0, "", trKey("Brute: 0 = none, 2 = sweeping"), PropertyKind::Number, true},
             {"stoop", trKey("Stoop"), 0.0, 0.0, 1.0, "", trKey("Upright figure: bent forwards with its arms in front"), PropertyKind::Number, true},
             {"body_color", trKey("Body color"), 0x4A3626, 0, 0xFFFFFF, "", trKey("Upright figure: its clothes. Brute: its bark"), PropertyKind::Color, true},
             {"growth_color", trKey("Growth color"), 0x4E6A2A, 0, 0xFFFFFF, "", trKey("Brute: moss on shoulders and head, beard"), PropertyKind::Color, true},
             {"skin_color", trKey("Skin color"), 0xC98F66, 0, 0xFFFFFF, "", trKey("Upright figure: face, arms and hands"), PropertyKind::Color, true},
             {"hair_color", trKey("Hair color"), 0x2B1E16, 0, 0xFFFFFF, "", trKey("Upright figure: hair and brows"), PropertyKind::Color, true},
             {"eye_color", trKey("Eye color"), 0xF2B83E, 0, 0xFFFFFF, "", trKey("Eyes (brute: also the embers in its chest; they glow)"), PropertyKind::Color, true},
             {"glowing_eyes", trKey("Glowing eyes"), 0, 0, 1, "", trKey("Upright figure: its eyes glow"), PropertyKind::Flag, true},
             {"model", trKey("Model"), 0, 0, 0, "", trKey("custom model instead of the built-in look: .glb from Blender in the folder \"models\" of the project"),
              PropertyKind::Model, true},
             {"picture", trKey("Picture in 2D"), 0, 0, 0, "",
              trKey("on a map in 2D: an image of the project (folder \"images\", PNG or a pixel picture .pix). Empty = a slime in the body color"),
              PropertyKind::Text, true},
         }},
        // An item (rules/Equipment.h): what players carry, wear and hold. ItemId = its place among the items of the
        // project
        {"item", trKey("Item"),
         {
             {"look", trKey("Look"), 17, 0, 24, "", // (the last of itemLooks)
              trKey("The built-in model and icon. It also decides where the item is worn: on the head, as a ring, in "
                    "the hand as a tool - or nowhere (a material)"),
              PropertyKind::Choice, true, itemLookOptions()},
             {"color", trKey("Color"), 0x8C8880, 0, 0xFFFFFF, "", trKey("Main color of model and icon"), PropertyKind::Color, true},
             {"accent_color", trKey("Second color"), 0xB4B0A8, 0, 0xFFFFFF, "",
              trKey("Gem, fittings, hat band, the head of an axe"), PropertyKind::Color, true},
             {"surface", trKey("Surface"), 0, 0, 2, "", trKey("How it shines on the figure"), PropertyKind::Choice, true,
              {{"cloth", trKey("Cloth")}, {"leather", trKey("Leather")}, {"metal", trKey("Metal")}}},
             {"rarity", trKey("Rarity"), 0, 0, 3, "", trKey("Color of its name"), PropertyKind::Choice, false,
              {{"common", trKey("Common")}, {"uncommon", trKey("Uncommon")}, {"rare", trKey("Rare")}, {"epic", trKey("Epic")}}},
             {"stack", trKey("Stack"), 1, 1, 9999, "", trKey("This many lie in one slot of the bag")},
             {"resource", trKey("Resource"), 0, 0, 1, "",
              trKey("It does not lie in the bag but in the pouch without a limit, shown at the bottom right (the first six "
                    "such items of a project)"),
              PropertyKind::Flag},
             {"armor", trKey("Armor"), 0, 0, 1000, "", trKey("worn: less damage per hit")},
             {"strength", trKey("Strength"), 0, 0, 1000, "", trKey("worn: more damage per blow")},
             {"agility", trKey("Agility"), 0, 0, 1000, "", trKey("worn: faster blows")},
             {"stamina", trKey("Stamina"), 0, 0, 1000, "", trKey("worn: more health")},
             {"damage", trKey("Damage"), 0, 0, 255, "", trKey("in the hand: per hit, before strength and armor")},
             {"work", trKey("Work points"), 0, 0, 250, "",
              trKey("in the hand: its blows fell plants - this much work per blow; 0 = it cannot")},
             {"mine", trKey("Mining"), 0, 0, 100, "",
              trKey("in the hand: its blows mine gathering spots that need a tool - this much per blow; 0 = it cannot")},
             {"light", trKey("Light"), 0, 0, 1, "", trKey("in the hand: it gives light - a torch burns, a flashlight or a gun (a lamp under its barrel) shines where its holder looks"), PropertyKind::Flag},
             {"start", trKey("At the start"), 0, 0, 3, "",
              trKey("What a new player has of it: nothing, wearing it, at the front of the bag (the quick bar, keys 1 "
                    "to 6) or in the bag"),
              PropertyKind::Choice, false,
              {{"none", trKey("Nothing##start")}, {"worn", trKey("Worn")}, {"quick", trKey("Quick bar")}, {"bag", trKey("Bag")}}},
             {"pouch_place", trKey("Place in the pouch"), 0, 0, 6, "",
              trKey("A resource: its place in the pouch from 1; 0 = behind those that name one, in the order of the items")},
             {"translated", trKey("Translated"), 0, 0, 1, "",
              trKey("Name and description are English texts that are shown in the language of the player where a "
                    "language file knows them"),
              PropertyKind::Flag},
             {"description", trKey("Description"), 0, 0, 0, "", trKey("A line below its name in the bag"), PropertyKind::Text},
             // (in the hand of the figure; the icon and what is worn stay the built-in look)
             {"model", trKey("Model"), 0, 0, 0, "",
              trKey("custom model instead of the built-in one: .glb from Blender in the folder \"models\" of the project"),
              PropertyKind::Model, true},
             {"size", trKey("Size"), 1.0, 0.2, 10.0, "", trKey("Factor on the model"), PropertyKind::Number, true},
         }},
        // A recipe (rules/Crafting.h): what players make of what
        {"recipe", trKey("Recipe"),
         {
             {"result", trKey("Result"), 0, 0, 0, "", trKey("The item that comes out (its name)"), PropertyKind::Text, false, {{"item", {}}}},
             {"count", trKey("Count"), 1, 1, 999, "", trKey("how many of it")},
             {"needs", trKey("Needs"), 0, 0, 0, "",
              trKey("what it takes from the bag, e.g. \"Holz 3, Stein 2\" (names of items, at most six)"), PropertyKind::Text, false,
              {{"item", {}}}},
             {"station", trKey("Station"), 0, 0, 0, "",
              trKey("Only near a structure that serves as this station (its property \"Station\"); empty = by hand, anywhere"),
              PropertyKind::Text},
         }},
        // A kind of gathering spot (rules/Resources.h): where players get items from the world
        {"gather", trKey("Gathering spot"),
         {
             {"look", trKey("Look"), 0, 0, 3, "", trKey("The built-in model; rocks and ore veins stand in the way and shrink while mined"),
              PropertyKind::Choice, false,
              {{"branches", trKey("Branches")}, {"stones", trKey("Stones")}, {"rock", trKey("Rock")}, {"ore_vein", trKey("Ore vein")}}},
             {"item", trKey("Item"), 0, 0, 0, "", trKey("The item it gives (its name)"), PropertyKind::Text, false, {{"item", {}}}},
             {"amount_min", trKey("Amount from"), 1, 0, 999, "", trKey("per pick or blow at least")},
             {"amount_max", trKey("Amount to"), 1, 0, 999, "", trKey("per pick or blow at most (which amount: fixed per spot)")},
             {"mined", trKey("Needs a tool"), 0, 0, 1, "",
              trKey("It is mined with blows of a tool that has \"Mining\"; otherwise it is picked up by hand (the key \"Use\")"),
              PropertyKind::Flag},
             {"hits", trKey("Blows"), 1, 1, 255, "", trKey("It holds this many blows (a stronger tool does several at once)")},
             {"regrow", trKey("Back after"), 300, 1, 86400, "s", trKey("until a spot that is used up is there again")},
             {"spread", trKey("In the landscape"), 0, 0, kGatherSpreads - 1, "",
              trKey("Where a landscape from the seed has them by itself. A map of your own only has the ones you place"),
              PropertyKind::Choice, false,
              {{"none", trKey("Nowhere")},
               {"scattered", trKey("Scattered")},
               {"under_plants", trKey("Under plants")},
               {"rocky", trKey("Rocky patches")},
               {"veins", trKey("Veins in rocky patches")},
               {"shore", trKey("At the shore")}}},
             {"density", trKey("Density"), 1, 0, 5, "", trKey("Factor on how many a landscape has")},
             {"draw_distance", trKey("Seen from"), 0, 0, 400, "m",
              trKey("So far away it is still drawn (many spots drawn far cost graphics power). 0 = as its look needs: 60 m, rocks and ore veins 140 m")},
             {"model", trKey("Model"), 0, 0, 0, "",
              trKey("custom model instead of the built-in one: .glb from Blender in the folder \"models\" of the project"),
              PropertyKind::Model, true},
         }},
        // A landscape (Project::landscape, world/WorldSettings.h): what a world is made of from its seed, with its
        // weather and the length of its days. The order of the options is the level of the generator (WorldSettings)
        {"landscape", trKey("Landscape"),
         {
             {"mountains", trKey("Mountains around"), 2, 0, 3, "", trKey("How high the mountains on the horizon are"),
              PropertyKind::Choice, false,
              {{"hills", trKey("Hill country")}, {"low", trKey("Low mountains")}, {"range", trKey("Mountain range")},
               {"high", trKey("High mountains")}}},
             {"mountain_height", trKey("Height of the mountains"), 100, 0, LandForm::kMaxMountainHeight, "%",
              trKey("Of the mountains around; 0 = none, the land runs on to the horizon")},
             {"mountains_from", trKey("Mountains from"), 900, LandForm::kMinMountainsFrom, LandForm::kMaxMountainsFrom, "m",
              trKey("So far from the middle the mountains around begin")},
             {"hills", trKey("Hills"), 0, 0, 1, "", trKey("The shape of the ground between the mountains"), PropertyKind::Choice, false,
              {{"round", trKey("Rolling")}, {"dunes", trKey("Dunes")}}},
             {"hill_height", trKey("Height of the hills"), 14, 0, LandForm::kMaxHillHeight, "m", trKey("0 = an even plain")},
             {"hill_length", trKey("Distance of the hills"), 125, LandForm::kMinHillLength, LandForm::kMaxHillLength, "m",
              trKey("From one hill or dune to the next")},
             {"step_height", trKey("Steps"), 0, 0, LandForm::kMaxStepHeight, "m",
              trKey("The land rises in steps of this height, with flat tops and steep walls (table mountains); 0 = smooth")},
             {"inner_mountains", trKey("Mountains in the middle"), 0, 0, 3, "",
              trKey("What rises between the start and the mountains around (the first 250 m stay gentle)"),
              PropertyKind::Choice, false,
              {{"none", trKey("None")}, {"hills", trKey("Hills")}, {"single", trKey("Single mountains")},
               {"many", trKey("Many mountains")}}},
             {"lakes", trKey("Lakes"), 0, 0, 3, "", trKey("At least 230 m away from the start"), PropertyKind::Choice, false,
              {{"none", trKey("None")}, {"few", trKey("Few")}, {"some", trKey("Some")}, {"many", trKey("Many")}}},
             {"rivers", trKey("Rivers"), 0, 0, 3, "", trKey("They come from the mountains and flow into a lake or out of the land"),
              PropertyKind::Choice, false,
              {{"none", trKey("None")}, {"brooks", trKey("Brooks")}, {"rivers", trKey("Brooks, rivers")},
               {"stream", trKey("Large river")}}},
             {"pond", trKey("Pond"), 1, 0, 1, "", trKey("A small pond near the start"), PropertyKind::Flag},
             {"grass", trKey("Grass"), 1, 0, 1, "", trKey("Grass grows on the ground"), PropertyKind::Flag},
             // (what it looks like: GroundDef. A color left at its standard keeps all shades of the engine)
             {"grass_color", trKey("Color of the grass"), GroundDef::kGrassColor, 0, 0xFFFFFF, "",
              trKey("Also of the ground it grows on, if that is the standard one"), PropertyKind::Color},
             {"grass_length", trKey("Length of the grass"), 1, 0.3, 2, "", trKey("Factor on the height of its blades")},
             {"grass_density", trKey("Density of the grass"), 1, 0.1, 1.5, "",
              trKey("Factor on the number of tufts (more cost graphics power)")},
             {"flowers", trKey("Flowers"), 1, 0, 1, "", trKey("Some stand in the grass"), PropertyKind::Flag},
             {"ground_flat", trKey("Flat ground"), 0, 0, 0, "", trKey("Open and level, where the grass grows, also above the tree line. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"ground_bare", trKey("Bare soil"), 0, 0, 0, "", trKey("Open spots in the grass and the slopes near the valley. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"ground_plants", trKey("Ground under plants"), 0, 0, 0, "", trKey("Around their trunks and under their crowns. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"ground_steep", trKey("Steep rock"), 0, 0, 0, "", trKey("Walls, ledges and ridges of the mountains. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"ground_loose", trKey("Loose slopes"), 0, 0, 0, "", trKey("At the foot of the rock and in gullies. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"ground_high", trKey("High ground"), 0, 0, 0, "", trKey("On the heights, from the height below on. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"ground_shore", trKey("Shore"), 0, 0, 0, "", trKey("Around ponds, lakes and rivers. A material of the project; empty = the standard ground"),
              PropertyKind::Template, false, {{"material", "material"}}},
             {"high_ground", trKey("High ground from"), 1150, 0, 10000, "m",
              trKey("Height above the valley; higher than the mountains (10000) = there is none")},
             {"far_plants", trKey("Plants on far slopes"), 1, 0, 1, "",
              trKey("The mountains show patches in the color of plants up to the tree line"), PropertyKind::Flag},
             {"far_plants_color", trKey("Color of the far plants"), GroundDef::kFarPlantsColor, 0, 0xFFFFFF, "",
              trKey("As dark as crowns look from afar"), PropertyKind::Color},
             {"water_color", trKey("Color of the water"), GroundDef::kWaterColor, 0, 0xFFFFFF, "",
              trKey("Of ponds, lakes and rivers where they are deep"), PropertyKind::Color},
             {"plant_density", trKey("Density of plants"), 1, 0, 3, "", trKey("How close the plants of the landscape stand"),
              PropertyKind::Choice, false,
              {{"sparse", trKey("Sparse")}, {"normal", trKey("Normal")}, {"dense", trKey("Dense")},
               {"very_dense", trKey("Very dense")}}},
             {"plants", trKey("Plants"), 0, 0, 0, "",
              trKey("Which plants grow by themselves: names of templates with their shares, e.g. \"Oak 7, Birch 3\"; groups "
                    "that form groves of their own are divided by |. Empty = none"),
              PropertyKind::Text, false, {{"plant", {}}}},
             {"details", trKey("Details"), 0, 0, 0, "",
              trKey("What lies on the ground: names of templates of the base type \"Detail\", e.g. \"Stone, Fern 0.5\" - a "
                    "number is a factor on how many. Empty = nothing"),
              PropertyKind::Text, false, {{"detail", {}}}},
             {"weather", trKey("Weather"), 0, 0, 3, "", trKey("What the sky does by itself (the rules may change it)"),
              PropertyKind::Choice, false,
              {{"changeable", trKey("Changeable")}, {"sunny", trKey("Mostly sunny")}, {"overcast", trKey("Mostly overcast")},
               {"stormy", trKey("Stormy")}}},
             {"day_minutes", trKey("Day"), 15, WorldSettings::kMinMinutes, WorldSettings::kMaxMinutes, "min",
              trKey("From sunrise to sunset, in steps of 5 minutes")},
             {"night_minutes", trKey("Night"), 5, WorldSettings::kMinMinutes, WorldSettings::kMaxMinutes, "min",
              trKey("From sunset to sunrise, in steps of 5 minutes")},
             {"sunrise", trKey("Sunrise"), 6, 0, 24 - WorldSettings::kMinSunHours, "h",
              trKey("What the clock shows when the sun rises (6.5 = 06:30)")},
             {"sunset", trKey("Sunset"), 20, WorldSettings::kMinSunHours, 24, "h",
              trKey("What the clock shows when the sun sets, at least an hour after the sunrise; the sounds and lights of the night follow it")},
             // (what lives in it: LandscapeLife, world/Details.h; a new landscape is still and empty)
             {"fog_banks", trKey("Fog banks"), 0, 0, 3, "",
              trKey("They drift in the morning and at night, mostly in hollows and at the pond. 0 = none, 1 = as usual"),
              PropertyKind::Number, false, {}, trKey("Air and animals")},
             {"birds", trKey("Birds"), 0, 0, 3, "", trKey("Flocks high up by day, with their calls; at night an owl is heard. 0 = none, 1 = as usual")},
             {"bird_color", trKey("Color of the birds"), LandscapeLife::kBirdColor, 0, 0xFFFFFF, "", trKey("Seen from below against the sky"),
              PropertyKind::Color},
             {"butterflies", trKey("Butterflies"), 0, 0, 3, "", trKey("By day just above the ground. 0 = none, 1 = as usual")},
             {"butterfly_color", trKey("Color of the butterflies"), LandscapeLife::kButterflyMix, 0, 0xFFFFFF, "",
              trKey("White = a mix of white, yellow and brown ones"), PropertyKind::Color},
             {"beetles", trKey("Beetles"), 0, 0, 3, "", trKey("They crawl over the ground by day. 0 = none, 1 = as usual")},
             {"midges", trKey("Midges"), 0, 0, 3, "",
              trKey("Small swarms by day, most at the pond. Where there are insects crickets chirp at night. 0 = none, 1 = as usual")},
             {"fireflies", trKey("Fireflies"), 0, 0, 3, "", trKey("They glow at night, most at the pond. 0 = none, 1 = as usual")},
             {"firefly_color", trKey("Color of the fireflies"), LandscapeLife::kFireflyColor, 0, 0xFFFFFF, "", trKey("Of their light"),
              PropertyKind::Color},
             {"frogs", trKey("Frogs"), 0, 0, 3, "", trKey("Only heard: at night at the water. 0 = none, 1 = as usual")},
         }},
        // A small thing on the ground of a landscape (world/Details.h): only to look at
        {"detail", trKey("Detail"), detailProperties()},
        // A species of plant (world/Plants.h): grows by itself in a landscape or stands on a map
        {"plant", trKey("Plant"), plantProperties()},
        // A race the players may choose (rules/Race.h): its values and its look. At most eight; their order is their
        // number. A project without races: everyone is the neutral figure with the neutral values
        {"race", trKey("Race"),
         withLook({
             {"speed", trKey("Speed"), 1, 0.5, 2, "", trKey("Factor on walking and sprinting speed")},
             {"jump", trKey("Jump"), 1, 0.5, 2, "", trKey("Factor on the take-off speed (the height grows with its square)")},
             {"stamina_regen", trKey("Stamina back"), 2, 0, 20, "",
              trKey("Stamina regenerated per tick (60 a second) in tenths of a point; 2 = normal")},
             {"work_power", trKey("Work power"), 1, 0.1, 10, "",
              trKey("Factor on the work points of its tools: 1.5 fells a plant with about two thirds of the blows")},
             {"extra_yield", trKey("Extra yield"), 0, 0, 20, "", trKey("It gets this much more of what a felled plant gives")},
             {"description", trKey("Description"), 0, 0, 0, "", trKey("What sets it apart, in a few words (shown with its name)"),
              PropertyKind::Text},
         })},
        // A figure the players may choose (rules/SideScroller.h FigureDef): a character with "figure choice" offers
        // those of the project - when it drives the vehicles, otherwise the others -, or names one of them. Only a look:
        // it plays by the rules of the character. Its place among them is its number (PlayerState::pick)
        {"figure", trKey("Figure"),
         withLook({
             {"look", trKey("Figure"), 0, 0, 4, "",
              trKey("What it is: an upright figure of the building blocks below, a vehicle (a kart has it at the wheel), or "
                    "the sprout, a finished figure in anime style"),
              PropertyKind::Choice, false,
              {{"person", trKey("Upright figure")}, {"sprout", trKey("Sprout")}, {"car", trKey("Car")}, {"kart", trKey("Kart")},
               {"kart-sprout", trKey("Kart: sprout")}}},
             {"description", trKey("Description"), 0, 0, 0, "", trKey("What sets it apart, in a few words (shown with its name)"),
              PropertyKind::Text},
             {"model", trKey("Model"), 0, 0, 0, "", trKey("Articulated humanoid GLB with named joints"),
              PropertyKind::Model, true},
             {"default", trKey("Default"), 0, 0, 1, "", trKey("Use this model for humanoid players without a figure choice"),
              PropertyKind::Flag},
             {"picture", trKey("Picture in 2D"), 0, 0, 0, "",
              trKey("on a map in 2D: an image of the project (four frames side by side: standing, two steps, in the air). "
                    "Empty = the built-in look"),
              PropertyKind::Text},
         }, "look=person|kart")},
        // A faction (side) of the players (rules/Faction.h): with factions everyone belongs to one, starts at its
        // camp, and the factions can hurt each other. At most four; their order is their number
        {"faction", trKey("Faction"),
         {
             {"color", trKey("Color"), 0x8A8A8A, 0, 0xFFFFFF, "", trKey("Its banner and the name tags of its players"),
              PropertyKind::Color, true},
             {"direction", trKey("Direction of the camp"), 0, 0, 360, "°",
              trKey("From the middle of the world: 0 = north, 90 = east (clockwise)")},
             {"distance", trKey("Distance of the camp"), 70, 20, 400, "m",
              trKey("From the middle of the world (moved inwards onto dry ground away from the pond)")},
             {"description", trKey("Description"), 0, 0, 0, "", trKey("A few words, e.g. where its camp lies"), PropertyKind::Text},
         }},
        // A thing with health that stands in the match (rules/Structure.h): the rules place it, enemies can be sent
        // to attack it
        {"structure", trKey("Structure"),
         {
             {"health", trKey("Health"), 100, 0, 60000, "", trKey("Health points when placed; 0 = it cannot be hurt")},
             {"body_radius", trKey("Foot radius"), 1.3, 0.2, 20, "m",
              trKey("Enemies strike from its edge; nothing else is placed inside")},
             {"height", trKey("Height"), 3.2, 0.5, 40, "m", trKey("for the health bar and name tag")},
             {"grid", trKey("Stands"), 0, 0, 2, "",
              trKey("Free: anywhere, facing any way. Or snapped into the 2 m grid, turned in quarter turns: on a cell (a "
                    "floor, a palisade) or on an edge between two cells (a wall, a door)"),
              PropertyKind::Choice, false,
              {{"free", trKey("Free")}, {"cell", trKey("Grid cell")}, {"edge", trKey("Grid edge")}}},
             {"box_width", trKey("Box width"), 0, 0, 20, "m",
              trKey("Collision: a box around its center, this wide (along an edge of the grid), \"Box depth\" deep and "
                    "\"Box height\" high. 0 = none: figures walk through it. In the grid it stops everyone and the enemies "
                    "go around it or break through; one that stands free only stops players, who can stand on it")},
             {"box_depth", trKey("Box depth"), 0, 0, 20, "m", trKey("along the direction it faces")},
             {"box_height", trKey("Box height"), 0, 0, 20, "m", trKey("above the ground; 0 = no collision")},
             {"door", trKey("Door"), 0, 0, 1, "", trKey("Players walk through its box, enemies do not"), PropertyKind::Flag},
             {"placeable", trKey("Players place it"), 0, 0, 1, "",
              trKey("It stands in the build mode of the game: players place it in front of themselves and tear it down again"),
              PropertyKind::Flag},
             {"cost", trKey("Cost"), 0, 0, 0, "",
              trKey("what placing it costs, e.g. \"Holz 4, Stein 3\" (names of items, at most two)"),
              PropertyKind::Text, false, {{"item", {}}}},
             {"refund", trKey("Given back"), 0.5, 0, 1, "",
              trKey("Share of the cost who tears it down gets back, in whole pieces: 0 = nothing, 0.5 = half, 1 = all of it")},
             {"limit", trKey("Max. per match"), 0, 0, 640, "", trKey("At most this many in a match; 0 = any number")},
             {"per_player", trKey("Max. per player"), 0, 0, 64, "",
              trKey("At most this many per player; 0 = any number. With a limit it belongs to who placed it, only they tear it down, and one more replaces their oldest")},
             {"spawn", trKey("Owner starts here"), 0, 0, 1, "",
              trKey("Who it belongs to starts next to it: at a new round and after a defeat"), PropertyKind::Flag},
             {"rest", trKey("Rest"), 0, 0, 1000, "",
              trKey("Health per second for who lies in it (the key \"Use\" next to it). 0 = nobody can lie in it. It needs a "
                    "box: you lie on top of it")},
             {"station", trKey("Station"), 0, 0, 0, "",
              trKey("what it serves as for who stands within 4 m, e.g. \"workbench\": recipes ask for it"), PropertyKind::Text},
             {"look", trKey("Look"), 0, 0, 7, "", trKey("The built-in model (a custom model replaces it)"), PropertyKind::Choice,
              true,
              {{"crystal", trKey("Crystal on a base")},
               {"floor", trKey("Wooden floor")},
               {"wood_wall", trKey("Wooden wall")},
               {"stone_wall", trKey("Stone wall")},
               {"door", trKey("Door")},
               {"palisade", trKey("Palisade")},
               {"workbench", trKey("Workbench")},
               {"bed", trKey("Bed")}}},
             {"size", trKey("Size"), 1.0, 0.2, 10.0, "", trKey("Factor on the model"), PropertyKind::Number, true},
             {"glow_color", trKey("Glow color"), 0x6FD3FF, 0, 0xFFFFFF, "",
              trKey("Crystal of the built-in model (it turns red when badly damaged)"), PropertyKind::Color, true},
             {"model", trKey("Model"), 0, 0, 0, "",
              trKey("custom model instead of the built-in one: .glb from Blender in the folder \"models\" of the project"),
              PropertyKind::Model, true},
         }},
        // A material (MaterialDef): what the shapes of a map are covered with. Its images are files of the folder
        // "images" of the project; only to look at
        {"material", trKey("Material"),
         {
             {"color_map", trKey("Color image"), 0, 0, 0, "",
              trKey("The picture of the surface, repeated every \"Tile size\" (an image of the folder \"images\")"),
              PropertyKind::Image},
             {"normal_map", trKey("Normal map"), 0, 0, 0, "",
              trKey("The fine slopes of the surface for the light (OpenGL format: green = up)"), PropertyKind::Image},
             {"height_map", trKey("Height image"), 0, 0, 0, "",
              trKey("White = the surface, black = deepest: for the relief, and for the light if there is no normal map"),
              PropertyKind::Image},
             {"roughness_map", trKey("Roughness image"), 0, 0, 0, "",
              trKey("White = rough, black = smooth (of a packed image its green channel)"), PropertyKind::Image},
             {"occlusion_map", trKey("Occlusion image"), 0, 0, 0, "",
              trKey("Black = a gap little light reaches (of a packed image its red channel)"), PropertyKind::Image},
             {"metal_map", trKey("Metal image"), 0, 0, 0, "",
              trKey("White = metal (of a packed image its blue channel)"), PropertyKind::Image},
             {"tile", trKey("Tile size"), 2, 0.05, 200, "m", trKey("One repeat of the images covers this much of a surface")},
             {"tint", trKey("Tint"), 0xFFFFFF, 0, 0xFFFFFF, "",
              trKey("Colors the picture; the color of a material without one"), PropertyKind::Color, true},
             {"roughness", trKey("Roughness"), 0.8, 0, 1, "",
              trKey("Without a roughness image: 0 = smooth and shiny, 1 = rough and matte")},
             {"metal", trKey("Metal"), 0, 0, 1, "", trKey("Without a metal image: the whole surface is metal"),
              PropertyKind::Flag},
             {"relief", trKey("Relief depth"), 0, 0, 200, "mm",
              trKey("How deep the height image reaches into the surface when seen at an angle; 0 = flat")},
             {"glow", trKey("Glows"), 0, 0, 1, "",
              trKey("Shows its colors as they are, also in the dark (a sign, a screen); it lights nothing around it"),
              PropertyKind::Flag},
         }},
    };
    return types;
}

bool changesWhileRunning(const AssetTemplate& t, std::string_view property) {
    struct Built {
        std::string_view base, properties; // the keys, each between two spaces; empty: all of them
    };
    static constexpr Built kBuilt[] = {
        {"landscape", ""}, {"plant", ""}, {"detail", ""}, {"material", ""}, // (the world and what is uploaded of it)
        {"enemy", " behavior "},                                          // (its program was compiled for it)
        {"item", " pouch_place resource "},                               // (the places in the bag of everyone)
        {"gather", " look spread density draw_distance model "},          // (the spots are laid out)
        {"figure", " look model default "},                               // (who has chosen one is what it was)
        {"faction", " direction distance "},                              // (the camps stand)
        {"structure", " body_radius grid box_width box_depth box_height door look size "}, // (those that stand)
    };
    if (t.type) return true; // (of the project: only its rules and its screen read it)
    for (const Built& built : kBuilt)
        if (built.base == t.base) // (a property somebody added himself: only the rules read it)
            return std::ranges::find(t.def()->properties, property, &PropertyDef::key) == t.def()->properties.end() ||
                   (!built.properties.empty() && built.properties.find(std::format(" {} ", property)) == std::string_view::npos);
    return true;
}

std::vector<TemplateChange> templateChanges(std::span<const AssetTemplate> running, std::span<const AssetTemplate> now, int& left) {
    std::vector<TemplateChange> changes;
    left = 0;
    std::vector<size_t> places; // of those both have: in another order the numbers of the match mean others
    for (const AssetTemplate& t : now) {
        const auto was = std::ranges::find(running, t.name, &AssetTemplate::name);
        if (was == running.end()) {
            ++left;
            continue;
        }
        places.push_back((size_t)(was - running.begin()));
        if (was->base != t.base || was->replaces != t.replaces) {
            ++left;
            continue;
        }
        for (const TemplateProperty& p : t.properties) {
            const auto before = std::ranges::find(was->properties, p.name, &TemplateProperty::name);
            if (before == was->properties.end()) ++left; // (a new field, or a new property)
            else if (before->value == p.value && before->text == p.text) continue;
            else if (!changesWhileRunning(*was, p.name) || p.text.size() > kMaxChangedText) ++left;
            else changes.push_back({t.name, p.name, p.value, p.text});
        }
        for (const TemplateProperty& p : was->properties)
            if (!t.find(p.name)) ++left;
    }
    left += (int)(running.size() - places.size());
    if (!std::ranges::is_sorted(places)) ++left;
    return changes;
}

bool applyTemplateChanges(std::vector<AssetTemplate>& templates, std::span<const TemplateChange> changes) {
    bool changed = false;
    for (const TemplateChange& change : changes) {
        const auto t = std::ranges::find(templates, change.name, &AssetTemplate::name);
        if (t == templates.end()) continue;
        const auto p = std::ranges::find(t->properties, change.property, &TemplateProperty::name);
        if (p == t->properties.end() || (p->value == change.value && p->text == change.text)) continue;
        p->value = change.value;
        p->text = change.text;
        changed = true;
    }
    return changed;
}

const BaseTypeDef* findBaseType(std::string_view key) {
    for (const BaseTypeDef& type : baseTypes())
        if (key == type.key) return &type;
    return nullptr;
}

std::string_view AssetTemplate::keyOf(std::string_view property) const {
    // A property of the base type may also be named by its displayed name (node "Eigenschaft der Vorlage": "Health")
    // - unless that is the key of another one
    const BaseTypeDef* type = def();
    if (!type || std::ranges::find(type->properties, property, &PropertyDef::key) != type->properties.end()) return property;
    for (const PropertyDef& def : type->properties)
        if (property == def.name) return def.key;
    return property;
}

const TemplateProperty* AssetTemplate::find(std::string_view property) const {
    const std::string_view key = keyOf(property);
    for (const TemplateProperty& p : properties)
        if (p.name == key) return &p;
    return nullptr;
}

double AssetTemplate::value(std::string_view property, double fallback) const {
    const TemplateProperty* p = find(property);
    return p ? p->value : fallback;
}

void AssetTemplate::set(std::string_view property, double value) {
    const std::string_view key = keyOf(property);
    for (TemplateProperty& p : properties)
        if (p.name == key) {
            p.value = value;
            return;
        }
    properties.push_back({std::string(key), value});
}

std::string AssetTemplate::text(std::string_view property) const {
    const TemplateProperty* p = find(property);
    return p ? p->text : std::string();
}

void AssetTemplate::setText(std::string_view property, std::string_view text) {
    set(property, value(property));
    const std::string_view key = keyOf(property);
    for (TemplateProperty& p : properties)
        if (p.name == key) p.text = std::string(text);
}

void AssetTemplate::fillDefaults() {
    const BaseTypeDef* type = def();
    if (!type) return;
    // Properties of the base type first and in its order, then the custom ones
    std::vector<TemplateProperty> ordered;
    for (const PropertyDef& def : type->properties)
        ordered.push_back({def.key, std::clamp(value(def.key, def.value), def.min, def.max), find(def.key) ? text(def.key) : def.standard});
    for (const TemplateProperty& p : properties)
        if (std::none_of(type->properties.begin(), type->properties.end(), [&](const PropertyDef& d) { return p.name == d.key; }))
            ordered.push_back(p);
    properties = std::move(ordered);
}

// ---------------------------------------------------------------------------------------------------------------------
// Game mode and project
// ---------------------------------------------------------------------------------------------------------------------
const char* propertyKindKey(PropertyKind kind) {
    switch (kind) {
    case PropertyKind::Color: return "color";
    case PropertyKind::Colors: return "colors";
    case PropertyKind::Model: return "model";
    case PropertyKind::Rune: return "rune";
    case PropertyKind::Choice: return "choice";
    case PropertyKind::Flag: return "flag";
    case PropertyKind::Text: return "text";
    case PropertyKind::Image: return "image";
    case PropertyKind::Sound: return "sound";
    case PropertyKind::Template: return "template";
    case PropertyKind::Scene: return "scene";
    default: return "number";
    }
}

const char* propertyKindName(PropertyKind kind) {
    switch (kind) {
    case PropertyKind::Color: return trKey("Color");
    case PropertyKind::Model: return trKey("Model");
    case PropertyKind::Rune: return trKey("Rune");
    case PropertyKind::Choice: return trKey("Choice");
    case PropertyKind::Flag: return trKey("Yes or no");
    case PropertyKind::Text: return trKey("Text");
    case PropertyKind::Image: return trKey("Image");
    case PropertyKind::Sound: return trKey("Sound");
    case PropertyKind::Template: return trKey("Template");
    case PropertyKind::Scene: return trKey("Scene");
    default: return trKey("Number");
    }
}

bool Project::namesScene(std::string_view scene) const {
    return !scene.empty() && std::ranges::any_of(templates, [&](const AssetTemplate& t) {
        return t.type && std::ranges::any_of(t.type->properties, [&](const PropertyDef& def) {
            return def.kind == PropertyKind::Scene && t.text(def.key) == scene;
        });
    });
}

TemplateType Project::findType(std::string_view key) const {
    const auto it = std::ranges::find_if(types, [&](const TemplateType& type) { return type->key == key; });
    return it == types.end() ? nullptr : *it;
}

bool Project::setType(std::string_view key, BaseTypeDef type, std::string& problem) {
    if (type.key.empty() || type.name.empty() || findBaseType(type.key) || (type.key != key && findType(type.key)))
        return problem = trKey("A type needs a name no other type has"), false;
    if (!isRuneName(type.name)) return problem = trKey("These characters do not work in the name of a type"), false;
    for (size_t i = 0; i < type.properties.size(); ++i) {
        PropertyDef& def = type.properties[i];
        for (size_t k = 0; k <= i; ++k)
            if (def.key.empty() || (k < i && type.properties[k].key == def.key))
                return problem = trKey("A field needs a name no other field has"), false;
        if (def.kind == PropertyKind::Flag) def.min = 0, def.max = 1;
        else if (def.kind == PropertyKind::Color) def.min = 0, def.max = 0xFFFFFF;
        else if (def.kind == PropertyKind::Choice) {
            if (def.options.empty()) def.options.push_back({"standard", "Standard"});
            def.min = 0, def.max = (double)def.options.size() - 1;
        }
        if (def.max < def.min) std::swap(def.min, def.max);
        def.value = std::clamp(def.value, def.min, def.max);
    }
    const TemplateType next = std::make_shared<const BaseTypeDef>(std::move(type));
    const auto it = std::ranges::find_if(types, [&](const TemplateType& t) { return t->key == key; });
    if (key.empty() || it == types.end()) {
        types.push_back(next);
        return true;
    }
    const TemplateType before = *it;
    *it = next;
    for (AssetTemplate& t : templates) {
        if (t.type != before) continue;
        t.type = next;
        t.base = next->key;
        // A field that is gone takes its value along (what nobody declared stays)
        std::erase_if(t.properties, [&](const TemplateProperty& p) {
            auto has = [&](const BaseTypeDef& in) {
                return std::ranges::any_of(in.properties, [&](const PropertyDef& d) { return d.key == p.name; });
            };
            return has(*before) && !has(*next);
        });
        // A choice keeps its option, wherever that stands now. A number outside new limits stays until it is edited:
        // while a limit is being dragged, the values must not follow it for good
        const std::vector<TemplateProperty> old = t.properties;
        for (TemplateProperty& p : t.properties) {
            const auto was = std::ranges::find(before->properties, p.name, &PropertyDef::key);
            const auto now = std::ranges::find(next->properties, p.name, &PropertyDef::key);
            if (was == before->properties.end() || now == next->properties.end() || was->kind != PropertyKind::Choice ||
                now->kind != PropertyKind::Choice || p.value < 0 || p.value >= (double)was->options.size())
                continue;
            const auto option = std::ranges::find(now->options, was->options[(size_t)p.value].key, &PropertyOption::key);
            p.value = option != now->options.end() ? (double)(option - now->options.begin()) : now->value;
        }
        t.fillDefaults();
        for (const TemplateProperty& p : old) {
            const auto now = std::ranges::find(next->properties, p.name, &PropertyDef::key);
            const auto was = std::ranges::find(before->properties, p.name, &PropertyDef::key);
            if (now != next->properties.end() && was != before->properties.end() && now->kind == PropertyKind::Number &&
                was->kind == PropertyKind::Number)
                t.set(p.name, p.value);
        }
    }
    return true;
}

bool Project::removeType(std::string_view key) {
    if (std::ranges::any_of(templates, [&](const AssetTemplate& t) { return t.type && t.base == key; })) return false;
    return std::erase_if(types, [&](const TemplateType& type) { return type->key == key; }) > 0;
}

const char* phaseKindKey(PhaseKind kind) {
    switch (kind) {
    case PhaseKind::Setup: return "setup";
    case PhaseKind::Prepare: return "prepare";
    case PhaseKind::Attack: return "attack";
    case PhaseKind::Won: return "won";
    case PhaseKind::Lost: return "lost";
    }
    return "setup";
}

const char* phaseKindName(PhaseKind kind) {
    switch (kind) {
    case PhaseKind::Setup: return trKey("Setup");
    case PhaseKind::Prepare: return trKey("Preparation");
    case PhaseKind::Attack: return trKey("Combat");
    case PhaseKind::Won: return trKey("Won");
    case PhaseKind::Lost: return trKey("Lost");
    }
    return "";
}

namespace {
std::string_view embedded(const unsigned char* bytes, size_t size) { // without the terminating null
    return std::string_view((const char*)bytes, size - 1);
}
} // namespace

static Project::Language parseProjectLanguage(std::string_view code, std::string_view text);

Project Project::builtinDefense() {
    return parseExample(embedded(kBuiltinProject, sizeof(kBuiltinProject)), embedded(kBuiltinTemplates, sizeof(kBuiltinTemplates)),
                        {{kExampleRune, embedded(kBuiltinRune, sizeof(kBuiltinRune))},
                         {"ShakeCamera", embedded(kBuiltinCamera, sizeof(kBuiltinCamera))},
                         {"Verteidiger", embedded(kBuiltinCharacter, sizeof(kBuiltinCharacter))},
                         {"Hud", embedded(kBuiltinHud, sizeof(kBuiltinHud))},
                         {"Menu", embedded(kDefenseMenu, sizeof(kDefenseMenu))}},
                        kDefaultProject, {{"de", embedded(kDefenseGerman, sizeof(kDefenseGerman))}});
}

Project Project::builtinSideScroller() {
    return parseExample(embedded(kSideProjectText, sizeof(kSideProjectText)), embedded(kSideTemplates, sizeof(kSideTemplates)),
                        {{kExampleRune, embedded(kSideRune, sizeof(kSideRune))},
                         {"Character", embedded(kSideCharacter, sizeof(kSideCharacter))},
                         {"SideCamera", embedded(kSideCamera, sizeof(kSideCamera))},
                         {"Hud", embedded(kSideHud, sizeof(kSideHud))},
                         {"Menu", embedded(kSideMenu, sizeof(kSideMenu))}},
                        kSideProject);
}

Project Project::builtinRunes() {
    auto text = [](const unsigned char* data, size_t size) { return embedded(data, size); };
    Project p = parseExample(text(kRunesProject_, sizeof(kRunesProject_)), text(kRunesTemplates, sizeof(kRunesTemplates)),
                             {{kExampleRune, text(kRunesGameMode, sizeof(kRunesGameMode))},
                              {"Hero", text(kRunesHero, sizeof(kRunesHero))},
                              {"ChaseCamera", text(kRunesChaseCamera, sizeof(kRunesChaseCamera))},
                              {"TopDown", text(kRunesTopDown, sizeof(kRunesTopDown))},
                              {"Eyes", text(kRunesEyes, sizeof(kRunesEyes))},
                              {"Orbit", text(kRunesOrbit, sizeof(kRunesOrbit))},
                              {"Hud", text(kRunesHud, sizeof(kRunesHud))},
                              {"Menu", text(kRunesMenu, sizeof(kRunesMenu))},
                              {"Archer", text(kRunesArcher, sizeof(kRunesArcher))},
                              {"Objects/Door", text(kRunesDoor, sizeof(kRunesDoor))},
                              {"Objects/Lift", text(kRunesLift, sizeof(kRunesLift))},
                              {"Objects/Trap", text(kRunesTrap, sizeof(kRunesTrap))},
                              {"Objects/Sundial", text(kRunesSundial, sizeof(kRunesSundial))}},
                             kRunesProject);
    p.runeFolders = {"Objects"};
    return p;
}

Project Project::builtinRace() {
    auto text = [](const unsigned char* data, size_t size) { return embedded(data, size); };
    return parseExample(text(kRaceProject_, sizeof(kRaceProject_)), text(kRaceTemplates, sizeof(kRaceTemplates)),
                        {{kExampleRune, text(kRaceGameMode, sizeof(kRaceGameMode))},
                         {"Auto", text(kRaceCar, sizeof(kRaceCar))},
                         {"Verfolger", text(kRaceCamera, sizeof(kRaceCamera))},
                         {"Hud", text(kRaceHud, sizeof(kRaceHud))},
                         {"Menu", text(kRaceMenu, sizeof(kRaceMenu))}},
                        kRaceProject);
}

Project Project::builtinTicTacToe() {
    auto text = [](const unsigned char* data, size_t size) { return embedded(data, size); };
    return parseExample(text(kTicTacToeProject_, sizeof(kTicTacToeProject_)),
                        text(kTicTacToeTemplates, sizeof(kTicTacToeTemplates)),
                        {{kExampleRune, text(kTicTacToeGameMode, sizeof(kTicTacToeGameMode))},
                         {"Bildschirm", text(kTicTacToeScreen, sizeof(kTicTacToeScreen))},
                         {"Brett", text(kTicTacToeCamera, sizeof(kTicTacToeCamera))},
                         {"Menu", text(kTicTacToeMenu, sizeof(kTicTacToeMenu))}},
                        kTicTacToeProject);
}

Project Project::builtinPixelJump() {
    auto text = [](const unsigned char* data, size_t size) { return embedded(data, size); };
    Project p = parseExample(text(kPixelProject_, sizeof(kPixelProject_)), text(kPixelTemplates, sizeof(kPixelTemplates)),
                        {{kExampleRune, text(kPixelGameMode, sizeof(kPixelGameMode))},
                         {"Character", text(kPixelCharacter, sizeof(kPixelCharacter))},
                         {"PixelKamera", text(kPixelCamera, sizeof(kPixelCamera))},
                         {"Hud", text(kPixelHud, sizeof(kPixelHud))},
                         {"Menu", text(kPixelMenu, sizeof(kPixelMenu))}},
                        kPixelProject);
    for (const EmbeddedImage& image : kPixelImages) // its folder "images" (tools/pixel_art.py)
        p.images.emplace_back(image.name, std::string(embedded(image.bytes, image.size)));
    return p;
}

std::string_view Project::embeddedModel(std::string_view file) const {
    for (const auto& [name, bytes] : embeddedModels)
        if (name == file) return bytes;
    return {};
}

Project Project::builtinFunkstille() {
    auto text = [](const unsigned char* data, size_t size) { return embedded(data, size); };
    Project p = parseExample(text(kFunkstilleProject_, sizeof(kFunkstilleProject_)),
                             text(kFunkstilleTemplates, sizeof(kFunkstilleTemplates)),
                             {{kExampleRune, text(kFunkstilleGameMode, sizeof(kFunkstilleGameMode))},
                              {"Überlebender", text(kFunkstilleCharacter, sizeof(kFunkstilleCharacter))},
                              {"Schulter", text(kFunkstilleCamera, sizeof(kFunkstilleCamera))},
                              {"Hud", text(kFunkstilleHud, sizeof(kFunkstilleHud))},
                              {"Menu", text(kFunkstilleMenu, sizeof(kFunkstilleMenu))},
                              {"Objects/Munition", text(kFunkstilleAmmo, sizeof(kFunkstilleAmmo))},
                              {"Objects/Logbuch", text(kFunkstilleLogbook, sizeof(kFunkstilleLogbook))}},
                             kFunkstilleProject);
    p.runeFolders = {"Objects"};
    p.embeddedModels.emplace_back("Wohnhaus.glb", embedded(kWohnhaus, sizeof(kWohnhaus)));
    for (const EmbeddedImage& image : kFunkstilleImages) // its folder "images": the title picture
        p.images.emplace_back(image.name, std::string(embedded(image.bytes, image.size)));
    return p;
}

// The package "Standard": no game, only runes projects build with - "Menu" (a plain menu with options, graphics and
// connection: what a project gets that draws none), "Hud" and "Basics" (they show the parts of the built-in HUD: all
// of them - what a project without a screen rune gets -, or only messages, chat and the like) and the building
// blocks menus are made of ("Run a rune":
// "Entry", "DisplayOptions", "GraphicsOptions", "Connection"). English with a German language file, like the engine
static Project makeStandard() {
    Project p;
    p.name = std::string(kStandardPackage);
    p.mode.name = p.name;
    p.assetsListed = true;
    std::string error;
    for (const auto& [path, text] : {std::pair<std::string_view, std::string_view>{"Menu", embedded(kStandardMenu, sizeof(kStandardMenu))},
                                     {"Hud", embedded(kStandardHudRune, sizeof(kStandardHudRune))},
                                     {"Basics", embedded(kStandardBasicsRune, sizeof(kStandardBasicsRune))},
                                     {"FigureChoice", embedded(kStandardFigureChoice, sizeof(kStandardFigureChoice))},
                                     {"Lines", embedded(kStandardLines, sizeof(kStandardLines))},
                                     {"Defeat", embedded(kStandardDefeat, sizeof(kStandardDefeat))},
                                     {"Marks", embedded(kStandardMarks, sizeof(kStandardMarks))},
                                     {"Actions", embedded(kStandardActions, sizeof(kStandardActions))},
                                     {"Vitals", embedded(kStandardVitals, sizeof(kStandardVitals))},
                                     {"Pouch", embedded(kStandardPouch, sizeof(kStandardPouch))},
                                     {"Aim", embedded(kStandardAim, sizeof(kStandardAim))},
                                     {"Build", embedded(kStandardBuild, sizeof(kStandardBuild))},
                                     {"Keys", embedded(kStandardKeys, sizeof(kStandardKeys))},
                                     {"Craft", embedded(kStandardCraft, sizeof(kStandardCraft))},
                                     {"Entry", embedded(kStandardEntry, sizeof(kStandardEntry))},
                                     {"DisplayOptions", embedded(kStandardDisplay, sizeof(kStandardDisplay))},
                                     {"GraphicsOptions", embedded(kStandardGraphics, sizeof(kStandardGraphics))},
                                     {"Connection", embedded(kStandardConnection, sizeof(kStandardConnection))}}) {
        Rune rune{.path = std::string(path)};
        if (!parseRune(text, path, rune, error)) fatal("The built-in package Standard is broken: {}", error);
        p.runes.push_back(std::move(rune));
    }
    p.languages.push_back(parseProjectLanguage("de", embedded(kStandardGerman, sizeof(kStandardGerman))));
    p.sortRunes();
    p.refreshParts();
    return p;
}
// (read once: every project that is loaded uses it)
const Project& Project::builtinStandard() {
    static const Project standard = makeStandard();
    return standard;
}

// The package "Natur": plants and landscapes, only templates. German names, like the examples that use it
const Project& Project::builtinNature() {
    static const Project nature = [] {
        Project p;
        p.name = p.mode.name = std::string(kNaturePackage);
        p.assetsListed = true;
        std::string error;
        if (!parseTemplateLines(embedded(kNatureTemplates, sizeof(kNatureTemplates)), p.templates, error, &p.types))
            fatal("The built-in package Natur is broken: {}", error);
        return p;
    }();
    return nature;
}

namespace {
std::mutex             inMemoryMutex;
std::optional<Project> inMemory; // Project::setInMemory
} // namespace

void Project::setInMemory(std::optional<Project> project) {
    const std::lock_guard lock(inMemoryMutex);
    inMemory = std::move(project);
}

void Project::setScreensInMemory(const Project& project) {
    const std::lock_guard lock(inMemoryMutex);
    if (!inMemory || inMemory->name != project.name) return;
    std::erase_if(inMemory->runes, [&](const Rune& old) { return old.kind == RuneKind::Screen && !project.findRune(old.path); });
    for (const Rune& rune : project.runes) {
        if (rune.kind != RuneKind::Screen) continue;
        const auto old = std::ranges::find(inMemory->runes, rune.path, &Rune::path);
        if (old != inMemory->runes.end()) *old = rune;
        else inMemory->runes.push_back(rune);
    }
    inMemory->languages = project.languages;
}

void Project::setTemplatesInMemory(std::span<const TemplateChange> changes) {
    const std::lock_guard lock(inMemoryMutex);
    if (inMemory) applyTemplateChanges(inMemory->templates, changes);
}

std::optional<Project> Project::builtin(std::string_view name) {
    struct Example {
        std::string_view name;
        Project (*make)();
    };
    static constexpr Example kExamples[] = {
        {kDefaultProject, builtinDefense}, {kSideProject, builtinSideScroller}, {kRunesProject, builtinRunes},
        {kRaceProject, builtinRace},       {kTicTacToeProject, builtinTicTacToe}, {kPixelProject, builtinPixelJump},
        {kFunkstilleProject, builtinFunkstille},
    };
    static_assert(std::size(kExamples) == std::size(kBuiltinProjects));
    for (const Example& example : kExamples)
        if (example.name == name) return example.make();
    return std::nullopt;
}

Project Project::forName(std::string_view name, std::string& note) {
    {
        const std::lock_guard lock(inMemoryMutex);
        if (inMemory && inMemory->name == name) {
            note = std::format("Project \"{}\" as the editor has it (unsaved changes included)", name);
            return *inMemory;
        }
    }
    // Never an example in place of the project asked for: whoever plays must not get another game without noticing
    auto instead = [&](const char* problem) {
        Project p = empty(name);
        p.problem = problem;
        return p;
    };
    const fs::path dir = projectDirFor(name);
    std::error_code ec;
    if (fs::exists(dir / "project.txt", ec)) {
        std::string error;
        if (std::optional<Project> p = load(dir, error)) {
            note = std::format("Project \"{}\" from {}", p->name, utf8Of(dir));
            return std::move(*p);
        }
        note = std::format("ERROR: the project \"{}\" cannot be loaded ({}) - the match runs without its rules", name, error);
        return instead(trKey("The project of this world cannot be loaded - the match runs without its rules."));
    } else if (std::optional<Project> example = builtin(name)) {
        note = std::format("Project \"{}\" (built-in)", name);
        return std::move(*example);
    } else if (name.empty()) { // a world without a project
        note = "No project: a flat bare ground";
        return none();
    }
    note = std::format("ERROR: the project \"{}\" is missing ({}) - the match runs without rules", name, utf8Of(dir));
    return instead(trKey("The project of this world is missing - the match runs without rules."));
}

Project Project::ofWorld(std::string_view name, const std::vector<MatchSetting>& chosen, std::string& note) {
    Project p = forName(name, note);
    for (const std::string& target : p.applySettings(chosen))
        note += std::format(" - a setting sets \"{}\", which is no field of a template of the project", target);
    return p;
}

Project Project::none() {
    Project p = empty("");
    p.landscape = "ground"; // (it has no template of that name: a flat bare ground)
    p.runes.clear(); // (no rules at all; its menu and HUD are those of the package "Standard")
    p.projectRunes.clear();
    return p;
}

Project Project::empty(std::string_view name) {
    Project p;
    p.name = std::string(name);
    p.mode.name = p.name;
    p.mode.phases.push_back({"Match", PhaseKind::Attack}); // (one phase: the match simply runs)
    p.assetsListed = true; // (nothing of the engine's assets is listed in a project anymore)
    p.areaMeters = 0;      // (no border around a player area; no world either: a map or a landscape brings one)
    p.runes.push_back(Rune{.path = std::string(kExampleRune)}); // (an empty rune for its rules: where one begins)
    p.projectRunes.push_back(std::string(kExampleRune));
    return p;
}

std::optional<Project> Project::load(const fs::path& dir, std::string& error) {
    bool ok = false;
    const std::string projectText = readFile(dir / "project.txt", ok);
    if (!ok) {
        error = std::format("{} is missing", utf8Of(dir / "project.txt"));
        return std::nullopt;
    }
    const std::string templatesText = readFile(dir / "templates.txt", ok);
    const std::string modeText = readFile(dir / "mode.txt", ok); // older projects (see below)
    Project p;
    LogicGraph legacyGraph;
    PlayRules legacyPlay;
    if (!parseProject(projectText, templatesText, modeText, p, legacyGraph, legacyPlay, error)) return std::nullopt;
    // Runes: every file NAME.rune below runes/, every directory a folder
    std::error_code ec;
    const fs::path runesDir = dir / "runes";
    for (fs::recursive_directory_iterator it(runesDir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string relative = utf8Of(it->path().lexically_relative(runesDir));
        std::replace(relative.begin(), relative.end(), '\\', '/');
        if (it->is_directory(ec)) {
            p.runeFolders.push_back(relative);
            continue;
        }
        if (it->path().extension() == ".prefab") { // the objects of a prefab the project lists
            const std::string path = relative.substr(0, relative.size() - 7);
            for (ProjectAsset& asset : p.assets)
                if (asset.key == kPrefabKey && asset.path == path) asset.data = readFile(it->path(), ok);
            continue;
        }
        if (!isRuneFile(it->path())) continue;
        if (!readRuneFile(relative, readFile(it->path(), ok), p.runes, error)) return std::nullopt;
    }
    // An older project: the graph of mode.txt becomes the rune "GameMode" of the project
    if (!legacyGraph.nodes.empty() || !legacyGraph.variables.empty()) {
        const std::string base = "GameMode";
        std::string path = base;
        for (int n = 2; p.findRune(path); ++n) path = std::format("{} {}", base, n);
        p.runes.push_back({.path = path, .graph = std::move(legacyGraph)});
        p.projectRunes.insert(p.projectRunes.begin(), path);
    }
    migratePlayStyle(p, legacyPlay);
    addOldSettings(p);
    std::erase_if(p.assets, [](const ProjectAsset& a) { return a.key == kPrefabKey && a.data.empty(); }); // file missing
    p.sortRunes();
    // Language files of the project: lang/CODE.txt
    for (fs::directory_iterator it(dir / "lang", ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".txt")
            p.languages.push_back(parseProjectLanguage(utf8Of(it->path().stem()), readFile(it->path(), ok)));
    p.finishRunes();
    p.loadPackages();
    return p;
}

// A language file of a project: lines "English" = "Translation" ("#" begins a comment; as assets/lang)
static Project::Language parseProjectLanguage(std::string_view code, std::string_view text) {
    Project::Language language{.code = std::string(code)};
    std::string error;
    forEachLine(text, code, error, [&](const std::vector<std::string>& w, std::string&) {
        if (w.size() == 3 && w[1] == "=" && !w[2].empty()) language.texts.emplace_back(w[0], w[2]);
        return true;
    });
    language.own = language.texts.size();
    return language;
}

// A package is no project: it lies in a folder of its own beside the projects (packagesDir()/NAME: runes below "runes",
// templates.txt, their files in "images", "models" and "sounds", language files below "lang") or is built into the
// program. It has no game mode and no map - only building blocks for projects
std::optional<Project> Project::package(std::string_view name) {
    if (!packageHasFolder(name))
        return name == kStandardPackage ? std::optional<Project>(builtinStandard())
               : name == kNaturePackage ? std::optional<Project>(builtinNature()) : std::nullopt;
    std::error_code ec;
    const fs::path dir = packagesDir() / pathOf(name);
    const fs::path runesDir = dir / "runes";
    Project p;
    p.name = std::string(name);
    p.mode.name = p.name;
    p.assetsListed = true;
    bool ok = false;
    std::string error;
    for (fs::recursive_directory_iterator it(runesDir, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->is_directory(ec) || !isRuneFile(it->path())) continue;
        std::string relative = utf8Of(it->path().lexically_relative(runesDir));
        std::replace(relative.begin(), relative.end(), '\\', '/');
        if (!readRuneFile(relative, readFile(it->path(), ok), p.runes, error))
            logInfo("Package \"{}\": {}", name, error); // (a broken rune is left out, the others work)
    }
    if (!parseTemplateLines(readFile(dir / "templates.txt", ok), p.templates, error, &p.types)) {
        logInfo("Package \"{}\": {}", name, error);
        p.templates.clear();
        p.types.clear();
        p.problem = trKey("The templates of a package this project uses cannot be read - they are not there (see the log).");
    }
    for (fs::directory_iterator it(dir / "lang", ec), end; !ec && it != end; it.increment(ec))
        if (it->path().extension() == ".txt")
            p.languages.push_back(parseProjectLanguage(utf8Of(it->path().stem()), readFile(it->path(), ok)));
    p.sortRunes();
    p.refreshParts();
    return p;
}

static std::string runeFileText(const Rune& rune); // (below)
static std::string runeFileEnd(const Rune& rune) { return std::string(rune.isScript() ? kScriptFile : kRuneFile); }

void Project::finishRunes() {
    for (Rune& rune : runes) {
        if (rune.kind == RuneKind::Screen && rune.path == screenRune && rune.oldHud != Rune::OldHud::None) {
            const std::string shows(rune.oldHud == Rune::OldHud::All ? kStandardHud : kStandardBasics);
            const bool already = std::ranges::any_of(rune.uses, [](const std::string& used) { return used == kStandardHud || used == kStandardBasics; });
            if (!already) rune.uses.push_back(shows);
        }
        rune.oldHud = Rune::OldHud::None; // (of a rune that is not the screen of the project the switch meant nothing)
    }
    // A package a rune names ("@NAME/...") is a package of the project
    auto named = [&](const std::string& path) {
        const size_t slash = path.find('/');
        if (!path.starts_with(kPackageMark) || slash == std::string::npos) return;
        const std::string package = path.substr(1, slash - 1);
        if (std::ranges::find(packages, package) == packages.end()) packages.push_back(package);
    };
    for (const Rune& rune : runes) {
        for (const std::string& used : rune.uses) named(used);
        for (const LogicNode& node : rune.graph.nodes)
            if (node.type == "flow.run_rune" || node.type == "flow.call_script") named(node.param);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Templates and files of packages (Project::packages)
// ---------------------------------------------------------------------------------------------------------------------
namespace {
// Whether a property names templates: the kind Template, or a text that says of which types (PropertyDef::options)
bool namesTemplates(const PropertyDef& def) {
    return def.kind == PropertyKind::Template || (def.kind == PropertyKind::Text && !def.options.empty());
}
const PropertyDef* definitionOf(const AssetTemplate& t, std::string_view key) {
    const BaseTypeDef* type = t.def();
    if (!type) return nullptr;
    const auto def = std::ranges::find(type->properties, key, &PropertyDef::key);
    return def == type->properties.end() ? nullptr : &*def;
}

// A new name for a name, nothing = it stays
using Rename = std::function<std::optional<std::string>(std::string_view)>;

// The names in a text like "Oak 7, Birch 3 | Pine", "Wood 4" or a single one: each through `rename`, first as it stands
// ("Oak 2" may be a name), then without the number at its end
std::string withNames(std::string_view list, const Rename& rename) {
    std::string text;
    for (size_t at = 0; at < list.size();) {
        const size_t end = std::min(list.find_first_of(",|", at), list.size());
        const std::string_view entry = list.substr(at, end - at);
        const size_t from = std::min(entry.find_first_not_of(' '), entry.size());
        size_t       to = entry.find_last_not_of(' ') + 1; // (npos + 1 = 0: only spaces)
        std::optional<std::string> name;
        if (to > from) {
            name = rename(entry.substr(from, to - from));
            const size_t space = entry.substr(0, to).rfind(' ');
            double count = 0;
            if (!name && space != std::string_view::npos && space > from &&
                parseNumberText(entry.substr(space + 1, to - space - 1), count)) {
                to = entry.find_last_not_of(' ', space) + 1;
                name = rename(entry.substr(from, to - from));
            }
        }
        text += name ? std::string(entry.substr(0, from)) + *name + std::string(entry.substr(to)) : std::string(entry);
        if (end < list.size()) text += list[end];
        at = end + 1;
    }
    return text;
}

// ... in all properties of a template that name others
void renameIn(AssetTemplate& t, const Rename& rename) {
    for (TemplateProperty& p : t.properties) {
        if (p.text.empty()) continue;
        const PropertyDef* def = definitionOf(t, p.name);
        if (def && def->kind == PropertyKind::Template) p.text = rename(p.text).value_or(p.text);
        else if (def && namesTemplates(*def)) p.text = withNames(p.text, rename);
    }
}
// ... and in the nodes of a graph (templates and items)
void renameIn(LogicGraph& graph, const Rename& rename) {
    for (LogicNode& node : graph.nodes) {
        if (std::ranges::all_of(node.values, [](const PinValue& v) { return v.text.empty(); })) continue;
        const std::vector<PinDef> pins = graph.inputs(node);
        for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i)
            if ((pins[i].type == PinType::Template || pins[i].type == PinType::Item) && !node.values[i].text.empty())
                node.values[i].text = rename(node.values[i].text).value_or(node.values[i].text);
    }
}

// The properties a template that stands in for one of a package says itself: what differs from that one. While the
// package is missing: what its file said, and what was changed since
std::vector<std::string> ownValues(const AssetTemplate& t) {
    std::vector<std::string> names;
    for (const TemplateProperty& p : t.properties) {
        bool own = false;
        if (t.theirs) {
            const TemplateProperty* theirs = t.theirs->find(p.name);
            own = !theirs || theirs->value != p.value || theirs->text != p.text;
        } else {
            const PropertyDef* def = definitionOf(t, p.name);
            own = !def || p.value != def->value || !p.text.empty() ||
                  std::ranges::any_of(t.given, [&](const std::string& given) { return t.keyOf(given) == p.name; });
        }
        if (own) names.push_back(p.name);
    }
    return names;
}

// "@PACKAGE/FILE" is there: in its folder, or a built-in package brings it
bool hasPackageFile(const Project& project, const std::string& file) {
    if (!project.embeddedModel(file).empty()) return true;
    if (std::ranges::any_of(project.images, [&](const auto& image) { return image.first == file; })) return true;
    const char* folder = isImageFileName(file) ? "images" : isModelFileName(file) ? "models" : isSoundFileName(file) ? "sounds" : nullptr;
    std::error_code ec;
    return folder && fs::exists(projectFilePath({}, folder, file), ec);
}

// Takes away what loadPackages brought: the editor loads them again after a change
void dropPackageThings(Project& p) {
    for (AssetTemplate& t : p.templates)
        if (t.theirs) t.given = ownValues(t);
    std::erase_if(p.templates, [](const AssetTemplate& t) { return t.ofPackage(); });
    for (TemplateType& type : p.types) { // (a type its own templates have stays: it is the project's then, as in its file)
        if (type->package.empty() || std::ranges::none_of(p.templates, [&](const AssetTemplate& t) { return t.type == type; })) continue;
        BaseTypeDef own = *type;
        own.package.clear();
        const TemplateType next = std::make_shared<const BaseTypeDef>(std::move(own));
        for (AssetTemplate& t : p.templates)
            if (t.type == type) t.type = next;
        type = next;
    }
    std::erase_if(p.types, [](const TemplateType& type) { return !type->package.empty(); });
    std::erase_if(p.images, [](const auto& image) { return image.first.starts_with(kPackageMark); });
    std::erase_if(p.embeddedModels, [](const auto& model) { return model.first.starts_with(kPackageMark); });
    for (Project::Language& language : p.languages) language.texts.resize(std::min(language.own, language.texts.size()));
    std::erase_if(p.languages, [](const Project::Language& l) { return l.own == 0 && !l.emptied; });
}

// Templates, types and files of the packages into the project, under their marked names. What a template of a package
// names is its neighbour there; if the project has a stand-in for that one, it names the stand-in
void takePackageTemplates(Project& p, std::vector<std::pair<std::string, Project>>& loaded) {
    std::map<std::string, std::string, std::less<>> standIns; // "@PACKAGE/NAME", name in the project
    for (AssetTemplate& t : p.templates) {
        if (t.replaces.empty()) continue;
        t.theirs = nullptr;
        standIns.try_emplace(t.replaces, t.name);
    }
    std::vector<AssetTemplate> brought;
    for (auto& [name, package] : loaded) {
        const std::string prefix = std::format("{}{}/", kPackageMark, name);
        for (auto& [file, bytes] : package.images) p.images.emplace_back(prefix + file, std::move(bytes));
        for (const auto& [file, bytes] : package.embeddedModels) p.embeddedModels.emplace_back(prefix + file, bytes);
        // A type of its own: the one of the project goes before, if that has one with the same key
        for (const TemplateType& type : package.types) {
            TemplateType known = p.findType(type->key);
            if (!known) {
                BaseTypeDef def = *type;
                def.package = name;
                known = p.types.emplace_back(std::make_shared<const BaseTypeDef>(std::move(def)));
            }
            for (AssetTemplate& t : package.templates)
                if (t.type == type) t.type = known, t.fillDefaults();
        }
        const Rename marked = [&](std::string_view thing) -> std::optional<std::string> {
            const bool        own = std::ranges::any_of(package.templates, [&](const AssetTemplate& t) { return t.name == thing; });
            const std::string full = own ? prefix + std::string(thing) : std::string(thing);
            const auto        instead = standIns.find(full);
            return instead != standIns.end() ? std::optional(instead->second) : own ? std::optional(full) : std::nullopt;
        };
        for (AssetTemplate& t : package.templates) {
            renameIn(t, marked);
            for (TemplateProperty& property : t.properties) { // a rune, an image, a model, a sound of the package
                if (property.text.empty() || property.text.starts_with(kPackageMark)) continue;
                const PropertyDef* def = definitionOf(t, property.name);
                if (def && namesTemplates(*def)) continue;
                const std::string there = prefix + property.text;
                if (def && def->kind == PropertyKind::Rune ? p.findRune(there) != nullptr
                    : def && def->kind == PropertyKind::Sound ? hasPackageFile(p, there + ".wav")
                                                              : (isImageFileName(there) || isModelFileName(there)) && hasPackageFile(p, there))
                    property.text = there;
            }
        }
        for (AssetTemplate& t : package.templates) {
            t.name = prefix + t.name;
            if (!standIns.contains(t.name)) {
                brought.push_back(std::move(t));
                continue;
            }
            const auto theirs = std::make_shared<const AssetTemplate>(std::move(t));
            for (AssetTemplate& own : p.templates) {
                if (own.replaces != theirs->name || own.base != theirs->base) continue;
                own.theirs = theirs;
                for (const TemplateProperty& property : theirs->properties) {
                    if (std::ranges::any_of(own.given, [&](const std::string& given) { return own.keyOf(given) == property.name; })) continue;
                    own.set(property.name, property.value);
                    own.setText(property.name, property.text);
                }
            }
        }
    }
    std::ranges::move(brought, std::back_inserter(p.templates));
}

// The nodes of the runes: those of a package name templates, images and sounds of it without its mark, those of the
// project may still name a template it has a stand-in for
void takePackageNames(Project& p) {
    for (const AssetTemplate& t : p.templates)
        if (!t.replaces.empty()) p.renameTemplateReferences(t.replaces, t.name);
    std::string prefix;    // of the package looked at last (they stand one after the other)
    bool        more = false; // it brings more than runes
    for (Rune& rune : p.packageRunes) {
        if (const std::string own = rune.path.substr(0, rune.path.find('/') + 1); own != prefix) {
            prefix = own;
            std::error_code ec;
            const fs::path dir = packagesDir() / pathOf(prefix.substr(1, prefix.size() - 2));
            auto           begins = [&](std::string_view name) { return name.starts_with(prefix); };
            more = std::ranges::any_of(p.templates, [&](const AssetTemplate& t) { return begins(t.name) || begins(t.replaces); }) ||
                   std::ranges::any_of(p.images, [&](const auto& image) { return begins(image.first); }) ||
                   fs::exists(dir / "images", ec) || fs::exists(dir / "sounds", ec);
        }
        if (!more) continue;
        renameIn(rune.graph, [&](std::string_view name) -> std::optional<std::string> {
            const int at = p.templateIndex(name.starts_with(kPackageMark) ? std::string(name) : prefix + std::string(name));
            return at < 0 ? std::nullopt : std::optional(p.templates[(size_t)at].name);
        });
        for (LogicNode& node : rune.graph.nodes) {
            if (std::ranges::all_of(node.values, [](const PinValue& v) { return v.text.empty(); })) continue;
            const std::vector<PinDef> pins = rune.graph.inputs(node);
            for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i) {
                std::string& text = node.values[i].text;
                if (pins[i].type != PinType::Text || text.empty() || text.starts_with(kPackageMark)) continue;
                const std::string there = prefix + text;
                if (std::string_view(pins[i].key) == "sound" ? hasPackageFile(p, there + ".wav") : isImageFileName(there) && hasPackageFile(p, there))
                    text = there;
            }
        }
    }
}
} // namespace

void Project::loadPackages() {
    packageRunes.clear();
    packageRuneTexts.clear();
    dropPackageThings(*this);
    std::vector<std::pair<std::string, Project>> loaded; // (their templates and files, below)
    for (const std::string& name : packages) {
        if (name == this->name) continue; // (not itself)
        std::optional<Project> package = Project::package(name);
        if (!package) {
            if (problem.empty()) problem = trKey("A package this project uses is missing - what it brings (e.g. the menu) is not there.");
            continue;
        }
        if (problem.empty()) problem = package->problem;
        for (Rune& rune : package->runes) {
            // (what a rune of the package uses or runs is a rune of the package too, unless it names another one)
            auto ofPackage = [&](std::string& path) {
                if (!path.empty() && !path.starts_with(kPackageMark)) path = std::format("{}{}/{}", kPackageMark, name, path);
            };
            packageRuneTexts.push_back(runeFileText(rune)); // (as its file says it: before the names get the mark)
            for (std::string& used : rune.uses) ofPackage(used);
            for (LogicNode& node : rune.graph.nodes)
                if (node.type == "flow.run_rune" || node.type == "flow.call_script") ofPackage(node.param);
            rune.path = std::format("{}{}/{}", kPackageMark, name, rune.path);
            packageRunes.push_back(std::move(rune));
        }
        for (Language& theirs : package->languages) { // the project's own texts come first
            auto mine = std::ranges::find(languages, theirs.code, &Language::code);
            if (mine == languages.end()) {
                theirs.own = 0; // (none of them is the project's: saving it does not write them)
                languages.push_back(std::move(theirs));
            } else mine->texts.insert(mine->texts.end(), theirs.texts.begin(), theirs.texts.end());
        }
        if (std::ranges::none_of(loaded, [&](const auto& other) { return other.first == name; }))
            loaded.emplace_back(name, std::move(*package));
    }
    takePackageTemplates(*this, loaded);
    refreshParts();
    takePackageNames(*this); // (after refreshParts: only now "Run a rune" knows its pins)
}

std::vector<std::string> Project::missingTemplates() const {
    std::vector<std::string> missing;
    auto check = [&](std::string_view name) {
        if (!name.starts_with(kPackageMark) || templateIndex(name) >= 0) return;
        if (std::ranges::find(missing, name) == missing.end()) missing.emplace_back(name);
    };
    check(landscape);
    for (const ProjectSetting& setting : settings) check(std::string_view(setting.sets).substr(0, std::min(setting.sets.rfind('.'), setting.sets.size())));
    for (const AssetTemplate& t : templates) {
        if (!t.replaces.empty() && !t.theirs) missing.push_back(t.replaces);
        const BaseTypeDef* type = t.def();
        for (const TemplateProperty& p : t.properties)
            if (!p.text.empty() && type)
                for (const PropertyDef& def : type->properties)
                    if (def.key == p.name && namesTemplates(def))
                        withNames(p.text, [&](std::string_view entry) -> std::optional<std::string> {
                            if (templateIndex(entry) >= 0) return std::string(entry); // ("Oak 2": the name, not a count)
                            const size_t space = entry.rfind(' ');
                            double count = 0;
                            if (space == std::string_view::npos || !parseNumberText(entry.substr(space + 1), count)) check(entry);
                            return std::nullopt;
                        });
    }
    for (const Rune& rune : runes)
        for (const LogicNode& node : rune.graph.nodes) {
            const std::vector<PinDef> pins = rune.graph.inputs(node);
            for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i)
                if (pins[i].type == PinType::Template || pins[i].type == PinType::Item) check(node.values[i].text);
        }
    return missing;
}

void Project::takeStandIns(Scene& scene) const {
    for (const AssetTemplate& t : templates) {
        if (t.replaces.empty()) continue;
        if (scene.landscape == t.replaces) scene.landscape = t.name;
        for (SceneEntity& e : scene.entities) {
            if (e.templateName == t.replaces) e.templateName = t.name;
            if (e.material == t.replaces) e.material = t.name;
        }
    }
}

void Rune::readHead() {
    const ScriptHead head = scriptHead(script);
    kind = head.screen ? RuneKind::Screen : RuneKind::Logic;
    screen.pointer = head.pointer;
}

void Project::refreshParts() {
    // The functions of the scripts: read again only when a text has changed. With errors in it those from before stay,
    // so the nodes that call them keep their pins and links until it works again
    std::vector<RunePart> functions;
    for (std::vector<Rune>* all : {&runes, &packageRunes})
        for (Rune& script : *all) {
            if (!script.isScript()) continue;
            script.readHead();
            std::vector<ScriptFunction> offered;
            if (script.functionsOf != script.script && scriptFunctions(script.script, offered)) {
                script.uses.clear(); // (what its text names: use "PATH", call("PATH"))
                const ScriptLinks links = scriptLinks(script.script);
                for (const auto* paths : {&links.uses, &links.calls})
                    for (const auto& [path, line] : *paths) script.uses.push_back(scriptPath(script.path, path));
                script.functions.clear();
                for (const ScriptFunction& f : offered) {
                    RunePart part{.path = f.name, .values = f.values};
                    const EventValues values = parseEventValues(f.values);
                    for (const PinDef& pin : values.in)
                        part.inputs.push_back({.name = pin.key, .type = pin.type, .pin = LogicVariable::Pin::Input});
                    for (const PinDef& pin : values.out)
                        part.outputs.push_back({.name = pin.key, .type = pin.type, .pin = LogicVariable::Pin::Output});
                    script.functions.push_back(std::move(part));
                }
                script.functionsOf = script.script;
            }
            if (script.kind != RuneKind::Logic) continue; // (a screen is one program: "Trigger custom event" reaches them)
            for (RunePart part : script.functions) {
                part.path = script.path + kScriptFunctionMark + part.path; // (now: the script may have been renamed)
                functions.push_back(std::move(part));
            }
        }
    for (std::vector<Rune>* all : {&runes, &packageRunes})
        for (Rune& rune : *all) {
            std::vector<RunePart> parts;
            if (rune.kind == RuneKind::Logic) parts = functions;
            for (const std::vector<Rune>* others : {&runes, &packageRunes})
                for (const Rune& other : *others) {
                    if (other.kind != rune.kind || other.path == rune.path || other.isScript()) continue;
                    RunePart part{.path = other.path, .exits = runeExits(other.graph)};
                    // (a rune of a package names its neighbours without the mark: "@NAME/" is added when it is loaded)
                    for (const LogicVariable& v : other.graph.variables)
                        if (v.pin != LogicVariable::Pin::None)
                            (v.pin == LogicVariable::Pin::Input ? part.inputs : part.outputs).push_back(v);
                    parts.push_back(std::move(part));
                }
            rune.graph.setParts(std::move(parts)); // (with the lines of its file that waited for these pins)
        }
    refreshEvents();
}

void Project::refreshEvents() {
    // The custom events of a rune, and the runes its graph is put together with (graphOf): there it finds the others
    struct Known {
        std::vector<std::pair<std::string, std::string>> events; // name, values
        std::vector<std::string>                         others, all; // (all: with itself and those of the others)
        bool                                             asks = false;
    };
    std::map<std::string, Known> known;
    bool                         any = false; // (most projects have no event with values: nothing to do)
    for (const std::vector<Rune>* all : {&runes, &packageRunes})
        for (const Rune& rune : *all) {
            Known& k = known[rune.path];
            k.others = rune.uses;
            for (const RunePart& f : rune.functions) { // (of a script: "Trigger custom event" reaches them too)
                k.events.push_back({f.path, f.values});
                any = any || !f.values.empty();
            }
            for (const LogicNode& node : rune.graph.nodes) {
                if (node.type == "event.custom" && !node.values.empty()) k.events.push_back({node.values[0].text, node.param});
                else if (node.type == "flow.run_rune") k.others.push_back(node.param);
                else if (node.type == "flow.trigger" || node.type == "flow.give_back") k.asks = true;
                else continue;
                any = any || (!node.param.empty() && node.type != "flow.run_rune");
            }
        }
    if (!any) return;
    for (auto& [path, k] : known) {
        k.all = {path};
        for (size_t i = 0; i < k.all.size(); ++i) // (grows while it runs)
            if (const auto it = known.find(k.all[i]); it != known.end())
                for (const std::string& other : it->second.others)
                    if (std::ranges::find(k.all, other) == k.all.end()) k.all.push_back(other);
    }
    for (std::vector<Rune>* all : {&runes, &packageRunes})
        for (Rune& rune : *all) {
            if (!known[rune.path].asks) continue;
            // By the name of the event, the nearest rune first: its own and those it is put together with, then those of
            // the runes it is a part of (a part may trigger an event of the whole or of another part)
            std::map<std::string, std::string> values;
            auto take = [&](const Known& from) {
                for (const std::string& path : from.all)
                    if (const auto it = known.find(path); it != known.end())
                        for (const auto& [name, text] : it->second.events) values.try_emplace(name, text);
            };
            take(known[rune.path]);
            for (const auto& [path, k] : known)
                if (path != rune.path && std::ranges::find(k.all, rune.path) != k.all.end()) take(k);
            for (LogicNode& node : rune.graph.nodes) {
                if ((node.type != "flow.trigger" && node.type != "flow.give_back") || node.values.empty()) continue;
                const auto it = values.find(node.values[0].text);
                if (it != values.end() && it->second != node.param && parseEventValues(it->second).error.empty())
                    rune.graph.setPinText(node, it->second);
            }
        }
}

std::vector<std::string> Project::installedPackages() {
    std::vector<std::string> names{std::string(kStandardPackage), std::string(kNaturePackage)};
    std::error_code ec;
    for (fs::directory_iterator it(packagesDir(), ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = utf8Of(it->path().filename());
        if (packageHasFolder(name) && std::ranges::find(names, name) == names.end()) names.push_back(name);
    }
    std::sort(names.begin() + 2, names.end());
    return names;
}

bool Project::packageHasFolder(std::string_view name) {
    std::error_code ec;
    if (!isRuneName(name)) return false;
    const fs::path dir = packagesDir() / pathOf(name);
    return fs::is_directory(dir / "runes", ec) || fs::exists(dir / "templates.txt", ec);
}

namespace {
// A rune of a package as its file names it: without the mark and the name of the package, also in what it uses, runs
// and names (a template: takePackageNames, the project may have one that stands in for it)
Rune withoutPackageMark(Rune rune, std::string_view package, const Project& project) {
    const std::string prefix = std::format("{}{}/", kPackageMark, package);
    auto strip = [&](std::string& path) {
        if (path.starts_with(prefix)) path.erase(0, prefix.size());
    };
    strip(rune.path);
    for (std::string& used : rune.uses) strip(used);
    for (LogicNode& node : rune.graph.nodes)
        if (node.type == "flow.run_rune" || node.type == "flow.call_script") strip(node.param);
    for (LogicNode& node : rune.graph.nodes) {
        const std::vector<PinDef> pins = rune.graph.inputs(node);
        for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i) {
            if (pins[i].type == PinType::Template || pins[i].type == PinType::Item)
                for (const AssetTemplate& t : project.templates)
                    if (t.name == node.values[i].text && !t.replaces.empty()) node.values[i].text = t.replaces;
            strip(node.values[i].text);
        }
    }
    return rune;
}
} // namespace

bool Project::savePackages(std::string& error) {
    for (size_t i = 0; i < packageRunes.size() && i < packageRuneTexts.size(); ++i) {
        const std::string& path = packageRunes[i].path; // "@NAME/PATH"
        const size_t slash = path.find('/');
        if (slash == std::string::npos) continue;
        const std::string package = path.substr(1, slash - 1);
        const Rune rune = withoutPackageMark(packageRunes[i], package, *this);
        const std::string text = runeFileText(rune);
        if (text == packageRuneTexts[i] || !packageHasFolder(package)) continue;
        const fs::path file = packagesDir() / pathOf(package) / "runes" / pathOf(rune.path + runeFileEnd(rune));
        if (!writeAtomic(file, text, error)) return false;
        packageRuneTexts[i] = text;
    }
    return true;
}

int Project::writePackage(std::string_view name, std::string_view folder, std::vector<std::string>& outside, std::string& error) const {
    if (name.empty() || name.find_first_of("/\\@\"") != std::string_view::npos) return error = "a package needs a name without / and @", -1;
    const std::string prefix = folder.empty() ? std::string() : std::string(folder) + "/";
    const fs::path runesDir = packagesDir() / pathOf(name) / "runes";
    std::error_code ec;
    int written = 0;
    std::vector<std::string> texts; // the texts of the runes written (which translations go with them)
    for (const Rune& mine : runes) {
        if (!mine.path.starts_with(prefix)) continue;
        Rune rune = mine;
        // What it uses or runs in the folder is its neighbour in the package; anything else of the project stays behind
        auto neighbour = [&](std::string& path) {
            if (path.empty() || path.starts_with(kPackageMark)) return;
            if (path.starts_with(prefix)) path.erase(0, prefix.size());
            else if (std::ranges::find(outside, path) == outside.end()) outside.push_back(path);
        };
        neighbour(rune.path);
        for (std::string& used : rune.uses) {
            const std::string before = used;
            neighbour(used);
            if (rune.isScript() && used != before) renameInScript(rune.script, before, used);
        }
        for (LogicNode& node : rune.graph.nodes)
            if (node.type == "flow.run_rune" || node.type == "flow.call_script") neighbour(node.param);
        const fs::path file = runesDir / pathOf(rune.path + runeFileEnd(rune));
        fs::create_directories(file.parent_path(), ec);
        if (!writeAtomic(file, runeFileText(rune), error)) return -1;
        ++written;
        for (const LogicNode& node : rune.graph.nodes)
            for (const PinValue& value : node.values)
                if (!value.text.empty()) texts.push_back(value.text);
    }
    // The templates of the folder with everything they say, their types, and the files they and the runes name
    Project package;
    for (const AssetTemplate& t : templates) {
        if (t.ofPackage() || (!folder.empty() && t.folder != folder && !t.folder.starts_with(prefix))) continue;
        AssetTemplate copy = t;
        copy.replaces.clear(); // (it stands on its own there)
        copy.folder.clear();
        if (t.type && !package.findType(t.base)) package.types.push_back(t.type);
        package.templates.push_back(std::move(copy));
        ++written;
    }
    auto takeFile = [&](const std::string& file) {
        const char* kind = isImageFileName(file) ? "images" : isModelFileName(file) ? "models" : isSoundFileName(file) ? "sounds" : nullptr;
        if (!kind || file.starts_with(kPackageMark)) return;
        const fs::path from = projectFilePath(this->name, kind, file), to = packagesDir() / pathOf(name) / kind;
        if (!fs::is_regular_file(from, ec)) return;
        fs::create_directories(to, ec);
        fs::copy_file(from, to / pathOf(file), fs::copy_options::overwrite_existing, ec);
    };
    for (AssetTemplate& t : package.templates) {
        renameIn(t, [&](std::string_view named) -> std::optional<std::string> { // (one that stays behind)
            if (templateIndex(named) >= 0 && !named.starts_with(kPackageMark) && package.templateIndex(named) < 0 &&
                std::ranges::find(outside, named) == outside.end())
                outside.emplace_back(named);
            return std::nullopt;
        });
        for (const TemplateProperty& p : t.properties)
            if (!p.text.empty()) takeFile(p.text), takeFile(p.text + ".wav"); // (a sound is named without its ending)
    }
    for (const std::string& text : texts) takeFile(text), takeFile(text + ".wav");
    if (written == 0) error = "no runes or templates in this folder";
    if (written == 0) return -1;
    if (!package.templates.empty()) {
        fs::create_directories(packagesDir() / pathOf(name), ec);
        if (!writeAtomic(packagesDir() / pathOf(name) / "templates.txt", package.templatesText(), error)) return -1;
    }
    // The project's own words for the texts of these runes go with them (the package's lang/CODE.txt)
    for (const Language& language : languages) {
        std::string text = "# best3dgame language file of a package: the texts its screen runes draw\n"
                           "# (lines \"English\" = \"Translation\", as assets/lang)\n";
        bool any = false;
        for (size_t i = 0; i < language.own && i < language.texts.size(); ++i)
            if (std::ranges::find(texts, language.texts[i].first) != texts.end()) {
                text += std::format("{} = {}\n", quoteText(language.texts[i].first), quoteText(language.texts[i].second));
                any = true;
            }
        if (!any) continue;
        const fs::path dir = packagesDir() / pathOf(name) / "lang";
        fs::create_directories(dir, ec);
        if (!writeAtomic(dir / pathOf(language.code + ".txt"), text, error)) return -1;
    }
    return written;
}

// The graph a rune runs with: its own and those of the runes it uses or runs ("Run a rune"), and theirs
LogicGraph Project::graphOf(const Rune& rune, std::vector<GraphSource>* sources, std::vector<const Rune*>* scripts) const {
    // The runes a graph runs, and the flows "This rune is run" named after their rune (so the caller finds them)
    // ... and its pins are its own: named "RUNE:NAME" here, so that two runes may both have an input "x"
    auto prepared = [&rune](const Rune& r, std::vector<std::string>& open) {
        LogicGraph graph = r.graph;
        for (LogicVariable& v : graph.variables) {
            if (v.pin == LogicVariable::Pin::None) continue;
            const std::string before = v.name;
            v.owner = r.path;
            v.name = r.path + ":" + before;
            for (LogicNode& node : graph.nodes) {
                if (node.param == before && findNodeDef(node.type) && nodeUsesVariable(findNodeDef(node.type)->kind))
                    node.param = v.name;
                if (node.type == "flow.run_rune" && v.size > 1) // (a list pin of a rune it runs names this list)
                    for (PinValue& value : node.values)
                        if (value.text == before) value.text = v.name;
            }
        }
        bool entry = false;
        for (LogicNode& node : graph.nodes) {
            if (node.type == "flow.run_rune" && !node.param.empty()) open.push_back(node.param);
            else if (node.type == "event.run" || node.type == "flow.run_exit") node.param = r.path;
            entry = entry || node.type == "event.run";
        }
        // (a rune without a flow "This rune is run" can be run all the same - it does nothing yet: so the graph
        // knows it, LogicGraph::canRun, and a building block that is still empty is no error where it is used)
        if (!entry && &r != &rune) graph.add("event.run", 0, 0, r.path);
        return graph;
    };
    // What belongs to a rune, read from the text of a script (Rune::uses of one is only as new as refreshParts)
    auto usesOf = [](const Rune& r) {
        if (!r.isScript()) return r.uses;
        std::vector<std::string> paths;
        const ScriptLinks        links = scriptLinks(r.script);
        for (const auto* named : {&links.uses, &links.calls})
            for (const auto& [path, line] : *named) paths.push_back(scriptPath(r.path, path));
        return paths;
    };
    std::vector<std::string> open = usesOf(rune);
    if (scripts && rune.isScript()) scripts->push_back(&rune);
    LogicGraph graph = prepared(rune, open);
    graph.templates = templateTableOf(templates);
    if (sources) sources->assign(1, {rune.path, 0});
    std::vector<std::string> done{rune.path};
    while (!open.empty() && (int)done.size() <= kMaxRuneUses) {
        const std::string path = std::move(open.front());
        open.erase(open.begin());
        if (std::ranges::find(done, path) != done.end()) continue; // (each once, also when runes use each other)
        done.push_back(path);
        const Rune* part = findRune(path);
        if (!part || (part->isScript() && !scripts)) continue; // (missing: the editor says so)
        if (part->kind != rune.kind && !(part->isScript() && scriptHead(part->script).shared)) continue; // (of another kind)
        const std::vector<std::string> uses = usesOf(*part);
        open.insert(open.end(), uses.begin(), uses.end());
        if (part->isScript()) {
            scripts->push_back(part);
            continue;
        }
        const uint32_t offset = graph.merge(prepared(*part, open));
        if (sources) sources->push_back({part->path, offset});
    }
    if ((int)done.size() > kMaxRuneUses && std::ranges::any_of(open, [&](const std::string& p) { return std::ranges::find(done, p) == done.end(); }))
        logInfo("Rune \"{}\": made of more than {} runes and scripts - \"{}\" and what comes after it is left out", rune.path, kMaxRuneUses, open.front());
    // (the graph has everything itself now: a rune that is missing shows as an error. The functions of scripts are not
    // in it, their nodes still need to know the pins)
    std::erase_if(graph.parts, [](const RunePart& p) { return p.path.find(kScriptFunctionMark) == std::string::npos; });
    return graph;
}

LogicProgram Project::compileRune(const Rune& rune, std::vector<LogicError>& errors, std::vector<std::string> texts) const {
    std::vector<GraphSource> runesOf;
    std::vector<const Rune*> scripts;
    LogicGraph               graph = graphOf(rune, &runesOf, &scripts);
    if (scripts.empty()) return compileLogic(graph, context(), errors, std::move(texts), rune.side());
    ScriptSet set{.main = rune.path};
    for (const Rune* script : scripts) set.scripts.push_back({script->path, script->script});
    for (const GraphSource& source : runesOf) set.runes.push_back(source.path);
    return compileScript(set, std::move(graph), context(), errors, std::move(texts), rune.side());
}

std::string_view runeKindKey(RuneKind kind) {
    switch (kind) {
    case RuneKind::Character: return "character";
    case RuneKind::Camera: return "camera";
    case RuneKind::Screen: return "screen";
    case RuneKind::Logic: break;
    }
    return "logic";
}

const char* runeKindName(RuneKind kind) {
    switch (kind) {
    case RuneKind::Character: return trKey("Character");
    case RuneKind::Camera: return trKey("Camera");
    case RuneKind::Screen: return trKey("Screen");
    case RuneKind::Logic: break;
    }
    return trKey("Logic");
}

std::vector<std::string> Project::runesOfKind(RuneKind kind) const {
    std::vector<std::string> paths;
    for (const Rune& r : runes)
        if (r.kind == kind) paths.push_back(r.path);
    return paths;
}

std::vector<std::string> Project::usableRunes(RuneKind kind, std::string_view except, bool scripts) const {
    std::vector<std::string> paths;
    for (const std::vector<Rune>* all : {&runes, &packageRunes})
        for (const Rune& r : *all)
            if (r.kind == kind && r.path != except && (scripts || !r.isScript())) paths.push_back(r.path);
    return paths;
}

// A screen rune as a match gets it: its whole graph, and what the texts it draws are called in other languages
ScreenStyle Project::screenStyle(const Rune& rune) const { return screenStyle(rune, nullptr); }

ScreenStyle Project::screenStyle(const Rune& rune, std::vector<GraphSource>* sources) const {
    ScreenStyle style = rune.screen;
    style.name = rune.path;
    std::vector<GraphSource> parts;
    std::vector<const Rune*> scripts;
    style.graph = graphOf(rune, sources ? sources : &parts, &scripts);
    if (!scripts.empty()) {
        style.scripts.main = rune.path;
        for (const GraphSource& source : sources ? *sources : parts) style.scripts.runes.push_back(source.path);
        for (const Rune* script : scripts) style.addScript(script->path, script->script);
    }
    std::vector<std::string_view> drawn; // the texts of its nodes (names of values and buttons too: they rarely differ)
    for (const LogicNode& node : style.graph.nodes)
        for (const PinValue& value : node.values)
            if (!value.text.empty()) drawn.push_back(value.text);
    drawn.insert(drawn.end(), style.scriptTexts.begin(), style.scriptTexts.end());
    // Names and texts of templates it shows ("Text of the template")
    if (std::ranges::find(style.graph.nodes, "template.text", &LogicNode::type) != style.graph.nodes.end() || !scripts.empty())
        for (const AssetTemplate& t : templates) {
            drawn.push_back(t.name);
            for (const TemplateProperty& p : t.properties)
                if (!p.text.empty()) drawn.push_back(p.text);
        }
    // A title screen reads the label and choices of world settings dynamically.
    for (const auto& setting : settings) {
        if (std::ranges::find(drawn, "world:" + setting.name) == drawn.end()) continue;
        drawn.push_back(setting.name);
        for (const auto& option : setting.options) drawn.push_back(option.label);
    }
    for (const Language& language : languages)
        for (const auto& [english, text] : language.texts)
            if (std::ranges::find(drawn, english) != drawn.end() &&
                std::ranges::none_of(style.translations, [&](const ScreenStyle::Translation& t) {
                    return t.language == language.code && t.english == english;
                }))
                style.translations.push_back({language.code, english, text});
    return style;
}

PlayStyles Project::playStyles(std::string_view mapCharacter, std::string_view mapCamera) const {
    PlayStyles styles;
    styles.characters.clear();
    styles.cameras.clear();
    styles.commands = commands; // (with what the language files call their names)
    const auto named = [&](const std::string& own, std::vector<std::pair<std::string, std::string>>& names) {
        names.clear();
        for (const Language& language : languages)
            for (const auto& [english, text] : language.texts)
                if (english == own) {
                    names.emplace_back(language.code, text);
                    break;
                }
    };
    for (CommandStyle& command : styles.commands) named(command.name, command.names);
    styles.texts = texts;
    for (ProjectText& text : styles.texts) named(text.text, text.names);
    auto rune = [&](std::string_view path, RuneKind kind) -> const Rune* {
        const Rune* r = findRune(path);
        return r && r->kind == kind ? r : nullptr;
    };
    // The default first: the map's, otherwise the project's, otherwise free movement / first person
    const Rune* character = rune(mapCharacter, RuneKind::Character);
    if (!character) character = rune(characterRune, RuneKind::Character);
    styles.characters.push_back(character ? character->character : CharacterStyle{});
    styles.characters.back().name = character ? character->path : std::string();
    if (character) styles.characters.back().graph = graphOf(*character);
    const Rune* camera = rune(mapCamera, RuneKind::Camera);
    if (!camera) camera = rune(cameraRune, RuneKind::Camera);
    styles.cameras.push_back(camera ? camera->camera : CameraStyle{});
    styles.cameras.back().name = camera ? camera->path : std::string();
    // Then all of them, so the logic can switch to any (the default once more: by its name)
    for (const Rune& r : runes) {
        if (r.kind == RuneKind::Character && styles.characters.size() < 250) {
            styles.characters.push_back(r.character);
            styles.characters.back().name = r.path;
            styles.characters.back().graph = graphOf(r); // what it does per step goes to the clients with it
        } else if (r.kind == RuneKind::Camera && styles.cameras.size() < 250) {
            styles.cameras.push_back(r.camera);
            styles.cameras.back().name = r.path;
            styles.cameras.back().graph = graphOf(r); // what it does per frame goes to the clients with it
        }
    }
    if (camera) styles.cameras.front().graph = graphOf(*camera);
    if (const Rune* hud = rune(screenRune, RuneKind::Screen)) styles.screen = screenStyle(*hud);
    return styles;
}

bool Project::runsInProject(std::string_view path) const {
    return std::find(projectRunes.begin(), projectRunes.end(), path) != projectRunes.end();
}

void Project::setRunsInProject(std::string_view path, bool runs) {
    std::erase(projectRunes, std::string(path));
    if (runs) projectRunes.emplace_back(path);
}

std::vector<std::string> Project::matchRunes(std::string_view mapRune) const {
    std::vector<std::string> paths;
    for (const std::string& path : projectRunes) // (a character or camera named here by mistake does not run)
        if (const Rune* r = findRune(path); !r || r->kind == RuneKind::Logic) paths.push_back(path);
    if (const Rune* r = findRune(mapRune); !mapRune.empty() && !runsInProject(mapRune) && (!r || r->kind == RuneKind::Logic))
        paths.emplace_back(mapRune);
    return paths;
}

std::string Rune::name() const {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}
std::string Rune::folder() const {
    const size_t slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

bool isRuneName(std::string_view name) {
    if (name.empty() || name == "." || name == ".." || name.size() > 60) return false;
    for (char c : name)
        if (std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20) return false;
    return name.front() != ' ' && name.back() != ' ' && name.back() != '.';
}

std::string pathName(std::string_view path) {
    const size_t slash = path.rfind('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}
std::string pathFolder(std::string_view path) {
    const size_t slash = path.rfind('/');
    return slash == std::string_view::npos ? std::string() : std::string(path.substr(0, slash));
}

std::string runePath(std::string_view folder, std::string_view name) {
    return folder.empty() ? std::string(name) : std::string(folder) + "/" + std::string(name);
}

std::string Project::sceneFolder(std::string_view scene) const {
    for (const auto& [name, folder] : sceneFolders)
        if (name == scene) return folder;
    return {};
}

void Project::setSceneFolder(std::string_view scene, std::string_view folder) {
    std::erase_if(sceneFolders, [&](const auto& entry) { return entry.first == scene; });
    if (!folder.empty()) sceneFolders.emplace_back(scene, folder);
}

Rune* Project::findRune(std::string_view path) {
    for (Rune& r : path.starts_with(kPackageMark) ? packageRunes : runes)
        if (r.path == path) return &r;
    return nullptr;
}
const Rune* Project::findRune(std::string_view path) const { return const_cast<Project*>(this)->findRune(path); }

void Project::sortRunes() {
    std::sort(runes.begin(), runes.end(), [](const Rune& a, const Rune& b) { return a.path < b.path; });
    std::sort(assets.begin(), assets.end(), [](const ProjectAsset& a, const ProjectAsset& b) { return a.path < b.path; });
    // Every folder something lies in is a folder, and so is every folder above a folder
    std::vector<std::string> all = runeFolders;
    for (const Rune& r : runes)
        if (!r.folder().empty()) all.push_back(r.folder());
    for (const ProjectAsset& a : assets)
        if (!pathFolder(a.path).empty()) all.push_back(pathFolder(a.path));
    for (const AssetTemplate& t : templates)
        if (!t.folder.empty()) all.push_back(t.folder);
    for (const auto& [scene, folder] : sceneFolders)
        if (!folder.empty()) all.push_back(folder);
    for (size_t i = 0; i < all.size(); ++i)
        for (size_t slash = all[i].find('/'); slash != std::string::npos; slash = all[i].find('/', slash + 1))
            all.push_back(all[i].substr(0, slash));
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    runeFolders = std::move(all);
}

static std::string templateLines(const Project& p, bool all);
std::string Project::templatesText() const { return templateLines(*this, false); }
std::string Project::matchTemplatesText() const { return templateLines(*this, true); }

// Content of templates.txt; all: with what the packages brought, every value written out (what the clients get)
static std::string templateLines(const Project& p, bool all) {
    std::string text = "# best3dgame templates: assets with properties (base type: enemy, structure, item, recipe, gather, plant, race,\n"
                       "# faction, material, landscape, or a type of the project)\n";
    for (const TemplateType& type : p.types) {
        // (a type of a package goes into the file too if templates of the project have it: the file is read on its own)
        if (!all && !type->package.empty() &&
            std::ranges::none_of(p.templates, [&](const AssetTemplate& t) { return t.type == type && !t.ofPackage(); }))
            continue;
        text += std::format("type {} {}{}\n", quoteText(type->key), quoteText(type->name), type->placed ? " placed" : "");
        for (const PropertyDef& def : type->properties) {
            text += std::format("field {} {} {} {} {} {} {} {}\n", quoteText(def.key), propertyKindKey(def.kind),
                                def.kind == PropertyKind::Color ? colorText(def.value) : numberText(def.value),
                                numberText(def.min), numberText(def.max), quoteText(def.unit), quoteText(def.name), quoteText(def.help));
            for (const PropertyOption& option : def.options)
                text += std::format("option {} {}\n", quoteText(option.key), quoteText(option.name));
        }
    }
    for (const AssetTemplate& t : p.templates) {
        if (!all && t.ofPackage()) continue;
        text += std::format("template {} {}\n", quoteText(t.name), t.type ? quoteText(t.base) : t.base);
        const BaseTypeDef* type = t.def();
        const bool standIn = !t.replaces.empty();
        const std::vector<std::string> own = standIn && !all ? ownValues(t) : std::vector<std::string>();
        if (standIn) text += std::format("replaces {}\n", quoteText(t.replaces));
        for (const TemplateProperty& p : t.properties) {
            if (standIn && !all && std::ranges::find(own, p.name) == own.end()) continue;
            PropertyKind kind = PropertyKind::Number; // colors of the base type as "#RRGGBB", models as text
            std::string  option;                     // a choice: the key of the option
            if (type)
                for (const PropertyDef& def : type->properties)
                    if (p.name == def.key) {
                        kind = def.kind;
                        if (kind == PropertyKind::Choice && p.value >= 0 && (size_t)p.value < def.options.size())
                            option = def.options[(size_t)p.value].key;
                    }
            if (propertyHasText(kind)) {
                if (!p.text.empty() || (standIn && !all)) text += std::format("property {} {}\n", quoteText(p.name), quoteText(p.text));
                continue;
            }
            if (kind == PropertyKind::Choice && !option.empty()) {
                text += std::format("property {} {}\n", quoteText(p.name), quoteText(option));
                continue;
            }
            text += std::format("property {} {}\n", quoteText(p.name),
                                kind == PropertyKind::Color ? colorText(p.value) : numberText(p.value));
        }
    }
    return text;
}

std::shared_ptr<const TemplateTable> Project::templateTableOf(std::span<const AssetTemplate> templates) {
    auto table = std::make_shared<TemplateTable>();
    for (const AssetTemplate& t : templates) {
        TemplateTable::Template& row = table->templates.emplace_back(TemplateTable::Template{t.name, t.base, t.replaces, {}});
        const BaseTypeDef* type = t.def();
        for (const TemplateProperty& p : t.properties) {
            TemplateTable::Value value{p.name, {}, p.value, p.text};
            if (type)
                for (const PropertyDef& def : type->properties)
                    if (def.key == p.name) {
                        value.name = def.name, value.image = def.kind == PropertyKind::Image;
                        const auto other = def.kind == PropertyKind::Template ? std::ranges::find(templates, p.text, &AssetTemplate::name)
                                                                              : templates.end();
                        if (other != templates.end()) value.link = (int)(other - templates.begin());
                    }
            row.values.push_back(std::move(value));
        }
    }
    return table;
}

bool Project::parseTemplates(std::string_view text, std::vector<AssetTemplate>& templates, std::string& error) {
    templates.clear();
    return parseTemplateLines(text, templates, error);
}

// Content of project.txt
static std::string projectFileText(const Project& p) {
    std::string projectText = std::format("# best3dgame project\nname {}\n", quoteText(p.name));
    if (!p.map.empty()) // map: a scene from the editor
        projectText += std::format("map {}\n", quoteText(p.map));
    // Without a map: the template that says what a world is made of from its seed, or no world at all (only the screen)
    projectText += std::format("landscape {}\n", p.landscape.empty() ? "none" : quoteText(p.landscape));
    if (!p.commands.empty())
        projectText += "# Keys of the game: what this project calls them, and their standard keys (key alternative gamepad)\n";
    for (const CommandStyle& command : p.commands) projectText += commandLine(command);
    if (!p.texts.empty())
        projectText += "# Texts of the game in the words of this project: text \"ENGLISH\" \"OWN\" (\"\" = say nothing)\n";
    for (const ProjectText& text : p.texts) projectText += projectTextLine(text);
    if (!p.characterRune.empty()) projectText += std::format("character {}\n", quoteText(p.characterRune));
    if (!p.cameraRune.empty()) projectText += std::format("camera {}\n", quoteText(p.cameraRune));
    if (!p.screenRune.empty()) projectText += std::format("screen {}\n", quoteText(p.screenRune));
    projectText += "# Game mode: name and phases (kind: setup, prepare, attack, won, lost); the runes every match runs\n";
    projectText += std::format("mode {}\n", quoteText(p.mode.name));
    // (older versions of the engine brought systems – beds, building, gathering, crafting – a project named here; they
    // are templates of the project now. The empty line tells a project of today from one of then)
    projectText += "features\n";
    for (const ModePhase& phase : p.mode.phases) projectText += std::format("phase {} {}\n", quoteText(phase.name), phaseKindKey(phase.kind));
    if (!p.settings.empty())
        projectText += "# Settings of a world of this project: what whoever creates one chooses (the rules read the number of the\n"
                       "# chosen option, node \"Setting of the world\"): setting NAME STANDARD \"TEXT = NUMBER, ...\", and what the\n"
                       "# number is put into without a rune: sets \"TEMPLATE.field\"\n";
    for (const ProjectSetting& setting : p.settings)
        projectText += std::format("setting {} {} {}{}\n", quoteText(setting.name), numberText(setting.standardValue()),
                                   quoteText(setting.optionsText()),
                                   setting.sets.empty() ? std::string() : " sets " + quoteText(setting.sets));
    projectText += "# Player area of a match: radius in m around the middle of the world (0 = no border), or the setting that says it\n";
    projectText += p.findSetting(p.areaSetting) ? std::format("area {}\n", quoteText(p.areaSetting))
                                                : std::format("area {}\n", p.areaMeters);
    if (p.opponents > 0)
        projectText += "# Computer players who join with the first human and hunt the players (opponents N)\n";
    if (p.opponents > 0) projectText += std::format("opponents {}\n", p.opponents);
    if (p.spawnFar)
        projectText += "# Players start and come back at the spawn point farthest from their opponents (spawn far)\n"
                       "spawn far\n";
    if (!p.sendContent)
        projectText += "# Map, models, images and sounds: every player has the project, the server sends none of them\n"
                       "content installed\n";
    if (!p.onlinePlugin.empty())
        projectText += "# Playing with friends over a service: its plugin and the number of this game there\n" +
                       std::format("online {} {}\n", quoteText(p.onlinePlugin), quoteText(p.onlineApp));
    if (p.game != Project::GameInfo{})
        projectText += "# The exported game: its name, icon (an image of the project), version, who made it; files that stay out of it\n";
    for (const auto& [key, value] : {std::pair("title", &p.game.title), std::pair("icon", &p.game.icon),
                                     std::pair("version", &p.game.version), std::pair("author", &p.game.author)})
        if (!value->empty()) projectText += std::format("game {} {}\n", key, quoteText(*value));
    for (const std::string& path : p.game.without) projectText += std::format("game without {}\n", quoteText(path));
    if (p.playStart != Project::PlayStart::Map)
        projectText += "# How \"Play\" of the editor starts the game: play map | title [PAGE] | save NAME\n";
    if (p.playStart == Project::PlayStart::Title)
        projectText += p.playPage > 0 ? std::format("play title {}\n", p.playPage) : std::string("play title\n");
    if (p.playStart == Project::PlayStart::Save) projectText += std::format("play save {}\n", quoteText(p.playSave));
    for (const std::string& rune : p.projectRunes) projectText += std::format("rune {}\n", quoteText(rune));
    if (!p.packages.empty()) projectText += "# Packages this project uses (building blocks beside the projects; their runes and templates: \"@NAME/...\")\n";
    for (const std::string& package : p.packages) projectText += std::format("use {}\n", quoteText(package));
    // The assets of the project in their folders (the folders themselves: directories below runes/)
    projectText += "# Assets of the engine the project uses: asset PATH KEY; folder of a template: template-folder NAME FOLDER\n";
    if (p.assetsListed) projectText += "assets 1\n";
    for (const ProjectAsset& asset : p.assets) // (a prefab keeps its objects in a file of its own)
        projectText += asset.key == kModelFileKey ? std::format("asset {} {} {}\n", quoteText(asset.path), asset.key, quoteText(asset.data))
                                                 : std::format("asset {} {}\n", quoteText(asset.path), asset.key);
    for (const auto& [scene, folder] : p.sceneFolders)
        projectText += std::format("scene-folder {} {}\n", quoteText(scene), quoteText(folder));
    for (const AssetTemplate& t : p.templates)
        if (!t.folder.empty()) projectText += std::format("template-folder {} {}\n", quoteText(t.name), quoteText(t.folder));
    return projectText;
}

// Content of the file of a rune
static std::string runeFileText(const Rune& rune) {
    if (rune.isScript()) return rune.script;
    // (version 2 of a screen rune: it says itself which parts of the built-in HUD it shows, see Rune::oldHud)
    std::string text = std::format("# best3dgame rune ({}; edit it in the editor: asset browser)\nrune {} {}\n",
                                   runeKindKey(rune.kind), rune.kind == RuneKind::Screen ? 2 : 1, runeKindKey(rune.kind));
    if (rune.kind == RuneKind::Character) appendCharacterText(rune.character, text);
    else if (rune.kind == RuneKind::Camera) appendCameraText(rune.camera, text);
    else if (rune.kind == RuneKind::Screen) appendScreenText(rune.screen, text);
    for (const std::string& used : rune.uses) text += std::format("use {}\n", quoteText(used));
    rune.graph.appendText(text); // (the graphs inside the styles are empty in a rune: this is it)
    return text;
}

std::string Project::text() const {
    std::string all = projectFileText(*this) + templatesText();
    for (const std::string& folder : runeFolders) all += "folder " + folder + "\n";
    for (const Rune& rune : runes) all += (rune.isScript() ? "script " : "file ") + rune.path + "\n" + runeFileText(rune);
    for (const ProjectAsset& asset : assets)
        if (asset.key == kPrefabKey) all += "prefab " + asset.path + "\n" + asset.data;
    return all;
}

bool Project::save(const fs::path& dir, std::string& error) const {
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string projectText = projectFileText(*this);
    if (!writeAtomic(dir / "project.txt", projectText, error) || !writeAtomic(dir / "templates.txt", templatesText(), error))
        return false;
    fs::remove(dir / "mode.txt", ec); // older projects: the graph is a rune now
    // Runes: folders as directories, every rune a file; what no longer exists (deleted, renamed) goes away
    const fs::path runesDir = dir / "runes";
    for (const std::string& folder : runeFolders) fs::create_directories(runesDir / pathOf(folder), ec);
    std::vector<fs::path> written;
    for (const Rune& rune : runes) {
        const std::string text = runeFileText(rune);
        const fs::path file = runesDir / pathOf(rune.path + runeFileEnd(rune));
        fs::create_directories(file.parent_path(), ec);
        if (!writeAtomic(file, text, error)) return false;
        written.push_back(file.lexically_normal());
    }
    for (const ProjectAsset& asset : assets) {
        if (asset.key != kPrefabKey) continue;
        const fs::path file = runesDir / pathOf(asset.path + ".prefab");
        fs::create_directories(file.parent_path(), ec);
        if (!writeAtomic(file, asset.data, error)) return false;
        written.push_back(file.lexically_normal());
    }
    for (const auto& [name, bytes] : embeddedModels) {
        if (!isModelFileName(name) || name.starts_with(kPackageMark)) continue;
        fs::create_directories(dir / "models", ec);
        const fs::path file = dir / "models" / pathOf(name);
        if (!fs::exists(file, ec) && !writeAtomic(file, std::string(bytes), error)) return false;
    }
    // The images it brings (a project made from a built-in example): a file that is there already stays the user's
    for (const auto& [name, bytes] : images) {
        if (!isImageFileName(name) || name.starts_with(kPackageMark)) continue;
        fs::create_directories(dir / "images", ec);
        const fs::path file = dir / "images" / pathOf(name);
        if (!fs::exists(file, ec) && !writeAtomic(file, bytes, error)) return false;
    }
    // Its own texts in other languages (lang/CODE.txt), not those of the packages it uses
    for (const Language& language : languages) {
        // (without own texts its file is left alone, unless they were taken away here: else they would be back)
        if (language.own == 0 && !(language.emptied && fs::exists(dir / "lang" / pathOf(language.code + ".txt"), ec))) continue;
        std::string text = "# best3dgame language file of a project: the texts its screen runes draw\n"
                           "# (lines \"English\" = \"Translation\", as assets/lang)\n";
        for (size_t i = 0; i < language.own && i < language.texts.size(); ++i)
            text += std::format("{} = {}\n", quoteText(language.texts[i].first), quoteText(language.texts[i].second));
        fs::create_directories(dir / "lang", ec);
        if (!writeAtomic(dir / "lang" / pathOf(language.code + ".txt"), text, error)) return false;
    }
    std::vector<fs::path> stale;
    for (fs::recursive_directory_iterator it(runesDir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string relative = utf8Of(it->path().lexically_relative(runesDir));
        std::replace(relative.begin(), relative.end(), '\\', '/');
        const bool folder = it->is_directory(ec);
        if (folder ? std::find(runeFolders.begin(), runeFolders.end(), relative) == runeFolders.end()
                   : (isRuneFile(it->path()) || it->path().extension() == ".prefab") &&
                         std::find(written.begin(), written.end(), it->path().lexically_normal()) == written.end())
            stale.push_back(it->path());
    }
    for (const fs::path& path : stale) fs::remove_all(path, ec); // (a stale folder takes its contents along)
    return true;
}

std::vector<std::pair<std::string, int>> Project::itemNamesOf(std::span<const AssetTemplate> templates) {
    std::vector<std::pair<std::string, int>> items;
    for (const AssetTemplate& t : templates)
        if (t.base == "item") items.emplace_back(t.name, (int)items.size() + 1);
    return items;
}

bool Project::hasFactions() const {
    return std::ranges::any_of(templates, [](const AssetTemplate& t) { return t.base == "faction"; });
}

std::shared_ptr<const FactionCatalog> Project::factionCatalogOf(std::span<const AssetTemplate> templates,
                                                                const Scene* map) {
    auto catalog = std::make_shared<FactionCatalog>();
    for (const AssetTemplate& t : templates) {
        if (t.base != "faction" || (int)catalog->factions.size() >= kMaxFactions) continue;
        catalog->factions.push_back({.name = std::string(shownName(t.name)),
                                     .description = t.text("description"),
                                     .color = (uint32_t)std::clamp(t.value("color", 0x8A8A8A), 0.0, 16777215.0),
                                     .campAngle = (float)(std::clamp(t.value("direction"), 0.0, 360.0) * kPi / 180.0),
                                     .campDistance = (float)std::clamp(t.value("distance", 70), 20.0, 400.0)});
        if (const SceneEntity* spot = map ? map->spawnNamed(shownName(t.name)) : nullptr) {
            const WorldPlacement at = map->spotOnMap(*spot);
            FactionDef& def = catalog->factions.back();
            def.campOnMap = true;
            def.campX = at.position.x;
            def.campZ = at.position.z;
        }
    }
    return catalog->factions.empty() ? nullptr : catalog;
}

std::shared_ptr<const RaceCatalog> Project::raceCatalogOf(std::span<const AssetTemplate> templates) {
    auto catalog = std::make_shared<RaceCatalog>();
    for (const AssetTemplate& t : templates) {
        if (t.base != "race" || (int)catalog->races.size() >= kMaxRaces) continue;
        RaceDef& def = catalog->races.emplace_back();
        def.name = shownName(t.name);
        def.advantage = t.text("description");
        def.shape = figureShapeOf(t);
        def.eyeHeight = def.shape.eyeHeight;
        def.moveSpeed = std::clamp((float)t.value("speed", 1), 0.5f, 2.0f);
        def.jumpSpeed = std::clamp((float)t.value("jump", 1), 0.5f, 2.0f);
        def.staminaRegen = std::clamp((int)t.value("stamina_regen", 2), 0, 20);
        def.workPower = std::clamp((float)t.value("work_power", 1), 0.1f, 10.0f);
        def.extraYield = std::clamp((int)t.value("extra_yield", 0), 0, 20);
    }
    return catalog->races.empty() ? nullptr : catalog;
}

std::shared_ptr<const FigureCatalog> Project::figureCatalogOf(std::span<const AssetTemplate> templates) {
    auto catalog = std::make_shared<FigureCatalog>();
    for (const AssetTemplate& t : templates) {
        if (t.base != "figure" || catalog->figures.size() >= (size_t)kMaxFigures) continue;
        static constexpr uint8_t kLooks[] = {kFigurePerson, kFigureSprout, kFigureCar, kFigureKart, kFigureKart + kFigureSprout};
        const size_t look = (size_t)std::clamp((int)t.value("look"), 0, (int)std::size(kLooks) - 1); // (the order of the options above)
        FigureDef def{.name = std::string(shownName(t.name)),
                      .description = t.text("description"),
                      .picture = isImageFileName(t.text("picture")) ? t.text("picture") : std::string(),
                      .look = kLooks[look],
                      .shape = figureShapeOf(t)};
        (isVehicleFigure(def.look) ? catalog->driving : catalog->walking).push_back((uint8_t)catalog->figures.size());
        catalog->figures.push_back(std::move(def));
    }
    return catalog->figures.empty() ? nullptr : catalog;
}

std::shared_ptr<const ItemCatalog> Project::itemCatalogOf(std::span<const AssetTemplate> templates) {
    auto catalog = std::make_shared<ItemCatalog>();
    for (const AssetTemplate& t : templates)
        if (t.base == "item") catalog->items.push_back(itemDefOf(t));
    catalog->finish();
    return catalog;
}

ItemDef Project::itemDefOf(const AssetTemplate& t) {
    const std::span<const ItemLook> looks = itemLooks();
    {
        const ItemLook& look = looks[(size_t)std::clamp((int)t.value("look"), 0, (int)looks.size() - 1)];
        auto whole = [&](const char* key, double most) { return (int)std::clamp(t.value(key), 0.0, most); };
        ItemDef def;
        def.name = t.name;
        def.replaces = t.replaces;
        def.kind = look.kind;
        def.style = look.style;
        def.rarity = (Rarity)whole("rarity", 3);
        def.color = (uint32_t)whole("color", 16777215);
        def.accent = (uint32_t)whole("accent_color", 16777215);
        def.material = (ItemMaterial)whole("surface", 2);
        def.stats = {whole("armor", 1000), whole("strength", 1000), whole("agility", 1000), whole("stamina", 1000)};
        def.description = t.text("description");
        def.maxStack = (uint16_t)std::max(1, whole("stack", 9999));
        def.damage = (uint8_t)whole("damage", 255);
        def.work = (uint8_t)whole("work", 250);
        def.mine = (uint8_t)whole("mine", 100);
        def.light = t.value("light") != 0;
        def.resource = t.value("resource") != 0;
        def.start = (ItemStart)whole("start", 3);
        def.pouchPlace = (uint8_t)whole("pouch_place", kPouchSlots);
        def.translated = t.value("translated") != 0;
        if (isModelFileName(t.text("model"))) def.model = t.text("model");
        def.modelScale = std::clamp((float)t.value("size", 1), 0.2f, 10.0f);
        return def;
    }
}

AssetTemplate Project::itemTemplate(const ItemDef& item, std::string_view name) {
    AssetTemplate t{.name = std::string(name), .base = "item"};
    t.fillDefaults();
    t.set("look", itemLookOf(item.kind, item.style));
    t.set("color", item.color);
    t.set("accent_color", item.accent);
    t.set("surface", (double)item.material);
    t.set("rarity", (double)item.rarity);
    t.set("stack", item.maxStack);
    t.set("resource", item.resource ? 1 : 0);
    t.set("armor", item.stats.armor);
    t.set("strength", item.stats.strength);
    t.set("agility", item.stats.agility);
    t.set("stamina", item.stats.stamina);
    t.set("damage", item.damage);
    t.set("work", item.work);
    t.set("mine", item.mine);
    t.set("light", item.light ? 1 : 0);
    t.set("start", (double)item.start);
    t.set("pouch_place", item.pouchPlace);
    t.set("translated", item.translated ? 1 : 0);
    t.setText("description", item.description);
    return t;
}

std::vector<Recipe> Project::recipesOf(std::span<const AssetTemplate> templates) {
    std::vector<Recipe> recipes;
    const auto items = itemNamesOf(templates);
    for (const AssetTemplate& t : templates) {
        if (t.base != "recipe") continue;
        Recipe recipe{.name = std::string(shownName(t.name)), .count = (int)std::clamp(t.value("count", 1), 1.0, 999.0), .station = t.text("station")};
        const std::string result = t.text("result");
        for (const auto& [name, id] : items)
            if (name == result) recipe.result = (ItemId)id;
        const std::vector<Ingredient> needs = parseIngredients(t.text("needs"), items, recipe.needs.size());
        std::copy(needs.begin(), needs.end(), recipe.needs.begin());
        recipes.push_back(std::move(recipe)); // (one without a result stays in the list: the numbers must not shift)
    }
    return recipes;
}

PlantDef Project::plantDefOf(const AssetTemplate& t) {
    // (the ranges are those of the properties: one place says them)
    const BaseTypeDef* type = findBaseType("plant");
    auto number = [&](const char* key) {
        for (const PropertyDef& def : type->properties)
            if (def.key == key) return std::clamp(t.value(key, def.value), def.min, def.max);
        return 0.0;
    };
    auto real = [&](const char* key) { return (float)number(key); };
    auto whole = [&](const char* key) { return (int)std::lround(number(key)); };
    auto color = [&](const char* key) { return (uint32_t)number(key); };
    PlantDef d;
    d.name = t.name;
    d.growth = (PlantGrowth)whole("growth");
    d.shapes = whole("shapes"), d.shapeSeed = whole("shape_seed");
    d.trunkMin = real("trunk_min"), d.trunkMax = std::max(d.trunkMin, real("trunk_max"));
    d.trunkRadius = real("trunk_radius"), d.trunkTip = real("trunk_tip");
    d.lean = real("lean"), d.crooked = real("crooked");
    d.stems = whole("stems"), d.stemSpread = real("stem_spread"), d.roots = real("roots");
    d.crownStart = real("crown_start"), d.crownSpread = real("crown_spread");
    d.branches = whole("branches");
    d.branchAngle = real("branch_angle"), d.branchAngleTop = real("branch_angle_top");
    d.branchLength = real("branch_length"), d.taper = real("taper"), d.crownCurve = real("crown_curve");
    d.branchThickness = real("branch_thickness"), d.branchTip = real("branch_tip");
    d.turnUp = real("turn_up"), d.roundTips = number("round_tips") != 0;
    d.tierSpacing = real("tier_spacing"), d.evenTiers = number("even_tiers") != 0;
    d.gnarl = real("gnarl"), d.rise = real("rise"), d.droop = real("droop"), d.tipsUp = real("tips_up");
    d.sideBranches = whole("side_branches");
    d.sideAngle = real("side_angle"), d.sideLength = real("side_length"), d.sideStart = real("side_start");
    d.twigs = whole("twigs");
    d.twigAngle = real("twig_angle"), d.twigLength = real("twig_length"), d.twigStart = real("twig_start");
    d.stubs = whole("stubs");
    d.leaf = (LeafShape)whole("leaf");
    d.leafSize = real("leaf_size"), d.leafCards = whole("leaf_cards"), d.leafTop = number("leaf_top") != 0;
    d.leafColor = color("leaf_color"), d.throughColor = color("through_color");
    d.bark = (BarkPattern)whole("bark");
    d.barkColor = color("bark_color"), d.furrowColor = color("furrow_color"), d.barkTopColor = color("bark_top_color");
    d.barkTopFrom = real("bark_top_from"), d.moss = number("moss") != 0, d.woodColor = color("wood_color");
    d.spines = number("spines") != 0;
    d.sizeMin = real("size_min"), d.sizeMax = std::max(d.sizeMin, real("size_max"));
    d.shade = real("shade"), d.dropsLeaves = number("drops_leaves") != 0 && d.leaf != LeafShape::None;
    d.blocks = number("blocks") != 0;
    d.fellable = number("fellable") != 0;
    d.work = whole("work"), d.item = t.text("item"), d.yield = whole("yield");
    d.pieces = whole("pieces"), d.pieceYield = whole("piece_yield"), d.regrow = real("regrow");
    return d;
}

std::shared_ptr<const PlantCatalog> Project::plantCatalogOf(std::span<const AssetTemplate> templates) {
    auto catalog = std::make_shared<PlantCatalog>();
    const auto items = itemNamesOf(templates);
    for (const AssetTemplate& t : templates) {
        if (t.base != "plant" || (int)catalog->plants.size() >= kMaxPlantKinds) continue;
        PlantDef def = plantDefOf(t);
        for (const auto& [name, id] : items)
            if (name == def.item) def.itemId = id;
        catalog->plants.push_back(std::move(def));
    }
    if (catalog->empty()) return nullptr;
    catalog->finish();
    return catalog;
}

DetailDef Project::detailDefOf(const AssetTemplate& t) {
    // (the ranges are those of the properties)
    const BaseTypeDef* type = findBaseType("detail");
    auto number = [&](const char* key) {
        const auto def = std::ranges::find(type->properties, key, &PropertyDef::key);
        return (float)std::clamp(t.value(key, def->value), def->min, def->max);
    };
    auto color = [&](const char* key, uint32_t standard) { return (uint32_t)std::clamp(t.value(key, standard), 0.0, 16777215.0); };
    DetailDef d{.name = t.name, .look = (DetailLook)std::lround(number("look"))};
    if (isModelFileName(t.text("model"))) d.model = t.text("model");
    d.color = color("color", d.color), d.secondColor = color("second_color", d.secondColor), d.topColor = color("top_color", d.topColor);
    d.topShare = number("top_share");
    d.sizeMin = number("size_min"), d.sizeMax = std::max(d.sizeMin, number("size_max"));
    d.sway = number("wind");
    d.scattered = number("scattered"), d.underPlants = number("under_plants"), d.slopes = number("slopes"), d.shore = number("shore");
    d.groups = number("groups") != 0, d.sources = number("sources") != 0;
    return d;
}

std::vector<DetailDef> Project::detailsOf(std::span<const AssetTemplate> templates, std::string_view landscape) {
    std::vector<DetailDef> details;
    const auto land = std::ranges::find_if(templates, [&](const AssetTemplate& t) { return t.base == "landscape" && t.name == landscape; });
    if (land == templates.end()) return details;
    auto named = [&](std::string_view name) {
        return std::ranges::find_if(templates, [&](const AssetTemplate& t) { return t.base == "detail" && t.name == name; });
    };
    auto trimmed = [](std::string_view s) {
        while (!s.empty() && s.front() == ' ') s.remove_prefix(1);
        while (!s.empty() && s.back() == ' ') s.remove_suffix(1);
        return s;
    };
    // "Stone, Fern 0.5": a number at the end is the factor - unless a template itself is called like that ("Stone 2")
    const std::string text = land->text("details");
    for (size_t at = 0; at < text.size();) {
        const size_t comma = std::min(text.find(',', at), text.size());
        std::string_view name = trimmed(std::string_view(text).substr(at, comma - at));
        at = comma + 1;
        auto found = named(name);
        double factor = 1;
        if (const size_t space = name.rfind(' '); found == templates.end() && space != std::string_view::npos &&
                                                  parseNumberText(name.substr(space + 1), factor) && std::isfinite(factor))
            found = named(trimmed(name.substr(0, space)));
        if (found == templates.end() || !(factor > 0)) continue; // (a name no template has is left out, as with the plants)
        DetailDef detail = detailDefOf(*found);
        for (float* amount : {&detail.scattered, &detail.underPlants, &detail.slopes, &detail.shore}) *amount *= (float)factor;
        details.push_back(std::move(detail));
    }
    return details;
}

LandscapeLife Project::lifeOf(std::span<const AssetTemplate> templates, std::string_view landscape) {
    LandscapeLife life;
    const auto t = std::ranges::find_if(templates, [&](const AssetTemplate& a) { return a.base == "landscape" && a.name == landscape; });
    if (t == templates.end()) return life;
    auto amount = [&](const char* key) { return std::clamp((float)t->value(key), 0.0f, 3.0f); };
    auto color = [&](const char* key, uint32_t standard) { return (uint32_t)std::clamp(t->value(key, standard), 0.0, 16777215.0); };
    life.fogBanks = amount("fog_banks"), life.birds = amount("birds"), life.butterflies = amount("butterflies");
    life.beetles = amount("beetles"), life.midges = amount("midges"), life.fireflies = amount("fireflies"), life.frogs = amount("frogs");
    life.birdColor = color("bird_color", life.birdColor), life.butterflyColor = color("butterfly_color", life.butterflyColor);
    life.fireflyColor = color("firefly_color", life.fireflyColor);
    return life;
}

std::vector<std::string> MaterialDef::images() const {
    std::vector<std::string> files;
    for (const std::string* file : {&color, &normal, &height, &roughness, &occlusion, &metal})
        if (!file->empty() && std::ranges::find(files, *file) == files.end()) files.push_back(*file);
    return files;
}

std::vector<MaterialDef> Project::materialDefsOf(std::span<const AssetTemplate> templates) {
    std::vector<MaterialDef> defs;
    for (const AssetTemplate& t : templates) {
        if (t.base != "material") continue;
        // (a name that is no image file - a typing mistake, a pixel picture - counts as none)
        auto image = [&](const char* key) {
            const std::string file = t.text(key);
            return isImageFileName(file) && !file.ends_with(".pix") ? file : std::string();
        };
        defs.push_back({.name = t.name,
                        .color = image("color_map"),
                        .normal = image("normal_map"),
                        .height = image("height_map"),
                        .roughness = image("roughness_map"),
                        .occlusion = image("occlusion_map"),
                        .metal = image("metal_map"),
                        .tile = std::clamp((float)t.value("tile", 2), 0.05f, 200.0f),
                        .tint = (uint32_t)std::clamp(t.value("tint", 0xFFFFFF), 0.0, 16777215.0),
                        .roughnessValue = std::clamp((float)t.value("roughness", 0.8), 0.0f, 1.0f),
                        .metalValue = t.value("metal") != 0 ? 1.0f : 0.0f,
                        .relief = std::clamp((float)t.value("relief") * 0.001f, 0.0f, 0.2f),
                        .glow = t.value("glow") != 0});
    }
    return defs;
}

const char* groundZoneKey(GroundZone place) {
    static constexpr const char* kKeys[kGroundZones] = {"ground_flat", "ground_bare", "ground_plants", "ground_steep",
                                                         "ground_loose", "ground_high", "ground_shore"};
    return kKeys[std::min((size_t)place, kGroundZones - 1)];
}

std::vector<std::string> GroundDef::images() const {
    std::vector<std::string> files;
    for (const MaterialDef& material : places)
        for (const std::string* file : {&material.color, &material.normal, &material.height}) // (the ground shows no more)
            if (!file->empty() && std::ranges::find(files, *file) == files.end()) files.push_back(*file);
    return files;
}

GroundDef Project::groundDefOf(std::span<const AssetTemplate> templates, std::string_view landscape) {
    GroundDef def;
    const auto t = std::ranges::find_if(templates, [&](const AssetTemplate& a) { return a.base == "landscape" && a.name == landscape; });
    if (t == templates.end()) return def;
    const std::vector<MaterialDef> materials = materialDefsOf(templates);
    for (size_t i = 0; i < kGroundZones; ++i) {
        const std::string name = t->text(groundZoneKey((GroundZone)i));
        if (const auto material = std::ranges::find(materials, name, &MaterialDef::name); material != materials.end())
            def.places[i] = *material;
        else if (!name.empty())
            logInfo("Landscape {}: the material \"{}\" ({}) does not exist - the standard ground", landscape, name, groundZoneKey((GroundZone)i));
    }
    auto color = [&](const char* key, uint32_t standard) { return (uint32_t)std::clamp(t->value(key, standard), 0.0, 16777215.0); };
    def.highFrom = std::clamp((float)t->value("high_ground", 1150), 0.0f, 10000.0f);
    def.grass = t->value("grass", 1) != 0;
    def.flowers = t->value("flowers", 1) != 0;
    def.grassColor = color("grass_color", GroundDef::kGrassColor);
    def.grassLength = std::clamp((float)t->value("grass_length", 1), 0.3f, 2.0f);
    def.grassDensity = std::clamp((float)t->value("grass_density", 1), 0.1f, 1.5f);
    def.farPlants = t->value("far_plants", 1) != 0;
    def.farPlantsColor = color("far_plants_color", GroundDef::kFarPlantsColor);
    def.waterColor = color("water_color", GroundDef::kWaterColor);
    return def;
}

std::vector<GatherDef> Project::gatherDefsOf(std::span<const AssetTemplate> templates) {
    std::vector<GatherDef> defs;
    const auto items = itemNamesOf(templates);
    for (const AssetTemplate& t : templates) {
        GatherDef def{.name = t.name};
        if (t.base == "gather") {
            def.gather = true;
            def.look = (GatherLook)std::clamp((int)t.value("look"), 0, kGatherLooks - 1);
            if (isModelFileName(t.text("model"))) def.model = t.text("model");
            const std::string item = t.text("item");
            for (const auto& [name, id] : items)
                if (name == item) def.item = (ItemId)id;
            def.amountMin = (int)std::clamp(t.value("amount_min", 1), 0.0, 999.0);
            def.amountMax = std::max(def.amountMin, (int)std::clamp(t.value("amount_max", 1), 0.0, 999.0));
            def.hits = (int)std::clamp(t.value("hits", 1), 1.0, 255.0);
            def.mined = t.value("mined") != 0;
            def.regrow = std::clamp((float)t.value("regrow", 300), 1.0f, 86400.0f);
            def.spread = (GatherSpread)std::clamp((int)t.value("spread"), 0, kGatherSpreads - 1);
            def.density = std::clamp((float)t.value("density", 1), 0.0f, 5.0f);
            def.drawDistance = std::clamp((float)t.value("draw_distance"), 0.0f, 400.0f);
        }
        defs.push_back(std::move(def)); // (keeps the index of the template)
    }
    return defs;
}

double Project::chosenValue(const ProjectSetting& setting, const std::vector<MatchSetting>& chosen) {
    struct Old {
        const char* key;
        double      values[4];
    };
    static constexpr Old kOld[] = {{"old:rounds", {5, 10, 15, 20}},
                                   {"old:difficulty", {0.75, 1.0, 1.3, 1.6}},
                                   {"old:prepare", {120, 180, 240, 300}},
                                   {"old:area", {150, 250, 400, 600}}};
    auto named = [&](std::string_view name) {
        const auto it = std::ranges::find_if(chosen, [&](const MatchSetting& m) { return m.name == name; });
        return it == chosen.end() ? nullptr : &*it;
    };
    if (const MatchSetting* own = named(setting.name)) return own->value;
    for (const Old& old : kOld) {
        const MatchSetting* level = named(old.key);
        bool same = level && setting.options.size() == 4;
        for (size_t i = 0; same && i < 4; ++i) same = std::abs(setting.options[i].value - old.values[i]) < 1e-6;
        if (same) return old.values[(size_t)std::clamp((int)level->value, 0, 3)];
    }
    return setting.standardValue();
}

int Project::areaOf(const std::vector<MatchSetting>& chosen) const {
    const ProjectSetting* setting = findSetting(areaSetting);
    const double meters = setting ? chosenValue(*setting, chosen) : (double)areaMeters;
    if (!(meters >= 1)) return 0; // no border
    return (int)std::clamp(meters, (double)WorldSettings::kMinArea, (double)WorldSettings::kMaxArea);
}

const AssetTemplate* Project::findLandscape(std::string_view templateName) const {
    const int at = templateIndex(templateName);
    return at >= 0 && templates[(size_t)at].base == "landscape" ? &templates[(size_t)at] : nullptr;
}

WorldSettings Project::worldSettings(WorldSettings world, const Scene* map) const {
    // (a map in 2D or a game on the screen: no landscape)
    const bool fromSeed = !map || map->terrainMode == Scene::TerrainMode::Seed;
    const AssetTemplate* own = findLandscape(landscape);
    const AssetTemplate* ground = findLandscape(groundLandscape(map));
    world.empty = map ? map->flat : !hasWorld();
    world.bare = !world.empty && fromSeed && !ground;
    if (fromSeed && ground) {
        // (within its range: a file written by hand may say anything)
        auto level = [&](const char* key, double standard = 0) { return (uint8_t)std::clamp(std::lround(ground->value(key, standard)), 0l, 255l); };
        auto meters = [&](const char* key, double standard) { return (uint16_t)std::clamp(std::lround(ground->value(key, standard)), 0l, 65535l); };
        world.mountains = level("mountains");
        world.innerMountains = level("inner_mountains");
        world.form = {.hills = (LandForm::Hills)level("hills"),
                      .hillHeight = level("hill_height", 14),
                      .hillLength = meters("hill_length", 125),
                      .stepHeight = level("step_height"),
                      .mountainsFrom = meters("mountains_from", 900),
                      .mountainHeight = level("mountain_height", 100)};
        world.lakes = level("lakes");
        world.rivers = level("rivers");
        world.trees = level("plant_density");
        world.pond = ground->value("pond", 1) != 0;
        world.plants = ground->text("plants");
        if (world.plants.size() > WorldSettings::kMaxPlantsText) // (whole entries only)
            world.plants.resize(std::string_view(world.plants).substr(0, WorldSettings::kMaxPlantsText).find_last_of(",|") + 1);
    }
    if (ground) world.grass = ground->value("grass", 1) != 0; // (also on a map built by hand: it shows this ground)
    if (const AssetTemplate* sky = own ? own : ground) {
        auto whole = [&](const char* key, double standard) { return std::clamp(std::lround(sky->value(key, standard)), 0l, 65535l); };
        world.weather = (uint8_t)std::min(whole("weather", 0), 255l);
        world.dayMinutes = (uint16_t)whole("day_minutes", 15);
        world.nightMinutes = (uint16_t)whole("night_minutes", 5);
        world.sunrise = (uint16_t)std::lround(std::clamp(sky->value("sunrise", 6), 0.0, 24.0) * 60);
        world.sunset = (uint16_t)std::lround(std::clamp(sky->value("sunset", 20), 0.0, 24.0) * 60);
    }
    world.areaMeters = (uint16_t)areaOf(world.match);
    world.factions = hasFactions(); // camps, and everyone starts at the one of their faction
    world.clamp();
    return world;
}

std::string Project::groundLandscape(const Scene* map) const {
    return map && !map->landscape.empty() ? map->landscape : landscape;
}

std::string Project::firstLandscape() const {
    if (findLandscape(landscape)) return landscape; // (the one the project names comes first)
    const auto first = std::ranges::find(templates, "landscape", &AssetTemplate::base);
    return first == templates.end() ? std::string() : first->name;
}

bool Project::findField(std::string_view target, Field& field) {
    const size_t dot = target.rfind('.'); // (a name of a template may have one, the key of a field has none)
    if (dot == std::string_view::npos) return false;
    const int at = meantTemplate(target.substr(0, dot));
    if (at < 0) return false;
    AssetTemplate* owner = &templates[(size_t)at];
    field = {.owner = owner, .key = std::string(owner->keyOf(target.substr(dot + 1)))};
    if (const BaseTypeDef* type = owner->def())
        if (const auto def = std::ranges::find(type->properties, field.key, &PropertyDef::key); def != type->properties.end())
            field.def = &*def;
    return field.def ? !propertyHasText(field.def->kind) : owner->find(field.key) != nullptr;
}

std::vector<std::string> Project::settableFields(const AssetTemplate& t) {
    std::vector<std::string> keys;
    const BaseTypeDef* type = t.def();
    if (type)
        for (const PropertyDef& def : type->properties)
            if (!propertyHasText(def.kind)) keys.push_back(def.key);
    for (const TemplateProperty& p : t.properties) // (the custom ones)
        if (!type || std::ranges::find(type->properties, p.name, &PropertyDef::key) == type->properties.end()) keys.push_back(p.name);
    return keys;
}

std::vector<std::string> Project::applySettings(const std::vector<MatchSetting>& chosen) {
    std::vector<std::string> unknown;
    auto put = [&](const std::string& target, double value) {
        Field field;
        if (!std::isfinite(value) || !findField(target, field)) {
            unknown.push_back(target);
            return;
        }
        if (field.def) {
            value = std::clamp(value, field.def->min, field.def->max);
            if (field.def->kind != PropertyKind::Number) value = std::round(value);
        }
        field.owner->set(field.key, value);
    };
    for (const ProjectSetting& setting : settings)
        if (!setting.sets.empty()) put(setting.sets, chosenValue(setting, chosen));
    for (const MatchSetting& m : chosen)
        if (m.name.find('.') != std::string::npos && !findSetting(m.name)) put(m.name, m.value);
    return unknown;
}

void Project::renameTemplateReferences(std::string_view before, std::string_view after) {
    if (landscape == before) landscape = after;
    for (ProjectSetting& setting : settings) {
        const size_t dot = setting.sets.rfind('.');
        if (dot == std::string::npos || std::string_view(setting.sets).substr(0, dot) != before) continue;
        setting.sets = after.empty() ? std::string() : std::string(after) + setting.sets.substr(dot);
    }
    // ... and in the lists of other templates (what grows in a landscape, what something costs) and in the nodes. A
    // deleted one is left out there as unknown
    if (after.empty() || before.empty()) return;
    const Rename rename = [&](std::string_view name) { return name == before ? std::optional(std::string(after)) : std::nullopt; };
    for (AssetTemplate& t : templates)
        if (!t.ofPackage()) renameIn(t, rename);
    for (Rune& rune : runes) renameIn(rune.graph, rename);
}

double ProjectSetting::standardValue() const {
    return options.empty() ? 0.0 : options[(size_t)std::clamp(standard, 0, (int)options.size() - 1)].value;
}

int ProjectSetting::optionOf(double value) const {
    for (size_t i = 0; i < options.size(); ++i)
        if (std::abs(options[i].value - value) < 1e-6) return (int)i;
    return -1;
}

std::string ProjectSetting::optionsText() const {
    std::string text;
    for (const SettingOption& option : options) {
        if (!text.empty()) text += ", ";
        const std::string number = numberText(option.value);
        text += option.label == number ? number : option.label + " = " + number;
    }
    return text;
}

bool ProjectSetting::setOptions(std::string_view text, std::string& problem) {
    auto trimmed = [](std::string_view part) {
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        return part;
    };
    std::vector<SettingOption> parsed;
    for (size_t at = 0; at <= text.size();) {
        const size_t comma = std::min(text.find(',', at), text.size());
        const std::string_view part = trimmed(text.substr(at, comma - at));
        at = comma + 1;
        if (part.empty()) continue; // (a comma at the end)
        const size_t equals = part.rfind('=');
        SettingOption option;
        option.label = std::string(trimmed(part.substr(0, std::min(equals, part.size()))));
        const std::string_view number = equals == std::string_view::npos ? part : trimmed(part.substr(equals + 1));
        if (option.label.empty() || option.label.size() > kMaxSettingLabelBytes || option.label.find('"') != std::string::npos ||
            !parseNumberText(number, option.value) || !std::isfinite(option.value))
            return problem = trKey("An option is a short text and its number, e.g. \"Easy = 0.75, Normal = 1\""), false;
        parsed.push_back(std::move(option));
    }
    if (parsed.empty()) return problem = trKey("A setting needs at least one option"), false;
    if (parsed.size() > kMaxSettingOptions) return problem = trKey("A setting has at most eight options"), false;
    const double before = standardValue();
    const bool   had = !options.empty();
    options = std::move(parsed);
    const int kept = had ? optionOf(before) : -1;
    standard = kept >= 0 ? kept : std::clamp(standard, 0, (int)options.size() - 1);
    return true;
}

bool isSettingName(std::string_view name) {
    return !name.empty() && name.size() <= kMaxSettingNameBytes && name.find_first_of("=,\"\r\n") == std::string_view::npos &&
           name.front() != ' ' && name.back() != ' ';
}

const ProjectSetting* Project::findSetting(std::string_view settingName) const {
    const auto it = std::ranges::find_if(settings, [&](const ProjectSetting& s) { return s.name == settingName; });
    return it == settings.end() ? nullptr : &*it;
}

LogicContext Project::context() const {
    LogicContext c;
    for (const ProjectSetting& setting : settings) c.settings.push_back(setting.name);
    for (const ModePhase& phase : mode.phases) c.phases.push_back(phase.name);
    for (const AssetTemplate& t : templates) c.templates.push_back(t.name);
    c.items = itemNames();
    return c;
}

std::vector<std::string> Project::behaviorRunes() const {
    std::vector<std::string> paths;
    for (const AssetTemplate& t : templates) {
        const std::string path = t.text("behavior");
        if (!path.empty() && std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
    }
    return paths;
}

std::vector<MonsterDef> Project::monsterDefsOf(std::span<const AssetTemplate> templates) {
    std::vector<MonsterDef> defs;
    auto color = [](const AssetTemplate& t, const char* name, uint32_t fallback) {
        return (uint32_t)std::clamp(t.value(name, fallback), 0.0, 16777215.0);
    };
    for (const AssetTemplate& t : templates) {
        const MonsterStyle basic;
        const float size = std::clamp((float)t.value("size", 1.0), 0.4f, 3.0f); // a large enemy is also thicker
        defs.push_back({.name = t.name,
                        .radius = (float)t.value("body_radius", 0.4) * size,
                        .height = (float)t.value("height", 1.85) * size,
                        .swingSeconds = (float)t.value("swing_pause", 2.0),
                        .reach = (float)t.value("reach", 2.0),
                        .aggroRange = (float)t.value("attention", 9.0),
                        .strikesSide = t.value("strikes_2d", 0.0) > 0.5,
                        .style = {.look = (EnemyLook)std::clamp((int)t.value("look", 0.0), 0, kEnemyLooks - 1),
                                  .scale = size,
                                  .width = std::clamp((float)t.value("width", 1.0), 0.6f, 1.8f),
                                  .antlers = std::clamp((float)t.value("antlers", 1.0), 0.0f, 2.0f),
                                  .stoop = std::clamp((float)t.value("stoop", 0.0), 0.0f, 1.0f),
                                  .body = color(t, "body_color", basic.body),
                                  .growth = color(t, "growth_color", basic.growth),
                                  .skin = color(t, "skin_color", basic.skin),
                                  .hair = color(t, "hair_color", basic.hair),
                                  .eyes = color(t, "eye_color", basic.eyes),
                                  .glowingEyes = t.value("glowing_eyes", 0.0) > 0.5,
                                  .model = isModelFileName(t.text("model")) ? t.text("model") : std::string(),
                                  .picture = isImageFileName(t.text("picture")) ? t.text("picture") : std::string()}});
    }
    if (defs.empty()) defs.push_back({});
    return defs;
}

std::vector<StructureDef> Project::structureDefsOf(std::span<const AssetTemplate> templates) {
    std::vector<StructureDef> defs;
    const auto items = itemNamesOf(templates);
    for (const AssetTemplate& t : templates) {
        const StructureDef basic;
        if (t.base != "structure") { // (keeps the index of the template)
            defs.push_back({.name = t.name});
            continue;
        }
        const float size = std::clamp((float)t.value("size", 1.0), 0.2f, 10.0f);
        auto metres = [&](const char* key) { return std::clamp((float)t.value(key, 0.0), 0.0f, 20.0f); };
        StructureDef def{.name = t.name,
                         .structure = true,
                         .health = (int)std::clamp(t.value("health", basic.health), 0.0, 60000.0),
                         .radius = std::clamp((float)t.value("body_radius", basic.radius), 0.2f, 20.0f),
                         .height = std::clamp((float)t.value("height", basic.height), 0.5f, 40.0f),
                         .scale = size,
                         .glow = (uint32_t)std::clamp(t.value("glow_color", basic.glow), 0.0, 16777215.0),
                         .look = (StructureLook)std::clamp((int)t.value("look", 0.0), 0, kStructureLooks - 1),
                         .model = isModelFileName(t.text("model")) ? t.text("model") : std::string()};
        def.grid = (StructureGrid)std::clamp((int)t.value("grid", 0.0), 0, 2);
        def.boxWidth = metres("box_width");
        def.boxDepth = metres("box_depth");
        def.boxHeight = metres("box_height");
        def.door = t.value("door", 0.0) != 0.0;
        def.placeable = t.value("placeable", 0.0) != 0.0;
        const std::vector<Ingredient> cost = parseIngredients(t.text("cost"), items, def.cost.size());
        std::copy(cost.begin(), cost.end(), def.cost.begin());
        def.refund = std::clamp((float)t.value("refund", basic.refund), 0.0f, 1.0f);
        def.limit = (int)std::clamp(t.value("limit", 0.0), 0.0, (double)kMaxStructures);
        def.perPlayer = (int)std::clamp(t.value("per_player", 0.0), 0.0, 64.0);
        def.spawn = t.value("spawn", 0.0) != 0.0;
        def.rest = def.hasBox() ? std::clamp((float)t.value("rest", 0.0), 0.0f, 1000.0f) : 0.0f; // (you lie on its box)
        def.station = t.text("station");
        defs.push_back(std::move(def));
    }
    return defs;
}

std::vector<Ingredient> Project::parseIngredients(std::string_view text, std::span<const std::pair<std::string, int>> items,
                                                  size_t most, std::string* problem) {
    // "Holz 4, Stein 3": names of items of the project (the logic names them the same way), each with a count
    std::vector<Ingredient> cost;
    while (!text.empty()) {
        const size_t comma = text.find(',');
        std::string_view part = text.substr(0, comma);
        text = comma == std::string_view::npos ? std::string_view() : text.substr(comma + 1);
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        if (part.empty()) continue;
        const size_t space = part.rfind(' ');
        double count = 1;
        std::string_view name = part;
        if (space != std::string_view::npos && parseNumberText(part.substr(space + 1), count)) name = part.substr(0, space);
        while (!name.empty() && name.back() == ' ') name.remove_suffix(1);
        const auto item = std::ranges::find_if(items, [&](const auto& entry) { return entry.first == name; });
        if (item == items.end() || count < 1 || cost.size() >= most) {
            if (problem)
                *problem = item == items.end() ? std::format("the item \"{}\" does not exist", name)
                           : count < 1         ? std::string("a count must be at least 1")
                                               : std::format("at most {} items", most);
            continue;
        }
        cost.push_back({(ItemId)item->second, (int)std::min(count, 9999.0)});
    }
    return cost;
}

AssetTemplate Project::structurePreset(std::string_view name, StructureLook look) {
    AssetTemplate t{.name = std::string(name), .base = "structure"};
    t.fillDefaults();
    t.set("look", (double)look);
    auto box = [&](StructureGrid grid, double width, double depth, double height) {
        t.set("grid", (double)grid);
        t.set("box_width", width);
        t.set("box_depth", depth);
        t.set("box_height", height);
    };
    auto built = [&](double health, double radius, double barHeight, std::string_view cost) {
        t.set("health", health);
        t.set("body_radius", radius);
        t.set("height", barHeight);
        t.set("placeable", 1);
        t.setText("cost", cost);
    };
    switch (look) {
    case StructureLook::Crystal: break; // (the defaults: a thing with 100 health that stands free)
    case StructureLook::Floor:
        built(0, 1.0, 0.5, "Wood 2");
        box(StructureGrid::Cell, 0, 0, 0);
        break;
    case StructureLook::WoodWall:
        built(150, 1.0, 2.9, "Wood 4");
        box(StructureGrid::Edge, 2.0, 0.3, 2.6);
        break;
    case StructureLook::StoneWall:
        built(400, 1.0, 2.9, "Stone 6");
        box(StructureGrid::Edge, 2.0, 0.3, 2.6);
        break;
    case StructureLook::Door:
        built(120, 1.0, 2.9, "Wood 4");
        box(StructureGrid::Edge, 2.0, 0.3, 2.6);
        t.set("door", 1);
        break;
    case StructureLook::Palisade:
        built(100, 1.0, 2.2, "Wood 3");
        box(StructureGrid::Cell, 1.6, 1.6, 1.7);
        break;
    case StructureLook::Workbench:
        built(200, 1.0, 1.6, "Wood 6, Stone 3");
        box(StructureGrid::Cell, 1.6, 0.8, 1.0);
        t.set("limit", 4);
        t.setText("station", "workbench");
        break;
    case StructureLook::Bed:
        built(0, 0.8, 1.2, "");
        box(StructureGrid::Free, 1.2, 2.3, 0.55);
        t.set("per_player", 1);
        t.set("spawn", 1);
        t.set("rest", 10);
        break;
    }
    return t;
}

std::vector<std::string> Project::scenesOf(std::span<const AssetTemplate> templates) {
    std::vector<std::string> names;
    for (const AssetTemplate& t : templates)
        if (t.type)
            for (const PropertyDef& def : t.type->properties)
                if (def.kind == PropertyKind::Scene)
                    if (std::string name(t.text(def.key)); !name.empty() && std::ranges::find(names, name) == names.end()) names.push_back(std::move(name));
    return names;
}

std::vector<std::string> Project::modelFilesOf(std::span<const AssetTemplate> templates) {
    std::vector<std::string> files;
    for (const AssetTemplate& t : templates) {
        auto add = [&](const std::string& file) {
            if (isModelFileName(file) && std::find(files.begin(), files.end(), file) == files.end()) files.push_back(file);
        };
        if (t.type) { // (a type of the project may have several)
            for (const PropertyDef& def : t.type->properties)
                if (def.kind == PropertyKind::Model) add(t.text(def.key));
        } else {
            add(t.text("model"));
        }
    }
    return files;
}

// The name of a file without a path in front of it; one of a package has "@PACKAGE/" there. Its lower-case form (for
// the extension), empty = not such a name
static std::string plainFileName(std::string_view name) {
    if (name.starts_with(kPackageMark)) {
        const size_t slash = name.find('/');
        if (slash == std::string_view::npos || !isRuneName(name.substr(1, slash - 1))) return {};
        name.remove_prefix(slash + 1);
    }
    if (name.size() < 5 || name.size() > 64 || name.front() == '.') return {};
    for (char c : name)
        if (std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20) return {};
    std::string lower(name);
    for (char& c : lower) c = (char)std::tolower((unsigned char)c);
    return lower;
}

bool isModelFileName(std::string_view name) { return plainFileName(name).ends_with(".glb"); }

fs::path projectFilePath(std::string_view project, const char* folder, std::string_view file) {
    const size_t slash = file.find('/');
    if (!file.starts_with(kPackageMark) || slash == std::string_view::npos) return projectDirFor(project) / folder / pathOf(file);
    return packagesDir() / pathOf(file.substr(1, slash - 1)) / folder / pathOf(file.substr(slash + 1));
}

std::string normalMapOf(std::string_view picture) {
    const size_t dot = picture.rfind('.');
    if (dot == std::string_view::npos) return std::string(picture) + "_n";
    return std::string(picture.substr(0, dot)) + "_n" + std::string(picture.substr(dot));
}

std::string pixelsImageOf(std::string_view name, std::span<const uint8_t> bytes) {
    if (name.size() < 4 || name.substr(name.size() - 4) != ".pix") return {};
    std::istringstream in(std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.starts_with("image ")) continue;
        std::string file = line.substr(6);
        while (!file.empty() && file.back() == ' ') file.pop_back();
        return isImageFileName(file) && !file.ends_with(".pix") ? file : std::string();
    }
    return {};
}

std::vector<uint8_t> projectImage(const Project& project, std::string_view name) {
    return isImageFileName(name) ? projectFile(project, name) : std::vector<uint8_t>();
}

std::vector<uint8_t> projectFile(const Project& project, std::string_view name) {
    const char* folder = isImageFileName(name) ? "images" : isModelFileName(name) ? "models" : isSoundFileName(name) ? "sounds" : nullptr;
    if (!folder) return {};
    for (const auto& [file, bytes] : project.images)
        if (file == name) return std::vector<uint8_t>(bytes.begin(), bytes.end());
    if (const std::string_view embedded = project.embeddedModel(name); !embedded.empty())
        return std::vector<uint8_t>(embedded.begin(), embedded.end());
    if (auto bytes = readFileBytes(projectFilePath(project.name, folder, name))) return std::move(*bytes);
    // (a script of a package names the files of its package without the mark: they apply where the project has none)
    if (!name.starts_with(kPackageMark))
        for (const std::string& package : project.packages) {
            const std::string there = std::format("{}{}/{}", kPackageMark, package, name);
            if (hasPackageFile(project, there)) return projectFile(project, there);
        }
    return {};
}

std::vector<std::vector<uint8_t>> projectFiles(const Project& project, std::span<const std::string> names) {
    std::vector<std::vector<uint8_t>> files(names.size());
    std::atomic<size_t> next = 0;
    const auto read = [&] {
        for (size_t i; (i = next++) < names.size();) files[i] = projectFile(project, names[i]);
    };
    const size_t others = std::min<size_t>(names.size() / 4, std::clamp(std::thread::hardware_concurrency(), 2u, 8u) - 1);
    std::vector<std::jthread> threads;
    for (size_t i = 0; i < others; ++i) threads.emplace_back(read);
    read();
    threads.clear(); // (waits for them)
    return files;
}

// The files of a folder of the project ("images", "sounds") and of its packages ("@PACKAGE/FILE"), sorted
static std::vector<std::string> projectFileNames(const Project& project, const char* folder, bool (*fits)(std::string_view)) {
    std::vector<std::string> names;
    for (const auto& [file, bytes] : project.images)
        if (fits(file)) names.push_back(file);
    auto list = [&](const fs::path& dir, const std::string& prefix) {
        std::error_code ec;
        for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            std::string name = prefix + utf8Of(it->path().filename());
            if (it->is_regular_file(ec) && fits(name) && std::ranges::find(names, name) == names.end()) names.push_back(std::move(name));
        }
    };
    list(projectDirFor(project.name) / folder, {});
    for (const std::string& package : project.packages)
        if (isRuneName(package)) list(packagesDir() / pathOf(package) / folder, std::format("{}{}/", kPackageMark, package));
    std::ranges::sort(names);
    return names;
}

std::vector<std::string> projectImageNames(const Project& project) { return projectFileNames(project, "images", isImageFileName); }

bool isImageFileName(std::string_view name) {
    const std::string lower = plainFileName(name);
    return lower.ends_with(".png") || lower.ends_with(".jpg") || lower.ends_with(".jpeg") || lower.ends_with(".bmp") ||
           lower.ends_with(".pix"); // (a pixel picture: pixel art as text, renderer/image/ImageFile.h)
}

bool isSoundFileName(std::string_view name) { return plainFileName(name).ends_with(".wav"); }

std::vector<std::string> projectSoundNames(const Project& project) { return projectFileNames(project, "sounds", isSoundFileName); }

int Project::templateIndex(std::string_view templateName) const {
    for (size_t i = 0; i < templates.size(); ++i)
        if (templates[i].name == templateName) return (int)i;
    for (size_t i = 0; templateName.starts_with(kPackageMark) && i < templates.size(); ++i)
        if (templates[i].replaces == templateName) return (int)i;
    return -1;
}

int Project::meantTemplate(std::string_view templateName) const {
    if (const int at = templateIndex(templateName); at >= 0) return at;
    for (size_t i = 0; i < templates.size(); ++i)
        if (templates[i].ofPackage() && shownName(templates[i].name) == templateName) return (int)i;
    return -1;
}

namespace {
// The chosen folder of the projects, read once per process (the server inside the game asks from its own thread)
std::mutex                projectsDirMutex;
std::optional<fs::path>   chosenProjectsDir;
fs::path projectsFolderFile() { return programDataDir() / "projects-folder.txt"; }

// The projects added from elsewhere, read at the first use and whenever the projects are listed (same mutex)
std::optional<std::vector<AddedProject>> addedList;
AddedProject openProject; // the one open in the editor (setOpenProject)
fs::path addedProjectsFile() { return programDataDir() / "added-projects.txt"; }

std::vector<AddedProject>& readAddedProjects(bool anew) {
    if (addedList && !anew) return *addedList;
    addedList.emplace();
    std::ifstream in(addedProjectsFile(), std::ios::binary);
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3); // (written by hand: some editors begin with a BOM)
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty()) addedList->push_back({projectNameIn(pathOf(line)), pathOf(line)});
    }
    return *addedList;
}

bool writeAddedProjects(const std::vector<AddedProject>& list) {
    std::error_code ec;
    fs::create_directories(addedProjectsFile().parent_path(), ec);
    std::ofstream out(addedProjectsFile(), std::ios::binary);
    for (const AddedProject& p : list) out << utf8Of(p.dir) << "\n";
    out.close();
    return (bool)out;
}
} // namespace

fs::path standardProjectsDir() { return programDataDir() / "projects"; }

// (beside the projects in the user folder - not inside the folder of the projects, which the user may move)
fs::path packagesDir() { return finishedGame() ? executableDir() / kFinishedPackagesFolder : programDataDir() / "packages"; }

fs::path projectsDir() {
    const std::lock_guard lock(projectsDirMutex);
    if (!chosenProjectsDir) {
        std::ifstream in(projectsFolderFile(), std::ios::binary);
        std::string line;
        std::getline(in, line);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        chosenProjectsDir = line.empty() ? fs::path() : pathOf(line);
    }
    return chosenProjectsDir->empty() ? standardProjectsDir() : *chosenProjectsDir;
}

void setProjectsDir(const fs::path& dir) {
    const std::lock_guard lock(projectsDirMutex);
    const bool standard = dir.empty() || dir == standardProjectsDir();
    chosenProjectsDir = standard ? fs::path() : dir;
    std::error_code ec;
    if (standard) {
        fs::remove(projectsFolderFile(), ec);
        return;
    }
    fs::create_directories(projectsFolderFile().parent_path(), ec);
    std::ofstream(projectsFolderFile(), std::ios::binary) << utf8Of(dir) << "\n";
}

std::vector<std::string> listProjects() {
    std::vector<std::string>  names;
    std::vector<AddedProject> added;
    {
        const std::lock_guard lock(projectsDirMutex);
        added = readAddedProjects(true);
    }
    std::erase_if(added, [](const AddedProject& p) { return p.name.empty(); });
    for (const AddedProject& p : added) names.push_back(p.name);
    std::error_code ec, none;
    for (const fs::directory_entry& d : fs::directory_iterator(projectsDir(), ec)) {
        if (!d.is_directory() || !fs::exists(d.path() / "project.txt")) continue;
        // (an added one that lies here too, or is linked here, is one project: it is listed once, as the added one)
        if (std::ranges::any_of(added, [&](const AddedProject& p) { return fs::equivalent(p.dir, d.path(), none); })) continue;
        names.push_back(utf8Of(d.path().filename()));
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return names;
}

std::vector<AddedProject> addedProjects() {
    const std::lock_guard lock(projectsDirMutex);
    return readAddedProjects(false);
}

bool isAddedProject(std::string_view name) {
    const std::lock_guard lock(projectsDirMutex);
    return !name.empty() && std::ranges::any_of(readAddedProjects(false), [&](const AddedProject& p) { return p.name == name; });
}

std::string projectNameIn(const fs::path& dir) {
    bool ok = false;
    const std::string text = readFile(dir / "project.txt", ok);
    if (!ok) return {};
    std::string name, error;
    forEachLine(text, "project.txt", error, [&](const std::vector<std::string>& w, std::string&) {
        if (w[0] == "name" && w.size() > 1) name = w[1];
        return true;
    });
    return name.empty() ? utf8Of(dir.filename()) : name;
}

std::string projectFromArgument(const std::string& nameOrPath) {
    if (nameOrPath.find_first_of("/\\") == std::string::npos) return nameOrPath;
    std::error_code ec;
    const fs::path dir = fs::absolute(pathOf(nameOrPath), ec).lexically_normal();
    const std::string name = projectNameIn(dir);
    if (name.empty()) return nameOrPath;
    setOpenProject(name, dir);
    return name;
}

bool addProjectFolder(const fs::path& dir) {
    const std::lock_guard lock(projectsDirMutex);
    std::vector<AddedProject>& list = readAddedProjects(true); // (another editor may have changed it)
    list.push_back({projectNameIn(dir), dir});
    if (writeAddedProjects(list)) return true;
    list.pop_back();
    return false;
}

bool removeAddedProject(std::string_view name) {
    const std::lock_guard lock(projectsDirMutex);
    std::vector<AddedProject>& list = readAddedProjects(true);
    const auto at = std::ranges::find(list, name, &AddedProject::name); // (only the one that is found by the name)
    if (name.empty() || at == list.end()) return false;
    list.erase(at);
    return writeAddedProjects(list);
}

void setOpenProject(std::string_view name, const fs::path& dir) {
    const std::lock_guard lock(projectsDirMutex);
    openProject = {std::string(name), dir};
}

std::string projectFolderName(std::string_view name) {
    std::string safe;
    for (char c : name) safe += std::strchr("/\\:*?\"<>|", c) || (unsigned char)c < 0x20 ? '_' : c;
    if (safe.empty() || safe == "." || safe == "..") safe = "Project";
    return safe;
}

fs::path projectDirFor(std::string_view name) {
    if (!name.empty()) {
        const std::lock_guard lock(projectsDirMutex);
        if (openProject.name == name) return openProject.dir;
        for (const AddedProject& p : readAddedProjects(false))
            if (p.name == name) return p.dir;
    }
    return projectsDir() / pathOf(projectFolderName(name));
}

fs::path ownProjectPicture(std::string_view name) {
    std::error_code ec;
    for (const char* ext : kPictureExtensions)
        if (const fs::path file = projectDirFor(name) / (std::string("preview") + ext); fs::exists(file, ec)) return file;
    return {};
}

fs::path autoProjectPicture(std::string_view name) {
    // (by the place of the project: two folders of projects can have one of the same name)
    const std::u8string where = projectDirFor(name).u8string();
    uint64_t hash = 1469598103934665603ull;
    for (const char8_t c : where) hash = (hash ^ (uint8_t)c) * 1099511628211ull;
    return userDataDir() / "editor" / "previews" / std::format("{:016x}.bmp", hash);
}

std::vector<uint8_t> projectPicture(std::string_view name) {
    const fs::path own = ownProjectPicture(name);
    if (auto bytes = readFileBytes(own.empty() ? autoProjectPicture(name) : own)) return std::move(*bytes);
    for (const EmbeddedImage& cover : kCovers)
        if (cover.name == name) return std::vector<uint8_t>(cover.bytes, cover.bytes + cover.size - 1); // (without the null)
    return {};
}
