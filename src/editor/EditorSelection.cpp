// Selection of the editor: one object or several (Shift + click) – see Editor.h.
#include <algorithm>

#include "core/Text.h"
#include "editor/Editor.h"

void Editor::select(uint32_t id) {
    selected_ = id;
    alsoSelected_.clear();
    clearPart();
    if (id) cardChosen_.clear(); // an object instead of a card of the tab "Runes" in the inspector
}

// Shift + click: a further object joins the selection and becomes the one the inspector shows; a selected one leaves it
void Editor::toggleSelected(uint32_t id) {
    if (id == 0) return;
    clearPart();
    if (id == selected_) {
        selected_ = alsoSelected_.empty() ? 0 : alsoSelected_.back();
        if (!alsoSelected_.empty()) alsoSelected_.pop_back();
    } else if (const auto it = std::find(alsoSelected_.begin(), alsoSelected_.end(), id); it != alsoSelected_.end()) {
        alsoSelected_.erase(it);
    } else {
        if (selected_) alsoSelected_.push_back(selected_);
        selected_ = id;
    }
}

bool Editor::isSelected(uint32_t id) const {
    return id != 0 && (id == selected_ || std::find(alsoSelected_.begin(), alsoSelected_.end(), id) != alsoSelected_.end());
}

bool Editor::selectionCovers(uint32_t id) const {
    if (!scene_ || !selected_) return false;
    if (isSelected(id) || scene_->isAncestor(selected_, id)) return true;
    for (uint32_t other : alsoSelected_)
        if (scene_->isAncestor(other, id)) return true;
    return false;
}

std::vector<uint32_t> Editor::selection() const {
    std::vector<uint32_t> all;
    if (selected_) all.push_back(selected_);
    all.insert(all.end(), alsoSelected_.begin(), alsoSelected_.end());
    return all;
}

// What an action on the selection has to touch: a selected object below another selected one moves, disappears or is
// copied with that one already
std::vector<uint32_t> Editor::selectionRoots() const {
    std::vector<uint32_t> roots;
    const std::vector<uint32_t> all = selection();
    for (uint32_t id : all) {
        bool below = false;
        for (uint32_t other : all) below |= other != id && scene_->isAncestor(other, id);
        if (!below) roots.push_back(id);
    }
    return roots;
}

// Objects that no longer exist (deleted with their parent, another scene) leave the selection
void Editor::pruneSelection() {
    if (!scene_) {
        select(0);
        return;
    }
    std::erase_if(alsoSelected_, [&](uint32_t id) { return id == selected_ || !scene_->find(id); });
    if (selected_ && !scene_->find(selected_)) {
        selected_ = alsoSelected_.empty() ? 0 : alsoSelected_.back();
        if (!alsoSelected_.empty()) alsoSelected_.pop_back();
    }
}

void Editor::deleteSelection() {
    const std::vector<uint32_t> roots = selectionRoots();
    if (roots.empty()) return;
    for (uint32_t id : roots) scene_->remove(id);
    select(0);
    markChanged(true);
}

void Editor::duplicateSelection() {
    const std::vector<uint32_t> roots = selectionRoots();
    if (roots.empty()) return;
    // The copies are selected afterwards (the copy of the object the inspector showed stays that one)
    std::vector<uint32_t> copies;
    uint32_t              first = 0;
    for (uint32_t id : roots) {
        const uint32_t copy = scene_->duplicate(id, tr(" (copy)"));
        if (id == selected_) first = copy;
        else copies.push_back(copy);
    }
    if (!first && !copies.empty()) {
        first = copies.back();
        copies.pop_back();
    }
    selected_ = first;
    alsoSelected_ = copies;
    markChanged(true);
}

// Puts the selected objects into a new group at their center; they stay where they are in the world
void Editor::groupSelection() {
    const std::vector<uint32_t> roots = selectionRoots();
    if (roots.empty() || !world_) return;
    const Terrain& terrain = world_->terrain();
    Vec3 center{};
    for (uint32_t id : roots) center = center + scene_->placement(*scene_->find(id), terrain).position;
    center = center * (1.0f / (float)roots.size());
    const uint32_t group = scene_->add("group", 0, {center.x, 0, center.z}, 0);
    scene_->find(group)->name = tr("Group");
    for (uint32_t id : roots) scene_->reparent(id, group, terrain);
    select(group);
    markChanged(true);
    say(trf("{} objects are now in a group - move, rotate and lift them together", roots.size()));
}
