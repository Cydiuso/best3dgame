// Areas of the workspace Scene: strip of tools above the scene, scene tree, inspector, asset browser.
#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"
#include "platform/Keys.h"
#include "renderer/passes/HudRenderer.h"

namespace {
// Limits of the draggable areas (units) and the smallest scene between them
constexpr float kMinSideW = 160, kMinBottomH = 90, kMinView = 240;
constexpr float kMinScale = 0.01f; // smallest size of an object (open upwards)

std::string formatNumber(float v) {
    std::string s = std::format("{:.2f}", v);
    while (s.size() > 1 && s.back() == '0') s.pop_back();
    if (!s.empty() && s.back() == '.') s.pop_back();
    return s == "-0" ? "0" : s;
}
} // namespace

void Editor::drawSceneWorkspace(float dt) {
    pruneSelection();
    const float S = s(), W = (float)window_.clientWidth();
    if (!scene_ || scenesOpen_ || thumbnails()) {
        drawScenesPage(0, contentTop(), W, contentBottom());
        return;
    }
    // The edges first: a click on one belongs to it, not to the scene or a row next to it
    const float unitsW = W / S, unitsH = (contentBottom() - contentTop()) / S;
    divider(SceneLeft, true, viewLeft(), contentTop(), contentBottom(), 1, kMinSideW, unitsW - kMinView - size_[SceneRight]);
    divider(SceneRight, true, viewRight(), contentTop(), contentBottom(), -1, kMinSideW, unitsW - kMinView - size_[SceneLeft]);
    divider(SceneBottom, false, viewBottom(), viewLeft(), viewRight(), -1, kMinBottomH, unitsH - kViewBarH - kMinView * 0.5f);
    updateCamera(dt);
    updateViewport(dt);
    buildSceneMeshes();
    if (treesPending_ && !window_.input().isMouseDown()) {
        treesPending_ = false;
        uploadTrees();
    }
    buildDragMotions();
    drawGizmo(); // before the areas: they cover what sticks out of the scene
    drawViewBar();
    drawSceneTree();
    drawInspector();
    drawAssets();

    if (!placing_.empty()) hint_ = tr("Click into the scene to place it  ·  Shift: several in a row  ·  Esc: cancel");
    else if (tool_ == Tool::Sculpt) hint_ = tr("Paint with the left button  ·  right button + WASD: fly  ·  Esc: back to selecting");
    else if (partActive())
        hint_ = part_ == Handle::Face
                    ? tr("Side chosen: drag the arrow to move it  ·  Alt: both opposite sides  ·  Shift: snap  ·  click "
                         "another side or corner  ·  Esc: the whole object")
                    : tr("Corner chosen: drag an arrow  ·  the height arrow of a top corner of a box raises only it  ·  "
                         "Shift: snap  ·  Esc: the whole object");
    else if (const Handle h = gizmoDrag_ != Handle::None ? gizmoDrag_ : gizmoHot_; h == Handle::Face)
        hint_ = tr("Side: drag to move it  ·  Alt: both opposite sides  ·  Shift: 0.5 m steps  ·  Esc: cancel");
    else if (h == Handle::Corner)
        hint_ = cornerSlants(gizmoDrag_ != Handle::None ? gizmoDragPart_ : gizmoHotPart_)
                    ? tr("Corner: drag to resize  ·  Ctrl: raise or lower only this corner (slanted top)  ·  Alt: from the "
                         "middle  ·  Shift: snap")
                    : tr("Corner: drag to resize  ·  Alt: from the middle  ·  Shift: 0.5 m steps  ·  Esc: cancel");
    else
        hint_ = tr("Right button + WASD/Q/E: fly  ·  click: select (Shift: several)  ·  W/E/R: move, rotate, scale "
                   "(Shift snaps)  ·  Del: delete  ·  Ctrl+D: duplicate  ·  F: look at it");
    figures_ = sceneIsMap() ? tr("Map of the project") : tr("Not the map of the project - plays alone");
    figuresColor_ = sceneIsMap() ? th().ok : th().textDim;
}

