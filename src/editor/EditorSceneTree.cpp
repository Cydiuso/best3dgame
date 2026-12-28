// List of the objects of the scene (scene tree) – see Editor.h.
//
// Rows in tree order, children indented below their parent. As in the hierarchy of other editors a row can be dragged
// to another place: dropped on the upper or lower edge of a row it lands in front of or behind it, dropped on its
// middle it becomes a child of it. Several selected rows move together. A right click offers renaming (also F2),
// duplicating, deleting, grouping and a color for the row – to tell things apart at a glance. Rows with children fold,
// a field above the list filters by name, and every row has an eye (hidden in the editor) and a lock (a click into the
// scene does not select it).
#include <algorithm>
#include <cmath>
#include <format>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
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
    items.push_back({.label = tr("Copy"), .key = "Ctrl+C", .run = [this] { copySelection(); }});
    items.push_back({.label = tr("Cut"), .key = "Ctrl+X", .run = [this] { cutSelection(); }});
    items.push_back({.label = tr("Paste"), .key = "Ctrl+V", .run = [this] { pasteClipboard(); }});
    items.push_back({.label = tr("Delete"), .key = "Del", .run = [this] { deleteSelection(); }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Put into a new group"), .run = [this] { groupSelection(); }});
    items.push_back({.label = tr("Save as a prefab"), .run = [this] { makePrefab(); }});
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

// Which objects are hidden or locked in the editor: those the user marked and everything below them. One pass in tree
// order (everything below an object follows it with a larger depth)
void Editor::updateTreeFlags() {
    hiddenAll_.clear();
    lockedAll_.clear();
    if (!scene_ || (hiddenIds_.empty() && lockedIds_.empty())) return;
    std::vector<int> depths;
    const std::vector<uint32_t> order = scene_->treeOrder(&depths);
    int hiddenBelow = -1, lockedBelow = -1; // depth of the marked object we are below (-1 = none)
    for (size_t i = 0; i < order.size(); ++i) {
        if (hiddenBelow >= 0 && depths[i] <= hiddenBelow) hiddenBelow = -1;
        if (lockedBelow >= 0 && depths[i] <= lockedBelow) lockedBelow = -1;
        if (hiddenBelow < 0 && hiddenIds_.contains(order[i])) hiddenBelow = depths[i];
        if (lockedBelow < 0 && lockedIds_.contains(order[i])) lockedBelow = depths[i];
        if (hiddenBelow >= 0) hiddenAll_.insert(order[i]);
        if (lockedBelow >= 0) lockedAll_.insert(order[i]);
    }
    // The picture is built from a copy without the hidden objects (parents of what remains are never hidden)
    if (!hiddenAll_.empty()) {
        shownScene_ = *scene_;
        std::erase_if(shownScene_.entities, [&](const SceneEntity& e) { return hiddenAll_.contains(e.id); });
    }
}

const Scene& Editor::shownScene() const { return hiddenAll_.empty() ? *scene_ : shownScene_; }

void Editor::revealInTree(uint32_t id) {
    treeRevealed_ = id;
    const SceneEntity* e = scene_ ? scene_->find(id) : nullptr;
    if (!e) return;
    for (int guard = 0; e && e->parent != 0 && guard < 64; ++guard) { // unfold everything above it
        treeFolded_.erase(e->parent);
        e = scene_->find(e->parent);
    }
    // Scroll so that its row is in view (rows as the list will show them: without what is folded)
    std::vector<int> depths;
    const std::vector<uint32_t> order = scene_->treeOrder(&depths);
    int row = 0, foldedBelow = -1;
    for (size_t i = 0; i < order.size(); ++i) {
        if (foldedBelow >= 0 && depths[i] > foldedBelow) continue;
        foldedBelow = treeFolded_.contains(order[i]) ? depths[i] : -1;
        if (order[i] == id) break;
        ++row;
    }
    const float rowH = kTreeRowH * s(), top = (float)row * rowH;
    if (top < treeScroll_) treeScroll_ = top;
    else if (treeListHeight_ > rowH && top + rowH > treeScroll_ + treeListHeight_) treeScroll_ = top + rowH - treeListHeight_;
}

void Editor::listSearch(std::string& text, float x, float y, float w) {
    const float S = s(), h = 20 * S, iconW = iconSize();
    ui_->textField("", text, 40, x, y, w, h, iconW + 6 * S);
    iconCentered(Icon::Search, x + iconW * 0.5f + 1 * S, y + h * 0.5f, th().textDim);
    if (text.empty()) overlay_->text(x + iconW + 13 * S, y + (h - Overlay::lineHeight(S)) * 0.5f, tr("Search"), th().textDim, S);
}

void Editor::drawSceneTree() {
    const float S = s(), x = 0, y = contentTop(), h = contentBottom() - y;
    float w = viewLeft(); // (from the list on without its bar)
    const float line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    panelGround(x, y, w, h);
    overlay_->rect(x + w - line, y, line, h, th().border);
    const float headBottom = panelHeader(x, y, w - line, trf("Objects ({})", scene_->entities.size()));
    const float buttonH = kRowH * S, buttonsY = y + h - buttonH - 6 * S;
    // Buttons at the bottom: new group, delete
    if (ui_->button(tr("+ Group"), x + 6 * S, buttonsY, (w - 16 * S) * 0.5f, buttonH)) {
        select(scene_->add("group", 0, {camera_.position.x, 0, camera_.position.z}, 0));
        scene_->find(selected_)->name = tr("Group");
        markChanged(false);
    }
    if (selected_ && ui_->button(tr("Delete"), x + w * 0.5f + 2 * S, buttonsY, (w - 16 * S) * 0.5f, buttonH)) deleteSelection();

    // Field above the list: only rows whose name contains the text
    const float searchY = headBottom + 3 * S, searchH = 20 * S, iconW = iconSize();
    listSearch(treeSearch_, x + 5 * S, searchY, w - 10 * S - line);
    auto lower = [](std::string text) {
        for (char& c : text)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return text;
    };
    const std::string wanted = lower(treeSearch_);

    // Rows: parents before their children, indented; what lies below a folded row is left out. While searching: the
    // matching rows in a flat list
    struct Row {
        uint32_t id = 0;
        int      depth = 0;
        bool     children = false;
    };
    std::vector<Row> rows;
    {
        std::vector<int> depths;
        const std::vector<uint32_t> order = scene_->treeOrder(&depths);
        int foldedBelow = -1; // depth of the folded row we are below (-1 = none)
        for (size_t i = 0; i < order.size(); ++i) {
            const bool children = i + 1 < order.size() && depths[i + 1] > depths[i];
            if (!wanted.empty()) {
                if (lower(scene_->find(order[i])->name).find(wanted) != std::string::npos) rows.push_back({order[i], 0, false});
                continue;
            }
            if (foldedBelow >= 0 && depths[i] > foldedBelow) continue;
            foldedBelow = treeFolded_.contains(order[i]) ? depths[i] : -1;
            rows.push_back({order[i], depths[i], children});
        }
    }
    auto rowOf = [&](uint32_t id) {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].id == id) return (int)i;
        return -1;
    };

    const float listTop = searchY + searchH + 3 * S, listBottom = buttonsY - 6 * S, rowH = kTreeRowH * S;
    treeListHeight_ = listBottom - listTop;
    // An object selected elsewhere (a click into the scene): its row comes into view
    if (selected_ != treeRevealed_) {
        if (selected_ && wanted.empty()) revealInTree(selected_);
        treeRevealed_ = selected_;
    }
    if (treeDragging_) { // dragging near the upper or lower end scrolls on
        if (in.mouseY() < listTop + rowH) treeScroll_ -= 6 * S;
        if (in.mouseY() > listBottom - rowH) treeScroll_ += 6 * S;
    }
    const float bar = scrollArea(treeScroll_, (float)rows.size() * rowH, x, listTop, w - kGrip, listBottom - listTop);
    if (bar > 0) w -= kGrip + bar; // the rows end before the bar, the bar before the edge that changes the width
    const bool overList = !dividerBusy() && !scrollDrag_ && in.mouseX() >= x && in.mouseX() < x + w - 2 * S &&
                          in.mouseY() >= listTop && in.mouseY() < listBottom;
    if (rows.empty())
        overlay_->text(x + kPad * S, listTop + 4 * S,
                      fitText(wanted.empty() ? tr("(empty - choose an asset below)") : tr("No object has this in its name"),
                              w - 2 * kPad * S, S),
                      th().textDim, S);

    // F2 renames the selected object in its row
    if (!ui_->typing() && in.wasKeyPressed(kF2) && scene_->find(selected_)) {
        if (wanted.empty()) revealInTree(selected_);
        beginRename(renameKeyOf(selected_), scene_->find(selected_)->name);
    }

    // Where a dragged row would land: the row under the mouse and which part of it (not while searching: the flat list
    // says nothing about where a row lies in the tree)
    uint32_t dropTarget = 0;
    int      dropZone = 1;
    bool     dropValid = false;
    if (treeDragging_ && overList && wanted.empty()) {
        const float at = (in.mouseY() - listTop + treeScroll_) / rowH;
        dropValid = true; // below the last row: the end of the top level
        if (at >= 0 && (size_t)at < rows.size()) {
            dropTarget = rows[(size_t)at].id;
            const float part = at - std::floor(at);
            dropZone = part < 0.28f ? -1 : part > 0.72f ? 1 : 0;
            // Not onto itself or into something that moves along
            dropValid = isSelected(treeDrag_) ? !selectionCovers(dropTarget)
                                              : dropTarget != treeDrag_ && !scene_->isAncestor(treeDrag_, dropTarget);
        }
    }

    const float markW = iconW + 3 * S; // eye and lock at the right end of a row
    for (size_t i = 0; i < rows.size(); ++i) {
        const float ry = listTop + (float)i * rowH - treeScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        SceneEntity* e = scene_->find(rows[i].id);
        const AssetDef* def = findAsset(e->asset);
        const float indent = (float)rows[i].depth * kIndent * S;
        const bool sel = isSelected(e->id);
        const bool hot = overList && !treeDragging_ && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        const bool hidden = hiddenInEditor(e->id), locked = lockedInEditor(e->id);
        // Its color: a bar at the left edge and a tint over the row (readable on every theme)
        if (e->color >= 1 && e->color <= kEntityColors) {
            const uint32_t color = kRowColors[e->color - 1];
            overlay_->rect(x + 2 * S, ry, w - 4 * S - line, rowH - line, (color & 0xFFFFFF00u) | 0x34);
            overlay_->rect(x, ry, 3 * S, rowH - line, color);
        }
        if (sel) overlay_->rect(x + 3 * S, ry, w - 5 * S - line, rowH - line, th().selection);
        else if (hot) overlay_->rect(x + 3 * S, ry, w - 5 * S - line, rowH - line, th().hover);

        // In front of the name: the arrow that folds a row with children, then the icon of what the object is (tree,
        // light, volume ...: Editor::kindIcon)
        const float gutterX = x + 6 * S + indent, kindX = gutterX + iconW + 1 * S, textX = kindX + iconW + 4 * S;
        const bool overArrow = hot && rows[i].children && in.mouseX() >= gutterX - 2 * S && in.mouseX() < kindX;
        if (rows[i].children)
            iconCentered(treeFolded_.contains(e->id) ? Icon::ChevronRight : Icon::ChevronDown, gutterX + iconW * 0.5f,
                         ry + rowH * 0.5f, overArrow ? th().text : th().textDim);
        // (an instance of a prefab: the icon of a prefab, in the accent color – it follows its prefab)
        iconCentered(!e->prefab.empty() ? Icon::Prefab : def ? kindIcon(def->kind) : Icon::Project, kindX + iconW * 0.5f,
                     ry + rowH * 0.5f,
                     hidden ? (th().textDim & 0xFFFFFF00u) | 0x70 : !e->prefab.empty() ? th().accent : sel ? th().text : th().textDim);

        // At the right end: eye (hidden in the editor) and lock (not selected by a click into the scene). Shown where
        // they are set and on the row under the mouse; set by a parent they are pale
        const float lockX = x + w - line - 4 * S - markW, eyeX = lockX - markW;
        const bool overEye = hot && in.mouseX() >= eyeX && in.mouseX() < lockX;
        const bool overLock = hot && in.mouseX() >= lockX && in.mouseX() < lockX + markW;
        const bool marks = hot || hidden || locked;
        if (hot || hidden)
            iconCentered(hidden ? Icon::EyeOff : Icon::Eye, eyeX + markW * 0.5f, ry + rowH * 0.5f,
                         overEye ? th().text : hiddenIds_.contains(e->id) ? th().accent : th().textDim);
        if (hot || locked)
            iconCentered(Icon::Lock, lockX + markW * 0.5f, ry + rowH * 0.5f,
                         overLock ? th().text : lockedIds_.contains(e->id) ? th().accent : locked ? th().textDim
                                                                                                   : (th().textDim & 0xFFFFFF00u) | 0x70);
        const float textW = (marks ? eyeX : x + w - 6 * S) - textX;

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
        overlay_->text(textX, ry + (rowH - line - Overlay::lineHeight(S)) * 0.5f, fitText(e->name, textW, S),
                      hidden ? th().textDim : th().text, S);
        if (hot && in.wasMouseClicked() && overArrow) { // fold or unfold
            if (!treeFolded_.erase(e->id)) treeFolded_.insert(e->id);
            ui_->focus(-1);
            continue;
        }
        if (hot && in.wasMouseClicked() && (overEye || overLock)) {
            std::unordered_set<uint32_t>& marked = overEye ? hiddenIds_ : lockedIds_;
            // Set by a parent: the click clears it there (the mark of this row alone would change nothing)
            uint32_t target = e->id;
            if ((overEye ? hidden : locked) && !marked.contains(target))
                for (const SceneEntity* p = scene_->find(e->parent); p; p = scene_->find(p->parent))
                    if (marked.contains(p->id)) {
                        target = p->id;
                        break;
                    }
            if (!marked.erase(target)) marked.insert(target);
            updateTreeFlags();
            if (overEye && world_) uploadTrees(); // hidden trees leave the picture
            ui_->focus(-1);
            continue;
        }
        if (hot && in.wasMouseClicked()) {
            // As in file lists: Ctrl adds or removes this row, Shift selects all rows from the selected one to here
            const int from = rowOf(selected_);
            if (in.isKeyHeld(VK_CONTROL)) {
                toggleSelected(e->id);
            } else if (in.isKeyHeld(VK_SHIFT) && from >= 0) {
                const size_t lo = std::min((size_t)from, i), hi = std::max((size_t)from, i);
                for (size_t k = lo; k <= hi; ++k)
                    if (rows[k].id != e->id && !isSelected(rows[k].id)) alsoSelected_.push_back(rows[k].id);
                if (!isSelected(e->id)) toggleSelected(e->id); // the clicked one becomes the one the inspector shows
            } else if (sel && !alsoSelected_.empty()) {
                treeSelectOnRelease_ = true; // one of several: they may be dragged together; a plain click selects it alone
            } else {
                select(e->id);
            }
            treeRevealed_ = selected_; // (chosen here: the list stays where it is)
            if (isSelected(e->id)) { // held: dragging moves it
                treeDrag_ = e->id;
                treeDragY_ = in.mouseY();
                treeDragging_ = false;
            }
            ui_->focus(-1);
        }
        if (hot && in.wasRightClicked()) {
            if (!sel) select(e->id);
            treeRevealed_ = selected_;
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
            treeRevealed_ = selected_;
            treeDrag_ = 0;
            treeDragging_ = treeSelectOnRelease_ = false;
        } else if (!treeDragging_ && std::abs(in.mouseY() - treeDragY_) > 5 * S) {
            treeDragging_ = true;
        }
    }
    if (treeDragging_ && dropValid) {
        const float mark = std::max(2.0f, 2 * S);
        const int at = rowOf(dropTarget);
        if (at < 0) { // behind the last row
            const float ry = std::min(listTop + (float)rows.size() * rowH - treeScroll_, listBottom - mark);
            overlay_->rect(x + 8 * S, ry, w - 16 * S, mark, th().accent);
        } else {
            const float ry = listTop + (float)at * rowH - treeScroll_;
            const float indent = (float)rows[(size_t)at].depth * kIndent * S;
            if (dropZone == 0) overlay_->outline(x + 3 * S, ry, w - 5 * S - line, rowH - line, mark, th().accent);
            else if (ry >= listTop - 1 && ry + rowH <= listBottom + 1)
                overlay_->rect(x + 8 * S + indent, dropZone < 0 ? ry - mark * 0.5f : ry + rowH - line - mark * 0.5f,
                              w - 16 * S - indent, mark, th().accent);
        }
    }
    if (treeDragging_)
        panelHint_ = tr("Drop on the edge of a row: in front of or behind it  ·  on its middle: into it  ·  below the list: to "
                        "the end");
    else if (overList)
        panelHint_ = tr("Click: select (Ctrl, Shift: several)  ·  drag: move in the list  ·  right click: rename, color ...  ·  "
                        "F2: rename  ·  eye: hide in the editor  ·  lock: no click into the scene selects it");
}
