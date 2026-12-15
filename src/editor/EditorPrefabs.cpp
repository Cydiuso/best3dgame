// Linked prefabs in the editor – see scene/Prefabs.h and Editor.h.
//
// A prefab of the project (logic/Project.h ProjectAsset, key "prefab") is placed as an instance: a group that names
// the prefab, with its objects below it. Every instance follows the prefab:
//   make a prefab         the selected objects become its first instance (asset browser: "+ New")
//   place the card        another instance
//   change an instance    its objects are ordinary objects – changes stay local until the prefab changes
//   "Update the prefab"   (inspector of the instance) makes the instance the prefab: all others follow at once, those
//                         of other scenes when they are opened or played (the server fills the map of a match)
//   "Reset"               discards the local changes, "Unlink" makes the instance a plain group
#include <algorithm>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "scene/Prefabs.h"

std::vector<PrefabSource> Editor::prefabSources() const {
    std::vector<PrefabSource> sources;
    for (const ProjectAsset& asset : project_.assets)
        if (asset.key == kPrefabKey) sources.push_back({asset.path, asset.data});
    return sources;
}

ProjectAsset* Editor::findPrefab(std::string_view path) {
    for (ProjectAsset& asset : project_.assets)
        if (asset.key == kPrefabKey && asset.path == path) return &asset;
    return nullptr;
}

// The objects below an instance as the text of a prefab: the ones right below it become its top objects, with the
// place they have relative to the instance (fillPrefabInstance puts them back exactly so)
std::string Editor::prefabTextOf(uint32_t root, const std::string& name) const {
    Scene clip = Scene::seedMap(name, 0, {});
    if (!scene_) return clip.text();
    std::vector<int> depths;
    const std::vector<uint32_t> order = scene_->treeOrder(&depths);
    std::vector<std::pair<uint32_t, uint32_t>> numbers; // in the scene -> in the prefab
    auto numberOf = [&](uint32_t id) {
        for (const auto& [from, to] : numbers)
            if (from == id) return to;
        return 0u;
    };
    for (const uint32_t id : order) {
        if (!scene_->isAncestor(root, id)) continue;
        SceneEntity e = *scene_->find(id);
        e.parent = e.parent == root ? 0 : numberOf(e.parent);
        numbers.push_back({e.id, (uint32_t)clip.entities.size() + 1});
        e.id = numbers.back().second;
        e.moves = e.hidden = false;
        clip.entities.push_back(std::move(e));
    }
    return clip.text();
}

// Fills the instances of the open scene whose prefab has changed. Returns how many
int Editor::syncScenePrefabs(bool force) {
    if (!scene_) return 0;
    const std::vector<PrefabSource> sources = prefabSources();
    const int filled = syncPrefabs(*scene_, sources, force);
    if (filled > 0) {
        pruneSelection();
        clearPart();
        if (world_) markChanged(true);
        else changed_ = true;
    }
    return filled;
}

// A new instance of the prefab at this spot of the ground
void Editor::placePrefab(const std::string& path, const Vec3& ground) {
    const ProjectAsset* asset = findPrefab(path);
    if (!asset || !scene_ || !world_) return;
    const Terrain& terrain = world_->terrain();
    Vec3 at{ground.x, std::max(0.0f, ground.y - terrain.heightAt(ground.x, ground.z)), ground.z};
    if (snapOn_) {
        at.x = std::round(at.x / snapMove_) * snapMove_;
        at.z = std::round(at.z / snapMove_) * snapMove_;
    }
    const uint32_t id = scene_->add("group", 0, at, 0);
    SceneEntity* root = scene_->find(id);
    root->name = pathName(asset->path);
    root->prefab = asset->path;
    if (!fillPrefabInstance(*scene_, id, asset->data)) {
        scene_->remove(id);
        say(tr("The prefab cannot be read"), 4);
        return;
    }
    select(id);
    clearPart();
    cardChosen_.clear();
    markChanged(true);
}

// The selected objects become a prefab of the project and its first instance: a group around them that names it
void Editor::makePrefab() {
    const std::vector<uint32_t> roots = selectionRoots();
    if (roots.empty() || !scene_ || !world_) {
        say(tr("Select the objects that should become a prefab first"));
        return;
    }
    const Terrain& terrain = world_->terrain();
    // The group: in the middle of them on the ground, at the place of the tree where they lie (if they share one)
    Vec3 center{};
    for (const uint32_t id : roots) {
        const WorldPlacement p = scene_->placement(*scene_->find(id), terrain);
        center = center + Vec3{p.position.x, 0, p.position.z};
    }
    center = center * (1.0f / (float)roots.size());
    uint32_t parent = scene_->find(roots.front())->parent;
    for (const uint32_t id : roots)
        if (scene_->find(id)->parent != parent) parent = 0;
    std::string name = roots.size() == 1 ? scene_->find(roots.front())->name : tr("Prefab");
    if (!isRuneName(name)) name = tr("Prefab");
    if (assetFolder_.starts_with(kPackageMark)) assetFolder_.clear(); // (nothing new goes into a package)
    name = freeEntryName(assetFolder_, name);
    const std::string path = runePath(assetFolder_, name);
    const uint32_t group = scene_->add("group", 0, {center.x, 0, center.z}, 0);
    scene_->find(group)->name = name;
    if (parent) scene_->reparent(group, parent, terrain);
    for (const uint32_t id : roots) scene_->reparent(id, group, terrain);
    // Its text is what lies below the group now – the same way an update writes it
    std::string data = prefabTextOf(group, name);
    SceneEntity* root = scene_->find(group);
    root->prefab = path;
    root->prefabStamp = prefabStamp(data);
    size_t objects = 0;
    for (size_t at = data.find("\nobject "); at != std::string::npos; at = data.find("\nobject ", at + 1)) ++objects;
    project_.assets.push_back({path, std::string(kPrefabKey), std::move(data)});
    project_.sortRunes();
    projectChanged();
    select(group);
    clearPart();
    markChanged(false);
    assetTab_ = AssetTab::Project; // (where its card lies now)
    say(trn("{} object is now the prefab {} - the group around it is its first instance, its card places more",
            "{} objects are now the prefab {} - the group around them is its first instance, its card places more",
            (long long)objects, name),
        6);
}

