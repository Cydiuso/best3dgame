// List of the objects of the scene (scene tree) – see Editor.h.
//
// Rows in tree order, children indented below their parent. As in the hierarchy of other editors a row can be dragged
// to another place: dropped on the upper or lower edge of a row it lands in front of or behind it, dropped on its
// middle it becomes a child of it. Several selected rows move together. A right click offers renaming (also F2),
// duplicating, deleting, grouping and a color for the row – to tell things apart at a glance.
#include <algorithm>
#include <cmath>
#include <format>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"
#include "platform/Keys.h"

namespace {
constexpr float kTreeRowH = 20, kIndent = 14; // units
constexpr int   kF2 = VK_F1 + 1;

std::string renameKeyOf(uint32_t id) { return std::format("object {}", id); }
} // namespace

void Editor::treeMenu(uint32_t id) {
    const SceneEntity* e = scene_->find(id);
    if (!e) return;
    std::vector<PopupItem> items;
    items.push_back({.label = tr("Rename"), .key = "F2", .run = [this, id] {
                         if (const SceneEntity* entity = scene_->find(id)) beginRename(renameKeyOf(id), entity->name);
                     }});
    items.push_back({.label = tr("Duplicate"), .key = "Ctrl+D", .run = [this] { duplicateSelection(); }});
    items.push_back({.label = tr("Delete"), .key = "Del", .run = [this] { deleteSelection(); }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Put into a new group"), .run = [this] { groupSelection(); }});
    items.push_back({.label = tr("Look at it"), .key = "F", .run = [this] { focusSelected(); }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Color")});
    PopupItem colors;
    colors.swatches.push_back(0); // none
    for (uint32_t color : kRowColors) colors.swatches.push_back(color);
    colors.marked = e->color;
    colors.pick = [this](int index) { // all selected rows get it
        for (uint32_t selectedId : selection())
            if (SceneEntity* entity = scene_->find(selectedId)) entity->color = (uint8_t)std::clamp(index, 0, kEntityColors);
        changed_ = true;
    };
    items.push_back(std::move(colors));
    openPopup(std::move(items));
}

// Drop the dragged rows (the selection) at target: zone -1 in front of it, 0 into it, +1 behind it; target 0 = at the
// end of the top level
void Editor::dropTreeDrag(uint32_t target, int zone) {
    if (!world_) return;
    std::vector<uint32_t> roots = isSelected(treeDrag_) ? selectionRoots() : std::vector<uint32_t>{treeDrag_};
    const std::vector<uint32_t> order = scene_->treeOrder();
    auto place = [&](uint32_t id) { return std::find(order.begin(), order.end(), id) - order.begin(); };
    std::sort(roots.begin(), roots.end(), [&](uint32_t a, uint32_t b) { return place(a) < place(b); }); // keep their order
    auto dragged = [&](uint32_t id) { return std::find(roots.begin(), roots.end(), id) != roots.end(); };
    auto nextSibling = [&](uint32_t id, uint32_t parent, bool firstChild) -> uint32_t {
        bool passed = firstChild; // firstChild: the first object below parent
        for (const SceneEntity& o : scene_->entities) {
            if (o.id == id) passed = true;
            else if (passed && o.parent == parent && !dragged(o.id)) return o.id;
        }
        return 0;
    };
    uint32_t parent = 0, before = 0;
    if (const SceneEntity* t = scene_->find(target)) {
        if (zone == 0) {
            parent = target;
        } else if (zone < 0) {
            parent = t->parent;
            before = target;
        } else if (const uint32_t child = nextSibling(0, target, true)) {
            // Below a row with children lies its first child: the dropped rows become the first ones in it
            parent = target;
            before = child;
        } else {
            parent = t->parent;
            before = nextSibling(target, t->parent, false);
        }
    }
    int moved = 0;
    for (uint32_t id : roots) moved += scene_->moveInTree(id, parent, before, world_->terrain()) ? 1 : 0;
    if (moved == 0) return;
    markChanged(true); // (the order of the objects is the order of the trees)
    const SceneEntity* into = scene_->find(parent);
    say(into ? trn("{} object moved into {}", "{} objects moved into {}", moved, into->name)
             : trn("{} object moved", "{} objects moved", moved),
        2);
}

void Editor::drawSceneTree() {
    const float S = s(), x = 0, y = contentTop(), w = viewLeft(), h = contentBottom() - y;
    const float line = std::max(1.0f, std::round(S));
    panelGround(x, y, w, h);
    overlay_.rect(x + w - line, y, line, h, th().border);
    const float headBottom = panelHeader(x, y, w - line, trf("Objects ({})", scene_->entities.size()));
    const float buttonH = kRowH * S, buttonsY = y + h - buttonH - 6 * S;
    // Buttons at the bottom: new group, delete
    if (ui_.button(tr("+ Group"), x + 6 * S, buttonsY, (w - 16 * S) * 0.5f, buttonH)) {
        select(scene_->add("group", 0, {camera_.position.x, 0, camera_.position.z}, 0));
        scene_->find(selected_)->name = tr("Group");
        markChanged(false);
    }
    if (selected_ && ui_.button(tr("Delete"), x + w * 0.5f + 2 * S, buttonsY, (w - 16 * S) * 0.5f, buttonH)) deleteSelection();

    // Rows (parents before children, indented); the mouse wheel over the list scrolls
    const float listTop = headBottom + 2 * S, listBottom = buttonsY - 6 * S, rowH = kTreeRowH * S;
    std::vector<int> depths;
    const std::vector<uint32_t> order = scene_->treeOrder(&depths);
    const Input& in = window_.input();
    const bool overList = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w - 2 * S && in.mouseY() >= listTop &&
                          in.mouseY() < listBottom;
    if (overList && in.wheel() != 0) treeScroll_ -= in.wheel() * rowH * 3;
    if (treeDragging_) { // dragging near the upper or lower end scrolls on
        if (in.mouseY() < listTop + rowH) treeScroll_ -= 6 * S;
        if (in.mouseY() > listBottom - rowH) treeScroll_ += 6 * S;
    }
    treeScroll_ = std::clamp(treeScroll_, 0.0f, std::max(0.0f, (float)order.size() * rowH - (listBottom - listTop)));
    if (order.empty())
        overlay_.text(x + kPad * S, listTop + 4 * S, fitText(tr("(empty - choose an asset below)"), w - 2 * kPad * S, S), th().textDim, S);

    // F2 renames the selected object in its row
    if (!ui_.typing() && in.wasKeyPressed(kF2) && scene_->find(selected_))
        beginRename(renameKeyOf(selected_), scene_->find(selected_)->name);

    // Where a dragged row would land: the row under the mouse and which part of it
    uint32_t dropTarget = 0;
    int      dropZone = 1;
    bool     dropValid = false;
    if (treeDragging_ && overList) {
        const float at = (in.mouseY() - listTop + treeScroll_) / rowH;
        dropValid = true; // below the last row: the end of the top level
        if (at >= 0 && (size_t)at < order.size()) {
            dropTarget = order[(size_t)at];
            const float part = at - std::floor(at);
            dropZone = part < 0.28f ? -1 : part > 0.72f ? 1 : 0;
            // Not onto itself or into something that moves along
            dropValid = isSelected(treeDrag_) ? !selectionCovers(dropTarget)
                                              : dropTarget != treeDrag_ && !scene_->isAncestor(treeDrag_, dropTarget);
        }
    }

    for (size_t i = 0; i < order.size(); ++i) {
        const float ry = listTop + (float)i * rowH - treeScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        SceneEntity* e = scene_->find(order[i]);
        const AssetDef* def = findAsset(e->asset);
        const float indent = (float)depths[i] * kIndent * S;
        const bool sel = isSelected(e->id);
        const bool hot = overList && !treeDragging_ && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        // Its color: a bar at the left edge and a tint over the row (readable on every theme)
        if (e->color >= 1 && e->color <= kEntityColors) {
            const uint32_t color = kRowColors[e->color - 1];
            overlay_.rect(x + 2 * S, ry, w - 4 * S - line, rowH - line, (color & 0xFFFFFF00u) | 0x34);
            overlay_.rect(x, ry, 3 * S, rowH - line, color);
        }
        if (sel) overlay_.rect(x + 3 * S, ry, w - 5 * S - line, rowH - line, th().selection);
        else if (hot) overlay_.rect(x + 3 * S, ry, w - 5 * S - line, rowH - line, th().hover);
        const float iconX = x + 8 * S + indent, textX = iconX + iconSize() + 4 * S, textW = x + w - 6 * S - textX;
        if (def && def->kind == AssetKind::Group) iconCentered(Icon::Folder, iconX + iconSize() * 0.5f, ry + rowH * 0.5f, th().textDim);
        const std::string key = renameKeyOf(e->id);
        if (renaming(key)) {
            std::string name;
            if (renameField(key, textX - 6 * S, ry, std::max(textW + 6 * S, 60 * S), rowH - line, name) && !name.empty() &&
                name != e->name) {
                e->name = name;
                changed_ = true;
            }
            continue;
        }
        overlay_.text(textX, ry + (rowH - line - Overlay::lineHeight(S)) * 0.5f, fitText(e->name, textW, S), th().text, S);
        if (hot && in.wasMouseClicked()) {
            // As in file lists: Ctrl adds or removes this row, Shift selects all rows from the selected one to here
            const auto from = std::find(order.begin(), order.end(), selected_);
            if (in.isKeyHeld(VK_CONTROL)) {
                toggleSelected(e->id);
            } else if (in.isKeyHeld(VK_SHIFT) && from != order.end()) {
                const size_t a = (size_t)(from - order.begin()), lo = std::min(a, i), hi = std::max(a, i);
                for (size_t k = lo; k <= hi; ++k)
                    if (order[k] != e->id && !isSelected(order[k])) alsoSelected_.push_back(order[k]);
                if (!isSelected(e->id)) toggleSelected(e->id); // the clicked one becomes the one the inspector shows
            } else if (sel && !alsoSelected_.empty()) {
                treeSelectOnRelease_ = true; // one of several: they may be dragged together; a plain click selects it alone
            } else {
                select(e->id);
            }
            if (isSelected(e->id)) { // held: dragging moves it
                treeDrag_ = e->id;
                treeDragY_ = in.mouseY();
                treeDragging_ = false;
            }
            ui_.focus(-1);
        }
        if (hot && in.wasRightClicked()) {
            if (!sel) select(e->id);
            treeMenu(e->id);
        }
    }

    // Dragging: mark where the rows would land; released there, they move
    if (treeDrag_ != 0) {
        if (!scene_->find(treeDrag_)) {
            treeDrag_ = 0;
            treeDragging_ = treeSelectOnRelease_ = false;
        } else if (!in.isMouseDown()) {
            if (treeDragging_ && dropValid) dropTreeDrag(dropTarget, dropZone);
            else if (!treeDragging_ && treeSelectOnRelease_) select(treeDrag_);
            treeDrag_ = 0;
            treeDragging_ = treeSelectOnRelease_ = false;
        } else if (!treeDragging_ && std::abs(in.mouseY() - treeDragY_) > 5 * S) {
            treeDragging_ = true;
        }
    }
    if (treeDragging_ && dropValid) {
        const float mark = std::max(2.0f, 2 * S);
        const auto at = std::find(order.begin(), order.end(), dropTarget);
        if (at == order.end()) { // behind the last row
            const float ry = std::min(listTop + (float)order.size() * rowH - treeScroll_, listBottom - mark);
            overlay_.rect(x + 8 * S, ry, w - 16 * S, mark, th().accent);
        } else {
            const float ry = listTop + (float)(at - order.begin()) * rowH - treeScroll_;
            const float indent = (float)depths[(size_t)(at - order.begin())] * kIndent * S;
            if (dropZone == 0) overlay_.outline(x + 3 * S, ry, w - 5 * S - line, rowH - line, mark, th().accent);
            else if (ry >= listTop - 1 && ry + rowH <= listBottom + 1)
                overlay_.rect(x + 8 * S + indent, dropZone < 0 ? ry - mark * 0.5f : ry + rowH - line - mark * 0.5f,
                              w - 16 * S - indent, mark, th().accent);
        }
    }
    if (treeDragging_)
        panelHint_ = tr("Drop on the edge of a row: in front of or behind it  ·  on its middle: into it  ·  below the list: to "
                   "the end");
    else if (overList)
        panelHint_ = tr("Click: select (Ctrl, Shift: several)  ·  drag: move in the list  ·  right click: rename, color ...  ·  "
                   "F2: rename");
}
