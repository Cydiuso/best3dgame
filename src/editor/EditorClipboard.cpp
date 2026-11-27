// Copying objects, and selecting them with a frame – see Editor.h.
//
// Copied objects are a small scene of their own (Editor::clipOf): the selected objects with everything below them,
// the top ones at the top level with their pose in the world. Its text (the format of scene.txt) goes to the clipboard
// of the system, so objects can be pasted into another scene, another project or another editor window; a prefab of
// the project (EditorAssets.cpp) is the same text kept as an asset.
#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "editor/Editor.h"
#include "platform/Keys.h"

namespace {
constexpr std::string_view kClipMark = "# best3dgame objects\n"; // first line of copied objects in the clipboard
}

Scene Editor::clipOf(const std::vector<uint32_t>& chosen) const {
    Scene clip = Scene::seedMap("Objects", 0, {});
    if (!scene_ || !world_) return clip;
    const Terrain& terrain = world_->terrain();
    std::vector<int> depths;
    const std::vector<uint32_t> order = scene_->treeOrder(&depths);
    std::vector<std::pair<uint32_t, uint32_t>> ids; // number in the scene -> number in the clip
    auto mapped = [&](uint32_t id) {
        for (const auto& [from, to] : ids)
            if (from == id) return to;
        return 0u;
    };
    for (size_t i = 0; i < order.size(); ++i) {
        if (std::find(chosen.begin(), chosen.end(), order[i]) == chosen.end() || mapped(order[i])) continue;
        // The object and what follows it deeper in the tree: everything below it
        for (size_t k = i; k < order.size() && (k == i || depths[k] > depths[i]); ++k) {
            SceneEntity e = *scene_->find(order[k]);
            if (k == i) { // top object: its pose in the world, the height above the ground (or absolute)
                const WorldPlacement p = scene_->placement(e, terrain);
                e.position = {p.position.x, e.grounded ? p.position.y - terrain.heightAt(p.position.x, p.position.z) : p.position.y,
                              p.position.z};
                e.yaw = p.yaw * 180.0f / kPi;
                e.scale = p.scale;
                e.parent = 0;
            } else {
                e.parent = mapped(e.parent);
            }
            ids.push_back({e.id, (uint32_t)clip.entities.size() + 1});
            e.id = ids.back().second;
            clip.entities.push_back(std::move(e));
        }
    }
    return clip;
}

Vec3 Editor::clipCenter(const Scene& clip) {
    Vec3 center{};
    int tops = 0;
    for (const SceneEntity& e : clip.entities)
        if (e.parent == 0) center = center + Vec3{e.position.x, 0, e.position.z}, ++tops;
    return tops ? center * (1.0f / (float)tops) : center;
}

std::vector<uint32_t> Editor::insertClip(const Scene& clip, const Vec3& shift) {
    std::vector<uint32_t> tops;
    if (!scene_) return tops;
    const uint32_t base = scene_->nextId() - 1; // numbers of the clip count from 1
    for (SceneEntity e : clip.entities) {
        e.id += base;
        if (e.parent != 0) {
            e.parent += base;
        } else {
            e.position.x += shift.x;
            e.position.z += shift.z;
            tops.push_back(e.id);
        }
        scene_->entities.push_back(std::move(e));
    }
    return tops;
}

void Editor::copySelection() {
    const std::vector<uint32_t> roots = selectionRoots();
    if (roots.empty()) return;
    const Scene clip = clipOf(roots);
    clipText_ = std::string(kClipMark) + clip.text();
    window_->setClipboardText(clipText_);
    say(trn("{} object copied - Ctrl+V pastes it at the mouse", "{} objects copied - Ctrl+V pastes them at the mouse",
            (long long)clip.entities.size()),
        3);
}

void Editor::cutSelection() {
    if (selectionRoots().empty()) return;
    copySelection();
    deleteSelection();
}

void Editor::pasteClipboard() {
    if (!scene_ || !world_) return;
    // From the clipboard of the system if it holds objects (copied in another window), otherwise the ones copied here
    std::string text = window_->clipboardText();
    if (!text.starts_with(kClipMark)) text = clipText_;
    std::string error;
    const std::optional<Scene> clip = text.starts_with(kClipMark) ? Scene::parse(text, {}, error) : std::nullopt;
    if (!clip || clip->entities.empty()) {
        say(tr("Nothing to paste - copy objects first (Ctrl+C)"), 3);
        return;
    }
    // At the mouse if it points into the scene, otherwise next to where they were copied
    Vec3 ground, shift{2, 0, 2};
    if (overViewport() && groundUnderCursor(ground)) shift = ground - clipCenter(*clip);
    const std::vector<uint32_t> tops = insertClip(*clip, shift);
    if (tops.empty()) return;
    selected_ = tops.back();
    alsoSelected_.assign(tops.begin(), tops.end() - 1);
    clearPart();
    cardChosen_.clear();
    markChanged(true);
    say(trn("{} object pasted", "{} objects pasted", (long long)clip->entities.size()), 3);
}

// Frame dragged in the scene with the left button: on release everything whose middle lies in it is selected (Shift or
// Ctrl: in addition). Hidden and locked objects and groups (they have no body) stay out
void Editor::updateMarquee() {
    const Input& in = window_->input();
    if (marquee_ == 0) return;
    const float S = s();
    if (marquee_ == 1 && in.isMouseDown() && std::hypot(in.mouseX() - marqueeX_, in.mouseY() - marqueeY_) > 6 * S) marquee_ = 2;
    const float x0 = std::min(marqueeX_, in.mouseX()), x1 = std::max(marqueeX_, in.mouseX());
    const float y0 = std::min(marqueeY_, in.mouseY()), y1 = std::max(marqueeY_, in.mouseY());
    if (in.isMouseDown()) {
        if (marquee_ != 2) return;
        const float left = std::max(x0, viewLeft()), top = std::max(y0, viewTop());
        const float right = std::min(x1, viewRight()), bottom = std::min(y1, viewBottom());
        if (right > left && bottom > top) {
            overlay_->rect(left, top, right - left, bottom - top, (th().accent & 0xFFFFFF00u) | 0x28);
            overlay_->outline(left, top, right - left, bottom - top, std::max(1.0f, std::round(S)), th().accent);
        }
        panelHint_ = tr("Release: select everything in the frame  ·  Shift: in addition");
        return;
    }
    if (marquee_ == 2 && world_) {
        const bool adding = in.isKeyHeld(VK_SHIFT) || in.isKeyHeld(VK_CONTROL);
        std::vector<uint32_t> inside;
        for (const SceneEntity& e : scene_->entities) {
            const AssetDef* def = findAsset(e.asset);
            if ((def && def->kind == AssetKind::Group) || hiddenInEditor(e.id) || lockedInEditor(e.id)) continue;
            Vec3 center;
            float radius, sx, sy;
            entityBounds(e, scene_->placement(e, world_->terrain()), center, radius);
            if (project(center, sx, sy) && sx >= x0 && sx <= x1 && sy >= y0 && sy <= y1) inside.push_back(e.id);
        }
        if (!adding) select(0);
        for (uint32_t id : inside)
            if (!isSelected(id)) toggleSelected(id);
        if (!inside.empty()) say(trn("{} object selected", "{} objects selected", (long long)selection().size()), 2);
    }
    marquee_ = 0;
}