// The instance becomes the prefab: its objects as they are now. Every other instance of the open scene follows
void Editor::updatePrefabFrom(uint32_t id) {
    SceneEntity* root = scene_ ? scene_->find(id) : nullptr;
    ProjectAsset* asset = root ? findPrefab(root->prefab) : nullptr;
    if (!asset) return;
    asset->data = prefabTextOf(id, pathName(asset->path));
    root->prefabStamp = prefabStamp(asset->data);
    projectChanged();
    changed_ = true;
    const int others = syncScenePrefabs(false);
    logInfo("Editor: prefab \"{}\" updated from an instance, {} other instances follow", asset->path, others);
    say(others > 0 ? trn("{} other instance of this scene follows the updated prefab {}",
                         "{} other instances of this scene follow the updated prefab {}", others, pathName(asset->path))
                   : trf("The prefab {} is updated - instances in other scenes follow when they are opened or played",
                         pathName(asset->path)),
        6);
}

void Editor::resetPrefabInstance(uint32_t id) {
    const SceneEntity* root = scene_ ? scene_->find(id) : nullptr;
    const ProjectAsset* asset = root ? findPrefab(root->prefab) : nullptr;
    if (!asset || !fillPrefabInstance(*scene_, id, asset->data)) return;
    pruneSelection();
    clearPart();
    markChanged(true);
    say(trf("{} is like its prefab again", root->name), 3);
}

void Editor::unlinkPrefab(uint32_t id) {
    SceneEntity* root = scene_ ? scene_->find(id) : nullptr;
    if (!root || root->prefab.empty()) return;
    root->prefab.clear();
    root->prefabStamp = 0;
    changed_ = true;
    say(trf("{} is a group of its own now - it no longer follows the prefab", root->name), 4);
}

// A prefab was renamed or moved: the instances of the open scene name it by its new path
void Editor::prefabPathChanged(const std::string& before, const std::string& after) {
    if (!scene_) return;
    for (SceneEntity& e : scene_->entities)
        if (e.prefab == before) {
            e.prefab = after;
            changed_ = true;
        }
}

// The section "Prefab" in the inspector of an instance
void Editor::drawPrefabInspector(SceneEntity& e, float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    y += gap;
    overlay_->text(x, y, tr("Prefab"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const ProjectAsset* asset = findPrefab(e.prefab);
    if (!asset) {
        y += wrappedText(*overlay_, x, y, w, trf("The project has no prefab {} any more - this group keeps its objects.", e.prefab),
                         th().error, S * 0.9f) + gap;
        if (ui_->button(tr("Unlink"), x, y, w, rowH)) unlinkPrefab(e.id);
        y += rowH + gap;
        return;
    }
    overlay_->text(x, y, fitText(trf("Instance of {}", asset->path), w, S), th().text, S);
    y += 20 * S;
    // Changed here: what lies below it is no longer what the prefab says
    const bool local = prefabTextOf(e.id, pathName(asset->path)) != asset->data;
    overlay_->text(x, y, fitText(local ? tr("Changed here - the prefab is different") : tr("Like the prefab"), w, S),
                  local ? th().accent : th().ok, S);
    y += 24 * S;
    const uint32_t id = e.id;
    if (ui_->button(tr("Update the prefab from this"), x, y, w, rowH, local)) {
        updatePrefabFrom(id);
        return;
    }
    y += rowH + gap;
    const float half = (w - gap) * 0.5f;
    if (ui_->button(tr("Reset"), x, y, half, rowH)) {
        resetPrefabInstance(id);
        return; // (the objects have moved in memory)
    }
    if (ui_->button(tr("Unlink"), x + half + gap, y, half, rowH)) {
        unlinkPrefab(id);
        return;
    }
    y += rowH + gap;
    y += wrappedText(*overlay_, x, y, w,
                     tr("Changes to the objects in it stay here until the prefab changes. \"Update the prefab from this\" "
                        "makes them the prefab: every instance follows."),
                     th().textDim, S * 0.9f) + gap;
}

// Script steps (--script): prefab-update ID (the instance becomes the prefab), prefab-reset ID, prefab-unlink ID
bool Editor::runPrefabScript(const std::vector<std::string>& w) {
    const uint32_t id = w.size() > 1 ? (uint32_t)std::strtoul(w[1].c_str(), nullptr, 10) : 0;
    if (w[0] == "prefab-update") updatePrefabFrom(id);
    else if (w[0] == "prefab-reset") resetPrefabInstance(id);
    else if (w[0] == "prefab-unlink") unlinkPrefab(id);
    else return false;
    return true;
}
