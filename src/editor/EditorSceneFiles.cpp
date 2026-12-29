// Scenes as files, from the asset browser – see Editor.h.
//
// A scene is a folder (scene.txt, heights.bin) in the folder of its project; scenes from before the projects had their
// own lie in the shared folder, those of the examples beside the program. Renaming, duplicating and deleting work on that
// folder right away – unlike the rest of the project these steps are not taken back with Ctrl+Z (deleting asks
// twice). What names the scene follows: the map of the project, the folder of its card, the open scene.
#include <algorithm>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"

namespace {
// (folders do not tell "Karte" from "karte" on every system: names that only differ in case count as the same)
bool sameName(std::string_view a, std::string_view b) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; };
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [&](char x, char y) { return lower(x) == lower(y); });
}
} // namespace

// Folder of the scene on disk: the project's own, otherwise the shared one; empty = only the built-in example
std::filesystem::path Editor::sceneFolderOnDisk(const std::string& name) const {
    std::error_code ec;
    for (const std::filesystem::path& dir : {sceneDirFor(name, project_.name), sceneDirFor(name)})
        if (std::filesystem::exists(dir / "scene.txt", ec)) return dir;
    return {};
}

bool Editor::sceneNameFree(const std::string& name, const std::string& except) const {
    for (const std::string& other : listScenes(project_.name, project_.map))
        if (other != except && sameName(other, name)) return false;
    return true;
}

void Editor::refreshSceneCards() {
    sceneList_ = listScenes(project_.name, project_.map);
    sceneListAt_ = time_;
}

bool Editor::renameScene(const std::string& before, const std::string& name) {
    if (name == before) return true;
    if (!isRuneName(name)) {
        say(tr("Not a valid name (no / \\ : * ? \" < > |)"));
        return false;
    }
    if (!sceneNameFree(name, before)) {
        say(trf("\"{}\" exists already", name));
        return false;
    }
    const std::filesystem::path dir = sceneFolderOnDisk(before);
    if (dir.empty()) {
        say(tr("A built-in example keeps its name - duplicate it to get a scene of your own"), 6);
        return false;
    }
    std::error_code ec;
    const std::filesystem::path target = dir.parent_path() / sceneDirFor(name).filename();
    std::filesystem::rename(dir, target, ec);
    if (ec) {
        say(trf("Cannot rename the scene: {}", ec.message()), 6);
        return false;
    }
    for (bool flat : {false, true}) {
        if (auto old = sceneViews_.extract(sceneViewKey(before, flat))) {
            sceneViews_[sceneViewKey(name, flat)] = old.mapped();
        }
    }
    // Its name stands in its file too
    std::string error;
    if (std::optional<Scene> saved = Scene::load(target, error)) {
        saved->name = name;
        saved->save(target, error);
    }
    if (scene_ && scene_->name == before) {
        scene_->name = name;
        ++documents_; // (steps to undo would bring the old name back while the folder has the new one)
    }
    const std::string folder = project_.sceneFolder(before);
    bool named = project_.map == before || !folder.empty();
    if (project_.map == before) project_.map = name;
    project_.setSceneFolder(before, {});
    project_.setSceneFolder(name, folder);
    for (AssetTemplate& t : project_.templates) // (templates name it too: a level)
        if (t.type)
            for (const PropertyDef& def : t.type->properties)
                if (def.kind == PropertyKind::Scene && t.text(def.key) == before) t.setText(def.key, name), named = true;
    if (named) projectChanged(); // (the project names it: its file follows with the next save)
    refreshSceneCards();
    if (!cardChosen_.empty()) cardChosen_ = runePath(folder, name);
    logInfo("Editor: scene \"{}\" renamed to \"{}\"", before, name);
    say(named ? trf("{} is now called {} - save the project (Ctrl+S): it names the scene", before, name)
              : trf("{} is now called {}", before, name),
        5);
    return true;
}

bool Editor::duplicateScene(const std::string& name) {
    // The open scene as it is in the editor (unsaved changes included), any other from its file
    std::string error;
    std::optional<Scene> copy = scene_ && scene_->name == name ? std::optional<Scene>(*scene_) : loadSceneNamed(name, error, project_.name);
    if (!copy) {
        say(tr("Cannot open the scene: ") + error, 6);
        return false;
    }
    std::string fresh;
    for (int n = 2; fresh.empty() || !sceneNameFree(fresh); ++n) fresh = std::format("{} {}", name, n);
    copy->name = fresh;
    if (!copy->save(sceneDirFor(fresh, project_.name), error)) {
        say(tr("Saving failed: ") + error, 6);
        return false;
    }
    const std::string folder = project_.sceneFolder(name);
    if (!folder.empty()) { // its card next to the one it was copied from
        project_.setSceneFolder(fresh, folder);
        projectChanged();
    }
    refreshSceneCards();
    select(0);
    cardChosen_ = runePath(folder, fresh);
    logInfo("Editor: scene \"{}\" duplicated as \"{}\"", name, fresh);
    say(trf("{} is a copy of {} - double click opens it", fresh, name), 5);
    return true;
}

bool Editor::deleteScene(const std::string& name, bool asked) {
    const std::filesystem::path dir = sceneFolderOnDisk(name);
    if (dir.empty()) {
        say(tr("A built-in example cannot be deleted"), 5);
        return false;
    }
    if (project_.map == name) {
        say(trf("{} is the map of the project - choose another map first (page Project)", name), 6);
        return false;
    }
    if (project_.namesScene(name)) {
        say(trf("A template of the project names {} - change or delete it first (page Templates)", name), 6);
        return false;
    }
    if (!asked && !confirmed("delete-scene " + name, trf("Delete the scene {} with its files? This cannot be undone - click again", name)))
        return false;
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    if (ec) {
        say(trf("Cannot delete: {}", ec.message()), 6);
        return false;
    }
    for (bool flat : {false, true}) sceneViews_.erase(sceneViewKey(name, flat));
    if (!project_.sceneFolder(name).empty()) {
        project_.setSceneFolder(name, {});
        projectChanged();
    }
    if (scene_ && scene_->name == name) { // it was open: the list of the scenes shows instead
        scene_.reset();
        world_.reset();
        changed_ = false;
        select(0);
        placing_.clear();
        ++documents_;
        closeScene();
    }
    refreshSceneCards();
    cardChosen_.clear();
    logInfo("Editor: scene \"{}\" deleted", name);
    const bool builtin = std::ranges::find(sceneList_, name) != sceneList_.end(); // (its copy in the project is gone)
    say(builtin ? trf("{} deleted - the built-in example of that name shows again", name) : trf("Scene {} deleted", name), 5);
    return true;
}