// Strip above the scene: which scene this is (a click leads to the list of the scenes), whether it is the map of the
// project, and the tools. What does not fit into a narrow scene is left out from the right; the tools come before the
// time of day, which the inspector shows as well.
void Editor::drawViewBar() {
    const float S = s(), x0 = viewLeft(), x1 = viewRight(), y0 = contentTop(), H = viewTop() - y0;
    const float line = std::max(1.0f, std::round(S));
    overlay_.rect(x0, y0, x1 - x0, H, th().header);
    overlay_.rect(x0, y0 + H - line, x1 - x0, line, th().border);
    const float y = y0 + 4 * S, h = H - 8 * S - line, limit = x1 - kPad * S;
    float x = x0 + kPad * S;
    auto width = [&](std::string_view label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 24 * S; };

    // Scene: its name, an arrow shows that there is more behind it
    const std::string sceneLabel = trf("Scene: {}", scene_->name + (changed_ ? " *" : ""));
    // (the label is centered in the button: as much room left of it as the arrow takes on the right)
    const float sceneW = std::min(width(sceneLabel) + 40 * S, limit - x);
    if (ui_.button(fitText(sceneLabel, sceneW - 64 * S, S, FontStyle::Bold), x, y, sceneW, h)) closeScene();
    iconCentered(Icon::ChevronDown, x + sceneW - 8 * S - iconSize() * 0.5f, y + h * 0.5f + S, th().textDim);
    x += sceneW + 6 * S;
    if (!sceneIsMap()) {
        const std::string label = tr("Use as map");
        if (x + width(label) <= limit && ui_.button(label, x, y, width(label), h)) {
            project_.map = scene_->name;
            projectDirty_ = true;
            say(trf("{} is now the map of the project {} - save with Ctrl+S", scene_->name, project_.name));
        }
        x += width(label) + 6 * S;
    }
    x += 6 * S;
    overlay_.rect(x, y0 + 7 * S, line, H - 14 * S, th().ui.fieldBorder);
    x += 12 * S;

    // Tools; with the key in the label if there is room
    struct ToolButton {
        const char* full;
        const char* brief;
        GizmoMode   mode;
        bool        sculpt;
    };
    static const ToolButton kTools[] = {{trKey("Move (W)"), trKey("Move"), GizmoMode::Move, false},
                                        {trKey("Rotate (E)"), trKey("Rotate"), GizmoMode::Rotate, false},
                                        {trKey("Scale (R)"), trKey("Scale"), GizmoMode::Scale, false},
                                        {trKey("Shape terrain"), trKey("Terrain"), GizmoMode::Move, true}};
    float fullW = 0;
    for (const ToolButton& b : kTools) fullW += width(tr(b.full)) + 4 * S;
    const bool brief = x + fullW > limit;
    for (const ToolButton& b : kTools) {
        if (b.sculpt && !scene_->grid) continue; // the valley from the seed cannot be shaped
        const std::string& label = tr(brief ? b.brief : b.full);
        const float bw = width(label);
        if (x + bw > limit) break;
        const bool active = b.sculpt ? tool_ == Tool::Sculpt : tool_ == Tool::Select && gizmoMode_ == b.mode;
        if (ui_.button(label, x, y, bw, h)) {
            tool_ = b.sculpt ? Tool::Sculpt : Tool::Select;
            if (b.sculpt) placing_.clear();
            else gizmoMode_ = b.mode;
        }
        if (active) overlay_.rect(x, y + h - std::max(2.0f, 2 * S), bw, std::max(2.0f, 2 * S), th().accent);
        x += bw + 4 * S;
    }

    // Right: time of day, if there is room left – the clock and a track without a label (the strip is too low for
    // the two lines of a slider row)
    const float sliderW = 108 * S, clockW = Overlay::textWidth("00:00", S, FontStyle::Bold) + 10 * S;
    if (limit - x >= sliderW + clockW + 12 * S) {
        float hours = scene_->hours;
        const std::string clock = std::format("{:02d}:{:02d}", (int)hours, (int)(std::fmod(hours, 1.0f) * 60));
        overlay_.text(limit - sliderW - clockW, y0 + (H - line - Overlay::lineHeight(S)) * 0.5f, clock, th().text, S, true,
                      FontStyle::Bold);
        if (ui_.slider("", hours, 0.0f, 24.0f, "", limit - sliderW, y0 + (H - line - 20 * S) * 0.5f, sliderW, 20 * S, 0.25f)) {
            scene_->hours = hours;
            changed_ = true;
        }
    }
}

bool Editor::numberField(std::string_view label, float& value, float x, float y, float w, float h, float labelWidth) {
    // Number as a text field: typing goes into editText_, taken over with Enter or when leaving the field
    const bool editing = editLabel_ == label;
    std::string text = editing ? editText_ : formatNumber(value);
    const std::string shown = text;
    const bool enter = ui_.textField(label, text, 16, x, y, w, h, labelWidth * s());
    if (text != shown) {
        editLabel_ = label;
        editText_ = text;
    }
    if (editLabel_ == label && (enter || (!ui_.typing() && editing))) {
        float parsed = value;
        std::string normalized = editText_; // comma like a dot
        std::replace(normalized.begin(), normalized.end(), ',', '.');
        const auto [end, ec] = std::from_chars(normalized.data(), normalized.data() + normalized.size(), parsed);
        (void)end;
        editLabel_.clear();
        if (ec == std::errc{} && std::isfinite(parsed) && parsed != value) {
            value = parsed;
            return true;
        }
    }
    return false;
}

