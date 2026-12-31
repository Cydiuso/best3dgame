// Page of the project (tab "Project") – see Editor.h.
//
// Everything that belongs to the project as a whole, in three columns: the project (name, map, play style with its
// rules), the game mode (name, phases) and what runs and appears in it (the runes every match runs, in their order; the
// templates). Runes, templates and the translations open in tabs of their own from here. Longer than the window: the
// page scrolls. Also here: the tab "Translations", the texts of the project in other languages as a table.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <unordered_map>
#include <unordered_set>
#include <utility>

#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "server/WorldStore.h"
#include "editor/ui/EditorLayout.h"
#include "editor/EditorLogicDetail.h"
#include "logic/Script.h"
#include "platform/Keys.h"

using namespace logic_ui;

// Choice from a list of names (a drop-down row); empty: first entry "empty" with this text
bool Editor::pickName(std::string_view label, std::string& value, const std::vector<std::string>& names, const char* empty,
                      float x, float& y, float w, std::string_view id, std::string_view usedKey, Icon icon, bool translate, bool sounds) {
    const float rowH = kRowH * s(), gap = 6 * s();
    std::vector<DropItem> items;
    if (empty) items.push_back({.value = std::string(), .label = empty});
    for (const std::string& name : names)
        items.push_back({.value = name, .label = translate ? tr(name) : std::string(), .icon = icon, .sound = sounds});
    if (items.empty()) return false;
    const bool known = value.empty() ? empty != nullptr : std::ranges::find(names, value) != names.end();
    const std::string name = translate ? tr(value) : value;
    const std::string shown = !known ? (value.empty() ? std::string("?") : name + " ?") : value.empty() ? std::string(empty) : name;
    std::string chosen;
    const bool picked = dropRow(std::format("name {}", id.empty() ? label : id), label, shown, value, std::move(items), x,
                                y, w, rowH, chosen, !known, {}, usedKey);
    y += rowH + gap;
    if (!picked || chosen == value) return false;
    value = chosen;
    return true;
}

void Editor::drawProjectWorkspace() {
    const float S = s(), W = (float)window_->clientWidth(), top = contentTop(), bottom = contentBottom();
    panelGround(0, top, W, bottom - top);
    const float pageTop = top + std::round(kHeaderH * S);
    scrollArea(projectPageScroll_, projectPageHeight_, 0, pageTop, W, bottom - pageTop); // (the bar lies in the margin)

    // Three columns of the same width, centered; the page gets no wider than reading needs
    const float margin = 16 * S, gap = 20 * S;
    const float colW = std::floor(std::min(380 * S, (W - 2 * margin - 2 * gap) / 3));
    float x = std::round((W - 3 * colW - 2 * gap) * 0.5f);
    const float y = pageTop + 12 * S - projectPageScroll_;
    float lowest = y;
    lowest = std::max(lowest, drawProjectColumn(x, y, colW));
    x += colW + gap;
    lowest = std::max(lowest, drawGameModeColumn(x, y, colW));
    x += colW + gap;
    lowest = std::max(lowest, drawProjectRunesColumn(x, y, colW));
    projectPageHeight_ = lowest + projectPageScroll_ + 12 * S - pageTop;
    panelHeader(0, top, W, trf("Project {}", project_.name)); // above what has scrolled under it

    hint_ = tr("Runes and templates open in tabs of their own  ·  mouse wheel: scroll  ·  F5: play the project");
    if (projectPlayable()) {
        figures_ = trn("{} rune in every match", "{} runes in every match", (long long)project_.projectRunes.size()) + "  ·  " +
                   trn("{} template", "{} templates", (long long)project_.templates.size());
        figuresColor_ = th().ok;
    } else {
        figures_ = tr("The project does not run like this - see the runes and phases");
        figuresColor_ = th().error;
    }
}

