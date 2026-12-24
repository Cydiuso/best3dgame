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
#include "editor/ui/EditorLayout.h"
#include "logic/Script.h"
#include "platform/Keys.h"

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

bool Editor::createRune(const std::string& folder, const std::string& name, RuneKind kind, std::string script) {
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
    rune.script = std::move(script);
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
    if (path.starts_with(kPackageMark)) return; // (a rune of a package is not the project's: it stays, and what uses it)
    std::erase_if(project_.runes, [&](const Rune& r) { return r.path == path; });
    std::erase(project_.projectRunes, path);
    closeTabsOf(Workspace::Logic, path);
    if (scene_ && scene_->rune == path) assignRune({});
    renameRuneReferences(path, {}); // character, camera of project and scene; nodes
    if (cardChosen_ == path) cardChosen_.clear();
    projectChanged();
}

// Makes a rune of a package the project's own: a copy in the project (named like it, in the top folder) that the
// runes of the project use and run from now on in its place. What the copy itself uses or runs of the package stays
// a rune of the package. Returns the path of the copy, empty = that rune is not there
std::string Editor::takePackageRune(const std::string& path) {
    const Rune* theirs = path.starts_with(kPackageMark) ? project_.findRune(path) : nullptr;
    if (!theirs) return {};
    Rune copy = *theirs;
    const size_t slash = path.rfind('/');
    copy.path = freeEntryName({}, path.substr(slash == std::string::npos ? 1 : slash + 1));
    const std::string mine = copy.path;
    for (const std::string& used : theirs->uses) // (a script names its neighbours in the package without its mark)
        if (const size_t package = used.find('/'); package != std::string::npos) renameInScript(copy.script, used.substr(package + 1), used);
    project_.runes.push_back(std::move(copy));
    for (Rune& rune : project_.runes) {
        std::ranges::replace(rune.uses, path, mine);
        renameInScript(rune.script, path, mine);
        for (LogicNode& node : rune.graph.nodes)
            if (node.type == "flow.run_rune" && node.param == path) node.param = mine;
    }
    project_.sortRunes();
    projectChanged();
    say(trf("{} is a rune of the project now: {}", path, mine));
    return mine;
}

// Makes a template of a package the project's own: a new one of the project that stands in for it
// (AssetTemplate::replaces). It keeps everything it does not say itself from the package, and whoever names the one of
// the package - runes, templates, the landscape, maps, also the package itself - means it from now on. Returns its name
std::string Editor::takePackageTemplate(const std::string& name) {
    const int index = project_.templateIndex(name);
    if (index < 0 || !project_.templates[(size_t)index].ofPackage()) return {};
    AssetTemplate mine = project_.templates[(size_t)index];
    const std::string theirs = mine.name, plain(shownName(theirs));
    mine.name = plain;
    for (int n = 2; project_.templateIndex(mine.name) >= 0 || !entryNameFree({}, mine.name); ++n) mine.name = std::format("{} {}", plain, n);
    mine.replaces = theirs;
    mine.folder.clear();
    const std::string own = mine.name;
    project_.templates.push_back(std::move(mine));
    project_.loadPackages(); // (the one of the package leaves, and what names it follows)
    takeStandInsInScene();
    assetPathChanged(theirs, own);
    if (placingTemplate_ == theirs) placingTemplate_ = own;
    if (cardChosen_ == theirs) cardChosen_ = own;
    renameTabs(Workspace::Templates, theirs, own);
    project_.sortRunes();
    projectChanged();
    say(trf("{} is a template of the project now: {}", theirs, own));
    return own;
}

// The open scene names a template of a package the project has a stand-in for
void Editor::takeStandInsInScene() {
    if (!scene_) return;
    auto replaced = [&](const std::string& name) {
        const int at = name.starts_with(kPackageMark) ? project_.templateIndex(name) : -1;
        return at >= 0 && !project_.templates[(size_t)at].ofPackage();
    };
    if (!replaced(scene_->landscape) &&
        std::ranges::none_of(scene_->entities, [&](const SceneEntity& e) { return replaced(e.templateName) || replaced(e.material); }))
        return;
    project_.takeStandIns(*scene_);
    changed_ = true;
}

