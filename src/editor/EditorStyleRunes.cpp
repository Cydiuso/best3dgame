// Character and camera runes in the editor – see Editor.h and rules/PlayStyle.h.
//
// A rune of the kind Character says how a player moves and looks (free in 3D or jump and run, figure, speed and the
// rules of the jump): its tab shows the values as a form (no canvas), next to it where the rune is used – as the
// default of the project, as the one of the open scene (for when it is the map), and that the logic switches to it
// with "Set character". A rune of the kind Camera has the canvas like a rule rune, with the nodes of the camera
// (NodeDomain::Camera: "Every frame", "Camera of the view", the figure, "Set camera"); its view and values (first
// person, third person, from the side) are in the inspector while no node is selected (drawCameraInspector). The
// project page and the inspector of the scene choose them (runeChoice).
#include <algorithm>
#include <cmath>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"

namespace {
// Figures to choose from, in this order
constexpr uint8_t kFigureChoices[] = {kNoFigure,  kFigureChoice, kFigurePerson, kFigureSprout,
                                      kFigureCar, kFigureKart,   kFigureKart + kFigureSprout};

// Name of a key for display: letters and digits as they are, the others translated
} // namespace

Icon Editor::runeIcon(RuneKind kind) {
    switch (kind) {
    case RuneKind::Character: return Icon::Character;
    case RuneKind::Camera: return Icon::Camera;
    case RuneKind::Screen: return Icon::Screen;
    case RuneKind::Logic: break;
    }
    return Icon::Rune;
}

bool Editor::runeChoice(std::string_view label, std::string& value, RuneKind kind, const char* empty, float x, float& y,
                        float w) {
    const std::string before = value;
    pickName(label, value, project_.runesOfKind(kind), empty, x, y, w, {}, "runes " + project_.name, runeIcon(kind));
    return value != before;
}

// Which parts of the built-in HUD a screen rune shows by a rune of the package "Standard" it uses: 0 = none of
// them, 1 = "Basics" (messages, chat, the list of the players ...), 2 = "Hud" (all of it)
int Editor::screenBuiltinHud(const Rune& rune) const {
    if (std::ranges::find(rune.uses, kStandardHud) != rune.uses.end()) return 2;
    return std::ranges::find(rune.uses, kStandardBasics) != rune.uses.end() ? 1 : 0;
}

void Editor::setScreenBuiltinHud(Rune& rune, int shows) {
    std::erase(rune.uses, kStandardHud);
    std::erase(rune.uses, kStandardBasics);
    if (shows > 0) rune.uses.emplace_back(shows == 2 ? kStandardHud : kStandardBasics);
    if (shows > 0 && std::ranges::find(project_.packages, kStandardPackage) == project_.packages.end()) {
        project_.packages.emplace_back(kStandardPackage);
        project_.loadPackages();
    }
}

