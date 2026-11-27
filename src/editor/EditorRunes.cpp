// Runes in the editor – see Editor.h and logic/Project.h (Rune).
//
// A rune is a graph of visual logic: the project names the runes every match runs (e.g. the rules of its game mode),
// a scene names one more as its own (as the level blueprint of Unreal). The asset browser of the tab Scene shows the
// runes of the project like files in its folders (EditorAssets.cpp): new folder, new rune, open (double click: in a
// tab of its own), rename, move, delete; the inspector of a chosen rune: run it in the project, give it to the scene.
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
constexpr std::string_view kFolderMark = "/"; // cardChosen_ ending in it: a folder, otherwise a rune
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
    overlay_->text(x, y, tr("Used in runes"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (uses.empty()) {
        y += wrappedText(*overlay_, x, y, w,
                         tr("No rune names it yet. Choose its name in a node of a rune (e.g. at the pin \"Volume\" of "
                            "\"Player enters a volume\")."),
                         th().textDim, S * 0.9f) + gap;
        return;
    }
    const int scripted = std::exchange(gotoRuneUse_, -1);
    for (size_t i = 0; i < uses.size(); ++i) {
        const Use& use = uses[i];
        if (ui_->button(fitText(use.label, w - 16 * S, S, FontStyle::Bold), x, y, w, rowH) || scripted == (int)i) {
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
    if (!entryNameFree(folder, name)) {
        say(trf("\"{}\" exists already", path));
        return false;
    }
    Rune rune{.path = path, .kind = kind};
    if (kind == RuneKind::Camera) rune.camera.resetFor(CameraView::ThirdPerson);
    project_.runes.push_back(std::move(rune));
    project_.sortRunes();
    projectChanged();
    return true;
}

bool Editor::createRuneFolder(const std::string& folder, const std::string& name) {
    if (!isRuneName(name)) {
        say(tr("Not a valid name (no / \\ : * ? \" < > |)"));
        return false;
    }
    const std::string path = runePath(folder, name);
    if (!entryNameFree(folder, name)) {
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
    if (cardChosen_ == path) cardChosen_.clear();
    projectChanged();
}

void Editor::deleteRuneFolder(const std::string& folder) {
    AssetEntry entry;
    if (findEntry(folder, entry) && entry.kind == EntryKind::Folder) deleteEntry(entry); // with everything in it
}

// A new folder or rune in the folder shown: with a free name, chosen and ready to be renamed right away (as in a file
// manager)
void Editor::newRuneEntry(bool folder, RuneKind kind) {
    const std::string base = folder                        ? tr("New folder")
                             : kind == RuneKind::Character ? tr("New character")
                             : kind == RuneKind::Camera    ? tr("New camera")
                             : kind == RuneKind::Hud       ? tr("New HUD")
                                                           : tr("New rune");
    const std::string name = freeEntryName(assetFolder_, base);
    if (folder ? !createRuneFolder(assetFolder_, name) : !createRune(assetFolder_, name, kind)) return;
    select(0);
    const std::string path = runePath(assetFolder_, name);
    cardChosen_ = path + (folder ? std::string(kFolderMark) : std::string());
    beginRename("card " + path, name);
}

bool Editor::renameRuneFolder(const std::string& folder, const std::string& name) {
    return isRuneName(name) && moveFolder(folder, runePath(pathFolder(folder), name));
}

bool Editor::renameRune(const std::string& path, const std::string& name) {
    return isRuneName(name) && moveRune(path, runePath(pathFolder(path), name));
}

void Editor::assignRune(const std::string& path) {
    if (!scene_) return;
    scene_->rune = path;
    changed_ = true;
    say(path.empty() ? tr("The scene has no rune now") : trf("Rune {} runs in this scene (as its map)", path));
}

// Script steps for runes (--script): rune PATH (create if new, open in its tab), rune-folder PATH,
// project-rune PATH 0|1 (runs in every match of the project), scene-rune PATH|- (rune of the open scene), delete-rune PATH,
// rune-browse [FOLDER] (asset browser: this folder), rune-choose PATH (select a card; folder with '/'),
// rune-new folder|rune (as "+ New"), rune-rename PATH NAME
// Inspector while a rune or folder of the asset browser is chosen: name (rename), folder, open, use in the scene, delete
void Editor::drawRuneInspector(float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 70 * S;
    const bool folder = cardChosen_.ends_with(kFolderMark);
    const std::string chosen = folder ? cardChosen_.substr(0, cardChosen_.size() - 1) : cardChosen_;
    auto heading = [&](std::string_view text) {
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };
    if (folder) {
        heading(tr("Folder"));
        const size_t slash = chosen.rfind('/');
        AssetEntry entry;
        if (std::string name; nameField(tr("Name"), pathName(chosen), name, x, y, w, rowH, labelW) && findEntry(chosen, entry)) {
            renameEntry(entry, name); // (says why if the name does not work)
            return;
        }
        y += rowH + gap;
        const std::string parent = slash == std::string::npos ? std::string() : chosen.substr(0, slash);
        overlay_->text(x, y, fitText(trf("Folder: {}", parent.empty() ? tr("(top level)") : parent), w, S), th().textDim, S);
        y += 26 * S;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH)) {
            assetFolder_ = chosen;
            cardChosen_.clear();
        }
        y += rowH + gap;
        if (ui_->button(tr("Delete"), x, y, w, rowH) &&
            confirmed("delete-rune-folder " + chosen, trf("Delete the folder {} with all runes in it? Click again", chosen)))
            deleteRuneFolder(chosen);
        y += rowH + gap;
        return;
    }
    Rune* rune = project_.findRune(chosen);
    if (!rune) return;
    heading(tr(runeKindName(rune->kind)));
    AssetEntry entry;
    if (std::string name; nameField(tr("Name"), rune->name(), name, x, y, w, rowH, labelW) && findEntry(chosen, entry)) {
        renameEntry(entry, name); // (says why if the name does not work)
        return;
    }
    y += rowH + gap;
    overlay_->text(x, y, fitText(trf("Folder: {}", rune->folder().empty() ? tr("(top level)") : rune->folder()), w, S),
                  th().textDim, S);
    y += 20 * S;
    const std::string path = rune->path; // (renaming changes it)
    if (rune->kind == RuneKind::Hud) { // the HUD of the project
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
        y += rowH + gap;
        const bool ofProject = project_.hudRune == path;
        if (ui_->checkbox(tr("HUD of the project"), ofProject, x, y, w, rowH)) {
            project_.hudRune = ofProject ? std::string() : path;
            projectChanged();
        }
        y += rowH + gap;
        if (ui_->button(tr("Delete"), x, y, w, rowH) && confirmed("delete-rune " + path, trf("Delete the rune {}? Click again", path)))
            deleteRune(path);
        y += rowH + gap;
        return;
    }
    if (rune->kind != RuneKind::Logic) { // character or camera: default of the project, of the scene
        overlay_->text(x, y, fitText(rune->kind == RuneKind::Character
                                        ? (rune->character.movement == Movement::Side ? tr("Jump and run") : tr("Free (3D)"))
                                        : tr(cameraViewName(rune->camera.view)), w, S),
                      th().textDim, S);
        y += 26 * S;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
        y += rowH + gap;
        std::string& projectRef = rune->kind == RuneKind::Character ? project_.characterRune : project_.cameraRune;
        const bool ofProject = projectRef == path;
        if (ui_->checkbox(rune->kind == RuneKind::Character ? tr("Character of the project") : tr("Camera of the project"),
                         ofProject, x, y, w, rowH)) {
            projectRef = ofProject ? std::string() : path;
            projectChanged();
        }
        y += rowH + gap;
        if (scene_) {
            std::string& sceneRef = rune->kind == RuneKind::Character ? scene_->character : scene_->camera;
            const bool ofScene = sceneRef == path;
            if (ui_->checkbox(trf("In the scene {}", scene_->name), ofScene, x, y, w, rowH)) {
                sceneRef = ofScene ? std::string() : path;
                changed_ = true;
            }
            y += rowH + gap;
        }
        if (ui_->button(tr("Delete"), x, y, w, rowH) && confirmed("delete-rune " + path, trf("Delete the rune {}? Click again", path)))
            deleteRune(path);
        y += rowH + gap;
        return;
    }
    overlay_->text(x, y, fitText(trn("{} node", "{} nodes", (long long)rune->graph.nodes.size()), w, S), th().textDim, S);
    y += 26 * S;
    if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
    y += rowH + gap;
    const bool inProject = project_.runsInProject(path);
    if (ui_->checkbox(tr("Runs in every match of the project"), inProject, x, y, w, rowH)) setRunsInProject(path, !inProject);
    y += rowH + gap;
    if (scene_) {
        const bool used = scene_->rune == path;
        if (ui_->button(used ? tr("Remove from the scene") : tr("Use in this scene"), x, y, w, rowH))
            assignRune(used ? std::string() : path);
        y += rowH + gap;
    }
    if (ui_->button(tr("Delete"), x, y, w, rowH) && confirmed("delete-rune " + path, trf("Delete the rune {}? Click again", path)))
        deleteRune(path);
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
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
        assetFolder_ = w.size() > 1 ? w[1] : std::string();
        assetScroll_ = 0;
    } else if (w[0] == "rune-choose" && w.size() > 1) {
        cardChosen_ = w[1];
    } else if (w[0] == "rune-new" && w.size() > 1) { // rune-new folder|rune: as the buttons of the tab Runes
        newRuneEntry(w[1] == "folder");
        renameKey_.clear(); // (a script names it with rune-rename)
    } else if (w[0] == "rune-rename" && w.size() > 2) { // rune-rename PATH NAME (folder: PATH with '/' at the end)
        if (w[1].ends_with('/')) renameRuneFolder(w[1].substr(0, w[1].size() - 1), w[2]);
        else renameRune(w[1], w[2]);
    } else {
        return false;
    }
    return true;
}