void Editor::drawSceneTree() {
    const float S = s(), x = 0, y = contentTop(), w = viewLeft(), h = contentBottom() - y;
    panelGround(x, y, w, h);
    overlay_.rect(x + w - std::max(1.0f, S), y, std::max(1.0f, S), h, th().border);
    const float headBottom = panelHeader(x, y, w - std::max(1.0f, S), trf("Objects ({})", scene_->entities.size()));
    const float buttonsY = y + h - (kRowH + kPad) * S;
    // Buttons at the bottom: new group, delete
    if (ui_.button(tr("+ Group"), x + kPad * S, buttonsY, (w - 3 * kPad * S) * 0.5f, kRowH * S)) {
        select(scene_->add("group", 0, {camera_.position.x, 0, camera_.position.z}, 0));
        scene_->find(selected_)->name = tr("Group");
        markChanged(false);
    }
    if (selected_ && ui_.button(tr("Delete"), x + w * 0.5f + kPad * 0.5f * S, buttonsY, (w - 3 * kPad * S) * 0.5f, kRowH * S)) {
        deleteSelection();
    }

    // Rows (parents before children, indented); the mouse wheel over the list scrolls
    const float listTop = headBottom + 4 * S, listBottom = buttonsY - kPad * S, rowH = 20 * S;
    const std::vector<uint32_t> order = scene_->treeOrder();
    const Input& in = window_.input();
    const bool overList = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= listTop && in.mouseY() < listBottom;
    if (overList && in.wheel() != 0) treeScroll_ -= in.wheel() * rowH * 3;
    treeScroll_ = std::clamp(treeScroll_, 0.0f, std::max(0.0f, (float)order.size() * rowH - (listBottom - listTop)));
    if (order.empty())
        overlay_.text(x + kPad * S, listTop + 4 * S, fitText(tr("(empty - choose an asset below)"), w - 2 * kPad * S, S), th().textDim, S);
    for (size_t i = 0; i < order.size(); ++i) {
        const float ry = listTop + (float)i * rowH - treeScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        const SceneEntity* e = scene_->find(order[i]);
        const AssetDef* def = findAsset(e->asset);
        const float indent = (float)scene_->depth(e->id) * 14 * S;
        const bool sel = isSelected(e->id);
        const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w - 2 * S && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (sel) overlay_.rect(x + 2 * S, ry, w - 4 * S, rowH, th().selection);
        else if (hot) overlay_.rect(x + 2 * S, ry, w - 4 * S, rowH, th().hover);
        const char* mark = def && def->kind == AssetKind::Group ? "+ " : "  ";
        overlay_.text(x + kPad * S + indent, ry + 2 * S, std::string(mark) + e->name, th().text, S);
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
            } else {
                select(e->id);
            }
            ui_.focus(-1);
        }
    }
}

