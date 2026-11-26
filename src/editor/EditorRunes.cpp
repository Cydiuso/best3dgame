// Runes in the editor – see Editor.h and logic/Project.h (Rune).
//
// A rune is a graph of visual logic: the project names the runes every match runs (e.g. the rules of its game mode),
// a scene names one more as its own (as the level blueprint of Unreal). The asset browser of the tab Scene shows the
// runes of the project like files in folders (tab "Runes"): new folder, new rune, open (double click: in a tab of its
// own), run it in the project, give it to the scene, delete.
#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <utility>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"

namespace {
constexpr double kDoubleClick = 0.45; // s between two clicks on the same card that open it
constexpr std::string_view kFolderMark = "/"; // runeChosen_ ending in it: a folder, otherwise a rune

bool inFolder(std::string_view path, std::string_view folder) { // directly in it, not deeper
    const size_t slash = path.rfind('/');
    const std::string_view parent = slash == std::string_view::npos ? std::string_view() : path.substr(0, slash);
    return parent == folder;
}
} // namespace

LogicGraph& Editor::logicGraph() {
    if (Rune* rune = project_.findRune(runeOpen_)) return rune->graph;
    noGraph_ = {}; // nothing open: an empty graph, what lands in it goes nowhere
    return noGraph_;
}
const LogicGraph& Editor::logicGraph() const { return const_cast<Editor*>(this)->logicGraph(); }

void Editor::openRune(const std::string& path) {
    if (project_.findRune(path)) openTab(Workspace::Logic, path);
}

void Editor::openRuneAt(const std::string& path, uint32_t node) {
    const Rune* rune = project_.findRune(path);
    if (!rune) return;
    openTab(Workspace::Logic, path);
    if (const LogicNode* n = rune->graph.find(node)) { // the node a bit in from the top left corner, selected
        logicSelected_ = node;
        variableSelected_ = -1;
        logicX_ = n->x - 200;
        logicY_ = n->y - 150;
    }
}