float Editor::drawProjectColumn(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 60 * S;
    auto heading = [&](std::string_view text) {
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    heading(tr("Project"));
    const std::string nameBefore = project_.name;
    ui_->textField(tr("Name"), project_.name, 32, x, y, w, rowH, labelW);
    if (project_.name != nameBefore) projectDirty_ = true;
    y += rowH + 3 * gap;

    // Map: a scene from the tab Scene – the server builds the world of the match from it
    heading(tr("Map"));
    if (time_ - mapChoicesAt_ > 2.0) {
        mapChoices_ = listScenes(project_.name, project_.map);
        mapChoicesAt_ = time_;
    }
    if (pickName(tr("Scene"), project_.map, mapChoices_, tr("None##map").c_str(), x, y, w)) projectDirty_ = true;
    // Landscape: a template of the project - without a map the seed of the world makes its ground, with one it says
    // weather and length of day; none and no map: no world at all
    std::vector<std::string> landscapes;
    for (const AssetTemplate& t : project_.templates)
        if (t.base == "landscape") landscapes.push_back(t.name);
    if (pickName(tr("Landscape"), project_.landscape, landscapes, tr("None##landscape").c_str(), x, y, w)) {
        projectChanged();
    }
    if (landscapes.empty()) {
        if (ui_->button(tr("+ Landscape"), x, y, w, rowH)) {
            project_.landscape = addTemplate("landscape");
            projectChanged();
        }
        y += rowH + gap;
    }
    if (scene_ && !changed_ && project_.map != scene_->name &&
        std::find(mapChoices_.begin(), mapChoices_.end(), scene_->name) != mapChoices_.end()) {
        if (ui_->button(trf("Take the open scene ({})", scene_->name), x, y, w, rowH)) {
            project_.map = scene_->name;
            projectChanged();
        }
        y += rowH + gap;
    }
    y += wrappedText(*overlay_, x, y, w,
                     project_.map.empty() && project_.hasWorld()
                         ? tr("Without a map the match plays in the landscape: every world has its own, from its seed and "
                              "the values of the template.")
                     : project_.map.empty()
                         ? tr("No map and no landscape: the project has no world. Nothing of one is made or loaded - no "
                              "ground, no figures; the picture is what the screen rune draws.")
                         : tr("The match plays on this scene: terrain, plants, gathering spots and structures as "
                               "placed; spawn points, structures and enemy spawn points set the places. The landscape "
                               "says the weather and the length of day and night."),
                     th().textDim, S * 0.9f) + gap;
    // Player area: a fixed radius, or the setting of the worlds that says it
    {
        std::vector<std::string> names;
        for (const ProjectSetting& setting : project_.settings) names.push_back(setting.name);
        if (!project_.findSetting(project_.areaSetting)) project_.areaSetting.clear();
        if (pickName(tr("Area"), project_.areaSetting, names, tr("Fixed size").c_str(), x, y, w)) projectChanged();
        if (project_.areaSetting.empty()) {
            float meters = (float)project_.areaMeters;
            if (numberField(tr("Radius (m)"), meters, x, y, w, rowH, labelW + 30 * S)) {
                project_.areaMeters = meters < 1 ? 0 : std::clamp((int)std::lround(meters), WorldSettings::kMinArea, WorldSettings::kMaxArea);
                projectChanged();
            }
            y += rowH + gap;
        }
        y += wrappedText(*overlay_, x, y, w,
                         tr("Nobody leaves this circle around the middle of the world (0 = no border; a map is never "
                            "larger than it is). With a setting, whoever creates a world chooses its radius in m."),
                         th().textDim, S * 0.9f) + 3 * gap;
    }
    // Playing with friends over a service: its plugin beside the program, and the number of the game there
    heading(tr("Playing with friends"));
    {
        const std::string before = project_.onlinePlugin + " " + project_.onlineApp;
        ui_->textField(tr("Service"), project_.onlinePlugin, 32, x, y, w, rowH, labelW + 40 * S);
        y += rowH + gap;
        ui_->textField(tr("App number"), project_.onlineApp, 20, x, y, w, rowH, labelW + 40 * S);
        y += rowH + gap;
        if (project_.onlinePlugin + " " + project_.onlineApp != before) projectChanged();
        y += wrappedText(*overlay_, x, y, w,
                         tr("The name of a plugin beside the program, e.g. steam, and the number of this game there (480 = "
                            "the free test app of Steam). Friends then find, invite and join each other over it. Empty: "
                            "only in the own network or by address."),
                         th().textDim, S * 0.9f) + 2 * gap;
    }
    // Who brings map and files to a player who joins: the server, or the player's own copy of the project
    if (ui_->checkbox(tr("Every player has the project"), !project_.sendContent, x, y, w, rowH)) {
        project_.sendContent = !project_.sendContent;
        projectChanged();
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     project_.sendContent
                         ? tr("Whoever joins a server gets map, models, images and sounds from it - nobody needs the "
                              "project, but what is sent is limited (a model 6 MB, an image or a sound 2 MB, all "
                              "together 16 MB).")
                         : tr("Nothing of map, models, images and sounds is sent: every player needs the project in "
                              "their projects folder, exactly as the server has it (whoever has another copy is told "
                              "so). The files may be as large as they like."),
                     th().textDim, S * 0.9f) + 3 * gap;

    // The project as a game for others
    heading(tr("Export##game"));
    if (ui_->button(tr("Export game ..."), x, y, w, rowH)) openExport();
    y += rowH + 3 * gap;

    heading(tr("Trying it out"));
    // How "Play" of the editor starts the game: a match on the map, or as a player starts it
    using Start = Project::PlayStart;
    static const char* const kStarts[] = {trKey("The map"), trKey("The title"), trKey("A save")};
    if (const int step = ui_->choice(tr("Play starts"), tr(kStarts[(int)project_.playStart]), x, y, w, rowH,
                                     (int)project_.playStart, 3)) {
        project_.playStart = (Start)std::clamp((int)project_.playStart + step, 0, 2);
        projectChanged();
    }
    y += rowH + gap;
    if (project_.playStart == Start::Title) {
        float page = (float)project_.playPage;
        if (numberField(tr("Page of the menu"), page, x, y, w, rowH, labelW + 60 * S)) {
            project_.playPage = std::clamp((int)std::lround(page), 0, 99);
            projectChanged();
        }
        y += rowH + gap;
    } else if (project_.playStart == Start::Save) {
        // (the saved worlds of this project: those its title lists)
        // Listing reads every world's files: once a second is enough to see a new save (or another project)
        if (time_ - playSavesAt_ > 1.0 || playSavesProject_ != project_.name) {
            playSavesAt_ = time_;
            playSavesProject_ = project_.name;
            playSaves_.clear();
            for (const WorldInfo& info : WorldStore::list(programDataDir() / "worlds"))
                if (info.projectNamed && info.project == project_.name)
                    playSaves_.push_back(pathToUtf8(info.dir.filename()));
        }
        if (pickName(tr("Save##game"), project_.playSave, playSaves_, nullptr, x, y, w)) projectChanged();
        if (playSaves_.empty()) {
            overlay_->text(x, y + (rowH - Overlay::lineHeight(S)) * 0.5f, tr("No save of this project yet"), th().textDim, S);
            y += rowH + gap;
        }
    }
    y += wrappedText(*overlay_, x, y, w,
                     project_.playStart == Start::Map
                         ? tr("\"Play\" starts a new match on the map (or plays a scene alone) - a test world that "
                              "begins anew each time.")
                     : project_.playStart == Start::Title
                         ? tr("\"Play\" starts the game as a player does: at the title of the screen rune, on this page "
                              "of its menu (0 = its first). Leaving a match leads back there, \"Quit\" back to the "
                              "editor. The worlds are your own saves.")
                         : tr("\"Play\" continues this save of the project, as its title would. Leaving the match leads "
                              "to the title, \"Quit\" back to the editor."),
                     th().textDim, S * 0.9f) + 3 * gap;

    // Sides: all together, or the factions the players choose - with a computer opponent if wanted
    heading(tr("Sides"));
    const int factions =
        (int)std::ranges::count_if(project_.templates, [](const AssetTemplate& t) { return t.base == "faction"; });
    overlay_->text(x, y + (rowH - Overlay::lineHeight(S)) * 0.5f, trn("{} faction", "{} factions", factions), th().text, S);
    const float addW = Overlay::textWidth(tr("+ Faction"), S) + 24 * S; // (sized by its label: languages differ)
    if (ui_->button(tr("+ Faction"), x + w - addW, y, addW, rowH)) {
        openTab(Workspace::Templates, addTemplate("faction")); // (the template tab opens next frame)
        return y;
    }
    y += rowH + gap;
    if (const int step = ui_->choice(tr("Computer opponents"), std::to_string(project_.opponents), x, y, w, rowH,
                                     project_.opponents, Project::kMaxOpponents + 1)) {
        project_.opponents = std::clamp(project_.opponents + step, 0, Project::kMaxOpponents);
        projectChanged();
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("Without factions all players belong together and start where the map or the rules say. With "
                        "them (templates \"Faction\": name, color, where the camp lies) the server puts every new "
                        "player on the smallest side, everyone starts and comes back at its camp, and the factions can "
                        "hurt each other. Computer opponents join with the first human (the rules may change how many: "
                        "\"Set computer players\") and hunt the players of the other factions. Who fights whom beyond "
                        "that is up to the rules: \"Set team of the player\" (e.g. everyone against everyone)."),
                     th().textDim, S * 0.9f) + 2 * gap;
    if (ui_->checkbox(tr("Start far from opponents"), project_.spawnFar, x, y, w, rowH)) {
        project_.spawnFar = !project_.spawnFar;
        projectChanged();
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     project_.spawnFar
                         ? tr("Players start and come back at the spawn point of the map farthest from their opponents: "
                              "the other players (with factions those of the others) and the enemies, the nearest of "
                              "them counts. Among those about as far as the best one by chance.")
                         : tr("Players start and come back at a spawn point of the map chosen by chance."),
                     th().textDim, S * 0.9f) + 3 * gap;

    // Character and camera of every match (runes of these kinds; a map can name its own, the logic switches them)
    heading(tr("Character and camera"));
    auto styleRow = [&](std::string_view label, std::string& value, RuneKind kind, const char* standard) {
        const float openW = Overlay::textWidth(tr("Open"), S, FontStyle::Bold) + 20 * S;
        const bool exists = project_.findRune(value) != nullptr;
        float rowY = y;
        if (runeChoice(label, value, kind, standard, x, rowY, exists ? w - openW - gap : w)) projectChanged();
        if (exists && ui_->button(tr("Open"), x + w - openW, y, openW, rowH)) openRune(value);
        y = rowY;
    };
    styleRow(tr("Character"), project_.characterRune, RuneKind::Character, tr("Standard: free").c_str());
    styleRow(tr("Camera"), project_.cameraRune, RuneKind::Camera, tr("Standard: first person").c_str());
    styleRow(tr("Screen"), project_.screenRune, RuneKind::Screen, tr("Standard: built in").c_str());
    // (the two runes' own settings only: Project::playStyles would compile every character and camera rune, each
    // picture - tens of ms in a big project)
    const Rune* characterFound = project_.findRune(project_.characterRune);
    const Rune* cameraFound = project_.findRune(project_.cameraRune);
    const CharacterStyle character = characterFound && characterFound->kind == RuneKind::Character
                                         ? characterFound->character : CharacterStyle{};
    const CameraStyle camera = cameraFound && cameraFound->kind == RuneKind::Camera ? cameraFound->camera : CameraStyle{};
    y += wrappedText(*overlay_, x, y, w,
                     trf("{}, {}. A scene can bring its own (inspector of the scene), the logic switches them per player "
                         "(\"Set character\", \"Set camera\").",
                         character.movement == Movement::Side ? tr("Jump and run") : tr("Free (3D)"),
                         tr(cameraViewName(camera.view))),
                     th().textDim, S * 0.9f) + gap;
    const float half = (w - 2 * gap) / 3;
    if (ui_->button(tr("+ Screen"), x + 2 * (half + gap), y, half, rowH)) {
        assetFolder_.clear();
        newRuneEntry(false, RuneKind::Screen);
        if (project_.findRune(cardChosen_)) {
            project_.screenRune = cardChosen_;
            openRune(cardChosen_);
        }
    }
    if (ui_->button(tr("+ Character"), x, y, half, rowH)) {
        assetFolder_.clear();
        newRuneEntry(false, RuneKind::Character);
        if (project_.findRune(cardChosen_)) {
            project_.characterRune = cardChosen_;
            openRune(cardChosen_);
        }
    }
    if (ui_->button(tr("+ Camera"), x + half + gap, y, half, rowH)) {
        assetFolder_.clear();
        newRuneEntry(false, RuneKind::Camera);
        if (project_.findRune(cardChosen_)) {
            project_.cameraRune = cardChosen_;
            openRune(cardChosen_);
        }
    }
    return drawPackages(x, drawProjectTexts(x, drawCommandNames(x, y + rowH + 18 * S, w), w), w);
}

// What the list of the keys calls commands of the game in this project (project.txt "key ..."): per command named its
// name and first standard key (the alternative and the gamepad's are set in the file)
float Editor::drawCommandNames(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, keyW = std::floor(86 * S), removeW = 26 * S;
    overlay_->text(x, y, tr("Names of the keys"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::span<const CommandDef> defs = commandDefs();
    int remove = -1;
    for (size_t i = 0; i < project_.commands.size(); ++i) {
        CommandStyle& command = project_.commands[i];
        const auto known = std::ranges::find_if(defs, [&](const CommandDef& d) { return command.command == d.key; });
        const bool action = known == defs.end(); // (an action of a character: its keys stand in its rune)
        overlay_->text(x, y, action ? std::string_view(command.command).substr(kActionPrefix.size()) : std::string_view(tr(known->name)), th().textDim, S * 0.9f);
        y += 16 * S;
        const float nameW = w - (action ? 0 : keyW + gap) - removeW - gap;
        const std::string before = command.name;
        ui_->textField("", command.name, 48, x, y, nameW, rowH, 0);
        if (command.name != before) projectChanged();
        InputCode key = action ? 0 : command.ownKeys ? command.keys[0] : known->keys[0];
        if (!action && keyButton("command " + command.command, key, false, x + nameW + gap, y, keyW, rowH)) {
            if (!command.ownKeys) command.keys = known->keys;
            command.keys[0] = key;
            command.ownKeys = true;
            projectChanged();
        }
        if (ui_->button("x", x + w - removeW, y, removeW, rowH)) remove = (int)i;
        y += rowH + gap;
    }
    if (remove >= 0) {
        project_.commands.erase(project_.commands.begin() + remove);
        projectChanged();
    }
    std::vector<DropItem> items;
    for (const CommandDef& def : defs)
        if (std::ranges::none_of(project_.commands, [&](const CommandStyle& c) { return c.command == def.key; }))
            items.push_back({.value = def.key, .label = tr(def.name)});
    for (const Rune& rune : project_.runes) // (the actions of its characters)
        for (const CharacterAction& a : rune.kind == RuneKind::Character ? rune.character.actions : std::vector<CharacterAction>{}) {
            const std::string key = std::string(kActionPrefix) + a.name;
            if (std::ranges::none_of(project_.commands, [&](const CommandStyle& c) { return c.command == key; }) &&
                std::ranges::none_of(items, [&](const DropItem& item) { return item.value == key; }))
                items.push_back({.value = key, .label = a.name});
        }
    std::string picked;
    if (dropRow("key name", "", tr("+ Name a key"), "", std::move(items), x, y, w, rowH, picked) && !picked.empty()) {
        const auto known = std::ranges::find_if(defs, [&](const CommandDef& d) { return picked == d.key; });
        project_.commands.push_back({.command = picked, .name = known == defs.end() ? picked.substr(kActionPrefix.size()) : std::string(tr(known->name))});
        projectChanged();
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("The list of the keys shows the commands this project has something for, under neutral names. A "
                        "command named here is listed under this name (translated like the other texts of the project)."),
                     th().textDim, S * 0.9f);
    return y + 18 * S;
}

namespace {
// Texts of a match the game itself says and a project is offered to word (project.txt "text ..." takes any text of the
// game): defeat, plants and trunks, items, joining. The offer goes on with what the screen runes of the packages draw
constexpr const char* kMatchTexts[] = {
    trKey("You were defeated."), trKey("You were defeated by {}."), trKey("You defeated {}!"), trKey("{} defeated {}."),
    trKey("You came to at your own place."), trKey("You came to at the start."), trKey("You came to in the camp of {}."),
    trKey("{}: fell ({} blows)"), trKey("1 more blow"), trKey("{} more blows"), trKey("{} (felled)"),
    trKey("{}: chop up ({} blows)"), trKey("A tool for felling needed"), trKey("Chopped up – {}: pick up the pieces"),
    trKey("{} felled: +{} {} (now {} in the bag)"), trKey("{} felled – the bag is full, {} {} left behind."),
    trKey("{}: pick up"), trKey("{}: pick up (+{} {})"), trKey("{}: mine ({} of {})"), trKey("A tool for mining needed"),
    trKey("+{} {} (now {} in the bag)"), trKey("{} in hand"), trKey("{} cannot be equipped."), trKey("{}: use"),
    trKey("{} · {}: attack"), trKey("That belongs to someone else."), trKey("Nothing is torn down during the attack."),
    trKey("You fight for {}."), trKey("New in this world as {} ({}) – the server saves your state."),
    trKey("Welcome back! Your save state was loaded."),
};
} // namespace

// Texts of the game in the project's own words (project.txt "text ..."): per text what the game says, below it the field
// with what the project says instead - an empty field: nothing
float Editor::drawProjectTexts(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, removeW = 26 * S;
    overlay_->text(x, y, tr("Texts of the game"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::vector<std::string>& drawn = packageTexts();
    // As it is said without the project: a text of the game, or of a package (it has its own language files)
    auto said = [&](const std::string& english) { return isEngineText(english) ? tr(english) : typeText(english); };
    int remove = -1;
    for (size_t i = 0; i < project_.texts.size(); ++i) {
        ProjectText& text = project_.texts[i];
        const bool known = isEngineText(text.english) || std::ranges::find(drawn, text.english) != drawn.end();
        overlay_->text(x, y, fitText(known ? said(text.english) : trf("The game has no text \"{}\"", text.english), w, S * 0.9f),
                       known ? th().textDim : th().error, S * 0.9f);
        y += 16 * S;
        const std::string before = text.text;
        ui_->textField("", text.text, 120, x, y, w - removeW - gap, rowH, 0);
        if (text.text != before) projectChanged();
        if (ui_->button("x", x + w - removeW, y, removeW, rowH)) remove = (int)i;
        y += rowH + gap;
    }
    if (remove >= 0) {
        project_.texts.erase(project_.texts.begin() + remove);
        projectChanged();
    }
    std::vector<DropItem> items;
    auto offer = [&](const std::string& english) {
        if (std::ranges::find(project_.texts, english, &ProjectText::english) == project_.texts.end())
            items.push_back({.value = english, .label = said(english)});
    };
    for (const char* english : kMatchTexts) offer(english);
    for (const std::string& english : drawn) offer(english);
    std::string picked;
    if (dropRow("project text", "", tr("+ Word a text"), "", std::move(items), x, y, w, rowH, picked) && !picked.empty()) {
        project_.texts.push_back({.english = picked, .text = said(picked)});
        projectChanged();
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("What the game says in a match, in the words of this project; an empty field says nothing. The "
                        "values stay in their braces: {} in order, or {0}, {1}. Translated like the other texts of the "
                        "project."),
                     th().textDim, S * 0.9f);
    return y + 18 * S;
}

// The project's own word for an English text in a language (its first `own` texts; "" takes it away)
void Editor::setTranslation(const std::string& code, const std::string& english, const std::string& text) {
    auto language = std::ranges::find(project_.languages, code, &Project::Language::code);
    if (language == project_.languages.end()) { // the first text of this language: its file begins
        if (text.empty()) return;
        project_.languages.insert(project_.languages.begin(), Project::Language{.code = code});
        language = project_.languages.begin();
    }
    const auto end = language->texts.begin() + (ptrdiff_t)language->own;
    if (auto at = std::find_if(language->texts.begin(), end, [&](const auto& t) { return t.first == english; }); at != end) {
        if (text.empty()) {
            language->texts.erase(at);
            --language->own;
            language->emptied = language->own == 0;
        } else {
            at->second = text;
        }
    } else if (!text.empty()) {
        language->texts.insert(end, {english, text});
        ++language->own;
    }
    projectChanged();
}

namespace {
// A color a building block takes as text: "#3A3270", "f7f2e6" (without # only with a digit in it: "Decade" is a word)
bool isColorText(std::string_view text) {
    const bool marked = text.starts_with('#');
    if (marked) text.remove_prefix(1);
    return std::ranges::all_of(text, [](char c) { return std::isxdigit((unsigned char)c) != 0; }) &&
           (marked || (text.size() == 6 && std::ranges::any_of(text, [](char c) { return c >= '0' && c <= '9'; })));
}
} // namespace

namespace {
// The texts the nodes of a screen rune draw: the text pins of nodes "Draw ..." and the text inputs of building blocks
template <class Add>
void addDrawnTexts(const Rune& rune, const Add& add) {
    for (const LogicNode& node : rune.graph.nodes) {
        const bool draws = node.type.starts_with("screen."), block = node.type == "flow.run_rune";
        if (!draws && !block) continue;
        const std::vector<PinDef> pins = rune.graph.inputs(node);
        for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i) {
            const std::string& text = node.values[i].text;
            if (pins[i].type != PinType::Text || text.empty() || (draws && std::string_view(pins[i].key) != "text"))
                continue;
            if (std::ranges::none_of(text, [](char c) { return std::isalpha((unsigned char)c); })) continue;
            if (isColorText(text)) continue;
            add(text);
        }
    }
}
} // namespace

const std::vector<std::string>& Editor::packageTexts() {
    if (packageTextsRevision_ == projectRevision_) return packageTexts_;
    packageTextsRevision_ = projectRevision_;
    packageTexts_.clear();
    std::unordered_set<std::string> known;
    auto add = [&](const std::string& text) {
        const bool words = std::ranges::count_if(text, [](char c) { return std::isalpha((unsigned char)c); }) > 1;
        if (words && known.insert(text).second) packageTexts_.push_back(text);
    };
    for (const Rune& rune : project_.packageRunes)
        if (rune.side() == NodeDomain::Screen) addDrawnTexts(rune, add);
    if (project_.screenRune.empty()) // (then the package "Standard" draws the screen: Game::loadScreen)
        for (const Rune& rune : Project::builtinStandard().runes) addDrawnTexts(rune, add);
    return packageTexts_;
}

// All texts of the project there are to translate, each once: those its screen runes draw (the text pins of nodes
// "Draw ..." and the text inputs of building blocks, "Run a rune": an entry of the menu) in the order of the runes, then
// what its language files name besides (a text a rule sends, an option of a setting). Collected anew after a change of
// the project, but not while a text is being typed: a row must not vanish under the caret
const std::vector<std::string>& Editor::translationTexts() {
    const bool other = translationDocuments_ != documents_;
    if (!other && (translationRevision_ == projectRevision_ || ui_->typing())) return translationTexts_;
    translationRevision_ = projectRevision_;
    translationDocuments_ = documents_;
    const std::vector<std::string> before = std::exchange(translationTexts_, {});
    if (other) translationExtras_.clear();
    std::unordered_set<std::string> known;
    auto add = [&](const std::string& text) {
        if (known.insert(text).second) translationTexts_.push_back(text);
    };
    for (const Rune& rune : project_.runes) {
        if (rune.side() != NodeDomain::Screen) continue;
        if (rune.isScript())
            for (const std::string& text : scriptTexts(rune.script)) { // (which of them it shows only running it would say)
                const bool words = text.find(' ') != std::string::npos ||
                                   (text.size() > 1 && std::isupper((unsigned char)text[0]) && std::islower((unsigned char)text[1]));
                if (words && !isImageFileName(text) && !isColorText(text)) add(text);
            }
        addDrawnTexts(rune, add);
    }
    // Names and texts of the project's own kinds of things, where a screen rune shows them ("Text of the template")
    const bool named = std::ranges::any_of(project_.runes, [](const Rune& rune) {
        return rune.side() == NodeDomain::Screen &&
               (rune.isScript() || std::ranges::find(rune.graph.nodes, "template.text", &LogicNode::type) != rune.graph.nodes.end());
    });
    for (const AssetTemplate& t : project_.templates) {
        if (!named || !t.type) continue;
        add(t.name);
        for (const PropertyDef& def : t.type->properties)
            if (const std::string text = t.text(def.key); def.kind == PropertyKind::Text && !text.empty()) add(text);
    }
    for (const Project::Language& language : project_.languages)
        for (size_t i = 0; i < language.own && i < language.texts.size(); ++i)
            if (const std::string& text = language.texts[i].first; !known.contains(text) && std::ranges::find(translationExtras_, text) == translationExtras_.end())
                translationExtras_.push_back(text);
    for (const CommandStyle& command : project_.commands)
        if (!command.name.empty()) add(command.name); // (what the list of the keys calls them)
    for (const ProjectText& text : project_.texts)
        if (!text.text.empty()) add(text.text); // (what it says instead of texts of the game)
    for (const std::string& text : translationExtras_) add(text); // (also one whose field was just emptied: it stays to be filled)
    if (translationTexts_ != before) translationShownFor_.clear(); // the table is made anew
    return translationTexts_;
}

namespace {
// The words a project has for its texts in one language, by the English text: its own and those of its packages.
// Points into the project: only for use at once
struct Words {
    std::unordered_map<std::string_view, const std::string*> own, packages;
    Words(const Project& project, std::string_view code) {
        for (const Project::Language& language : project.languages) {
            if (language.code != code) continue;
            for (size_t i = 0; i < language.texts.size(); ++i) // (the first one counts, as in the game)
                if (!language.texts[i].second.empty())
                    (i < language.own ? own : packages).try_emplace(language.texts[i].first, &language.texts[i].second);
        }
    }
    const std::string* find(const std::unordered_map<std::string_view, const std::string*>& in, const std::string& text) const {
        const auto it = in.find(text);
        return it == in.end() ? nullptr : it->second;
    }
    bool has(const std::string& text) const { return own.contains(text) || packages.contains(text); }
};
} // namespace

int Editor::untranslated(const std::string& code, const std::vector<std::string>& texts) const {
    const Words words(project_, code);
    return (int)std::ranges::count_if(texts, [&](const std::string& text) { return !words.has(text); });
}

// Project page: which languages the project has words for and how far they are; the texts have a tab of their own
float Editor::drawTranslationsSummary(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S;
    overlay_->text(x, y, tr("Translations"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::vector<std::string>& texts = translationTexts();
    if (texts.empty()) return y + wrappedText(*overlay_, x, y, w, tr("The screen runes of the project draw no texts yet."), th().textDim, S * 0.9f);
    bool any = false;
    for (const Language& language : languages()) {
        const auto of = std::ranges::find(project_.languages, language.code, &Project::Language::code);
        if (of == project_.languages.end() || of->own == 0) continue;
        any = true;
        const int missing = untranslated(language.code, texts);
        const std::string state = trf("{} of {} translated", (long long)texts.size() - missing, (long long)texts.size());
        const float stateW = Overlay::textWidth(state, S);
        overlay_->text(x, y, fitText(language.name, w - stateW - 12 * S, S), th().text, S);
        overlay_->text(x + w - stateW, y, state, missing ? th().textDim : th().ok, S);
        y += 20 * S;
    }
    if (!any) {
        overlay_->text(x, y, fitText(tr("No text is translated yet."), w, S), th().textDim, S);
        y += 20 * S;
    }
    y += 4 * S;
    if (ui_->button(tr("Open the translations"), x, y, w, rowH)) openTab(Workspace::Translations);
    return y + rowH;
}

// Tab "Translations": a table of all texts of the project – on the left the text, on the right its field in the chosen
// language (written to lang/CODE.txt when saving). Words of a package the project uses count as translated; they stand
// dim in the empty field. Only the rows in view are drawn, a project has hundreds
void Editor::drawTranslationsWorkspace() {
    const float S = s(), W = (float)window_->clientWidth(), top = contentTop(), bottom = contentBottom();
    const float rowH = kRowH * S, gap = 6 * S, margin = 16 * S, line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    panelGround(0, top, W, bottom - top);
    float y = panelHeader(0, top, W, tr("Translations")) + 8 * S;
    // Every language of the game, English too: a project written in another language (the examples are German)
    // is translated into English the same way (lang/en.txt)
    const std::vector<Language>& all = languages();
    translationLanguage_ = std::clamp(translationLanguage_, 0, (int)all.size() - 1);
    const float w = std::min(W - 2 * margin, 1300 * S), x = std::round((W - w) * 0.5f);

    // Language, filter, search; how far the language is
    float tx = x;
    const float languageW = 230 * S, searchW = 230 * S, iconW = kIconSize * S;
    if (const int d = ui_->choice(tr("Language"), all[(size_t)translationLanguage_].name, tx, y, languageW, rowH,
                                  translationLanguage_, (int)all.size())) {
        translationLanguage_ = std::clamp(translationLanguage_ + d, 0, (int)all.size() - 1);
        translationScroll_ = 0;
    }
    tx += languageW + 2 * gap;
    const std::string onlyMissing = tr("Only without translation");
    const float missingW = Overlay::textWidth(onlyMissing, S) + 44 * S;
    if (ui_->checkbox(onlyMissing, translationMissing_, tx, y, missingW, rowH)) translationMissing_ = !translationMissing_;
    tx += missingW + 2 * gap;
    ui_->textField("", translationSearch_, 60, tx, y, searchW, rowH, iconW + 5 * S);
    iconCentered(Icon::Search, tx + iconW * 0.5f, y + rowH * 0.5f, th().textDim);
    if (translationSearch_.empty())
        overlay_->text(tx + iconW + 11 * S, y + (rowH - Overlay::lineHeight(S)) * 0.5f, tr("Search"), th().textDim, S);
    tx += searchW + 2 * gap;

    const std::string code = all[(size_t)translationLanguage_].code;
    const std::vector<std::string>& texts = translationTexts();
    const Words words(project_, code);
    const auto missing = std::ranges::count_if(texts, [&](const std::string& text) { return !words.has(text); });
    figures_ = trf("{} of {} translated", (long long)texts.size() - missing, (long long)texts.size());
    figuresColor_ = missing ? th().textDim : th().ok;
    if (const float room = x + w - tx; room > 60 * S) {
        const std::string shown = fitText(figures_, room, S);
        overlay_->text(x + w - Overlay::textWidth(shown, S), y + (rowH - Overlay::lineHeight(S)) * 0.5f, shown, figuresColor_, S);
    }
    hint_ = tr("Tab or Enter: next text  ·  mouse wheel, bar, Page up/down: scroll  ·  saved with the project");
    y += rowH + 8 * S;

    // What language, filter and search leave. Made only when one of them changes: a text that gets its translation under
    // the filter "without" stays in its row until then
    const std::string shownFor = std::format("{}\n{}\n{}\n{}\n{}", documents_, texts.size(), code, translationMissing_, translationSearch_);
    if (shownFor != translationShownFor_) {
        translationShownFor_ = shownFor;
        translationShown_.clear();
        for (const std::string& text : texts) {
            if (translationMissing_ && words.has(text)) continue;
            const std::string* own = words.find(words.own, text);
            if (!containsIgnoreCase(text, translationSearch_) && !(own && containsIgnoreCase(*own, translationSearch_))) continue;
            translationShown_.push_back(text);
        }
    }

    // Head of the table
    const float headH = std::round(kHeaderH * S), textW = std::floor(w * 0.46f), fieldX = x + textW + gap;
    overlay_->rect(x, y, w, headH, th().header);
    const float headY = y + (headH - Overlay::lineHeight(S)) * 0.5f;
    overlay_->text(x + 6 * S, headY, tr("Text in the project"), th().textDim, S, true, FontStyle::Bold);
    overlay_->text(fieldX + 6 * S, headY, all[(size_t)translationLanguage_].name, th().textDim, S, true, FontStyle::Bold);
    y += headH + 2 * S;
    const int count = (int)translationShown_.size();
    if (count == 0) {
        translationRow_ = -1;
        wrappedText(*overlay_, x + 6 * S, y + 4 * S, w - 12 * S,
                    texts.empty()                 ? tr("The screen runes of the project draw no texts yet.")
                    : translationSearch_.empty() ? tr("Every text has a translation in this language.")
                                                 : tr("No text fits the search."),
                    th().textDim, S);
        return;
    }

    // The rows: always whole ones, from `first` on
    const float stepH = std::round(rowH + 4 * S), listH = bottom - 6 * S - y;
    const int   visible = std::max(1, (int)(listH / stepH));
    const float viewH = (float)visible * stepH;
    const int   firstField = ui_->nextIndex(), focused = ui_->focused() - firstField;
    const int   row = ui_->typing() && focused >= 0 && focused < count ? focused : -1;
    if (row != translationRow_ && translationRow_ >= 0) updateHistory(true); // each text typed is a step to undo
    if (row >= 0 && row != translationRow_) // Tab or Enter went on to a row outside of the view: it comes into view
        translationScroll_ = std::clamp(translationScroll_, (float)(row - visible + 1) * stepH, (float)row * stepH);
    if (in.wasKeyPressed(VK_NEXT)) translationScroll_ += viewH - stepH;
    if (in.wasKeyPressed(VK_PRIOR)) translationScroll_ -= viewH - stepH;
    const float bar = scrollArea(translationScroll_, (float)count * stepH, x, y, w, viewH);
    const int   first = std::clamp((int)std::lround(translationScroll_ / stepH), 0, std::max(0, count - visible));
    const int   last = std::min(count, first + visible);
    if (row >= 0 && (row < first || row >= last)) ui_->focus(-1); // scrolled away: nobody types into a row he does not see
    translationRow_ = row;

    const float fieldW = x + w - fieldX - (bar > 0 ? bar + gap : 0);
    std::string english, changed; // (written after the rows: they show what `words` points at)
    bool edited = false, next = false;
    ui_->skip(first);
    for (int i = first; i < last; ++i, y += stepH) {
        const std::string& text = translationShown_[(size_t)i];
        const bool  hot = !scrollDrag_ && in.mouseX() >= x && in.mouseX() < fieldX + fieldW && in.mouseY() >= y && in.mouseY() < y + stepH;
        const float textY = y + (rowH - Overlay::lineHeight(S)) * 0.5f;
        if (hot) overlay_->rect(x, y - 2 * S, fieldX + fieldW - x, stepH, th().hover);
        const std::string* own = words.find(words.own, text);
        const std::string* theirs = words.find(words.packages, text);
        if (!own && !theirs) overlay_->rect(x, y, 3 * S, rowH, th().accent); // still to do
        overlay_->text(x + 8 * S, textY, fitText(text, textW - 12 * S, S), th().text, S);
        if (hot && Overlay::textWidth(text, S) > textW - 12 * S) hint_ = text; // shortened: whole in the status bar
        const std::string before = own ? *own : std::string();
        std::string value = before;
        const bool typingHere = ui_->focused() == ui_->nextIndex();
        next |= ui_->textField({}, value, 400, fieldX, y, fieldW, rowH, 0.01f); // (no label in front)
        if (value.empty() && !typingHere) {
            const std::string pale = theirs ? trf("From a package: {}", *theirs) : tr("not translated");
            overlay_->text(fieldX + 6 * S, textY, fitText(pale, fieldW - 12 * S, S), (th().textDim & 0xFFFFFF00u) | 0xA0, S);
        }
        if (value != before) {
            english = text;
            changed = value;
            edited = true;
        }
    }
    ui_->skip(count - last);
    overlay_->rect(x, y, fieldX + fieldW - x, line, th().border);
    if (next && row >= 0) ui_->focus(firstField + std::min(row + 1, count - 1)); // Enter: on to the next text
    if (edited) setTranslation(code, english, changed);
}

// Project page: the packages - collections of building blocks for several projects (logic/Project.h; a package is no
// project). Every package there is can be switched on for this project; of those in use the runes and templates are
// listed: open one (to read it, or to change a rune if the package is the user's) or make it the project's own. Below:
// a new package from the runes and templates of a folder of the project
float Editor::drawPackages(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    overlay_->text(x, y, tr("Packages"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (time_ - packageChoicesAt_ > 2.0) {
        packageChoices_ = Project::installedPackages();
        packageChoicesAt_ = time_;
    }
    std::vector<std::string> names = packageChoices_;
    for (const std::string& used : project_.packages) // (one the project names that is not there: shown as missing)
        if (std::ranges::find(names, used) == names.end()) names.push_back(used);
    const std::string open = tr("Open"), take = tr("Make it my own");
    const float openW = Overlay::textWidth(open, S, FontStyle::Bold) + 20 * S, takeW = Overlay::textWidth(take, S, FontStyle::Bold) + 20 * S;
    for (const std::string& name : names) {
        const bool used = std::ranges::find(project_.packages, name) != project_.packages.end();
        const bool there = std::ranges::find(packageChoices_, name) != packageChoices_.end();
        const std::string label = !there                       ? trf("{} (missing)", name)
                                  : Project::packageHasFolder(name) ? name
                                                                    : trf("{} (built in)", name);
        if (ui_->checkbox(label, used, x, y, w, rowH)) {
            if (used) std::erase(project_.packages, name);
            else project_.packages.push_back(name);
            project_.loadPackages();
            projectChanged();
            return y + rowH; // (the lists below have changed)
        }
        y += rowH + gap;
        if (!used) continue;
        const std::string prefix = std::format("{}{}/", kPackageMark, name);
        for (const Rune& rune : project_.packageRunes) {
            if (!rune.path.starts_with(prefix)) continue;
            const std::string path = rune.path; // (a copy: "Make it my own" changes the runes)
            const std::string shown = std::format("{}  ·  {}", path.substr(prefix.size()), tr(runeKindName(rune.kind)));
            overlay_->text(x + 14 * S, y + 4 * S, fitText(shown, w - 14 * S - openW - takeW - 2 * gap, S), th().text, S);
            if (ui_->button(open, x + w - openW - takeW - gap, y, openW, rowH)) openRune(path);
            if (ui_->button(take, x + w - takeW, y, takeW, rowH)) {
                if (const std::string copy = takePackageRune(path); !copy.empty()) openRune(copy);
                return y + rowH;
            }
            y += rowH + gap;
        }
        for (const AssetTemplate& t : project_.templates) {
            if (!t.name.starts_with(prefix)) continue;
            const std::string path = t.name, shown = std::format("{}  ·  {}", path.substr(prefix.size()), templateKindName(t.base));
            overlay_->text(x + 14 * S, y + 4 * S, fitText(shown, w - 14 * S - openW - takeW - 2 * gap, S), th().text, S);
            if (ui_->button(open, x + w - openW - takeW - gap, y, openW, rowH)) openTab(Workspace::Templates, path);
            if (ui_->button(take, x + w - takeW, y, takeW, rowH)) {
                if (const std::string own = takePackageTemplate(path); !own.empty()) openTab(Workspace::Templates, own);
                return y + rowH;
            }
            y += rowH + gap;
        }
    }
    y += wrappedText(*overlay_, x, y, w,
                     tr("A package is a collection of building blocks for several projects: runes to use (\"Uses the "
                        "runes\") and to run (\"Run a rune\"), templates (plants, landscapes, items ...) and their files, "
                        "named @PACKAGE/NAME. It is referenced, not copied - \"Make it my own\" puts one into the "
                        "project to change it."),
                     th().textDim, S * 0.9f) + 2 * gap;

    // A new package from runes and templates of the project
    ui_->textField(tr("New package"), newPackageName_, 32, x, y, w, rowH, 110 * S);
    y += rowH + gap;
    if (!newPackageFolder_.empty() && std::ranges::find(project_.runeFolders, newPackageFolder_) == project_.runeFolders.end())
        newPackageFolder_.clear();
    pickName(tr("Contents of"), newPackageFolder_, project_.runeFolders, tr("(everything in the project)").c_str(), x, y, w, "package folder");
    if (ui_->button(tr("Make a package of it"), x, y, w, rowH)) {
        std::string name = newPackageName_;
        name.erase(0, name.find_first_not_of(' '));
        name.erase(name.find_last_not_of(' ') + 1);
        std::vector<std::string> outside;
        std::string error;
        if (name.empty()) {
            say(tr("Give the new package a name"));
        } else if (std::ranges::find(packageChoices_, name) != packageChoices_.end()) {
            say(trf("A package named {} exists already", name));
        } else if (const int written = project_.writePackage(name, newPackageFolder_, outside, error); written < 0) {
            say(tr("Saving failed: ") + error);
        } else {
            project_.packages.push_back(name);
            project_.loadPackages();
            packageChoicesAt_ = -10;
            newPackageName_.clear();
            projectChanged();
            std::string missing;
            for (const std::string& path : outside) missing += (missing.empty() ? "" : ", ") + path;
            say(outside.empty() ? trn("{} rune or template written as the package {}", "{} runes and templates written as the package {}", written, name)
                                : trf("Package {} written - but what is in it needs something that is not: {}", name, missing), 8);
        }
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("Runes, templates and the files they name are copied into the folder \"packages\" beside the "
                        "projects; this project uses the new package at once. What is here stays - delete it once the "
                        "project uses that of the package."),
                     th().textDim, S * 0.9f);
    return y;
}

float Editor::drawGameModeColumn(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 60 * S;
    overlay_->text(x, y, tr("Game mode"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::string modeBefore = project_.mode.name;
    ui_->textField(tr("Name"), project_.mode.name, 32, x, y, w, rowH, labelW);
    if (project_.mode.name != modeBefore) projectDirty_ = true;
    y += rowH + 3 * gap;

    overlay_->text(x, y, tr("Phases"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    y += wrappedText(*overlay_, x, y, w,
                     tr("The kind decides what is allowed in the phase and how the HUD shows it. The runes change the "
                        "phase (node \"Change phase\")."),
                     th().textDim, S * 0.9f) + gap;
    if (project_.mode.phases.empty()) {
        overlay_->text(x, y, fitText(tr("The game mode needs at least one phase"), w, S), th().error, S);
        y += 22 * S;
    }
    static constexpr PhaseKind kKinds[] = {PhaseKind::Setup, PhaseKind::Prepare, PhaseKind::Attack,
                                              PhaseKind::Won, PhaseKind::Lost};
    int removePhase = -1;
    for (size_t i = 0; i < project_.mode.phases.size(); ++i) {
        ModePhase& phase = project_.mode.phases[i];
        const std::string before = phase.name;
        ui_->textField(trf("Phase {}", i + 1), phase.name, 24, x, y, w - 28 * S, rowH, labelW);
        if (phase.name != before) {
            renameReferences(PinType::Phase, before, phase.name);
            projectChanged();
        }
        if (ui_->button("x", x + w - 24 * S, y, 24 * S, rowH)) removePhase = (int)i;
        y += rowH + 2 * S;
        if (const int step = ui_->choice(tr("Kind"), tr(phaseKindName(phase.kind)), x, y, w - 28 * S, rowH, (int)phase.kind, 5)) {
            phase.kind = kKinds[std::clamp((int)phase.kind + step, 0, 4)];
            projectChanged();
        }
        y += rowH + 2 * gap;
    }
    if (removePhase >= 0 && project_.mode.phases.size() > 1) {
        project_.mode.phases.erase(project_.mode.phases.begin() + removePhase);
        projectChanged();
    }
    if (project_.mode.phases.size() < 12 && ui_->button(tr("+ Phase"), x, y, w, rowH)) {
        project_.mode.phases.push_back({trf("Phase {}", project_.mode.phases.size() + 1), PhaseKind::Prepare});
        projectChanged();
    }
    y += rowH + 3 * gap;

    // Settings of a world: what whoever creates one chooses for its matches. The engine brings none
    overlay_->text(x, y, tr("Settings of a world"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    y += wrappedText(*overlay_, x, y, w,
                     tr("What whoever creates a world chooses for its matches (menu \"New world\", a server: --setting). "
                        "The options are short texts with the number the rules get, e.g. \"Easy = 0.75, Normal = 1\" "
                        "(node \"Setting of the world\"). \"Sets\" puts the number into a value of a template, without a rune."),
                     th().textDim, S * 0.9f) + gap;
    const float wideLabel = 96 * S;
    int removeSetting = -1;
    for (size_t i = 0; i < project_.settings.size(); ++i) {
        ProjectSetting& setting = project_.settings[i];
        std::string typed;
        if (nameField(trf("Setting {}", i + 1), setting.name, typed, x, y, w - 28 * S, rowH, wideLabel, kMaxSettingNameBytes)) {
            if (isSettingName(typed) && !project_.findSetting(typed)) {
                renameReferences(PinType::Setting, setting.name, typed); // the nodes that ask for it follow along
                if (project_.areaSetting == setting.name) project_.areaSetting = typed;
                setting.name = typed;
                projectChanged();
            } else {
                say(tr("A setting needs a name of its own, without = , and quotes."));
            }
        }
        if (ui_->button("x", x + w - 24 * S, y, 24 * S, rowH)) removeSetting = (int)i;
        y += rowH + 2 * S;
        const std::string options = setting.optionsText();
        if (nameField(trf("Options {}", i + 1), options, typed, x, y, w - 28 * S, rowH, wideLabel, 240)) {
            std::string problem;
            if (setting.setOptions(typed, problem)) projectChanged();
            else say(tr(problem));
        }
        y += rowH + 2 * S;
        // (a field shows the end of a text that is longer than it: then all of it below, to read)
        if (Overlay::textWidth(options, S) > w - 28 * S - wideLabel - 16 * S)
            y += wrappedText(*overlay_, x + wideLabel, y, w - 28 * S - wideLabel, options, th().textDim, S * 0.9f) + 2 * S;
        const std::string& standard = setting.options[(size_t)std::clamp(setting.standard, 0, (int)setting.options.size() - 1)].label;
        if (const int step = ui_->choice(tr("Standard"), standard, x, y, w - 28 * S, rowH, setting.standard, (int)setting.options.size())) {
            setting.standard = std::clamp(setting.standard + step, 0, (int)setting.options.size() - 1);
            projectChanged();
        }
        y += rowH + 2 * S;
        drawSettingTarget(setting, i, x, y, w - 28 * S);
        y += 2 * gap;
    }
    if (removeSetting >= 0) {
        project_.settings.erase(project_.settings.begin() + removeSetting);
        projectChanged();
    }
    if (project_.settings.size() < kMaxProjectSettings && ui_->button(tr("+ Setting"), x, y, w, rowH)) {
        ProjectSetting setting;
        for (size_t n = project_.settings.size() + 1; setting.name.empty() || project_.findSetting(setting.name); ++n)
            setting.name = trf("Setting {}", n);
        std::string problem;
        setting.setOptions("1, 2, 3", problem);
        project_.settings.push_back(std::move(setting));
        projectChanged();
    }
    y += rowH;
    return y;
}

// What a setting sets (ProjectSetting::sets): the template, then one of its values that take a number
void Editor::drawSettingTarget(ProjectSetting& setting, size_t index, float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S;
    const size_t dot = setting.sets.rfind('.');
    std::string owner = dot == std::string::npos ? std::string() : setting.sets.substr(0, dot);
    std::string key = dot == std::string::npos ? std::string() : setting.sets.substr(dot + 1);
    std::vector<DropItem> items{{.value = std::string(), .label = tr("- (the rules read it)")}};
    for (const AssetTemplate& t : project_.templates)
        if (!Project::settableFields(t).empty()) items.push_back({.value = t.name});
    std::string chosen;
    const int at = project_.templateIndex(owner);
    if (dropRow(std::format("setting target {}", index), tr("Sets##setting"),
                owner.empty() ? tr("- (the rules read it)") : at < 0 ? owner + " ?" : owner, owner, std::move(items), x, y, w, rowH,
                chosen, !owner.empty() && at < 0) &&
        chosen != owner) {
        const int to = project_.templateIndex(chosen);
        const std::vector<std::string> fields = to < 0 ? std::vector<std::string>{} : Project::settableFields(project_.templates[(size_t)to]);
        setting.sets = fields.empty() ? std::string() : chosen + "." + fields.front();
        projectChanged();
        y += rowH;
        return;
    }
    y += rowH;
    if (at < 0) return;
    y += 2 * S;
    const AssetTemplate& t = project_.templates[(size_t)at];
    auto nameOf = [&](const std::string& field) {
        if (const BaseTypeDef* type = t.def())
            for (const PropertyDef& def : type->properties)
                if (field == def.key) return t.type ? typeText(def.name) : tr(def.name);
        return field; // (a custom property)
    };
    items.clear();
    const std::vector<std::string> fields = Project::settableFields(t);
    for (const std::string& field : fields) items.push_back({.value = field, .label = nameOf(field)});
    const bool known = std::ranges::find(fields, key) != fields.end();
    if (dropRow(std::format("setting field {}", index), tr("Value##setting"), known ? nameOf(key) : key + " ?", key, std::move(items),
                x, y, w, rowH, chosen, !known) &&
        chosen != key) {
        setting.sets = owner + "." + chosen;
        projectChanged();
    }
    y += rowH;
}

float Editor::drawProjectRunesColumn(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    const Input& in = window_->input();
    overlay_->text(x, y, tr("Runes of the project"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    y += wrappedText(*overlay_, x, y, w,
                     tr("Every match of the project runs these runes, in this order, and reports every event to all of "
                        "them. A scene can add one of its own for when it is the map."),
                     th().textDim, S * 0.9f) + gap;
    // A row per rune: icon, name (a click opens it), state of its compilation, cross = no longer in the project
    auto errorsOf = [&](const std::string& path) {
        for (const auto& [rune, errors] : matchRuneErrors_)
            if (rune == path) return errors;
        return 0;
    };
    auto runeRow = [&](const std::string& path, bool removable) {
        const float rowW = removable ? w - 28 * S : w;
        const bool hot = in.mouseX() >= x && in.mouseX() < x + rowW && in.mouseY() >= y && in.mouseY() < y + rowH;
        if (hot) overlay_->rect(x, y, rowW, rowH, th().hover);
        const int errors = errorsOf(path);
        const Rune* shown = project_.findRune(path);
        iconCentered(shown && shown->isScript() ? Icon::Script : Icon::Rune, x + 4 * S + kIconSize * S * 0.5f, y + rowH * 0.5f, errors ? th().error : th().accent);
        const std::string state = errors < 0 ? tr("missing") : errors ? trn("{} error", "{} errors", (long long)errors) : tr("in order");
        const float stateW = Overlay::textWidth(state, S * 0.9f);
        const float textY = y + (rowH - Overlay::lineHeight(S)) * 0.5f, nameX = x + 10 * S + kIconSize * S;
        overlay_->text(nameX, textY, fitText(path, rowW - (nameX - x) - stateW - 12 * S, S), th().text, S);
        overlay_->text(x + rowW - 4 * S - stateW, textY + 1 * S, state, errors ? th().error : th().textDim, S * 0.9f);
        if (hot && in.wasMouseClicked() && errors >= 0) openRune(path);
        if (removable && ui_->button("x", x + w - 24 * S, y, 24 * S, rowH)) setRunsInProject(path, false);
        y += rowH + 2 * S;
    };
    if (project_.projectRunes.empty()) {
        y += wrappedText(*overlay_, x, y, w, tr("None yet: without a rune nothing happens in a match."), th().error, S * 0.9f) + gap;
    }
    for (const std::string& path : std::vector<std::string>(project_.projectRunes)) runeRow(path, true); // (copy: x removes)
    // The rune the open scene adds when it is the map
    if (sceneIsMap() && !scene_->rune.empty() && !project_.runsInProject(scene_->rune)) {
        y += gap;
        overlay_->text(x, y, fitText(trf("Added by the map {}:", scene_->name), w, S * 0.9f), th().textDim, S * 0.9f);
        y += 18 * S;
        runeRow(scene_->rune, false);
    }
    y += gap;
    // Add: one of the runes not in it yet, or a new one
    std::vector<std::string> candidates;
    for (const Rune& rune : project_.runes)
        if (rune.kind == RuneKind::Logic && !project_.runsInProject(rune.path)) candidates.push_back(rune.path);
    if (std::find(candidates.begin(), candidates.end(), runeToAdd_) == candidates.end())
        runeToAdd_ = candidates.empty() ? std::string() : candidates.front();
    if (!candidates.empty()) {
        const float addW = Overlay::textWidth(tr("Add"), S, FontStyle::Bold) + 24 * S;
        float pickY = y;
        pickName(tr("Rune"), runeToAdd_, candidates, nullptr, x, pickY, w - addW - gap);
        if (ui_->button(tr("Add"), x + w - addW, y, addW, rowH)) setRunsInProject(runeToAdd_, true);
        y += rowH + gap;
    }
    if (ui_->button(tr("+ New rune for the project"), x, y, w, rowH)) {
        assetFolder_.clear();
        newRuneEntry(false);
        if (cardChosen_.size() && project_.findRune(cardChosen_)) {
            const std::string path = cardChosen_;
            setRunsInProject(path, true);
            openRune(path);
        }
    }
    y += rowH + 4 * gap;

    // Everything else in the folders of the project: the list beside a script has it
    const auto script = std::ranges::find_if(project_.runes, [&](const Rune& rune) { return rune.isScript(); });
    if (script != project_.runes.end()) {
        y -= 3 * gap;
        if (ui_->button(trn("{} rune and script", "All {} runes and scripts", (long long)project_.runes.size()), x, y, w, rowH)) {
            const Rune* first = project_.projectRunes.empty() ? nullptr : project_.findRune(project_.projectRunes.front());
            openRune(first && first->isScript() ? first->path : script->path);
            return y;
        }
        y += rowH + 4 * gap;
    }

    // Templates: a click opens one in its tab. Many: a row per type, the list beside the form has them all
    overlay_->text(x, y, tr("Templates"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    struct TemplateRow {
        std::string open, label, note;
        int         count = 1;
    };
    std::vector<TemplateRow> rows;
    const bool many = project_.templates.size() > 40;
    for (const AssetTemplate& t : project_.templates) {
        const BaseTypeDef* type = t.def();
        const std::string  kind = !type ? "?" : t.type ? typeText(type->name) : tr(type->name);
        if (!many) rows.push_back({t.name, std::string(t.name), kind});
        else if (const auto at = std::ranges::find(rows, kind, &TemplateRow::label); at != rows.end()) ++at->count;
        else rows.push_back({t.name, kind, {}});
    }
    for (const TemplateRow& row : rows) {
        const bool hot = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH;
        if (hot) overlay_->rect(x, y, w, rowH, th().hover);
        iconCentered(Icon::Template, x + 4 * S + kIconSize * S * 0.5f, y + rowH * 0.5f, th().textDim);
        const std::string note = many ? std::to_string(row.count) : row.note;
        const float noteW = Overlay::textWidth(note, S * 0.9f), textY = y + (rowH - Overlay::lineHeight(S)) * 0.5f;
        const float nameX = x + 10 * S + kIconSize * S;
        overlay_->text(nameX, textY, fitText(row.label, w - (nameX - x) - noteW - 12 * S, S), th().text, S);
        overlay_->text(x + w - 4 * S - noteW, textY + 1 * S, note, th().textDim, S * 0.9f);
        if (hot && in.wasMouseClicked()) {
            openTab(Workspace::Templates, row.open);
            return y;
        }
        y += rowH + 2 * S;
    }
    y += gap;
    if (ui_->button(tr("+ New template"), x, y, w, rowH)) newTemplateMenu();
    return drawTranslationsSummary(x, y + rowH + 18 * S, w);
}