void Editor::deleteRuneFolder(const std::string& folder) {
    AssetEntry entry;
    if (findEntry(folder, entry) && entry.kind == EntryKind::Folder) deleteEntry(entry); // with everything in it
}

// A new folder or rune in the folder shown: with a free name, chosen and ready to be renamed right away (as in a file
// manager)
void Editor::newRuneEntry(bool folder, RuneKind kind, bool script) {
    if (assetFolder_.starts_with(kPackageMark)) assetFolder_.clear(); // (nothing new goes into a package: the top level)
    const std::string base = folder                        ? tr("New folder")
                             : script                      ? tr("New script")
                             : kind == RuneKind::Character ? tr("New character")
                             : kind == RuneKind::Camera    ? tr("New camera")
                             : kind == RuneKind::Screen       ? tr("New screen")
                                                           : tr("New rune");
    const std::string name = freeEntryName(assetFolder_, base);
    if (folder ? !createRuneFolder(assetFolder_, name) : !createRune(assetFolder_, name, kind, script ? newScriptText(kind) : std::string())) return;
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
            assetTab_ = AssetTab::Project;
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
    if (chosen.starts_with(kPackageMark)) { // a rune of a package: read it, or copy it into the project to change it
        overlay_->text(x, y, fitText(rune->path, w, S), th().text, S);
        y += 20 * S;
        y += wrappedText(*overlay_, x, y, w, tr("Of a package: changed there (\"Open\")"), th().textDim, S * 0.9f) + gap;
        const std::string path = rune->path;
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
        y += rowH + gap;
        if (ui_->button(tr("Make it my own"), x, y, w, rowH))
            if (const std::string copy = takePackageRune(path); !copy.empty()) openRune(copy);
        y += rowH + gap;
        return;
    }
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
    if (rune->kind == RuneKind::Screen) { // the Screen of the project
        if (ui_->button(tr("Open (double click)"), x, y, w, rowH, true)) openRune(path);
        y += rowH + gap;
        const bool ofProject = project_.screenRune == path;
        if (ui_->checkbox(tr("Screen of the project"), ofProject, x, y, w, rowH)) {
            project_.screenRune = ofProject ? std::string() : path;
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
    if (runScriptScript(w)) return true; // the text of a script (EditorScript.cpp)
    if (runStyleScript(w)) return true; // character and camera runes (EditorStyleRunes.cpp)
    std::string folder, name;
    if (w[0] == "rune" && w.size() > 1) {
        split(w[1], folder, name);
        if (!project_.findRune(w[1])) createRune(folder, name);
        openRune(w[1]);
    } else if (w[0] == "rune-folder" && w.size() > 1) {
        split(w[1], folder, name);
        createRuneFolder(folder, name);
    } else if (w[0] == "package" && w.size() > 2) { // package NAME 0|1: the project uses it or not (project page)
        std::erase(project_.packages, w[1]);
        if (w[2] != "0") project_.packages.push_back(w[1]);
        project_.loadPackages();
        projectChanged();
    } else if (w[0] == "take-rune" && w.size() > 1) { // take-rune @PACKAGE/PATH: as "Make it my own"
        if (const std::string copy = takePackageRune(w[1]); !copy.empty()) openRune(copy);
    } else if (w[0] == "take-template" && w.size() > 1) { // take-template @PACKAGE/NAME: the same for a template
        if (const std::string own = takePackageTemplate(w[1]); !own.empty()) openTab(Workspace::Templates, own);
    } else if (w[0] == "make-package" && w.size() > 1) { // make-package NAME [FOLDER]: as the button of the project page
        newPackageName_ = w[1];
        std::vector<std::string> outside;
        std::string error;
        const int written = project_.writePackage(w[1], w.size() > 2 ? w[2] : std::string(), outside, error);
        logInfo("Editor: package \"{}\": {} runes and templates written, {} they need are outside{}", w[1], written, outside.size(),
                error.empty() ? "" : " - " + error);
        if (written >= 0) {
            project_.packages.push_back(w[1]);
            project_.loadPackages();
            projectChanged();
        }
    } else if (w[0] == "project-rune" && w.size() > 2) {
        setRunsInProject(w[1], w[2] != "0");
    } else if (w[0] == "scene-rune" && w.size() > 1) {
        assignRune(w[1] == "-" ? std::string() : w[1]);
    } else if (w[0] == "delete-rune" && w.size() > 1) {
        deleteRune(w[1]);
    } else if (w[0] == "rune-browse") {
        openTab(Workspace::Scene);
        assetTab_ = AssetTab::Project;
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

// ---------------------------------------------------------------------------------------------------------------------
// Pin "Volume": a volume of the map from a list or picked in the scene
// ---------------------------------------------------------------------------------------------------------------------
// Events and values about volumes name a volume of the map by the name of its object. The pin is a drop-down list of
// those volumes (the one selected in the scene first); on top of it "Pick in the scene" as the pipette of other
// editors: the Scene tab opens, the volume under the mouse is named at the mouse, a click on it sets the pin and the
// rune comes back (a rune in a tab window stays there – the main window only showed the scene). Esc cancels.
namespace {
const char kPickValue[] = "\x01pick"; // value of the entry "Pick in the scene" (no name of an object can be it)
} // namespace

bool Editor::volumesOfOpenScene() const { return scene_ && (sceneIsMap() || project_.map.empty()); }

// Volumes the logic can name: those of the map of the project (the open scene if it is the map or the project has
// none, otherwise the map read from its file – anew every few seconds). The one selected in the open scene comes first
std::vector<std::string> Editor::volumeNames(std::string& selectedName) {
    selectedName.clear();
    std::vector<std::string> names;
    if (volumesOfOpenScene()) {
        for (const SceneEntity& e : scene_->entities)
            if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Volume) names.push_back(e.name);
        if (const SceneEntity* sel = scene_->find(selected_); sel && findAsset(sel->asset) &&
                                                              findAsset(sel->asset)->kind == AssetKind::Volume)
            selectedName = sel->name;
    } else if (!project_.map.empty()) {
        if (mapVolumesOf_ != project_.map || time_ - mapVolumesAt_ > 3.0) {
            mapVolumes_.clear();
            std::string error;
            if (std::optional<Scene> map = loadSceneNamed(project_.map, error, project_.name))
                for (const SceneEntity& e : map->entities)
                    if (const AssetDef* def = findAsset(e.asset); def && def->kind == AssetKind::Volume)
                        mapVolumes_.push_back(e.name);
            mapVolumesOf_ = project_.map;
            mapVolumesAt_ = time_;
        }
        names = mapVolumes_;
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    if (!selectedName.empty()) { // first
        std::erase(names, selectedName);
        names.insert(names.begin(), selectedName);
    }
    return names;
}

std::string Editor::volumeListId(uint32_t node, int pin) const { return std::format("volume {} {} {}", runeOpen_, node, pin); }

// The row of the pin: its name and the drop-down list (a filter of an event also offers "any volume"). Returns true
// when another volume was chosen; y moves below the row
bool Editor::volumePicker(uint32_t node, int pin, std::string_view label, std::string& value, bool anyAllowed, float x,
                          float& y, float w, float rowH, float labelW) {
    const float S = s(), gap = 6 * S;
    std::string selectedName;
    const std::vector<std::string> names = volumeNames(selectedName);
    const bool known = value.empty() || std::find(names.begin(), names.end(), value) != names.end();
    const bool picking = volumePick_.rune == runeOpen_ && volumePick_.node == node && volumePick_.pin == pin;
    const std::string shown = picking       ? tr("Click a volume in the scene ...")
                              : value.empty() ? (anyAllowed ? tr("(any volume)") : tr("(choose)"))
                              : known         ? value
                                              : value + " ?";
    overlay_->text(x, y + (rowH - Overlay::lineHeight(S)) * 0.5f, fitText(label, labelW - 4 * S, S), th().text, S);

    std::vector<DropItem> items;
    // (the map of the project opens for it if another scene is open)
    const bool canPick = (volumesOfOpenScene() || !project_.map.empty()) && !game_;
    items.push_back({.value = kPickValue,
                     .label = tr("Pick in the scene"),
                     .detail = game_              ? tr("not while playing")
                               : !canPick           ? tr("no map")
                               : volumesOfOpenScene() ? std::string()
                                                      : trf("opens {}", project_.map),
                     .icon = Icon::Crosshair,
                     .action = true,
                     .enabled = canPick});
    if (anyAllowed) items.push_back({.value = std::string(), .label = tr("(any volume)")});
    for (const std::string& n : names)
        items.push_back({.value = n, .detail = n == selectedName ? tr("selected in the scene") : std::string()});
    std::string note;
    if (names.empty())
        note = project_.map.empty() && !scene_ ? tr("No map: open the scene of the project.")
                                               : tr("The map has no volume yet: place one (Scene, General).");

    bool changed = false;
    std::string chosen;
    if (dropField(volumeListId(node, pin), shown, value, std::move(items), x + labelW, y, w - labelW, rowH, chosen,
                  !known && !picking, note, "volume " + project_.name)) {
        if (chosen == kPickValue) {
            beginVolumePick(node, pin);
        } else if (chosen != value) {
            value = chosen;
            changed = true;
        }
    }
    y += rowH + gap;
    if (!known && !picking) {
        overlay_->text(x, y, fitText(tr("Not a volume of the map"), w, S * 0.9f), th().error, S * 0.9f);
        y += 18 * S;
    }
    return changed;
}

void Editor::beginVolumePick(uint32_t node, int pin) {
    if (game_) return;
    if (!volumesOfOpenScene() && !project_.map.empty()) openSceneEntry(project_.map); // (asks first if unsaved)
    if (!volumesOfOpenScene()) {
        if (!scene_ || !changed_) say(tr("Open the map of the project to pick a volume in it"));
        return;
    }
    volumePick_ = {.rune = runeOpen_, .node = node, .pin = pin, .inWindow = drawingWindow_ != nullptr};
    dropId_.clear();
    openTab(Workspace::Scene); // (of the main window, also when asked from a tab window)
    scenesOpen_ = false;
    logInfo("Editor: picking a volume in the scene for node {} of \"{}\"", node, volumePick_.rune);
}

void Editor::endVolumePick(const std::string& name, bool take) {
    const VolumePick pick = std::exchange(volumePick_, {});
    if (pick.rune.empty()) return;
    if (take) {
        Rune*      rune = project_.findRune(pick.rune);
        LogicNode* node = rune ? rune->graph.find(pick.node) : nullptr;
        if (node && pick.pin >= 0) {
            if (node->values.size() <= (size_t)pick.pin) node->values.resize((size_t)pick.pin + 1);
            node->values[(size_t)pick.pin].text = name;
            projectChanged();
            say(trf("Volume \"{}\" chosen", name));
            logInfo("Editor: volume \"{}\" for node {} of \"{}\"", name, pick.node, pick.rune);
        }
    }
    // Back to the rune, its node selected (a rune in a tab window never left it)
    if (!pick.inWindow && project_.findRune(pick.rune)) {
        openTab(Workspace::Logic, pick.rune);
        logicSelected_ = pick.node;
        variableSelected_ = -1;
    }
}

// In the scene while picking: the volume under the mouse is named next to it, a click takes it. Instead of selecting
void Editor::updateVolumePick() {
    Input& in = window_->input();
    if (!project_.findRune(volumePick_.rune)) { // (the rune is gone: undo, another project)
        volumePick_ = {};
        return;
    }
    if (in.wasKeyPressed(VK_ESCAPE)) {
        endVolumePick({}, false);
        return;
    }
    volumePick_.hover = 0;
    if (!overViewport()) return;
    const uint32_t hit = pickEntity(true);
    volumePick_.hover = hit;
    const SceneEntity* volume = hit ? scene_->find(hit) : nullptr;
    const float S = s(), mx = in.mouseX(), my = in.mouseY();
    const std::string text = volume ? volume->name : tr("no volume here");
    const float tw = Overlay::textWidth(text, S, FontStyle::Bold) + 16 * S, th_ = Overlay::lineHeight(S) + 8 * S;
    const float bx = std::round(mx + 16 * S), by = std::round(my + 16 * S);
    overlay_->rect(bx, by, tw, th_, th().tooltip);
    overlay_->outline(bx, by, tw, th_, std::max(1.0f, std::round(S)), volume ? th().accent : th().ui.fieldBorder);
    overlay_->text(bx + 8 * S, by + 4 * S, text, volume ? th().text : th().textDim, S, false, FontStyle::Bold);
    if (in.wasMouseClicked()) {
        if (volume) endVolumePick(volume->name, true);
        else say(tr("No volume there - click into one"), 3);
    }
}