void Editor::drawRuneUses(std::string_view pinKey, const std::string& name, const std::string& ownRune, float x, float& y,
                          float w) {
    struct Use {
        std::string path;
        uint32_t    node = 0;
        std::string label;
    };
    std::vector<Use> uses;
    if (!ownRune.empty() && project_.findRune(ownRune)) uses.push_back({ownRune, 0, trf("{} (its own rune)", ownRune)});
    if (!name.empty())
        for (const Rune& rune : project_.runes)
            for (const LogicNode& node : rune.graph.nodes) {
                const NodeDef* def = findNodeDef(node.type);
                if (!def) continue;
                const std::vector<PinDef> pins = rune.graph.inputs(node);
                for (size_t i = 0; i < pins.size() && i < node.values.size(); ++i) {
                    if (pinKey != pins[i].key) continue;
                    // its name, or the filter of an event left empty: that rule runs for every one, this one too
                    const bool any = def->kind == NodeKind::Event && node.values[i].text.empty();
                    if (node.values[i].text == name || any)
                        uses.push_back({rune.path, node.id,
                                        std::format("{}: {}{}", rune.path, tr(def->name), any ? " " + tr("(any)") : "")});
                }
            }
    const float S = s(), rowH = kRowH * S, gap = 4 * S;
    overlay_.text(x, y, tr("Used in runes"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (uses.empty()) {
        y += wrappedText(overlay_, x, y, w,
                         tr("No rune names it yet. Choose its name in a node of a rune (e.g. at the pin \"Volume\" of "
                            "\"Player enters a volume\")."),
                         th().textDim, S * 0.9f) + gap;
        return;
    }
    const int scripted = std::exchange(gotoRuneUse_, -1);
    for (size_t i = 0; i < uses.size(); ++i) {
        const Use& use = uses[i];
        if (ui_.button(fitText(use.label, w - 16 * S, S, FontStyle::Bold), x, y, w, rowH) || scripted == (int)i) {
            if (use.node) openRuneAt(use.path, use.node);
            else openRune(use.path);
            return; // another tab is shown now
        }
        y += rowH + gap;
    }
    if (hint_.empty()) hint_ = tr("Click: open the rune at this node");
}

void Editor::setRunsInProject(const std::string& path, bool runs) {
    project_.setRunsInProject(path, runs);
    projectChanged();
    say(runs ? trf("Rune {} runs in every match of the project", path)
             : trf("Rune {} no longer runs in every match", path));
}

bool Editor::createRune(const std::string& folder, const std::string& name, RuneKind kind) {
    if (!isRuneName(name)) {
        say(tr("Not a valid name (no / \\ : * ? \" < > |)"));
        return false;
    }
    const std::string path = runePath(folder, name);
    if (project_.findRune(path) || std::ranges::find(project_.runeFolders, path) != project_.runeFolders.end()) {
        say(trf("\"{}\" exists already", path));
        return false;
    }
    Rune rune{.path = path, .kind = kind};
    if (kind == RuneKind::Camera) rune.camera.resetFor(CameraView::ThirdPerson);
    project_.runes.push_back(std::move(rune));
    project_.sortRunes();
    projectChanged();
    say(trf("Rune {} created - double click opens it", path));
    return true;
}

bool Editor::createRuneFolder(const std::string& folder, const std::string& name) {
    if (!isRuneName(name)) {
        say(tr("Not a valid name (no / \\ : * ? \" < > |)"));
        return false;
    }
    const std::string path = runePath(folder, name);
    if (project_.findRune(path) || std::ranges::find(project_.runeFolders, path) != project_.runeFolders.end()) {
        say(trf("\"{}\" exists already", path));
        return false;
    }
    project_.runeFolders.push_back(path);
    project_.sortRunes();
    projectDirty_ = true;
    return true;
}

void Editor::deleteRune(const std::string& path) {
    std::erase_if(project_.runes, [&](const Rune& r) { return r.path == path; });
    std::erase(project_.projectRunes, path);
    closeTabsOf(Workspace::Logic, path);
    if (scene_ && scene_->rune == path) assignRune({});
    renameRuneReferences(path, {}); // character, camera of project and scene; nodes
    if (runeChosen_ == path) runeChosen_.clear();
    projectChanged();
}

void Editor::deleteRuneFolder(const std::string& folder) {
    const std::string prefix = folder + "/";
    std::vector<std::string> gone;
    for (const Rune& r : project_.runes)
        if (r.path.starts_with(prefix)) gone.push_back(r.path);
    for (const std::string& path : gone) deleteRune(path);
    std::erase_if(project_.runeFolders, [&](const std::string& f) { return f == folder || f.starts_with(prefix); });
    if (runeFolder_ == folder || runeFolder_.starts_with(prefix)) runeFolder_.clear();
    runeChosen_.clear();
    projectDirty_ = true;
}

void Editor::newRuneEntry(bool folder, RuneKind kind) {
    const std::string base = folder                        ? tr("New folder")
                             : kind == RuneKind::Character ? tr("New character")
                             : kind == RuneKind::Camera    ? tr("New camera")
                             : kind == RuneKind::Hud       ? tr("New HUD")
                                                           : tr("New rune");
    std::string name = base;
    for (int n = 2; project_.findRune(runePath(runeFolder_, name)) ||
                    std::ranges::find(project_.runeFolders, runePath(runeFolder_, name)) != project_.runeFolders.end();
         ++n)
        name = std::format("{} {}", base, n);
    if (folder ? !createRuneFolder(runeFolder_, name) : !createRune(runeFolder_, name, kind)) return;
    select(0);
    runeChosen_ = runePath(runeFolder_, name) + (folder ? std::string(kFolderMark) : std::string());
}

bool Editor::renameRuneFolder(const std::string& folder, const std::string& name) {
    if (!isRuneName(name)) return false;
    const size_t slash = folder.rfind('/');
    const std::string renamed = runePath(slash == std::string::npos ? std::string() : folder.substr(0, slash), name);
    if (renamed == folder || project_.findRune(renamed) ||
        std::ranges::find(project_.runeFolders, renamed) != project_.runeFolders.end())
        return false;
    // The folder, its subfolders and every rune below it get the new beginning of their path
    auto moved = [&](const std::string& path) -> std::optional<std::string> {
        if (path == folder) return renamed;
        if (path.starts_with(folder + "/")) return renamed + path.substr(folder.size());
        return std::nullopt;
    };
    for (std::string& f : project_.runeFolders)
        if (auto to = moved(f)) f = *to;
    for (Rune& r : project_.runes)
        if (auto to = moved(r.path)) {
            if (scene_ && scene_->rune == r.path) {
                scene_->rune = *to;
                changed_ = true;
            }
            renameTabs(Workspace::Logic, r.path, *to);
            renameRuneReferences(r.path, *to);
            r.path = *to;
        }
    for (std::string& path : project_.projectRunes)
        if (auto to = moved(path)) path = *to;
    if (auto to = moved(runeFolder_)) runeFolder_ = *to;
    if (runeChosen_ == folder + std::string(kFolderMark)) runeChosen_ = renamed + std::string(kFolderMark);
    project_.sortRunes();
    projectDirty_ = true;
    return true;
}

bool Editor::renameRune(const std::string& path, const std::string& name) {
    Rune* rune = project_.findRune(path);
    if (!rune || !isRuneName(name)) return false;
    const std::string renamed = runePath(rune->folder(), name);
    if (renamed == path || project_.findRune(renamed)) return false;
    rune->path = renamed;
    renameTabs(Workspace::Logic, path, renamed);
    renameRuneReferences(path, renamed);
    std::ranges::replace(project_.projectRunes, path, renamed);
    if (runeChosen_ == path) runeChosen_ = renamed;
    if (scene_ && scene_->rune == path) { // the open scene names it: take the new name along
        scene_->rune = renamed;
        changed_ = true;
    }
    project_.sortRunes();
    projectDirty_ = true;
    return true;
}

void Editor::assignRune(const std::string& path) {
    if (!scene_) return;
    scene_->rune = path;
    changed_ = true;
    say(path.empty() ? tr("The scene has no rune now") : trf("Rune {} runs in this scene (as its map)", path));
}

// Tab "Runes" of the asset browser: a strip with the folder shown (Up), name field and the buttons, below it the folders
// and runes of this folder as cards. A click selects a card, a double click opens it (folder: go in; rune: its tab).
// What does not fit into one row of the strip continues in a second one
void Editor::drawRuneBrowser(float x0, float y0, float w0, float y1) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, pad = kPad * S;
    const Input& in = window_.input();
    float x = x0 + pad, y = y0 + gap;
    const float right = x0 + w0 - pad;
    auto place = [&](float w) { // next spot in the strip for something w wide (a new row if it does not fit)
        if (x + w > right && x > x0 + pad) {
            x = x0 + pad;
            y += rowH + gap;
        }
        const float at = x;
        x += w + gap;
        return at;
    };
    auto buttonWidth = [&](std::string_view label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 24 * S; };
    auto button = [&](std::string_view label, bool primary = false) {
        const float w = buttonWidth(label);
        const float at = place(w);
        return ui_.button(label, at, y, w, rowH, primary);
    };

    // Where we are: "Runes / folder / subfolder", Up goes one folder higher
    if (!runeFolder_.empty() && button(tr("Up"))) {
        const size_t slash = runeFolder_.rfind('/');
        runeFolder_ = slash == std::string::npos ? std::string() : runeFolder_.substr(0, slash);
        runeChosen_.clear();
    }
    std::string where = tr("Runes");
    for (size_t start = 0; start < runeFolder_.size();) {
        const size_t slash = runeFolder_.find('/', start);
        const size_t end = slash == std::string::npos ? runeFolder_.size() : slash;
        where += " / " + runeFolder_.substr(start, end - start);
        start = end + 1;
    }
    const float whereW = std::min(Overlay::textWidth(where, S, FontStyle::Bold) + 8 * S, 260 * S);
    const float whereX = place(whereW);
    overlay_.text(whereX, y + (rowH - Overlay::lineHeight(S)) * 0.5f, fitText(where, whereW, S, FontStyle::Bold), th().text, S,
                  true, FontStyle::Bold);

    // New folder or rune in this folder: with a free name, chosen right away – the inspector renames it (as in a file
    // manager)
    if (button(tr("+ Folder"))) newRuneEntry(true);
    if (button(tr("+ Rune"), true)) newRuneEntry(false);
    if (button(tr("+ Character"))) newRuneEntry(false, RuneKind::Character);
    if (button(tr("+ Camera"))) newRuneEntry(false, RuneKind::Camera);
    if (button(tr("+ HUD"))) newRuneEntry(false, RuneKind::Hud);
    // Cards: the folders of this folder, then its runes (alphabetical)
    struct Card {
        std::string path;
        bool        folder;
        RuneKind    kind = RuneKind::Logic;
    };
    std::vector<Card> cards;
    for (const std::string& f : project_.runeFolders)
        if (inFolder(f, runeFolder_)) cards.push_back({f, true});
    for (const Rune& r : project_.runes)
        if (inFolder(r.path, runeFolder_)) cards.push_back({r.path, false, r.kind});
    const float gridTop = y + rowH + 2 * gap, gridBottom = y1 - gap;
    const float cardH = std::min(gridBottom - gridTop, 112 * S), cardW = std::max(104 * S, cardH - 8 * S);
    if (cardH < 40 * S) return; // the area is too low for cards
    if (cards.empty()) {
        overlay_.text(x0 + pad, gridTop + 4 * S,
                      fitText(runeFolder_.empty() ? tr("No rune yet: press \"+ Rune\".")
                                                  : tr("This folder is empty."),
                              w0 - 2 * pad, S),
                      th().textDim, S);
        return;
    }
    const int perRow = std::max(1, (int)((w0 - 2 * pad + gap) / (cardW + gap)));
    const int rows = ((int)cards.size() + perRow - 1) / perRow;
    const bool overGrid = !dividerBusy() && in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= gridTop &&
                          in.mouseY() < gridBottom;
    if (overGrid && in.wheel() != 0) assetScroll_ -= in.wheel() * (cardH + gap);
    assetScroll_ = std::clamp(assetScroll_, 0.0f, std::max(0.0f, (float)rows * (cardH + gap) - gap - (gridBottom - gridTop)));
    for (size_t i = 0; i < cards.size(); ++i) {
        const Card& card = cards[i];
        const int col = (int)i % perRow, row = (int)i / perRow;
        const float cx = x0 + pad + (float)col * (cardW + gap), cy = gridTop + (float)row * (cardH + gap) - assetScroll_;
        if (cy < gridTop - 1 || cy + cardH > gridBottom + 1) continue; // only whole cards
        const std::string key = card.folder ? card.path + std::string(kFolderMark) : card.path;
        const bool selected = runeChosen_ == key;
        // Where it is used: by the open scene (rune, character, camera), by the project (runs, default)
        const bool used = !card.folder && scene_ &&
                          (scene_->rune == card.path || scene_->character == card.path || scene_->camera == card.path);
        const bool inProject = !card.folder && (project_.runsInProject(card.path) || project_.characterRune == card.path ||
                                                project_.cameraRune == card.path);
        if (ui_.card(cx, cy, cardW, cardH, selected)) {
            const bool twice = runeClicked_ == key && time_ - runeClickAt_ < kDoubleClick;
            select(0); // the inspector shows the card (like the details of an asset)
            runeChosen_ = key;
            runeClicked_ = key;
            runeClickAt_ = time_;
            if (twice && card.folder) {
                runeFolder_ = card.path;
                runeChosen_.clear();
                runeClicked_.clear();
            } else if (twice) {
                openRune(card.path);
            }
        }
        const std::string name = card.path.substr(card.path.rfind('/') == std::string::npos ? 0 : card.path.rfind('/') + 1);
        iconCentered(card.folder ? Icon::Folder : runeIcon(card.kind), cx + cardW * 0.5f, cy + (cardH - 22 * S) * 0.5f,
                     card.folder ? th().textDim : used || inProject ? th().accent : th().text, true);
        overlay_.textCentered(cx + cardW * 0.5f, cy + cardH - 20 * S, fitText(name, cardW - 8 * S, S, FontStyle::Bold),
                              th().text, S, true, FontStyle::Bold);
        // Where it runs: in the project, in the open scene (a low card: only the icon in the accent color)
        if ((used || inProject) && cardH >= 96 * S)
            overlay_.textCentered(cx + cardW * 0.5f, cy + 4 * S,
                                  fitText(used && inProject ? tr("Project, scene") : used ? tr("Scene") : tr("Project"),
                                          cardW - 8 * S, S * 0.85f, FontStyle::Bold),
                                  th().accent, S * 0.85f, true, FontStyle::Bold);
        if (selected) overlay_.outline(cx, cy, cardW, cardH, std::max(2.0f, 2 * S), th().accent);
    }
}

// Script steps for runes (--script): rune PATH (create if new, open in its tab), rune-folder PATH,
// project-rune PATH 0|1 (runs in every match of the project), scene-rune PATH|- (rune of the open scene), delete-rune PATH,
// rune-browse [FOLDER] (asset browser: tab Runes in this folder), rune-choose PATH (select a card; folder with '/'),
// rune-new folder|rune (the buttons "+ Folder"/"+ Rune"), rune-rename PATH NAME
// Inspector while a card of the tab "Runes" is chosen: name (rename), folder, open, use in the scene, delete
void Editor::drawRuneInspector(float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 70 * S;
    const bool folder = runeChosen_.ends_with(kFolderMark);
    const std::string chosen = folder ? runeChosen_.substr(0, runeChosen_.size() - 1) : runeChosen_;
    auto heading = [&](std::string_view text) {
        overlay_.text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    if (folder) {
        heading(tr("Folder"));
        const size_t slash = chosen.rfind('/');
        std::string name = slash == std::string::npos ? chosen : chosen.substr(slash + 1);
        const std::string before = name;
        ui_.textField(tr("Name"), name, 40, x, y, w, rowH, labelW);
        if (name != before) renameRuneFolder(chosen, name); // only valid and free names take
        y += rowH + gap;
        const std::string parent = slash == std::string::npos ? std::string() : chosen.substr(0, slash);
        overlay_.text(x, y, fitText(trf("Folder: {}", parent.empty() ? tr("(top level)") : parent), w, S), th().textDim, S);
        y += 26 * S;
        if (ui_.button(tr("Open (double click)"), x, y, w, rowH)) {
            runeFolder_ = chosen;
            runeChosen_.clear();
        }
        y += rowH + gap;
        if (ui_.button(tr("Delete"), x, y, w, rowH) &&
            confirmed("delete-rune-folder " + chosen, trf("Delete the folder {} with all runes in it? Click again", chosen)))
            deleteRuneFolder(chosen);
        y += rowH + gap;
        return;
    }
    Rune* rune = project_.findRune(chosen);
    if (!rune) return;
    heading(tr(runeKindName(rune->kind)));
    std::string name = rune->name();
    ui_.textField(tr("Name"), name, 40, x, y, w, rowH, labelW);
    if (name != rune->name()) renameRune(chosen, name); // only valid and free names take
    rune = project_.findRune(runeChosen_);
    if (!rune) return;
    y += rowH + gap;
    overlay_.text(x, y, fitText(trf("Folder: {}", rune->folder().empty() ? tr("(top level)") : rune->folder()), w, S),
                  th().textDim, S);
    y += 20 * S;
    const std::string path = rune->path; // (renaming changes it)
    if (rune->kind == RuneKind::Hud) { // the HUD of the project
        if (ui_.button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
        y += rowH + gap;
        const bool ofProject = project_.hudRune == path;
        if (ui_.checkbox(tr("HUD of the project"), ofProject, x, y, w, rowH)) {
            project_.hudRune = ofProject ? std::string() : path;
            projectChanged();
        }
        y += rowH + gap;
        if (ui_.button(tr("Delete"), x, y, w, rowH) && confirmed("delete-rune " + path, trf("Delete the rune {}? Click again", path)))
            deleteRune(path);
        y += rowH + gap;
        return;
    }
    if (rune->kind != RuneKind::Logic) { // character or camera: default of the project, of the scene
        overlay_.text(x, y, fitText(rune->kind == RuneKind::Character
                                        ? (rune->character.movement == Movement::Side ? tr("Jump and run") : tr("Free (3D)"))
                                        : tr(cameraViewName(rune->camera.view)), w, S),
                      th().textDim, S);
        y += 26 * S;
        if (ui_.button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
        y += rowH + gap;
        std::string& projectRef = rune->kind == RuneKind::Character ? project_.characterRune : project_.cameraRune;
        const bool ofProject = projectRef == path;
        if (ui_.checkbox(rune->kind == RuneKind::Character ? tr("Character of the project") : tr("Camera of the project"),
                         ofProject, x, y, w, rowH)) {
            projectRef = ofProject ? std::string() : path;
            projectChanged();
        }
        y += rowH + gap;
        if (scene_) {
            std::string& sceneRef = rune->kind == RuneKind::Character ? scene_->character : scene_->camera;
            const bool ofScene = sceneRef == path;
            if (ui_.checkbox(trf("In the scene {}", scene_->name), ofScene, x, y, w, rowH)) {
                sceneRef = ofScene ? std::string() : path;
                changed_ = true;
            }
            y += rowH + gap;
        }
        if (ui_.button(tr("Delete"), x, y, w, rowH) && confirmed("delete-rune " + path, trf("Delete the rune {}? Click again", path)))
            deleteRune(path);
        y += rowH + gap;
        return;
    }
    overlay_.text(x, y, fitText(trn("{} node", "{} nodes", (long long)rune->graph.nodes.size()), w, S), th().textDim, S);
    y += 26 * S;
    if (ui_.button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
    y += rowH + gap;
    const bool inProject = project_.runsInProject(path);
    if (ui_.checkbox(tr("Runs in every match of the project"), inProject, x, y, w, rowH)) setRunsInProject(path, !inProject);
    y += rowH + gap;
    if (scene_) {
        const bool used = scene_->rune == path;
        if (ui_.button(used ? tr("Remove from the scene") : tr("Use in this scene"), x, y, w, rowH))
            assignRune(used ? std::string() : path);
        y += rowH + gap;
    }
    if (ui_.button(tr("Delete"), x, y, w, rowH) && confirmed("delete-rune " + path, trf("Delete the rune {}? Click again", path)))
        deleteRune(path);
    y += rowH + gap;
    y += wrappedText(overlay_, x, y, w,
                     tr("A match runs the runes of the project and the rune of its map (the scene that uses it)."),
                     th().textDim, S * 0.9f) + gap;
}

bool Editor::runRuneScript(const std::vector<std::string>& w) {
    auto split = [](const std::string& path, std::string& folder, std::string& name) {
        const size_t slash = path.rfind('/');
        folder = slash == std::string::npos ? std::string() : path.substr(0, slash);
        name = slash == std::string::npos ? path : path.substr(slash + 1);
    };
    if (runStyleScript(w)) return true; // character and camera runes (EditorStyleRunes.cpp)
    std::string folder, name;
    if (w[0] == "rune" && w.size() > 1) {
        split(w[1], folder, name);
        if (!project_.findRune(w[1])) createRune(folder, name);
        openRune(w[1]);
    } else if (w[0] == "rune-folder" && w.size() > 1) {
        split(w[1], folder, name);
        createRuneFolder(folder, name);
    } else if (w[0] == "project-rune" && w.size() > 2) {
        setRunsInProject(w[1], w[2] != "0");
    } else if (w[0] == "scene-rune" && w.size() > 1) {
        assignRune(w[1] == "-" ? std::string() : w[1]);
    } else if (w[0] == "delete-rune" && w.size() > 1) {
        deleteRune(w[1]);
    } else if (w[0] == "rune-browse") {
        openTab(Workspace::Scene);
        assetCategory_ = "Runes";
        runeFolder_ = w.size() > 1 ? w[1] : std::string();
        assetScroll_ = 0;
    } else if (w[0] == "rune-choose" && w.size() > 1) {
        runeChosen_ = w[1];
    } else if (w[0] == "rune-new" && w.size() > 1) { // rune-new folder|rune: as the buttons of the tab Runes
        newRuneEntry(w[1] == "folder");
    } else if (w[0] == "rune-rename" && w.size() > 2) { // rune-rename PATH NAME (folder: PATH with '/' at the end)
        if (w[1].ends_with('/')) renameRuneFolder(w[1].substr(0, w[1].size() - 1), w[2]);
        else renameRune(w[1], w[2]);
    } else {
        return false;
    }
    return true;
}
