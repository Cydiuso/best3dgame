// Page of the project (tab "Project") – see Editor.h.
//
// Everything that belongs to the project as a whole, in three columns: the project (name, map, play style with its
// rules), the game mode (name, phases) and what runs and appears in it (the runes every match runs, in their order; the
// templates). Runes and templates open in tabs of their own from here. Longer than the window (rules of the side view
// open): the mouse wheel scrolls the page.
#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>

#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "server/WorldStore.h"
#include "editor/ui/EditorLayout.h"
#include "editor/EditorLogicDetail.h"

using namespace logic_ui;

// Choice from a list of names (a drop-down row); empty: first entry "empty" with this text
bool Editor::pickName(std::string_view label, std::string& value, const std::vector<std::string>& names, const char* empty,
                      float x, float& y, float w, std::string_view id, std::string_view usedKey, Icon icon, bool translate) {
    const float rowH = kRowH * s(), gap = 6 * s();
    std::vector<DropItem> items;
    if (empty) items.push_back({.value = std::string(), .label = empty});
    for (const std::string& name : names)
        items.push_back({.value = name, .label = translate ? tr(name) : std::string(), .icon = icon});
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
    const Input& in = window_->input();
    if (in.mouseY() >= pageTop && in.mouseY() < bottom && in.wheel() != 0) projectPageScroll_ -= in.wheel() * 48 * S;
    projectPageScroll_ = std::clamp(projectPageScroll_, 0.0f, std::max(0.0f, projectPageHeight_ - (bottom - pageTop)));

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
    if (project_.map.empty()) { // no map: the valley the engine makes, or no world at all
        if (ui_->checkbox(tr("Valley from the seed"), project_.valleyWithoutMap(), x, y, w, rowH)) {
            project_.valley = !project_.valleyWithoutMap();
            project_.landscapeSaid = true;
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
                     project_.map.empty() && project_.valleyWithoutMap()
                         ? tr("Without a map the match plays in the valley of the world (seed and settings under \"New world\").")
                     : project_.map.empty()
                         ? tr("No map and no valley: the project has no world. Nothing of one is made or loaded - no "
                              "ground, no figures; the picture is what the screen rune draws.")
                         : tr("The match plays on this scene: terrain, trees, gathering spots and structures as "
                              "placed; spawn points, structures and enemy villages (round 1 the first, then in turn) "
                              "set the places."),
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
        std::vector<std::string> saves;
        for (const WorldInfo& info : WorldStore::list(userDataDir() / "best3dgame" / "worlds"))
            if (info.projectNamed && info.project == project_.name) saves.push_back(pathToUtf8(info.dir.filename()));
        if (pickName(tr("Save##game"), project_.playSave, saves, nullptr, x, y, w)) projectChanged();
        if (saves.empty()) {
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
    const PlayStyles styles = project_.playStyles({}, {});
    const CharacterStyle& character = styles.character(0);
    y += wrappedText(*overlay_, x, y, w,
                     trf("{}, {}. A scene can bring its own (inspector of the scene), the logic switches them per player "
                         "(\"Set character\", \"Set camera\").",
                         character.movement == Movement::Side ? tr("Jump and run") : tr("Free (3D)"),
                         tr(cameraViewName(styles.camera(0).view))),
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
    return drawPackages(x, y + rowH + 18 * S, w);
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
        } else {
            at->second = text;
        }
    } else if (!text.empty()) {
        language->texts.insert(end, {english, text});
        ++language->own;
    }
    projectChanged();
}

// Project page: what the screen runes of the project draw, in another language (its file lang/CODE.txt; saving writes
// it). The texts are those of the text pins of nodes "Draw ..." and the text inputs of building blocks ("Run a rune":
// an entry of the menu) - words of a package it uses are translated by the package already and shown dim below
float Editor::drawTranslations(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    overlay_->text(x, y, tr("Translations"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    // Every language of the game, English too: a project written in another language (the examples are German)
    // is translated into English the same way (lang/en.txt)
    const std::vector<Language>& all = languages();
    translationLanguage_ = std::clamp(translationLanguage_, 0, (int)all.size() - 1);
    if (const int d = ui_->choice(tr("Language"), all[(size_t)translationLanguage_].name, x, y, w, rowH,
                                  translationLanguage_, (int)all.size()))
        translationLanguage_ = std::clamp(translationLanguage_ + d, 0, (int)all.size() - 1);
    y += rowH + gap;
    const std::string& code = all[(size_t)translationLanguage_].code;

    // The texts its screen runes draw, each once, in the order of the runes
    std::vector<std::string> texts;
    for (const Rune& rune : project_.runes) {
        if (rune.side() != NodeDomain::Screen) continue;
        for (const LogicNode& node : rune.graph.nodes) {
            const bool draws = node.type.starts_with("screen."), block = node.type == "flow.run_rune";
            if (!draws && !block) continue;
            const std::vector<PinDef> pins = rune.graph.inputs(node);
            for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i) {
                const std::string& text = node.values[i].text;
                if (pins[i].type != PinType::Text || text.empty() || (draws && std::string_view(pins[i].key) != "text"))
                    continue;
                if (std::ranges::none_of(text, [](char c) { return std::isalpha((unsigned char)c); })) continue;
                if (text[0] == '#' && std::ranges::all_of(text.substr(1), [](char c) { return std::isxdigit((unsigned char)c); }))
                    continue; // (a color: "#3A3270")
                if (std::ranges::find(texts, text) == texts.end()) texts.push_back(text);
            }
        }
    }
    if (texts.empty()) {
        y += wrappedText(*overlay_, x, y, w, tr("The screen runes of the project draw no texts yet."), th().textDim, S * 0.9f);
        return y;
    }
    auto language = std::ranges::find(project_.languages, code, &Project::Language::code);
    auto translated = [&](const std::string& english, bool own) -> const std::string* {
        if (language == project_.languages.end()) return nullptr;
        const size_t from = own ? 0 : language->own, to = own ? language->own : language->texts.size();
        for (size_t i = from; i < to && i < language->texts.size(); ++i)
            if (language->texts[i].first == english) return &language->texts[i].second;
        return nullptr;
    };
    for (const std::string& english : texts) {
        overlay_->text(x, y, fitText(english, w, S * 0.9f), th().textDim, S * 0.9f);
        y += 18 * S;
        const std::string* own = translated(english, true);
        std::string value = own ? *own : std::string();
        ui_->textField({}, value, 200, x, y, w, rowH);
        if (value != (own ? *own : std::string())) {
            setTranslation(code, english, value); // (may move or erase what `own` pointed at)
            language = std::ranges::find(project_.languages, code, &Project::Language::code);
        }
        y += rowH;
        if (value.empty()) // a package's word for it, if it has one
            if (const std::string* theirs = translated(english, false)) {
                overlay_->text(x, y + 2 * S, fitText(trf("From a package: {}", *theirs), w, S * 0.85f), th().textDim, S * 0.85f);
                y += 16 * S;
            }
        y += gap;
    }
    return y;
}

// Project page: the packages - collections of runes for several projects (logic/Project.h; a package is no
// project). Every package there is can be switched on for this project; of those in use the runes are listed: open
// one (to read it, or to change it if the package is the user's) or make it the project's own. Below: a new package
// from the runes of a folder of the project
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
            return y + rowH; // (the runes below have changed)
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
    }
    y += wrappedText(*overlay_, x, y, w,
                     tr("A package is a collection of runes for several projects: building blocks to use (\"Uses the "
                        "runes\") and to run (\"Run a rune\"), named @PACKAGE/RUNE. It is referenced, not copied - "
                        "\"Make it my own\" copies one rune into the project to change it."),
                     th().textDim, S * 0.9f) + 2 * gap;

    // A new package from runes of the project
    ui_->textField(tr("New package"), newPackageName_, 32, x, y, w, rowH, 110 * S);
    y += rowH + gap;
    if (!newPackageFolder_.empty() && std::ranges::find(project_.runeFolders, newPackageFolder_) == project_.runeFolders.end())
        newPackageFolder_.clear();
    pickName(tr("Runes of"), newPackageFolder_, project_.runeFolders, tr("(all runes of the project)").c_str(), x, y, w, "package folder");
    if (ui_->button(tr("Make a package of these runes"), x, y, w, rowH)) {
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
            say(outside.empty() ? trn("{} rune written as the package {}", "{} runes written as the package {}", written, name)
                                : trf("Package {} written - but its runes need runes that are not in it: {}", name, missing), 8);
        }
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("The runes are copied into the folder \"packages\" beside the projects; this project uses the "
                        "new package at once. The runes here stay - delete them once the project uses those of the "
                        "package."),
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
                        "(node \"Setting of the world\")."),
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
        y += rowH + 2 * gap;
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
        iconCentered(Icon::Rune, x + 4 * S + kIconSize * S * 0.5f, y + rowH * 0.5f, errors ? th().error : th().accent);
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

    // Templates: a click opens one in its tab
    overlay_->text(x, y, tr("Templates"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    for (const AssetTemplate& t : project_.templates) {
        const bool hot = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH;
        if (hot) overlay_->rect(x, y, w, rowH, th().hover);
        iconCentered(Icon::Template, x + 4 * S + kIconSize * S * 0.5f, y + rowH * 0.5f, th().textDim);
        const BaseTypeDef* type = findBaseType(t.base);
        const std::string kind = type ? tr(type->name) : "?";
        const float kindW = Overlay::textWidth(kind, S * 0.9f), textY = y + (rowH - Overlay::lineHeight(S)) * 0.5f;
        const float nameX = x + 10 * S + kIconSize * S;
        overlay_->text(nameX, textY, fitText(t.name, w - (nameX - x) - kindW - 12 * S, S), th().text, S);
        overlay_->text(x + w - 4 * S - kindW, textY + 1 * S, kind, th().textDim, S * 0.9f);
        if (hot && in.wasMouseClicked()) {
            openTab(Workspace::Templates, t.name);
            return y;
        }
        y += rowH + 2 * S;
    }
    y += gap;
    const float half = (w - gap) * 0.5f, third = (w - 2 * gap) / 3.0f;
    if (ui_->button(tr("+ Enemy"), x, y, half, rowH)) openTab(Workspace::Templates, addTemplate("enemy"));
    else if (ui_->button(tr("+ Structure"), x + half + gap, y, half, rowH)) openTab(Workspace::Templates, addTemplate("structure"));
    y += rowH + gap;
    if (ui_->button(tr("+ Item"), x, y, third, rowH)) openTab(Workspace::Templates, addTemplate("item"));
    else if (ui_->button(tr("+ Recipe"), x + third + gap, y, third, rowH)) openTab(Workspace::Templates, addTemplate("recipe"));
    else if (ui_->button(tr("+ Gathering spot"), x + 2 * (third + gap), y, third, rowH))
        openTab(Workspace::Templates, addTemplate("gather"));
    y += rowH + gap;
    if (ui_->button(tr("+ Race"), x, y, third, rowH)) openTab(Workspace::Templates, addTemplate("race"));
    else if (ui_->button(tr("+ Faction"), x + third + gap, y, third, rowH)) openTab(Workspace::Templates, addTemplate("faction"));
    else if (ui_->button(tr("+ Material"), x + 2 * (third + gap), y, third, rowH))
        openTab(Workspace::Templates, addTemplate("material"));
    return drawTranslations(x, y + rowH + 18 * S, w);
}