// The runes the open rune uses (Rune::uses): their graphs belong to it - their events run with it, "Trigger custom
// event" reaches their custom events, variables of the same name are shared. One row per rune (choosing "none" takes
// it out) and an empty one to add another; runes of the packages of the project are offered too ("@NAME/PATH")
void Editor::drawRuneUses(float x, float& y, float w) {
    Rune* rune = project_.findRune(runeOpen_);
    if (!rune) return;
    const float S = s(), gap = 6 * S;
    overlay_->text(x, y, tr("Uses the runes"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::vector<std::string> offered = project_.usableRunes(rune->kind, rune->path, true); // (scripts too)
    std::vector<std::string> uses = rune->uses;
    uses.emplace_back(); // the row that adds one
    for (size_t i = 0; i < uses.size(); ++i) {
        const std::string before = uses[i];
        pickName(i + 1 < uses.size() ? trf("Rune {}", i + 1) : tr("Add"), uses[i], offered, tr("(none)").c_str(), x, y, w, {},
                 std::format("uses {} {}", rune->path, i), runeIcon(rune->kind));
        if (uses[i] == before) continue;
        std::erase(uses, std::string()); // (none chosen: that row goes, and the adding row with it)
        std::vector<std::string> unique;
        for (const std::string& path : uses)
            if (std::ranges::find(unique, path) == unique.end()) unique.push_back(path);
        rune->uses = std::move(unique);
        projectChanged();
        return;
    }
    y += wrappedText(*overlay_, x, y, w,
                     tr("The graphs of these runes belong to this one: their events run with it, \"Trigger custom "
                        "event\" reaches their custom events, variables of the same name are shared. So a menu or a "
                        "rule is built once and used in several runes."),
                     th().textDim, S * 0.9f) + 2 * gap;
}

// The project and the scene name runes by their path; a renamed or deleted rune takes these references along
void Editor::renameRuneReferences(const std::string& before, const std::string& after) {
    auto follow = [&](std::string& path, bool scene) {
        if (path != before) return;
        path = after;
        (scene ? changed_ : projectDirty_) = true;
    };
    follow(project_.characterRune, false);
    follow(project_.cameraRune, false);
    follow(project_.screenRune, false);
    for (Rune& rune : project_.runes) // runes that use it
        for (std::string& used : rune.uses) follow(used, false);
    for (AssetTemplate& t : project_.templates) // the behavior of the enemies of a template
        if (t.text("behavior") == before) {
            t.setText("behavior", after);
            projectDirty_ = true;
        }
    if (scene_) {
        follow(scene_->rune, true);
        follow(scene_->character, true);
        follow(scene_->camera, true);
        for (SceneEntity& e : scene_->entities) follow(e.rune, true); // runes of single objects
    }
    renameRuneInScripts(before, after);
    // Nodes "Set character" / "Set camera" name them in their pin; "Call a function of a script" in front of the function
    for (Rune& rune : project_.runes)
        for (LogicNode& node : rune.graph.nodes) {
            if (node.type == "flow.call_script" && !after.empty() && node.param.starts_with(before + kScriptFunctionMark))
                node.param = after + node.param.substr(before.size());
            const std::vector<PinDef> pins = rune.graph.inputs(node);
            for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i)
                if ((std::string_view(pins[i].key) == "character" || std::string_view(pins[i].key) == "camera") &&
                    node.values[i].text == before)
                    node.values[i].text = after;
        }
}

void Editor::drawStyleWorkspace() {
    Rune* rune = project_.findRune(runeOpen_);
    if (!rune) return;
    const float S = s(), W = (float)window_->clientWidth(), top = contentTop(), bottom = contentBottom();
    panelGround(0, top, W, bottom - top);
    const float pageTop = top + std::round(kHeaderH * S);
    const Input& in = window_->input();
    scrollArea(styleScroll_, styleHeight_, 0, pageTop, W, bottom - pageTop); // (the bar lies in the margin)

    const float margin = 16 * S, gap = 28 * S;
    const float colW = std::floor(std::min(440 * S, (W - 2 * margin - gap) / 2));
    const float x0 = std::round((W - 2 * colW - gap) * 0.5f), x1 = x0 + colW + gap;
    const float y0 = pageTop + 12 * S - styleScroll_;
    const float rowH = kRowH * S, rowGap = 6 * S, labelW = 60 * S;
    float y = y0;
    auto heading = [&](float hx, float& hy, std::string_view text) {
        overlay_->text(hx, hy, text, th().accent, S, true, FontStyle::Bold);
        hy += 22 * S;
    };
    auto note = [&](float nx, float& ny, std::string_view text) {
        ny += wrappedText(*overlay_, nx, ny, colW, text, th().textDim, S * 0.9f) + rowGap;
    };
    // Number fields of a table (StyleField or SideField, whose flags are check boxes); the explanation of the row under
    // the mouse in the status bar
    auto fields = [&](auto table, auto& style) {
        for (const auto& field : table) {
            float value = style.*field.member;
            bool flag = false;
            if constexpr (requires { field.flag; }) flag = field.flag;
            if (flag) {
                if (ui_->checkbox(tr(field.name), value > 0, x0, y, colW, rowH)) {
                    style.*field.member = value > 0 ? 0.0f : 1.0f;
                    projectChanged();
                }
            } else if (const std::string label = field.unit[0] ? std::format("{} ({})", tr(field.name), field.unit) : tr(field.name);
                       numberField(label, value, x0, y, colW, rowH, 170)) {
                style.*field.member = std::clamp(value, field.min, field.max);
                projectChanged();
            }
            if (in.mouseX() >= x0 && in.mouseX() < x0 + colW && in.mouseY() >= y && in.mouseY() < y + rowH) hint_ = tr(field.help);
            y += rowH + 4 * S;
        }
    };

    // Left: name and the values
    heading(x0, y, tr(runeKindName(rune->kind)));
    const std::string path = rune->path;
    std::string name = rune->name();
    ui_->textField(tr("Name"), name, 40, x0, y, colW, rowH, labelW);
    if (name != rune->name()) renameRune(path, name); // only valid and free names take
    y += rowH + rowGap;
    rune = project_.findRune(runeOpen_); // (renaming changed the path)
    if (!rune) return;
    overlay_->text(x0, y, fitText(trf("Folder: {}", rune->folder().empty() ? tr("(top level)") : rune->folder()), colW, S),
                  th().textDim, S);
    y += 30 * S;
    if (rune->kind == RuneKind::Character) {
        CharacterStyle& c = rune->character;
        heading(x0, y, tr("Movement"));
        static constexpr Movement kMovements[] = {Movement::Free, Movement::Side, Movement::Drive};
        static constexpr const char* kMovementNames[] = {trKey("Free (3D)"), trKey("Jump and run"), trKey("Driving")};
        const int movement = (int)(std::ranges::find(kMovements, c.movement) - std::begin(kMovements));
        if (const int step = ui_->choice(tr("Movement"), tr(kMovementNames[movement]), x0, y, colW, rowH, movement, 3)) {
            c.movement = kMovements[std::clamp(movement + step, 0, 2)];
            if (c.movement == Movement::Drive && c.figure == kNoFigure) c.figure = kFigureCar; // (it looks like one)
            projectChanged();
        }
        y += rowH + rowGap;
        note(x0, y, c.movement == Movement::Side
                        ? tr("Running and jumping in one plane (z = play plane), keys left/right and jump, as in 2D games. "
                             "The camera of the player should then look from the side.")
                    : c.movement == Movement::Drive
                        ? tr("A vehicle: forward/back are gas and brake, left/right steer, jump is the handbrake (it drifts). "
                             "The view follows the vehicle; a camera from behind fits.")
                        : tr("Walking, sprinting, jumping and swimming freely in 3D; the mouse turns the view."));
        heading(x0, y, tr("Figure"));
        // (the templates "Figure" of the project, by their names, then the ones built in)
        std::vector<DropItem> figures;
        for (const uint8_t figure : kFigureChoices)
            figures.push_back({.value = std::to_string(figure), .label = tr(figureName(figure))});
        bool known = c.figure != kFigureNamed;
        for (const AssetTemplate& t : project_.templates) {
            if (t.base != "figure") continue;
            figures.push_back({.value = "=" + t.name, .label = trf("Figure \"{}\"", t.name)});
            known |= t.name == c.figureName;
        }
        const std::string now = c.figure == kFigureNamed ? "=" + c.figureName : std::to_string(c.figure);
        const std::string shown = c.figure != kFigureNamed ? tr(figureName(c.figure))
                                                           : trf("Figure \"{}\"", c.figureName) + (known ? "" : " ?");
        std::string chosen;
        if (dropRow("figure", tr("Model"), shown, now, std::move(figures), x0, y, colW, rowH, chosen, !known) && chosen != now) {
            c.figure = chosen[0] == '=' ? kFigureNamed : (uint8_t)std::stoi(chosen);
            c.figureName = chosen[0] == '=' ? chosen.substr(1) : std::string();
            projectChanged();
        }
        y += rowH + rowGap;
        note(x0, y, c.figure == kFigureChoice && c.movement == Movement::Drive
                        ? tr("At the start every player chooses one of the templates \"Figure\" of the project with the look "
                             "of a vehicle (C changes it); the screen rune shows the choice.")
                    : c.figure == kFigureChoice
                        ? tr("At the start every player chooses one of the templates \"Figure\" of the project (C changes it); "
                             "the screen rune shows the choice.")
                    : c.figure == kNoFigure ? tr("Every player looks like their race.")
                                            : tr("Every player with this character looks like this figure; it plays with the "
                                                 "values of the character."));
        // Whether a player may choose another race or side in a world (a screen rune offers it)
        if (ui_->checkbox(tr("Players choose their race in a world"), c.chooseRace, x0, y, colW, rowH)) {
            c.chooseRace = !c.chooseRace;
            projectChanged();
        }
        y += rowH + rowGap;
        if (ui_->checkbox(tr("Players choose their side in a world"), c.chooseSide, x0, y, colW, rowH)) {
            c.chooseSide = !c.chooseSide;
            projectChanged();
        }
        y += rowH + rowGap;
        // The debug key F4: flying through everything (off in a race or a jump and run - there it is a cheat)
        if (ui_->checkbox(tr("Flying with F4 (a debug key)"), c.fly, x0, y, colW, rowH)) {
            c.fly = !c.fly;
            projectChanged();
        }
        y += rowH + rowGap;
        if (c.movement == Movement::Side) { // (on a map in 2D an image of the project may stand for the figure)
            if (pickName(tr("Picture in 2D"), c.picture, projectImages(), tr("(built-in figure)").c_str(), x0, y, colW,
                         "character picture", "images " + project_.name))
                projectChanged();
            note(x0, y, tr("On a map in 2D: an image of the project with four frames of the same width side by side - "
                           "standing, two steps of running, in the air - each looking to the right."));
        }
        heading(x0, y, c.movement == Movement::Side    ? tr("Rules of the jump and run")
                       : c.movement == Movement::Drive ? tr("Rules of driving")
                                                       : tr("Values"));
        if (c.movement == Movement::Drive) {
            fields(driveFields(), c.drive);
        } else if (c.movement == Movement::Side) {
            fields(sideFields(), c.side);
            note(x0, y, tr("Jump height and jump duration give gravity and take-off speed. Blocks are 2 m in size: "
                           "3.1 m jump height clears one step, not two."));
        } else {
            fields(characterFields(), c);
            fields(walkFields(), c.walk);
        }
        y += rowGap;
        heading(x0, y, tr("Health, stamina, blows and pickups"));
        fields(vitalFields(), c.vitals);
        // Own keys: the graph of the character and the rules of the match hear of them by their name
        y += rowGap;
        heading(x0, y, tr("Actions"));
        int removeAction = -1;
        // A row per action: its name, then its standard keys – key, alternative key, button of the gamepad
        const float removeW = 26 * S, keyGap = 4 * S, keyW = std::floor(86 * S);
        const float nameW = colW - 3 * (keyW + keyGap) - removeW - keyGap;
        if (!c.actions.empty()) {
            static constexpr const char* kColumns[kActionKeys] = {trKey("Key"), trKey("Alternative"), trKey("Gamepad")};
            for (int k = 0; k < kActionKeys; ++k)
                overlay_->text(x0 + nameW + keyGap + (float)k * (keyW + keyGap) + 2 * S, y,
                               fitText(tr(kColumns[k]), keyW - 2 * S, S * 0.85f), th().textDim, S * 0.85f);
            y += 16 * S;
        }
        for (size_t i = 0; i < c.actions.size(); ++i) {
            CharacterAction& action = c.actions[i];
            const std::string before = action.name;
            ui_->textField("", action.name, 24, x0, y, nameW, rowH, 0);
            if (action.name != before) {
                if (c.botAction == before) c.botAction = action.name; // (its computer players keep using it)
                projectChanged();
            }
            for (int k = 0; k < kActionKeys; ++k) {
                if (!keyButton(std::format("action {} {} {}", rune->path, i, k), action.keys[(size_t)k], k == 2,
                               x0 + nameW + keyGap + (float)k * (keyW + keyGap), y, keyW, rowH))
                    continue;
                for (int other = 0; other < kActionKeys; ++other) // (the same key twice: the other place gives it up)
                    if (other != k && action.keys[(size_t)k] && action.keys[(size_t)other] == action.keys[(size_t)k])
                        action.keys[(size_t)other] = 0;
                projectChanged();
            }
            if (ui_->button("x", x0 + colW - removeW, y, removeW, rowH)) removeAction = (int)i;
            y += rowH + 4 * S;
            // When its computer players press it (below the keys, the value beside the choice)
            const float botW = std::floor(colW * 0.68f);
            std::vector<DropItem> whens;
            for (int when = 0; when <= (int)BotPress::Sometimes; ++when)
                whens.push_back({.value = botPressKey((BotPress)when), .label = tr(botPressName((BotPress)when))});
            std::string picked;
            if (dropRow(std::format("bot press {} {}", rune->path, i), tr("Computer players"), tr(botPressName(action.bot)),
                        botPressKey(action.bot), std::move(whens), x0, y, action.bot == BotPress::Never ? colW : botW, rowH,
                        picked) &&
                picked != botPressKey(action.bot)) {
                for (int when = 0; when <= (int)BotPress::Sometimes; ++when)
                    if (picked == botPressKey((BotPress)when)) action.bot = (BotPress)when;
                action.botValue = botPressStandard(action.bot);
                projectChanged();
            }
            if (action.bot != BotPress::Never) {
                const bool hurt = action.bot == BotPress::Hurt; // (shown in percent)
                float value = hurt ? action.botValue * 100 : action.botValue;
                if (numberField(hurt ? "%" : action.bot == BotPress::Near ? "m" : "s", value, x0 + botW + keyGap, y,
                                colW - botW - keyGap, rowH, 24 * S)) {
                    action.botValue = std::clamp(hurt ? value / 100 : value, hurt ? 0.05f : 0.5f, hurt ? 1.0f : 600.0f);
                    projectChanged();
                }
            }
            y += rowH + 8 * S;
        }
        if (removeAction >= 0) {
            if (c.botAction == c.actions[(size_t)removeAction].name) c.botAction.clear();
            c.actions.erase(c.actions.begin() + removeAction);
            projectChanged();
        }
        if (c.actions.size() < (size_t)kMaxCharacterActions && ui_->button(tr("+ Action"), x0, y, colW, rowH)) {
            std::string fresh = tr("Action");
            for (int n = 2; c.actionIndex(fresh) >= 0; ++n) fresh = std::format("{} {}", tr("Action"), n);
            c.actions.push_back({.name = fresh});
            projectChanged();
        }
        y += rowH + rowGap;
        note(x0, y, tr("An action is a command of this character with a name. Click a key to choose another: these are "
                       "the standard keys, every player can change them in the options of the game. The graph of the "
                       "character reacts to an action at once (\"Action pressed\": a dash, a double jump), the rules of "
                       "the match hear it as \"Player triggers an action\" (heal, shoot)."));
        // How its computer players fight: close with a blow, or from afar with one of the actions (a shot)
        heading(x0, y, tr("Computer players"));
        std::vector<DropItem> attacks{{.value = "", .label = tr("Close: a blow")}};
        for (const CharacterAction& a : c.actions) attacks.push_back({.value = a.name, .label = a.name});
        std::string attack;
        if (dropRow("bot action", tr("Attack with"), c.botAction.empty() ? tr("Close: a blow") : c.botAction,
                    c.botAction, std::move(attacks), x0, y, colW, rowH, attack) &&
            attack != c.botAction) {
            c.botAction = attack;
            projectChanged();
        }
        y += rowH + rowGap;
        if (!c.botAction.empty()) {
            static const StyleField<CharacterStyle> kBotRange[] = {
                {"bot_range", trKey("Range"), &CharacterStyle::botRange, 2.0f, 200.0f, "m",
                 trKey("From this far computer players attack with the action; closer than about half of it they stop and step aside.")}};
            fields(std::span(kBotRange), c);
        }
        note(x0, y, c.botAction.empty()
                        ? tr("Computer players with this character run to the nearest player they may hurt and strike.")
                        : tr("Computer players with this character go for the nearest player they may hurt, aim and press "
                             "the action while they see them - what it does is up to the rules."));
        heading(x0, y, tr("Graph"));
        if (ui_->button(rune->graph.nodes.empty() ? tr("Open the graph") : trn("Open the graph ({} node)", "Open the graph ({} nodes)",
                                                                              (int)rune->graph.nodes.size()),
                       x0, y, colW, rowH, true))
            styleGraph_ = true;
        y += rowH + rowGap;
        note(x0, y, tr("The graph runs in every simulation step of a player with this character and changes how it moves: "
                       "speed, gravity and jump height of the step, a push, a jump in the air. Without nodes the values "
                       "above apply alone."));
    }
    float lowest = y;

    // Right: where it is used
    y = y0;
    const bool character = true; // (a camera has the canvas: drawCameraInspector)
    heading(x1, y, tr("Used by"));
    std::string& projectRef = character ? project_.characterRune : project_.cameraRune;
    const bool ofProject = projectRef == rune->path;
    if (ui_->checkbox(character ? tr("Character of the project") : tr("Camera of the project"), ofProject, x1, y, colW, rowH)) {
        projectRef = ofProject ? std::string() : rune->path;
        projectChanged();
    }
    y += rowH + rowGap;
    if (scene_) {
        std::string& sceneRef = character ? scene_->character : scene_->camera;
        const bool ofScene = sceneRef == rune->path;
        if (ui_->checkbox(trf("In the scene {}", scene_->name), ofScene, x1, y, colW, rowH)) {
            sceneRef = ofScene ? std::string() : rune->path;
            changed_ = true;
        }
        y += rowH + rowGap;
    }
    y += rowGap;
    const float textW = colW;
    y += wrappedText(*overlay_, x1, y, textW,
                     character ? tr("A match starts with the character of its map, otherwise with that of the project. "
                                    "The logic gives a player another one with the node \"Set character\" - e.g. jump "
                                    "and run in a section of the map (event \"Player enters a volume\").")
                               : tr("A match starts with the camera of its map, otherwise with that of the project. The "
                                    "logic gives a player another one with the node \"Set camera\"."),
                     th().textDim, S * 0.9f) + 2 * rowGap;
    if (ui_->button(tr("Project settings"), x1, y, colW, rowH)) openTab(Workspace::Project);
    y += rowH;
    lowest = std::max(lowest, y);
    styleHeight_ = lowest + styleScroll_ + 12 * S - pageTop;
    panelHeader(0, top, W, trf("{} {}", tr(runeKindName(rune->kind)), rune->path)); // above what scrolled under it
    if (hint_.empty()) hint_ = tr("Changes apply in the next match  ·  mouse wheel: scroll  ·  F5: play the project");
    figures_.clear();
}

// Inspector of a camera rune while no node is selected: its name, the view with its values (the camera the graph gets
// as "Camera of the view" – and the picture as long as the graph sets none), where it is used
void Editor::drawCameraInspector(float x, float& y, float w) {
    Rune* rune = project_.findRune(runeOpen_);
    if (!rune) return;
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 96 * S;
    const Input& in = window_->input();
    auto heading = [&](std::string_view text) {
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    heading(tr("Camera"));
    const std::string path = rune->path;
    std::string name = rune->name();
    ui_->textField(tr("Name"), name, 40, x, y, w, rowH, labelW);
    if (name != rune->name()) renameRune(path, name); // only valid and free names take
    y += rowH + gap;
    rune = project_.findRune(runeOpen_); // (renaming changed the path)
    if (!rune) return;
    CameraStyle& c = rune->camera;
    heading(tr("View"));
    const int view = (int)c.view;
    constexpr int kViews = (int)CameraView::Screen + 1;
    if (const int step = ui_->choice(tr("View"), tr(cameraViewName(c.view)), x, y, w, rowH, view, kViews)) {
        c.resetFor((CameraView)std::clamp(view + step, 0, kViews - 1)); // the values that fit the new view
        projectChanged();
    }
    y += rowH + gap;
    for (const auto& field : cameraFields(c.view)) {
        float value = c.*field.member;
        const std::string label = field.unit[0] ? std::format("{} ({})", tr(field.name), field.unit) : tr(field.name);
        if (numberField(label, value, x, y, w, rowH, 130)) {
            c.*field.member = std::clamp(value, field.min, field.max);
            projectChanged();
        }
        if (in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + rowH) hint_ = tr(field.help);
        y += rowH + 4 * S;
    }
    if (c.view != CameraView::Screen) { // what stands over the other players
        y += gap;
        heading(tr("Over the other players"));
        static const char* const kNames[] = {trKey("Always"), trKey("When aimed at"), trKey("Never##names")};
        const int names = (int)c.names;
        if (const int step = ui_->choice(tr("Names##tags"), tr(kNames[names]), x, y, w, rowH, names, 3)) {
            c.names = (NameTags)std::clamp(names + step, 0, 2);
            projectChanged();
        }
        y += rowH + 4 * S;
        if (c.names != NameTags::Never) {
            if (ui_->checkbox(tr("Health##tags"), c.healthBars, x, y, w, rowH, c.healthBars ? tr("under the name") : tr("off"))) {
                c.healthBars = !c.healthBars;
                projectChanged();
            }
            y += rowH + 4 * S;
        }
        y += wrappedText(*overlay_, x, y, w,
                         c.names == NameTags::Aimed
                             ? tr("A name shows while the cross of the view points at the player (nothing in between) "
                                  "and fades out after: nobody sees through walls who is where.")
                             : c.names == NameTags::Never ? tr("No names and no health over the other players.")
                                                          : tr("Every player within 70 m has the name over the head."),
                         th().textDim, S * 0.9f) + gap;
    }
    if (c.view == CameraView::Screen)
        y += wrappedText(*overlay_, x, y, w,
                         tr("No picture of the world: only what the screen rune draws is seen - a game in 2D (a board, "
                            "cards). Draw a box over the whole screen as its ground."),
                         th().textDim, S * 0.9f) + gap;
    y += wrappedText(*overlay_, x, y, w,
                     rune->graph.nodes.empty()
                         ? tr("Without nodes the picture is this view. For a camera of your own start with \"Every "
                              "frame\", take \"Camera of the view\" or the figure, and end with \"Set camera\": "
                              "position, angles and view angle are free (shake, zoom, rails, a view from above).")
                         : tr("The graph runs before every picture and sets the camera; \"Camera of the view\" gives it "
                              "this view to build on."),
                     th().textDim, S * 0.9f) + 2 * gap;
    heading(tr("Used by"));
    const bool ofProject = project_.cameraRune == rune->path;
    if (ui_->checkbox(tr("Camera of the project"), ofProject, x, y, w, rowH)) {
        project_.cameraRune = ofProject ? std::string() : rune->path;
        projectChanged();
    }
    y += rowH + gap;
    if (scene_) {
        const bool ofScene = scene_->camera == rune->path;
        if (ui_->checkbox(fitText(trf("In the scene {}", scene_->name), w - 40 * S, S), ofScene, x, y, w, rowH)) {
            scene_->camera = ofScene ? std::string() : rune->path;
            changed_ = true;
        }
        y += rowH + gap;
    }
    y += wrappedText(*overlay_, x, y, w,
                     tr("A match starts with the camera of its map, otherwise with that of the project. The logic gives a "
                        "player another one with the node \"Set camera\"."),
                     th().textDim, S * 0.9f) + gap;
    if (ui_->button(tr("Project settings"), x, y, w, rowH)) openTab(Workspace::Project);
    y += rowH;
}

// Inspector of a character rune that shows its graph, while no node is selected: back to its values, its actions
void Editor::drawCharacterInspector(float x, float& y, float w) {
    Rune* rune = project_.findRune(runeOpen_);
    if (!rune) return;
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    overlay_->text(x, y, tr("Character"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    overlay_->text(x, y, fitText(rune->path, w, S), th().text, S);
    y += 24 * S;
    if (ui_->button(tr("Values of the character"), x, y, w, rowH, true)) styleGraph_ = false;
    y += rowH + 2 * gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("The graph runs in every simulation step of a player with this character (60 per second), on "
                        "the server and in the prediction of the client. Start with \"Every step\" or \"Action "
                        "pressed\". Its variables belong to each player: at most four numbers."),
                     th().textDim, S * 0.9f) + 2 * gap;
    overlay_->text(x, y, tr("Actions"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (rune->character.actions.empty()) {
        y += wrappedText(*overlay_, x, y, w, tr("None yet: add them under the values of the character."), th().textDim, S * 0.9f) + gap;
    }
    for (const CharacterAction& action : rune->character.actions) {
        std::string keys; // its standard keys, e.g. "Q, Pad X"
        for (const InputCode code : action.keys)
            if (code) keys += (keys.empty() ? "" : ", ") + inputCodeLabel(code);
        overlay_->text(x, y, fitText(std::format("{}  ·  {}", action.name, keys.empty() ? std::string("-") : keys), w, S), th().text, S);
        y += 20 * S;
    }
}

// Inspector of a screen rune while no node is selected: its name, whether the built-in HUD stays, where it is used
void Editor::drawScreenInspector(float x, float& y, float w) {
    Rune* rune = project_.findRune(runeOpen_);
    if (!rune) return;
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 96 * S;
    overlay_->text(x, y, tr("Screen"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::string path = rune->path;
    std::string name = rune->name();
    ui_->textField(tr("Name"), name, 40, x, y, w, rowH, labelW);
    if (name != rune->name()) renameRune(path, name);
    y += rowH + gap;
    rune = project_.findRune(runeOpen_); // (renaming changed the path)
    if (!rune) return;
    // What the game itself draws - the health bar, the map, messages, the chat ... - are parts a screen rune shows
    // (node "Show a part of the built-in HUD"). The package "Standard" has two runes that show them: this choice
    // uses one of them (it is a line of "Uses the runes" below)
    const int shows = screenBuiltinHud(*rune);
    static constexpr const char* kShows[] = {trKey("nothing##hud"), trKey("messages and chat"), trKey("all of it")};
    if (const int step = ui_->choice(tr("Built-in HUD"), tr(kShows[shows]), x, y, w, rowH, shows, 3); step != 0) {
        setScreenBuiltinHud(*rune, std::clamp(shows + step, 0, 2));
        projectChanged();
    }
    y += rowH + gap;
    // The mouse as a pointer for the buttons of the HUD instead of turning the view
    if (ui_->checkbox(tr("Mouse pointer"), rune->screen.pointer, x, y, w, rowH)) {
        rune->screen.pointer = !rune->screen.pointer;
        projectChanged();
    }
    y += rowH + gap;
    // (its graph measures the window: the player's interface size has nothing to do there)
    if (ui_->checkbox(tr("Scales itself to the window"), rune->screen.fitsWindow, x, y, w, rowH)) {
        rune->screen.fitsWindow = !rune->screen.fitsWindow;
        projectChanged();
    }
    y += rowH + gap;
    const bool ofProject = project_.screenRune == rune->path;
    if (ui_->checkbox(tr("Screen of the project"), ofProject, x, y, w, rowH)) {
        project_.screenRune = ofProject ? std::string() : rune->path;
        projectChanged();
    }
    y += rowH + 2 * gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("The graph runs for every picture at each player: start with \"Draw the screen\" and draw texts, "
                        "bars and boxes. Positions count in units of the interface from an anchor (7 = top left, 5 = "
                        "center, 3 = bottom right), so it fits every window. Values come from the own figure and from the "
                        "rules (\"Value of the match\")."),
                     th().textDim, S * 0.9f) + gap;
    y += wrappedText(*overlay_, x, y, w,
                     shows == 2   ? tr("The health bar, the action bar and the map of the game stay.")
                     : shows == 1 ? tr("Only what this graph draws is shown (plus messages and chat).")
                                  : tr("Only what this graph draws is shown - and the parts of the built-in HUD it asks "
                                       "for (node \"Show a part of the built-in HUD\")."),
                     th().textDim, S * 0.9f) + 2 * gap;
    // Where things stand is easier to say with the mouse: the page "Screen" shows the picture, dragging moves them
    if (project_.screenRune == rune->path && ui_->button(tr("Arrange on the screen"), x, y, w, rowH)) {
        screenPageOpen_ = true;
        openTab(Workspace::Scene);
    }
    y += rowH + gap;
    if (ui_->button(tr("Project settings"), x, y, w, rowH)) openTab(Workspace::Project);
    y += rowH;
}

// Script steps (--script): character-rune PATH / camera-rune PATH / screen-rune PATH (create if new, open its tab; "hud-rune" and
// "project-hud" are the older names of the two steps for the screen rune),
// style-graph 0|1 (the tab of a character shows its graph), project-screen PATH|-, style PATH LINE ...
// (one line as in the rune file, e.g. "style Character movement side", "style Cam view third", "style Cam distance 6"),
// project-character PATH|-, project-camera PATH|-, scene-character PATH|-, scene-camera PATH|-; for older scripts
// play side|standard (the project's character plays jump and run or freely) and rule KEY VALUE (a rule of it)
bool Editor::runStyleScript(const std::vector<std::string>& w) {
    auto split = [](const std::string& path, std::string& folder, std::string& name) {
        const size_t slash = path.rfind('/');
        folder = slash == std::string::npos ? std::string() : path.substr(0, slash);
        name = slash == std::string::npos ? path : path.substr(slash + 1);
    };
    auto ensure = [&](const std::string& path, RuneKind kind) -> Rune* {
        std::string folder, name;
        split(path, folder, name);
        if (!project_.findRune(path)) createRune(folder, name, kind);
        Rune* rune = project_.findRune(path);
        return rune && rune->kind == kind ? rune : nullptr;
    };
    auto reference = [&](const std::string& word) { return word == "-" ? std::string() : word; };
    if ((w[0] == "character-rune" || w[0] == "camera-rune" || w[0] == "screen-rune" || w[0] == "hud-rune") && w.size() > 1) {
        const RuneKind kind = w[0] == "character-rune" ? RuneKind::Character : w[0] == "camera-rune" ? RuneKind::Camera : RuneKind::Screen;
        if (ensure(w[1], kind)) openRune(w[1]);
        else logInfo("Editor script: {} exists with another kind", w[1]);
        styleGraph_ = false;
    } else if (w[0] == "style-graph" && w.size() > 1) {
        styleGraph_ = w[1] != "0";
    } else if ((w[0] == "project-screen" || w[0] == "project-hud") && w.size() > 1) {
        project_.screenRune = reference(w[1]);
        projectChanged();
    } else if (w[0] == "style" && w.size() > 3) {
        Rune* rune = project_.findRune(w[1]);
        const std::vector<std::string> line(w.begin() + 2, w.end());
        bool ok = false;
        const bool graphLine = line[0] == "node" || line[0] == "value" || line[0] == "flow" || line[0] == "data" || line[0] == "variable";
        if (rune && rune->kind == RuneKind::Character && !graphLine) ok = parseCharacterLine(line, rune->character);
        if (rune && rune->kind == RuneKind::Screen && (line[0] == "pointer" || line[0] == "fits")) ok = parseScreenLine(line, rune->screen);
        // ("style PATH builtin 0|1|none": what the choice "Built-in HUD" says - messages and chat, all of it, nothing)
        if (rune && rune->kind == RuneKind::Screen && line[0] == "builtin" && line.size() > 1) {
            setScreenBuiltinHud(*rune, line[1] == "none" ? 0 : line[1] == "0" ? 1 : 2);
            ok = true;
        }
        if (rune && rune->kind == RuneKind::Camera) {
            if (line[0] == "view") { // a new view brings its values (as in the editor)
                CameraStyle view;
                parseCameraLine(line, view);
                rune->camera.resetFor(view.view);
                ok = true;
            } else {
                ok = parseCameraLine(line, rune->camera);
            }
        }
        if (!ok) logInfo("Editor script: style {} - no character or camera rune, or an unknown value", w[1]);
        projectChanged();
    } else if (w[0] == "project-character" && w.size() > 1) {
        project_.characterRune = reference(w[1]);
        projectChanged();
    } else if (w[0] == "project-camera" && w.size() > 1) {
        project_.cameraRune = reference(w[1]);
        projectChanged();
    } else if ((w[0] == "scene-character" || w[0] == "scene-camera") && w.size() > 1 && scene_) {
        (w[0] == "scene-character" ? scene_->character : scene_->camera) = reference(w[1]);
        changed_ = true;
    } else if (w[0] == "play" && w.size() > 1) {
        // The project's character (created as "Character" if it has none) plays jump and run or freely; jump and run
        // brings the camera "SideCamera" along
        const bool side = w[1] == "side";
        if (project_.characterRune.empty() || !project_.findRune(project_.characterRune)) {
            if (!side) return true; // free without a rune is the standard anyway
            project_.characterRune = "Character";
        }
        if (Rune* character = ensure(project_.characterRune, RuneKind::Character)) {
            character->character.movement = side ? Movement::Side : Movement::Free;
            if (side && character->character.figure == kNoFigure) character->character.figure = kFigureChoice;
        }
        if (side && project_.cameraRune.empty()) {
            project_.cameraRune = "SideCamera";
            if (Rune* camera = ensure(project_.cameraRune, RuneKind::Camera)) camera->camera.resetFor(CameraView::Side);
        }
        projectChanged();
    } else if (w[0] == "rule" && w.size() > 2) {
        if (Rune* character = project_.findRune(project_.characterRune); character && character->kind == RuneKind::Character)
            parseCharacterLine(w, character->character);
        else logInfo("Editor script: rule - the project has no character (play side first)");
        projectChanged();
    } else {
        return false;
    }
    return true;
}