void Editor::drawInspector() {
    const float S = s(), x0 = viewRight(), y0 = contentTop(), w0 = (float)window_.clientWidth() - x0, h0 = contentBottom() - y0;
    const float line = std::max(1.0f, std::round(S));
    panelGround(x0, y0, w0, h0);
    overlay_.rect(x0, y0, line, h0, th().border);
    const float x = x0 + line + kPad * S, w = w0 - line - 2 * kPad * S, rowH = kRowH * S, gap = 6 * S;
    float y = panelHeader(x0 + line, y0, w0 - line, tr("Inspector")) + 8 * S;
    // Longer than the area (e.g. a shape with all its values): the mouse wheel scrolls. The title strip is drawn once
    // more at the end, above what has scrolled under it; the status bar covers the bottom
    const float top = y;
    const Input& in = window_.input();
    if (!dividerBusy() && !looking_ && in.mouseX() >= x0 && in.mouseY() >= y0 && in.mouseY() < y0 + h0 && in.wheel() != 0)
        inspectorScroll_ -= in.wheel() * 48 * S;
    inspectorScroll_ = std::clamp(inspectorScroll_, 0.0f, std::max(0.0f, inspectorHeight_ - (contentBottom() - top - 8 * S)));
    y -= inspectorScroll_;
    struct Finish { // on every way out: remember the height, cover the strip
        Editor& editor;
        const float& y;
        float top, scroll, x0, y0, w0, line;
        ~Finish() {
            editor.inspectorHeight_ = y + scroll - top;
            editor.panelHeader(x0 + line, y0, w0 - line, tr("Inspector"));
        }
    } finish{*this, y, top, inspectorScroll_, x0, y0, w0, line};
    auto heading = [&](std::string_view text) {
        overlay_.text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };

    if (tool_ == Tool::Sculpt) {
        heading(tr("Shape terrain"));
        static const char* kBrushNames[] = {trKey("Raise"), trKey("Lower"), trKey("Smooth"), trKey("Flatten")};
        const int step = ui_.choice(tr("Brush"), tr(kBrushNames[(int)brush_]), x, y, w, rowH, (int)brush_, 4);
        if (step != 0) brush_ = (Brush)std::clamp((int)brush_ + step, 0, 3);
        y += rowH + gap;
        ui_.slider(tr("Radius"), brushRadius_, 2.0f, 60.0f, std::format("{:.0f} m", brushRadius_), x, y, w, 40 * S, 1.0f);
        y += 40 * S + gap;
        ui_.slider(tr("Strength"), brushStrength_, 0.5f, 20.0f, std::format("{:.1f}", brushStrength_), x, y, w, 40 * S, 0.5f);
        y += 40 * S + gap;
        overlay_.text(x, y, tr("Paint with the left button. Flatten:"), th().textDim, S);
        overlay_.text(x, y + 18 * S, tr("to the height at the click. Esc: back."), th().textDim, S);
        return;
    }

    SceneEntity* e = scene_->find(selected_);
    if (!e && !runeChosen_.empty() && assetCategory_ == "Runes") { // a card of the tab "Runes" is chosen
        drawRuneInspector(x, y, w);
        return;
    }
    if (!e) {
        // Nothing selected: what belongs to the scene as a whole
        heading(tr("Scene"));
        overlay_.text(x, y, fitText(scene_->name, w, S), th().text, S);
        y += 20 * S;
        overlay_.text(x, y, fitText(scene_->terrainMode == Scene::TerrainMode::Custom ? tr("Custom map") : tr("Seed (valley)"), w, S),
                      th().textDim, S);
        y += 24 * S;
        float hours = scene_->hours;
        if (ui_.slider(tr("Time of day"), hours, 0.0f, 24.0f, std::format("{:02d}:{:02d}", (int)hours, (int)(std::fmod(hours, 1.0f) * 60)),
                       x, y, w, 40 * S, 0.25f)) {
            scene_->hours = hours;
            changed_ = true;
        }
        y += 40 * S + gap;
        // Rune of the scene: its logic runs next to the game mode when the scene is the map of a match
        {
            std::vector<std::string> runes{std::string()};
            for (const std::string& path : project_.runesOfKind(RuneKind::Logic)) runes.push_back(path);
            const auto at = std::ranges::find(runes, scene_->rune);
            const int index = at == runes.end() ? 0 : (int)(at - runes.begin());
            const std::string shown = scene_->rune.empty() ? tr("(none)") : at == runes.end() ? scene_->rune + " ?" : scene_->rune;
            if (const int step = ui_.choice(tr("Rune"), shown, x, y, w, rowH, index, (int)runes.size()))
                assignRune(runes[(size_t)std::clamp(index + step, 0, (int)runes.size() - 1)]);
            y += rowH + gap;
            if (!scene_->rune.empty() && at != runes.end() && ui_.button(tr("Open the rune"), x, y, w, rowH))
                openRune(scene_->rune);
            if (!scene_->rune.empty() && at != runes.end()) y += rowH + gap;
            if (at == runes.end()) {
                overlay_.text(x, y, fitText(tr("Not a rune of this project"), w, S * 0.9f), th().error, S * 0.9f);
                y += 20 * S;
            }
        }
        // Character and camera of a match on this map (empty: those of the project)
        if (runeChoice(tr("Character"), scene_->character, RuneKind::Character, tr("of the project").c_str(), x, y, w))
            changed_ = true;
        if (runeChoice(tr("Camera"), scene_->camera, RuneKind::Camera, tr("of the project").c_str(), x, y, w))
            changed_ = true;
        y += 2 * gap;
        heading(tr("Controls"));
        const char* help[] = {trKey("Right mouse button + WASD/Q/E: fly"), trKey("Mouse wheel: forward/back, with RMB speed"),
                              trKey("Left: select, drag at the gizmo"), trKey("Shift + click: select several"),
                              trKey("W/E/R: move/rotate/scale"),
                              trKey("R at a volume or shape: drag sides and corners"),
                              trKey("(Shift while dragging: snap)"), trKey("Choose an asset below, click into the scene"),
                              trKey("(Shift: place several)"), trKey("Del deletes, Ctrl+D duplicates"),
                              trKey("F: look at it, Ctrl+S: save"), trKey("F5: play the scene")};
        for (const char* text : help) {
            y += wrappedText(overlay_, x, y, w, tr(text), th().textDim, S * 0.9f) + 2 * S;
        }
        return;
    }
    const AssetDef* def = findAsset(e->asset);
    if (!alsoSelected_.empty()) {
        // Several selected: what applies to all of them, and one step that makes them one thing
        heading(trf("{} objects selected", alsoSelected_.size() + 1));
        y += wrappedText(overlay_, x, y - 2 * S, w,
                         tr("The gizmo, Del, Ctrl+D and \"On the ground\" apply to all of them; the values below belong to "
                            "the one selected last."), th().textDim, S * 0.9f) + 4 * S;
        if (ui_.button(tr("Put into a new group"), x, y, w, rowH)) {
            groupSelection();
            return;
        }
        y += rowH + 2 * gap;
    }
    heading(def ? tr(def->name) : e->asset);
    std::string name = e->name;
    ui_.textField(tr("Name"), name, 60, x, y, w, rowH, 70 * S);
    if (name != e->name) {
        e->name = name;
        changed_ = true;
    }
    y += rowH + gap;
    const bool enemy = def && def->kind == AssetKind::Enemy;
    if (enemy) { // template of the project: values and look come from there (area "Templates")
        std::vector<std::string> names;
        for (const AssetTemplate& t : project_.templates)
            if (t.base == "enemy") names.push_back(t.name);
        const auto it = std::find(names.begin(), names.end(), e->templateName);
        const int at = it == names.end() ? -1 : (int)(it - names.begin());
        const std::string shown = at >= 0 ? e->templateName : e->templateName.empty() ? tr("(first)") : e->templateName + " ?";
        const int step = ui_.choice(tr("Template"), shown, x, y, w, rowH, std::max(at, 0), std::max(1, (int)names.size()));
        if (step != 0 && !names.empty()) {
            const std::string before = e->templateName;
            e->templateName = names[(size_t)std::clamp(std::max(at, 0) + (at < 0 ? 0 : step), 0, (int)names.size() - 1)];
            if (e->name == before || e->name == tr("Enemy") || e->name == "Enemy") e->name = e->templateName; // as long as it is not named separately
            changed_ = true;
        }
        y += rowH + gap;
        if (at < 0 && !e->templateName.empty()) {
            overlay_.text(x, y, tr("Missing in the project: the first applies."), th().error, S * 0.9f);
            y += 20 * S;
        }
    }

    // Parent: all that are not itself or one of its children
    std::vector<uint32_t> parents{0};
    for (uint32_t id : scene_->treeOrder())
        if (id != e->id && !scene_->isAncestor(e->id, id)) parents.push_back(id);
    const auto at = std::find(parents.begin(), parents.end(), e->parent);
    const int index = at == parents.end() ? 0 : (int)(at - parents.begin());
    const SceneEntity* parent = scene_->find(e->parent);
    const int step = ui_.choice(tr("Parent"), parent ? parent->name : tr("(none)"), x, y, w, rowH, index, (int)parents.size());
    if (step != 0) {
        const int next = std::clamp(index + step, 0, (int)parents.size() - 1);
        if (scene_->reparent(e->id, parents[(size_t)next], world_->terrain())) markChanged(true);
        e = scene_->find(selected_);
    }
    y += rowH + gap;

    const bool tree = def && def->kind == AssetKind::Tree;
    bool moved = false;
    moved |= numberField("X", e->position.x, x, y, w, rowH);
    y += rowH + gap;
    moved |= numberField("Z", e->position.z, x, y, w, rowH);
    y += rowH + gap;
    moved |= numberField(tr("Height"), e->position.y, x, y, w, rowH);
    y += rowH + gap;
    // On the ground: height above the terrain, follows when shaping; off: fixed height, free in the air. Applies to
    // everything below the object in the tree as well (a group passes it on, like position, rotation and size)
    if (ui_.checkbox(tr("On the ground"), e->grounded, x, y, w, rowH, e->grounded ? tr("follows the terrain") : tr("fixed height"))) {
        const bool grounded = !e->grounded;
        int count = scene_->setGrounded(*e, grounded, world_->terrain());
        for (uint32_t id : alsoSelected_) // the other selected objects take it over
            if (SceneEntity* other = scene_->find(id)) count += scene_->setGrounded(*other, grounded, world_->terrain());
        if (!alsoSelected_.empty()) {
            say(grounded ? trf("{} objects now follow the terrain", count) : trf("{} objects now keep a fixed height", count));
        } else if (count > 1)
            say(e->grounded ? trf("{} and the {} objects in it now follow the terrain", e->name, count - 1)
                            : trf("{} and the {} objects in it now keep a fixed height", e->name, count - 1));
        moved = true;
    }
    y += rowH + gap;
    float yaw = std::fmod(std::fmod(e->yaw, 360.0f) + 360.0f, 360.0f);
    if (ui_.slider(tr("Rotation"), yaw, 0.0f, 360.0f, std::format("{:.0f}°", yaw), x, y, w, 40 * S, 5.0f)) {
        e->yaw = yaw;
        moved = true;
    }
    y += 40 * S + gap;
    // Size: number field without an upper limit, below it a slider for the usual range up to 3 (stands at the end for
    // larger values and only changes them when dragged)
    if (!enemy) { // the size of an enemy is determined by its template
        if (numberField(tr("Size"), e->scale, x, y, w, rowH)) {
            e->scale = std::max(e->scale, kMinScale);
            moved = true;
        }
        y += rowH + 2 * S;
        if (ui_.slider("", e->scale, 0.1f, 3.0f, "", x, y, w, 20 * S, 0.05f)) moved = true;
        y += 20 * S + gap;
    }
    const bool shape = def && def->kind == AssetKind::Shape;
    const ShapeKind shapeKind = shape ? (ShapeKind)def->sub : ShapeKind::Box;
    if (e->hasSize()) {
        // Box of the volume or shape: width (x), height, depth (z) in m – it stands on its foot point, "Size" scales all
        // three. A sphere has one diameter
        static const char* kAxes[3] = {trKey("Width"), trKey("Height##box"), trKey("Depth")};
        float* values[3] = {&e->size.x, &e->size.y, &e->size.z};
        for (int i = 0; i < (shapeKind == ShapeKind::Sphere ? 1 : 3); ++i) {
            if (numberField(shapeKind == ShapeKind::Sphere ? tr("Diameter") : tr(kAxes[i]), *values[i], x, y, w, rowH)) {
                *values[i] = std::clamp(*values[i], 0.1f, 4000.0f);
                if (shapeKind == ShapeKind::Sphere) e->size = {e->size.x, e->size.x, e->size.x};
                moved = true;
            }
            y += rowH + gap;
        }
        if (!shape) {
            y += wrappedText(overlay_, x, y, w,
                             tr("Invisible in the game. The logic asks about it by the name above: events \"Player "
                                "enters a volume\" and \"Player leaves a volume\", value \"Player is in the volume\"."),
                             th().textDim, S * 0.9f) + gap;
            drawRuneUses("volume", e->name, {}, x, y, w); // where the logic uses it: a click opens the rune there
            if (workspace_ != Workspace::Scene) return;
        }
    }
    if (shape || (def && def->kind == AssetKind::Block)) {
        // Collision: players stand on it and cannot walk through it – off, it is only to look at
        if (ui_.checkbox(tr("Collision"), e->solid, x, y, w, rowH, e->solid ? tr("solid") : tr("walk through"))) {
            e->solid = !e->solid;
            for (uint32_t id : alsoSelected_)
                if (SceneEntity* other = scene_->find(id)) other->solid = e->solid;
            moved = true;
        }
        y += rowH + gap;
    }
    if (def && (shape || def->kind == AssetKind::Volume || def->kind == AssetKind::Block || def->kind == AssetKind::Group || def->kind == AssetKind::Model ||
                def->kind == AssetKind::Light || def->kind == AssetKind::Banner)) {
        // Live object: the logic of the match can move, turn and hide it (with everything below it in the tree); with
        // a rune of its own it does so by itself (a door, a lift, a trap)
        y += gap;
        overlay_.text(x, y, tr("Logic"), th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
        const bool live = e->live || !e->rune.empty();
        if (ui_.checkbox(tr("Live object"), live, x, y, w, rowH, live ? tr("the logic moves it") : tr("stands still"))) {
            e->live = !live;
            if (!e->live) e->rune.clear(), e->usable = false;
            moved = true;
        }
        y += rowH + gap;
        if (live) {
            if (ui_.checkbox(tr("Can be used (E)"), e->usable, x, y, w, rowH)) {
                e->usable = !e->usable;
                moved = true;
            }
            y += rowH + gap;
            const std::string before = e->rune;
            runeChoice(tr("Rune"), e->rune, RuneKind::Logic, tr("(none)").c_str(), x, y, w);
            if (e->rune != before) moved = true;
            y += wrappedText(overlay_, x, y, w,
                             tr("The logic names it by the name above (\"Move object\", \"Player uses an object\"). Its "
                                "own rune runs once per object, with its own variables; an empty object pin there means "
                                "this object."),
                             th().textDim, S * 0.9f) + gap;
            drawRuneUses("object", e->name, e->rune, x, y, w);
            if (workspace_ != Workspace::Scene) return;
        }
    }
    if (shape) {
        static const char* kLooks[(int)ShapeLook::Count] = {trKey("Stone"), trKey("Wood"), trKey("Grass"), trKey("Sand")};
        const int look = std::clamp((int)e->look, 0, (int)ShapeLook::Count - 1);
        if (const int lookStep = ui_.choice(tr("Look"), tr(kLooks[look]), x, y, w, rowH, look, (int)ShapeLook::Count)) {
            e->look = (uint8_t)std::clamp(look + lookStep, 0, (int)ShapeLook::Count - 1);
            moved = true;
        }
        y += rowH + gap;
        if (shapeKind == ShapeKind::Stairs) {
            float steps = (float)e->steps;
            const float rise = e->size.y * e->scale / (float)std::max(e->steps, 1);
            if (ui_.slider(tr("Steps"), steps, (float)kMinSteps, (float)kMaxSteps, trf("{} ({:.2f} m each)", e->steps, rise),
                           x, y, w, 40 * S, 1.0f)) {
                e->steps = std::clamp((int)std::lround(steps), kMinSteps, kMaxSteps);
                moved = true;
            }
            y += 40 * S + gap;
        }
        if (shapeKind == ShapeKind::Box || shapeKind == ShapeKind::Wedge) {
            // Height of the top face at the corners (share of the height): slants the top – a ramp, a wedge, a roof
            heading(tr("Top corners"));
            static const char* kCorners[4] = {trKey("Front left"), trKey("Front right"), trKey("Back right"),
                                              trKey("Back left")};
            for (int i = 0; i < 4; ++i) {
                float percent = e->corners[i] * 100.0f;
                if (ui_.slider(tr(kCorners[i]), percent, 0.0f, 100.0f, std::format("{:.0f} %", percent), x, y, w, 40 * S, 5.0f)) {
                    e->corners[i] = std::clamp(percent / 100.0f, 0.0f, 1.0f);
                    moved = true;
                }
                y += 40 * S + gap;
            }
            if (ui_.button(tr("Flat top"), x, y, w, rowH)) {
                std::fill(std::begin(e->corners), std::end(e->corners), 1.0f);
                moved = true;
            }
            y += rowH + gap;
        }
        y += wrappedText(overlay_, x, y, w,
                         tr("R (scale): drag the squares at its sides and corners. Ctrl at a golden corner raises or "
                            "lowers only that one. Front = the side the gizmo \"Rotate\" points to."),
                         th().textDim, S * 0.9f) + gap;
    }
    if (e->hasSize())
        y += wrappedText(overlay_, x, y, w,
                         tr("Click the selected object once more: that side or corner lights up and gets arrows to move "
                            "it. Esc: the whole object again."),
                         th().textDim, S * 0.9f) + gap;
    if (tree || (def && def->kind == AssetKind::Light)) {
        if (ui_.slider(tree ? tr("Growth") : tr("Flicker"), e->variant, 0.0f, 1.0f, std::format("{:.2f}", e->variant), x, y, w,
                       40 * S, 0.01f))
            moved = true;
        y += 40 * S + gap;
    }
    if (moved) {
        // While a slider is dragged, the trees stand at the new spot via TreeMotion (buildDragMotions); uploading anew
        // happens on release
        const bool trees = tree || (def && def->kind == AssetKind::Group) || !alsoSelected_.empty();
        if (trees && window_.input().isMouseDown()) {
            changed_ = true;
            treesPending_ = true;
        } else {
            markChanged(trees);
        }
    }
    // Position in the world (for orientation)
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    overlay_.text(x, y, trf("World: {:.1f}, {:.1f}, {:.1f}", p.position.x, p.position.y, p.position.z),
                  th().textDim, S);
    y += 24 * S;
    const float half = (w - gap) * 0.5f;
    if (ui_.button(tr("Duplicate"), x, y, half, rowH)) {
        duplicateSelection();
    } else if (ui_.button(tr("Look at it (F)"), x + half + gap, y, half, rowH)) {
        focusSelected();
    }
    if (enemy) {
        y += rowH + 2 * gap;
        const char* help[] = {trKey("Guard: stays at this spot and"), trKey("attacks whoever enters the red"),
                              trKey("circle; chases up to the outer one."), trKey("In the game: scene as the map of a"),
                              trKey("project (area Logic, F5).")};
        for (const char* text : help) {
            y += wrappedText(overlay_, x, y, w, tr(text), th().textDim, S * 0.9f) + 2 * S;
        }
    }
}

void Editor::drawAssets() {
    const float S = s(), x0 = viewLeft(), y0 = viewBottom(), w0 = viewRight() - viewLeft(), h0 = contentBottom() - y0;
    const float line = std::max(1.0f, std::round(S)), tabH = 26 * S;
    panelGround(x0, y0, w0, h0);
    // Title strip with the categories as tabs
    overlay_.rect(x0, y0, w0, tabH + line, th().header);
    overlay_.rect(x0, y0, w0, line, th().border);
    overlay_.rect(x0, y0 + tabH, w0, line, th().border);
    // Tabs per category (order as in the catalog)
    std::vector<std::string> categories;
    for (const AssetDef& a : assetCatalog())
        if (std::find(categories.begin(), categories.end(), a.category) == categories.end())
            categories.push_back(a.category);
    categories.push_back("Runes"); // graphs of the project in folders (EditorRunes.cpp), not objects of the scene
    float x = x0 + kPad * S;
    float allTabs = 0;
    for (const std::string& c : categories) allTabs += Overlay::textWidth(tr(c), S, FontStyle::Bold) + 24 * S;
    if (x + allTabs > x0 + w0) {
        // Not all tabs fit (narrow scene, large interface): one choice row with arrows instead, so every category stays
        // reachable
        const auto at = std::ranges::find(categories, assetCategory_);
        const int index = at == categories.end() ? 0 : (int)(at - categories.begin());
        const float rowW = std::min(w0 - 2 * kPad * S, 360 * S);
        if (const int step = ui_.choice(tr("Category"), tr(categories[(size_t)index]), x, y0 + line + 1 * S, rowW,
                                        tabH - line - 2 * S, index, (int)categories.size())) {
            assetCategory_ = categories[(size_t)std::clamp(index + step, 0, (int)categories.size() - 1)];
            assetScroll_ = 0;
        }
    } else {
        for (const std::string& c : categories) { // c: English key of the catalog
            const float tw = Overlay::textWidth(tr(c), S, FontStyle::Bold) + 20 * S;
            if (ui_.tab(tr(c), x, y0 + line, tw, tabH - line, c == assetCategory_)) {
                assetCategory_ = c;
                assetScroll_ = 0;
            }
            x += tw + 4 * S;
        }
    }
    if (assetCategory_ == "Runes") {
        drawRuneBrowser(x0, y0 + tabH + line, w0, y0 + h0);
        return;
    }
    // Cards of the assets in rows (a taller panel shows more of them); the mouse wheel over the cards scrolls
    const float gridTop = y0 + tabH + 8 * S, gridBottom = y0 + h0 - 6 * S, gap = 6 * S;
    const float cardH = std::min(gridBottom - gridTop, 128 * S), cardW = std::max(104 * S, cardH - 18 * S);
    const int perRow = std::max(1, (int)((w0 - 2 * kPad * S + gap) / (cardW + gap)));
    // Cards of the category: one per asset; for "Gegner" one per enemy template of the project
    struct Card {
        const AssetDef*      def;
        const AssetTemplate* tmpl; // enemy: its template
    };
    std::vector<Card> cards;
    for (const AssetDef& a : assetCatalog()) {
        if (assetCategory_ != a.category) continue;
        if (a.kind != AssetKind::Enemy) {
            cards.push_back({&a, nullptr});
            continue;
        }
        for (const AssetTemplate& t : project_.templates)
            if (t.base == "enemy") cards.push_back({&a, &t});
    }
    const int count = (int)cards.size();
    const int rows = (count + perRow - 1) / perRow;
    const Input& in = window_.input();
    const bool overGrid = !dividerBusy() && in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= gridTop && in.mouseY() < gridBottom;
    if (overGrid && in.wheel() != 0) assetScroll_ -= in.wheel() * (cardH + gap);
    assetScroll_ = std::clamp(assetScroll_, 0.0f, std::max(0.0f, (float)rows * (cardH + gap) - gap - (gridBottom - gridTop)));
    int slot = 0;
    for (const Card& card : cards) {
        const AssetDef& a = *card.def;
        const int col = slot % perRow, row = slot / perRow;
        ++slot;
        x = x0 + kPad * S + (float)col * (cardW + gap);
        const float cardY = gridTop + (float)row * (cardH + gap) - assetScroll_;
        if (cardY < gridTop - 1 || cardY + cardH > gridBottom + 1) continue; // only whole cards
        const bool armed = placing_ == a.key && (!card.tmpl || placingTemplate_ == card.tmpl->name);
        if (ui_.card(x, cardY, cardW, cardH, armed)) {
            // A template: a double click opens it in its tab (the first click armed it, the second takes that back)
            const std::string key = card.tmpl ? "template:" + card.tmpl->name : std::string();
            if (card.tmpl && runeClicked_ == key && time_ - runeClickAt_ < 0.45) {
                placing_.clear();
                runeClicked_.clear();
                openTab(Workspace::Templates, card.tmpl->name);
                return;
            }
            runeClicked_ = key;
            runeClickAt_ = time_;
            placing_ = armed ? std::string() : std::string(a.key);
            placingTemplate_ = card.tmpl ? card.tmpl->name : std::string();
            tool_ = Tool::Select;
        }
        const size_t index = (size_t)(&a - assetCatalog().data());
        if (card.tmpl) {
            // Enemy template: drawn icon in its colors (follows every change to the template right away), with a custom
            // model its file stands above it
            const MonsterDef look = Project::monsterDefsOf({card.tmpl, 1}).front();
            const float pic = std::min(cardW - 8 * S, cardH - 26 * S);
            drawTemplateIcon(x + (cardW - pic) * 0.5f, cardY + 4 * S, pic, look.style);
            if (!look.style.model.empty())
                overlay_.textCentered(x + cardW * 0.5f, cardY + 5 * S, look.style.model, th().textDim, S * 0.8f);
            overlay_.textCentered(x + cardW * 0.5f, cardY + cardH - 20 * S, card.tmpl->name,
                                  th().text, S, true, FontStyle::Bold);
        } else if (index < hasThumb_.size() && hasThumb_[index]) {
            // Thumbnail at the top, name below it
            const float pic = std::min(cardW - 8 * S, cardH - 26 * S);
            const int perRow = (int)HudRenderer::kImageAtlasSize / kThumbSize;
            const float atlas = (float)HudRenderer::kImageAtlasSize, cell = (float)kThumbSize / atlas;
            const float u = (float)((int)index % perRow) * cell, v = (float)((int)index / perRow) * cell;
            overlay_.image(x + (cardW - pic) * 0.5f, cardY + 4 * S, pic, pic, u, v, u + cell, v + cell,
                           armed ? 0xFFFFFFFF : 0xE6E6E6FF);
            overlay_.textCentered(x + cardW * 0.5f, cardY + cardH - 20 * S, tr(a.name),
                                  th().text, S, true, FontStyle::Bold);
        } else {
            overlay_.textCentered(x + cardW * 0.5f, cardY + cardH * 0.5f - Overlay::lineHeight(S) * 0.5f, tr(a.name),
                                  th().text, S, true, FontStyle::Bold);
        }
        if (armed) overlay_.outline(x, cardY, cardW, cardH, std::max(2.0f, 2 * S), th().accent);
    }
}

// Icon of an enemy template made of rectangles: torso, head, arms and legs in the body color, growth on head and
// shoulders, two eyes, antlers by their size. Width and size of the template shape it too. A custom model (file) cannot
// be shown this way – then a gray block
void Editor::drawTemplateIcon(float x, float y, float size, const MonsterStyle& style) {
    auto rgba = [](uint32_t rgb) { return (rgb << 8) | 0xFFu; };
    const bool file = !style.model.empty();
    const uint32_t body = rgba(file ? 0x5A5A60 : style.body), growth = rgba(file ? 0x6E6E76 : style.growth),
                   eyes = rgba(file ? 0xC9C2B0 : style.eyes);
    const float k = size * (0.70f + 0.15f * std::clamp(style.scale, 0.4f, 2.0f)); // height of the figure
    const float wide = file ? 1.2f : std::clamp(style.width, 0.6f, 1.8f);
    const float cx = x + size * 0.5f, foot = y + size * 0.97f;
    auto box = [&](float left, float top, float w, float h, uint32_t color) { // dimensions in shares of the figure height
        overlay_.rect(cx + left * k, foot - top * k, w * k, h * k, color);
    };
    const float torso = 0.34f * wide, head = 0.24f;
    box(-0.15f * wide, 0.16f, 0.11f * wide, 0.16f, body);          // legs
    box(0.04f * wide, 0.16f, 0.11f * wide, 0.16f, body);
    box(-torso * 0.5f, 0.58f, torso, 0.44f, body);                 // torso
    box(-torso * 0.5f - 0.09f, 0.56f, 0.08f, 0.36f, body);         // arms
    box(torso * 0.5f + 0.01f, 0.56f, 0.08f, 0.36f, body);
    box(-head * 0.5f, 0.80f, head, 0.22f, body);                   // head
    box(-torso * 0.5f - 0.10f, 0.62f, torso + 0.20f, 0.07f, growth); // growth: shoulders, crown
    box(-head * 0.5f - 0.02f, 0.84f, head + 0.04f, 0.06f, growth);
    box(-0.075f, 0.72f, 0.045f, 0.045f, eyes);
    box(0.03f, 0.72f, 0.045f, 0.045f, eyes);
    if (!file && style.antlers > 0.05f) {
        const float reach = 0.10f * std::clamp(style.antlers, 0.0f, 2.0f);
        box(-head * 0.5f - 0.01f, 0.84f + reach, 0.03f, reach, body);
        box(head * 0.5f - 0.02f, 0.84f + reach, 0.03f, reach, body);
        box(-head * 0.5f - 0.01f - reach * 0.6f, 0.84f + reach, reach * 0.6f, 0.03f, body);
        box(head * 0.5f + 0.01f, 0.84f + reach, reach * 0.6f, 0.03f, body);
    }
}

