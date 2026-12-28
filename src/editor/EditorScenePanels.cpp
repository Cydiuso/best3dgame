// Areas of the workspace Scene: strip of tools above the scene, scene tree, inspector, asset browser.
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <format>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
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
    const float S = s(), W = (float)window_->clientWidth();
    if (!thumbnails() && (screenPageOpen_ || (!scene_ && screenProject() && !scenesOpen_))) {
        drawScreenPage(0, contentTop(), W, contentBottom());
        return;
    }
    if (!scene_ || scenesOpen_ || thumbnails()) {
        drawScenesPage(0, contentTop(), W, contentBottom());
        return;
    }
    updateTreeFlags(); // what the list of the objects hides or locks
    reloadProjectModels(); // (only if the objects name other model files than the ones loaded)
    // The edges first: a click on one belongs to it, not to the scene or a row next to it
    const float unitsW = W / S, unitsH = (contentBottom() - contentTop()) / S;
    divider(SceneLeft, true, viewLeft(), contentTop(), contentBottom(), 1, kMinSideW, unitsW - kMinView - size_[SceneRight]);
    divider(SceneRight, true, viewRight(), contentTop(), contentBottom(), -1, kMinSideW, unitsW - kMinView - size_[SceneLeft]);
    divider(SceneBottom, false, viewBottom(), viewLeft(), viewRight(), -1, kMinBottomH, unitsH - kViewBarH - kMinView * 0.5f);
    // While the game plays in the area of the scene (EditorPlay.cpp) the panels around it stay, the scene does not
    // react: the renderer holds the world of the game
    if (!game_) {
        updateCamera(dt);
        updateViewport(dt);
        if (flatScene()) { // a map in 2D: its picture instead of the scene in 3D (EditorFlat.cpp)
            drawFlatScene();
        } else {
            buildSceneMeshes();
            if (treesPending_ && !window_->input().isMouseDown()) {
                treesPending_ = false;
                uploadTrees();
            }
            buildDragMotions();
            drawGizmo(); // before the areas: they cover what sticks out of the scene
        }
    }
    drawViewBar();
    drawSceneTree();
    drawInspector();
    drawAssets();

    if (!placing_.empty()) hint_ = tr("Click into the scene to place it  ·  Shift: several in a row  ·  Esc: cancel");
    else if (tool_ == Tool::Sculpt && flatScene())
        hint_ = tr("Paint the ground with the left button  ·  Shift: erase  ·  right button: move the view  ·  Esc: back to selecting");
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
    else if (flatScene())
        hint_ = tr("Right button: move the view  ·  wheel: zoom  ·  click: select (Shift: several), drag: move  ·  Del: "
                   "delete  ·  Ctrl+D: duplicate  ·  F: look at it");
    else
        hint_ = tr("Right button + WASD/Q/E: fly  ·  click: select (Shift: several)  ·  W/E/R: move, rotate, scale "
                   "(Shift snaps)  ·  Del: delete  ·  Ctrl+D: duplicate  ·  F: look at it");
    if (!panelHint_.empty() && placing_.empty()) hint_ = panelHint_; // the area under the mouse knows better
    if (game_)
        hint_ = window_->input().isMouseCaptured() ? tr("Playing  ·  Esc: the mouse is free for the editor  ·  Shift+F5: stop")
                                           : tr("Playing  ·  click into the game: play on  ·  Esc again: its menu  ·  Shift+F5: stop");
    if (!volumePick_.rune.empty()) hint_ = tr("Pick a volume: click it in the scene  ·  Esc: cancel");
    figures_ = sceneIsMap() ? tr("Map of the project") : sceneIsPlan() ? tr("A template of the project names it - plays with the project")
                                                      : tr("Not the map of the project - plays alone");
    figuresColor_ = sceneIsMap() || sceneIsPlan() ? th().ok : th().textDim;
}

// Strip above the scene: which scene this is (a click leads to the list of the scenes), whether it is the map of the
// project, and the tools. What does not fit into a narrow scene is left out from the right. (The time of day is a
// setting of the scene: it stands in the inspector, not here.)
void Editor::drawViewBar() {
    const float S = s(), x0 = viewLeft(), x1 = viewRight(), y0 = contentTop(), H = viewTop() - y0;
    const float line = std::max(1.0f, std::round(S));
    overlay_->rect(x0, y0, x1 - x0, H, th().header);
    overlay_->rect(x0, y0 + H - line, x1 - x0, line, th().border);
    const float y = y0 + kBarGap * S, h = H - 2 * kBarGap * S - line, limit = x1 - 4 * S;
    float x = x0 + 4 * S;
    auto width = [&](std::string_view label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 2 * kButtonPad * S; };

    // Scene: its name, an arrow shows that there is more behind it (the list of the scenes)
    float sceneW = 0;
    if (dropButton(trf("Scene: {}", scene_->name + (changed_ ? " *" : "")), x, y, limit - x, h, sceneW)) closeScene();
    x += sceneW + 4 * S;
    if (!sceneIsMap()) {
        const std::string label = tr("Use as map");
        if (x + width(label) <= limit && ui_->button(label, x, y, width(label), h)) {
            project_.map = scene_->name;
            projectDirty_ = true;
            say(trf("{} is now the map of the project {} - save with Ctrl+S", scene_->name, project_.name));
        }
        x += width(label) + 4 * S;
    }
    x += 3 * S;
    overlay_->rect(x, y0 + 6 * S, line, H - 12 * S - line, th().ui.fieldBorder);
    x += 7 * S;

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
    // A map in 2D has none of them: its objects are dragged in its view, blocks snap into their cells by themselves
    // (EditorFlat.cpp) - the strip only names the scene
    if (flatScene()) {
        const std::string& paint = tr("Paint ground"); // (the ground of pixels: EditorFlat.cpp)
        if (const float bw = width(paint); x + bw <= limit) {
            if (ui_->button(paint, x, y, bw, h)) {
                tool_ = tool_ == Tool::Sculpt ? Tool::Select : Tool::Sculpt;
                placing_.clear();
            }
            if (tool_ == Tool::Sculpt) overlay_->rect(x, y + h - std::max(2.0f, 2 * S), bw, std::max(2.0f, 2 * S), th().accent);
            x += bw + 6 * S;
        }
        const std::string label = tr("Map in 2D");
        if (x + Overlay::textWidth(label, S) <= limit)
            overlay_->text(x + kButtonPad * S, y + (h - Overlay::lineHeight(S)) * 0.5f, label, th().textDim, S);
        return;
    }
    float fullW = 0;
    for (const ToolButton& b : kTools) fullW += width(tr(b.full)) + 3 * S;
    const bool brief = x + fullW > limit;
    for (const ToolButton& b : kTools) {
        if (b.sculpt && (!scene_->grid || scene_->noGround)) continue; // a landscape from a seed (and no ground) cannot be shaped
        const std::string& label = tr(brief ? b.brief : b.full);
        const float bw = width(label);
        if (x + bw > limit) break;
        const bool active = b.sculpt ? tool_ == Tool::Sculpt : tool_ == Tool::Select && gizmoMode_ == b.mode;
        if (ui_->button(label, x, y, bw, h)) {
            tool_ = b.sculpt ? Tool::Sculpt : Tool::Select;
            if (b.sculpt) placing_.clear();
            else gizmoMode_ = b.mode;
        }
        if (active) overlay_->rect(x, y + h - std::max(2.0f, 2 * S), bw, std::max(2.0f, 2 * S), th().accent);
        x += bw + 3 * S;
    }

    // At the right end: snapping – on or off, and its steps (metres along the ground, degrees of a rotation). Left
    // out where the strip is too narrow
    static constexpr float kMoveSteps[] = {0.25f, 0.5f, 1, 2, 5, 10}, kTurnSteps[] = {5, 15, 30, 45, 90};
    const std::string snapLabel = tr("Snap"), moveLabel = formatNumber(snapMove_) + " m", turnLabel = formatNumber(snapTurn_) + "\u00b0";
    const float dropW = width(moveLabel) + width(turnLabel) + 2 * iconSize(); // (two buttons with an arrow each)
    float rx = limit - (width(snapLabel) + dropW + 8 * S);
    const float dropMax = 160 * S; // (their room is reserved above: the labels are not shortened)
    if (rx < x + 8 * S) return;
    const Input& in = window_->input();
    const bool   overSnap = !dividerBusy() && in.mouseX() >= rx && in.mouseX() < limit && in.mouseY() >= y && in.mouseY() < y + h;
    if (ui_->button(snapLabel, rx, y, width(snapLabel), h)) {
        snapOn_ = !snapOn_;
        saveSettings();
    }
    if (snapOn_) overlay_->rect(rx, y + h - std::max(2.0f, 2 * S), width(snapLabel), std::max(2.0f, 2 * S), th().accent);
    rx += width(snapLabel) + 3 * S;
    float used = 0;
    if (dropButton(moveLabel, rx, y, dropMax, h, used)) {
        std::vector<PopupItem> steps;
        steps.push_back({.label = tr("Step along the ground")});
        for (const float step : kMoveSteps)
            steps.push_back({.label = formatNumber(step) + " m", .run = [this, step] {
                                 snapMove_ = step;
                                 saveSettings();
                             }});
        openPopup(std::move(steps));
    }
    rx += used + 3 * S;
    if (dropButton(turnLabel, rx, y, dropMax, h, used)) {
        std::vector<PopupItem> steps;
        steps.push_back({.label = tr("Step of a rotation")});
        for (const float step : kTurnSteps)
            steps.push_back({.label = formatNumber(step) + "\u00b0", .run = [this, step] {
                                 snapTurn_ = step;
                                 saveSettings();
                             }});
        openPopup(std::move(steps));
    }
    if (overSnap)
        panelHint_ = snapOn_ ? tr("Snapping is on: dragging and placing snap to these steps  ·  Shift while dragging: freely")
                             : tr("Snapping is off: Shift while dragging snaps to these steps  ·  click Snap to turn it on");
}

bool Editor::colorField(std::string_view label, uint32_t& rgb, float x, float y, float w, float h, float labelWidth) {
    const std::string key = editKey(label, "color " + std::to_string(selected_));
    bool editing = editLabel_ == key;
    if (editing && editSeen_ + 1 < frameNo_) editLabel_.clear(), editing = false; // not shown meanwhile: typed text is gone
    if (editing) editSeen_ = frameNo_;
    std::string text = editing ? editText_ : colorText(rgb);
    const std::string shown = text;
    const float swatch = h;
    const bool enter = ui_->textField(label, text, 7, x, y, w - swatch - 6 * s(), h, labelWidth * s());
    if (text != shown) {
        editLabel_ = key;
        editText_ = text;
        editSeen_ = frameNo_;
    }
    overlay_->rect(x + w - swatch, y, swatch, h, th().border);
    overlay_->rect(x + w - swatch + s(), y + s(), swatch - 2 * s(), h - 2 * s(), (rgb << 8) | 0xFF);
    if (editLabel_ == key && (enter || (!ui_->typing() && editing))) {
        double parsed = 0;
        const std::string typed = editText_.starts_with('#') ? editText_ : "#" + editText_;
        editLabel_.clear();
        if (parseNumberText(typed, parsed) && parsed >= 0 && parsed <= 16777215.0 && (uint32_t)parsed != rgb) {
            rgb = (uint32_t)parsed;
            return true;
        }
    }
    return false;
}

std::string Editor::editKey(std::string_view label, std::string_view owner) const {
    return std::string(label) + "\x01" + std::string(owner);
}

bool Editor::numberField(std::string_view label, float& value, float x, float y, float w, float h, float labelWidth,
                         std::string_view owner) {
    // Number as a text field: typing goes into editText_, taken over with Enter or when leaving the field
    const std::string key = editKey(label, owner.empty() ? std::to_string(selected_) : std::string(owner));
    bool editing = editLabel_ == key;
    if (editing && editSeen_ + 1 < frameNo_) editLabel_.clear(), editing = false; // not shown meanwhile: typed text is gone
    if (editing) editSeen_ = frameNo_;
    std::string text = editing ? editText_ : formatNumber(value);
    const std::string shown = text;
    const bool enter = ui_->textField(label, text, 16, x, y, w, h, labelWidth * s());
    if (text != shown) {
        editLabel_ = key;
        editText_ = text;
        editSeen_ = frameNo_;
    }
    // Dragging left or right on the label changes the value, as in other editors: the farther, the more – faster for
    // large values, Shift ten times as fast, Ctrl ten times as fine
    const Input& in = window_->input();
    const bool overLabel = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + labelWidth * s() && in.mouseY() >= y &&
                           in.mouseY() < y + h;
    if (overLabel && in.wasMouseClicked() && scrubKey_.empty()) {
        scrubKey_ = key;
        scrubX_ = in.mouseX();
        scrubStart_ = value;
        scrubMoved_ = false;
        editLabel_.clear();
        ui_->focus(-1); // (the click must not put the keyboard into the field)
    }
    if (overLabel || scrubKey_ == key) scrubCursor_ = true;
    if (scrubKey_ == key) {
        if (!in.isMouseDown()) {
            scrubKey_.clear();
        } else if (const float dx = (in.mouseX() - scrubX_) / s(); scrubMoved_ || std::abs(dx) > 3) {
            scrubMoved_ = true;
            const float perUnit = 0.05f * std::max(1.0f, std::sqrt(std::abs(scrubStart_))) *
                                  (in.isKeyHeld(VK_SHIFT) ? 10.0f : in.isKeyHeld(VK_CONTROL) ? 0.1f : 1.0f);
            const float dragged = std::round((scrubStart_ + dx * perUnit) * 100.0f) / 100.0f;
            if (dragged != value) {
                value = dragged;
                return true;
            }
        }
        return false;
    }
    if (editLabel_ == key && (enter || (!ui_->typing() && editing))) {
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

int Editor::typedChoice(std::string_view label, std::string_view shown, float number, float x, float y, float w,
                        float h, int position, int count, float& typed, bool& wasTyped) {
    wasTyped = false;
    const std::string key = editKey(label, std::to_string(selected_)) + "#typed";
    if (editLabel_ == key && editSeen_ + 1 < frameNo_) editLabel_.clear(); // not shown meanwhile: typing is over
    if (editLabel_ == key) {
        editSeen_ = frameNo_;
        // The first frame puts the keyboard into the field with all selected (typing replaces it); from the second
        // on, leaving the field (a click elsewhere, Tab, Esc) takes what is there like Enter
        const bool first = frameNo_ <= typedSince_ + 1;
        if (first) ui_->focusNextText(true);
        const bool enter = ui_->textField(label, editText_, 16, x, y, w, h);
        if (enter || (!first && !ui_->typing())) {
            std::string normalized = editText_; // (a comma like a dot, spaces around it do not count)
            std::replace(normalized.begin(), normalized.end(), ',', '.');
            std::erase(normalized, ' ');
            float parsed = 0;
            const auto [end, ec] = std::from_chars(normalized.data(), normalized.data() + normalized.size(), parsed);
            (void)end;
            if (ec == std::errc{} && std::isfinite(parsed)) {
                typed = parsed;
                wasTyped = true;
            }
            editLabel_.clear();
        }
        return 0;
    }
    const int step = ui_->choice(label, shown, x, y, w, h, position, count);
    // A click on the value (between the two arrow buttons, which keep stepping) begins typing
    const Ui::WidgetInfo* row = ui_->lastDrawn();
    const Input& in = window_->input();
    const float half = ui_->choiceArrowWidth() * 0.5f;
    if (row && row->backX >= 0 && in.wasMouseClicked() && !dividerBusy() && in.mouseY() >= y && in.mouseY() < y + h &&
        in.mouseX() > row->backX + half && in.mouseX() < row->nextX - half) {
        editLabel_ = key;
        editText_ = formatNumber(number);
        editSeen_ = typedSince_ = frameNo_;
    }
    return step;
}

// Three numbers in one row, each with a letter in front of its field (dragging on the letter changes the value).
// Returns the index of the field that changed, -1 if none
int Editor::vectorRow(const char* const labels[], float* const values[], float x, float y, float w, float h, int count) {
    const float gap = 6 * s(), fieldW = (w - (float)(count - 1) * gap) / (float)count;
    int changed = -1;
    for (int i = 0; i < count; ++i)
        if (numberField(labels[i], *values[i], x + (float)i * (fieldW + gap), y, fieldW, h, 17)) changed = i;
    return changed;
}

bool Editor::nameField(std::string_view label, const std::string& current, std::string& typed, float x, float y, float w,
                       float h, float labelWidth, size_t maxBytes) {
    const std::string key = editKey(label, current);
    bool editing = editLabel_ == key;
    if (editing && editSeen_ + 1 < frameNo_) editLabel_.clear(), editing = false;
    if (editing) editSeen_ = frameNo_;
    std::string text = editing ? editText_ : current;
    const std::string shown = text;
    const bool enter = ui_->textField(label, text, maxBytes, x, y, w, h, labelWidth);
    if (text != shown) {
        editLabel_ = key;
        editText_ = text;
        editSeen_ = frameNo_;
    }
    if (editLabel_ == key && (enter || (!ui_->typing() && editing))) {
        editLabel_.clear();
        typed = editText_;
        return typed != current;
    }
    return false;
}

void Editor::drawInspector() {
    const float S = s(), x0 = viewRight(), y0 = contentTop(), w0 = (float)window_->clientWidth() - x0, h0 = contentBottom() - y0;
    const float line = std::max(1.0f, std::round(S));
    panelGround(x0, y0, w0, h0);
    overlay_->rect(x0, y0, line, h0, th().border);
    const float x = x0 + line + kPad * S, rowH = kRowH * S, gap = 6 * S;
    float y = panelHeader(x0 + line, y0, w0 - line, tr("Inspector")) + 8 * S;
    // Longer than the area (e.g. a shape with all its values): it scrolls. The title strip is drawn once
    // more at the end, above what has scrolled under it; the status bar covers the bottom
    const float top = y;
    const float listTop = y0 + std::round(kHeaderH * S);
    const float bar = scrollArea(inspectorScroll_, inspectorHeight_ + (top - listTop) + 8 * S, x0 + line, listTop, w0 - line, y0 + h0 - listTop);
    const float w = w0 - line - 2 * kPad * S - (bar > 0 ? bar - 4 * S : 0); // (the bar takes part of the padding)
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
        overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
    };

    if (tool_ == Tool::Sculpt && flatScene()) {
        flatGroundRows(x, y, w);
        return;
    }
    if (tool_ == Tool::Sculpt) {
        heading(tr("Shape terrain"));
        static const char* kBrushNames[] = {trKey("Raise"), trKey("Lower"), trKey("Smooth"), trKey("Flatten")};
        const int step = ui_->choice(tr("Brush"), tr(kBrushNames[(int)brush_]), x, y, w, rowH, (int)brush_, 4);
        if (step != 0) brush_ = (Brush)std::clamp((int)brush_ + step, 0, 3);
        y += rowH + gap;
        ui_->slider(tr("Radius"), brushRadius_, 2.0f, 60.0f, std::format("{:.0f} m", brushRadius_), x, y, w, 40 * S, 1.0f);
        y += 40 * S + gap;
        ui_->slider(tr("Strength"), brushStrength_, 0.5f, 20.0f, std::format("{:.1f}", brushStrength_), x, y, w, 40 * S, 0.5f);
        y += 40 * S + gap;
        overlay_->text(x, y, tr("Paint with the left button. Flatten:"), th().textDim, S);
        overlay_->text(x, y + 18 * S, tr("to the height at the click. Esc: back."), th().textDim, S);
        return;
    }

    SceneEntity* e = scene_->find(selected_);
    if (!e && !cardChosen_.empty() && drawAssetInspector(x, y, w)) return; // a card of the asset browser is chosen
    if (!e) {
        // Nothing selected: what belongs to the scene as a whole
        heading(tr("Scene"));
        overlay_->text(x, y, fitText(scene_->name, w, S), th().text, S);
        y += 20 * S;
        overlay_->text(x, y, fitText(scene_->terrainMode == Scene::TerrainMode::Custom ? tr("Custom map")
                                      : trf("Landscape \"{}\" from the seed {}", scene_->landscape, scene_->seed), w, S),
                      th().textDim, S);
        y += 24 * S;
        float hours = scene_->hours;
        if (ui_->slider(tr("Time of day"), hours, 0.0f, 24.0f, std::format("{:02d}:{:02d}", (int)hours, (int)(std::fmod(hours, 1.0f) * 60)),
                       x, y, w, 40 * S, 0.25f)) {
            scene_->hours = hours;
            changed_ = true;
        }
        y += 40 * S + gap;
        // A custom map in 3D may do without a ground: a level only of what is placed (Scene::noGround)
        if (scene_->terrainMode == Scene::TerrainMode::Custom && !flatScene()) {
            if (ui_->checkbox(tr("Ground##map"), !scene_->noGround, x, y, w, rowH)) {
                scene_->noGround = !scene_->noGround;
                if (tool_ == Tool::Sculpt) tool_ = Tool::Select; // (nothing to shape without a ground)
                loadSceneWorld(false); // (the world gets the heights or none)
                changed_ = true;
            }
            y += rowH + gap;
            if (scene_->noGround)
                y += wrappedText(*overlay_, x, y, w, tr("No ground: whoever falls below the map has fallen off and is "
                                                        "defeated. Things are placed on the plane at height 0."),
                                 th().textDim, S * 0.9f) + gap;
        }
        // A map in 2D: images of the project behind the level instead of the hills, far to near - the rows there are and
        // one empty to add another (choosing nothing removes a row)
        if (flatScene()) {
            std::vector<std::string>& layers = scene_->backdrops;
            for (size_t i = 0; i <= layers.size() && i < Scene::kMaxBackdrops; ++i) {
                std::string file = i < layers.size() ? layers[i] : std::string();
                const std::string label = layers.empty() ? std::string(tr("Backdrop")) : trf("Backdrop {}", i + 1);
                const std::string none(i == 0 ? tr("(hills)") : tr("(none)"));
                if (pickName(label, file, projectImages(), none.c_str(), x, y, w,
                             std::format("scene backdrop {}", i), "images " + project_.name)) {
                    if (i == layers.size()) layers.push_back(file);
                    else if (file.empty()) layers.erase(layers.begin() + (std::ptrdiff_t)i);
                    else layers[i] = file;
                    changed_ = true;
                    break;
                }
            }
            if (layers.size() > 1)
                y += wrappedText(*overlay_, x, y, w, tr("The first is the farthest: it moves slowest."), th().textDim,
                                 S * 0.9f) + gap;
            // Its air (FlatAir): the haze of the depth and how bright its light is - the engine's picture by default
            FlatAir& air = scene_->air;
            const FlatAir before = air;
            constexpr float kLabel = 120;
            auto number = [&](const std::string& label, float& value) {
                if (numberField(label, value, x, y, w, rowH, kLabel)) changed_ = true;
                y += rowH + gap;
            };
            auto color = [&](const std::string& label, uint32_t& value) {
                if (colorField(label, value, x, y, w, rowH, kLabel)) changed_ = true;
                y += rowH + gap;
            };
            number(tr("Haze"), air.haze);
            number(tr("Haze from (m)"), air.top);
            number(tr("Darkest at (m)"), air.bottom);
            color(tr("Haze tint"), air.tint);
            color(tr("Below the level"), air.voidColor);
            number(tr("Sky light"), air.sky);
            number(tr("Sunlight"), air.sun);
            air.clamp();
            if (!before.isDefault() || !air.isDefault()) {
                if (ui_->button(tr("Haze and light as built in"), x, y, w, rowH)) {
                    air = FlatAir{};
                    changed_ = true;
                }
                y += rowH + gap;
            }
        }
        // Rune of the scene: its logic runs next to the game mode when the scene is the map of a match
        {
            const std::vector<std::string> runes = project_.runesOfKind(RuneKind::Logic);
            std::string rune = scene_->rune;
            if (pickName(tr("Rune"), rune, runes, tr("(none)").c_str(), x, y, w, "scene rune", "runes " + project_.name,
                         runeIcon(RuneKind::Logic)))
                assignRune(rune);
            const bool known = scene_->rune.empty() || std::ranges::find(runes, scene_->rune) != runes.end();
            if (!scene_->rune.empty() && known && ui_->button(tr("Open the rune"), x, y, w, rowH)) openRune(scene_->rune);
            if (!scene_->rune.empty() && known) y += rowH + gap;
            if (!known) {
                overlay_->text(x, y, fitText(tr("Not a rune of this project"), w, S * 0.9f), th().error, S * 0.9f);
                y += 20 * S;
            }
        }
        // Character and camera of a match on this map (empty: those of the project)
        if (runeChoice(tr("Character"), scene_->character, RuneKind::Character, tr("of the project").c_str(), x, y, w))
            changed_ = true;
        if (runeChoice(tr("Camera"), scene_->camera, RuneKind::Camera, tr("of the project").c_str(), x, y, w))
            changed_ = true;
        y += 2 * gap;
        // The picture of the project in the project selection: this view (otherwise the editor takes it by itself
        // when saving and closing)
        if (ui_->button(tr("This view as the picture of the project"), x, y, w, rowH)) wishPicture(PictureWish::Own);
        y += rowH + gap;
        // What mouse and keys do stands on one page for the whole editor (EditorHelp.cpp)
        if (ui_->button(tr("Keys and mouse (F1)"), x, y, w, rowH)) helpOpen_ = true;
        y += rowH + gap;
        return;
    }
    const AssetDef* def = findAsset(e->asset);
    if (!alsoSelected_.empty()) {
        // Several selected: what applies to all of them, and one step that makes them one thing
        heading(trf("{} objects selected", alsoSelected_.size() + 1));
        y += wrappedText(*overlay_, x, y - 2 * S, w,
                         flatScene() ? tr("Dragging, Del and Ctrl+D apply to all of them; the values below belong to the one "
                                          "selected last.")
                                     : tr("The gizmo, Del, Ctrl+D and \"On the ground\" apply to all of them; the values below "
                                          "belong to the one selected last."),
                         th().textDim, S * 0.9f) + 4 * S;
        if (ui_->button(tr("Put into a new group"), x, y, w, rowH)) {
            groupSelection();
            return;
        }
        y += rowH + 2 * gap;
    }
    heading(def ? tr(def->name) : e->asset);
    std::string name = e->name;
    ui_->textField(tr("Name"), name, 60, x, y, w, rowH, 70 * S);
    if (name != e->name) {
        e->name = name;
        changed_ = true;
    }
    y += rowH + gap;
    if (def && def->kind == AssetKind::Spawn) { // a spawn point named like a faction is its camp (factionCatalogOf)
        std::vector<std::string> factions;
        for (const AssetTemplate& t : project_.templates)
            if (t.base == "faction") factions.push_back(t.name);
        if (!factions.empty()) {
            std::string camp; // the faction this point is the camp of (the name decides, without case)
            for (const std::string& f : factions)
                if (std::ranges::equal(f, e->name, [](char a, char b) { return std::tolower((unsigned char)a) ==
                                                                               std::tolower((unsigned char)b); }))
                    camp = f;
            if (pickName(tr("Camp of"), camp, factions, tr("(no side)").c_str(), x, y, w)) {
                e->name = camp.empty() ? std::string("Spawn point") : camp;
                changed_ = true;
            }
        }
    }
    bool moved = false;
    if (def && def->kind == AssetKind::ModelFile) { // which file of the project it shows
        const bool loaded = projectModelIndex(e->model) >= 0;
        overlay_->text(x, y, fitText(trf("Model file: {}", e->model), w, S), loaded ? th().textDim : th().error, S);
        y += 20 * S;
        if (!loaded) {
            y += wrappedText(*overlay_, x, y, w, tr("The file is missing in the folder \"models\" of the project, or cannot be read."),
                             th().error, S * 0.9f) + gap;
        }
    }
    if (const auto* grid = e->model.empty() ? nullptr : gridLayout(*e)) {
        auto cells = e->gridModel() ? e->grid.cells : grid->original.cells;
        const auto pitch = grid->original.pitch;
        // Floors as a count, width and length in m (whole cells of the pitch): stepped with the arrows or typed
        const auto axisRow = [&](size_t axis, const std::string& label) {
            const int lo = grid->minimum[axis], hi = grid->maximum[axis];
            const float meters = (float)cells[axis] * (axis == 1 ? 1.0f : pitch);
            const std::string value = axis == 1 ? std::to_string(cells[axis]) : formatNumber(meters) + " m";
            float typed = 0;
            bool wasTyped = false;
            cells[axis] += typedChoice(label, value, meters, x, y, w, rowH, cells[axis] - lo, hi - lo + 1, typed, wasTyped);
            if (wasTyped) // (metres to the nearest whole cell)
                cells[axis] = std::clamp((int)std::lround(axis == 1 ? typed : typed / pitch), lo, hi);
            y += rowH + gap;
        };
        axisRow(1, tr("Floors"));
        axisRow(0, tr("Width"));
        axisRow(2, tr("Length"));
        if (cells != (e->gridModel() ? e->grid.cells : grid->original.cells))
            moved |= resizeGridModel(*e, cells);
    }
    const std::string_view templateBase = def ? baseOf(def->kind) : std::string_view();
    const bool enemy = def && (def->kind == AssetKind::Enemy || def->kind == AssetKind::Structure); // (no size of its own)
    const bool marker = def && def->kind == AssetKind::Marker; // (its template is one of any type of the project that is placed)
    if (!templateBase.empty() || marker) { // template of the project: values and look come from there (area "Templates")
        std::vector<std::string> names;
        for (const AssetTemplate& t : project_.templates)
            if (marker ? t.type && t.type->placed : t.base == templateBase) names.push_back(t.name);
        const auto it = std::find(names.begin(), names.end(), e->templateName);
        const int at = it == names.end() ? -1 : (int)(it - names.begin());
        const std::string shown = at >= 0 ? e->templateName : e->templateName.empty() ? tr("(first)") : e->templateName + " ?";
        std::vector<DropItem> items;
        for (const std::string& n : names) items.push_back({.value = n, .icon = kindIcon(def->kind)});
        std::string chosen;
        if (dropRow("template", tr("Template"), shown, e->templateName, std::move(items), x, y, w, rowH, chosen,
                    at < 0 && !e->templateName.empty(), tr("The project has no template of this kind yet."),
                    "templates " + project_.name) &&
            chosen != e->templateName) {
            const std::string before = e->templateName;
            e->templateName = chosen;
            // (an enemy or a plant is named like its template as long as it is not named separately; a structure keeps its name –
            // the rules know it by that)
            if ((def->kind == AssetKind::Enemy || def->kind == AssetKind::Tree || marker) &&
                (e->name == before || e->name == shownName(before) || e->name == tr(def->name) || e->name == def->name))
                e->name = marker ? shownName(e->templateName) : e->templateName;
            markChanged(def->kind == AssetKind::Tree); // (another species: other models stand there)
        }
        y += rowH + gap;
        if (at < 0 && !e->templateName.empty()) {
            overlay_->text(x, y, tr("Missing in the project: the first applies."), th().error, S * 0.9f);
            y += 20 * S;
        }
    }

    // Parent: all that are not itself or one of its children
    // (in tree order everything below an object follows it directly with a larger depth)
    // In the list they stand as in the tree, indented by their depth, each with the icon of its kind
    std::vector<DropItem> parents{{.value = "0", .label = tr("(none)")}};
    std::vector<int> depths;
    const std::vector<uint32_t> order = scene_->treeOrder(&depths);
    for (size_t i = 0; i < order.size(); ++i) {
        if (order[i] != e->id) {
            const SceneEntity* candidate = scene_->find(order[i]);
            const AssetDef* kind = candidate ? findAsset(candidate->asset) : nullptr;
            parents.push_back({.value = std::to_string(order[i]),
                               .label = std::string((size_t)depths[i] * 3, ' ') + (candidate ? candidate->name : "?"),
                               .icon = kind ? kindIcon(kind->kind) : Icon::Count});
            continue;
        }
        const int own = depths[i];
        while (i + 1 < order.size() && depths[i + 1] > own) ++i;
    }
    const SceneEntity* parent = scene_->find(e->parent);
    std::string chosen;
    if (dropRow("parent", tr("Parent"), parent ? parent->name : tr("(none)"), std::to_string(e->parent), std::move(parents),
                x, y, w, rowH, chosen) &&
        chosen != std::to_string(e->parent)) {
        if (scene_->reparent(e->id, (uint32_t)std::stoul(chosen), world_->terrain())) markChanged(true);
        e = scene_->find(selected_);
    }
    y += rowH + gap;

    const bool tree = def && def->kind == AssetKind::Tree;
    {
        // Position in one row: x and z relative to the parent, y = the height (above the ground or fixed, see below);
        // a map in 2D has only its plane (x and the height)
        static const char* const kAxes[3] = {"X", "Y", "Z"};
        float* const values[3] = {&e->position.x, &e->position.y, &e->position.z};
        moved |= vectorRow(kAxes, values, x, y, w, rowH, flatScene() ? 2 : 3) >= 0;
        y += rowH + gap;
    }
    const bool shape = def && def->kind == AssetKind::Shape;
    if (flatScene()) { // (no ground to follow, no turn, no size in 2D: its picture and which way it looks instead)
        moved |= flatObjectRows(*e, def, x, y, w);
    } else {
        const ModelData* model = def && def->kind == AssetKind::ModelFile ? placedMesh(*e) : nullptr;
        if ((def && def->kind == AssetKind::Light && def->sub == 1) || (model && model->light.reach > 0 && !e->sky))
            moved |= lightRows(*e, x, y, w);
        if (def && def->kind == AssetKind::Fog) { // a box of mist: its colour and how thick it is towards the bottom
            moved |= colorField(tr("Fog color"), e->fogColor, x, y, w, rowH, 85);
            y += rowH + gap;
            if (ui_->slider(tr("Density##fog"), e->fogDensity, 0.0f, 20.0f, std::format("{:g}", e->fogDensity), x, y, w,
                            40 * S, 0.5f))
                moved = true;
            y += 40 * S + gap;
        }
        if (shape || (def && def->kind == AssetKind::ModelFile)) {
            bool& flag = shape ? e->collisionOnly : e->sky;
            if (ui_->checkbox(shape ? tr("Collision only") : tr("Sky model"), flag, x, y, w, rowH, flag ? tr("on") : tr("off"))) {
                flag = !flag;
                moved = true;
            }
            y += rowH + gap;
        }
        // On the ground: height above the terrain, follows when shaping; off: fixed height, free in the air. Applies to
        // everything below the object in the tree as well (a group passes it on, like position, rotation and size)
        if (ui_->checkbox(tr("On the ground"), e->grounded, x, y, w, rowH, e->grounded ? tr("follows the terrain") : tr("fixed height"))) {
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
        if (ui_->slider(tr("Rotation"), yaw, 0.0f, 360.0f, std::format("{:.0f}°", yaw), x, y, w, 40 * S, 5.0f)) {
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
            if (ui_->slider("", e->scale, 0.1f, 3.0f, "", x, y, w, 20 * S, 0.05f)) moved = true;
            y += 20 * S + gap;
        }
    } // (not a map in 2D)
    const ShapeKind shapeKind = shape ? (ShapeKind)def->sub : ShapeKind::Box;
    if (e->hasSize()) {
        // Box of the volume or shape: width (x), height, depth (z) in m – it stands on its foot point, "Size" scales all
        // three. A sphere has one diameter
        if (shapeKind == ShapeKind::Sphere) {
            if (numberField(tr("Diameter"), e->size.x, x, y, w, rowH)) {
                e->size.x = std::clamp(e->size.x, 0.1f, 4000.0f);
                e->size = {e->size.x, e->size.x, e->size.x};
                moved = true;
            }
        } else {
            // (the letters as displayed: W, H, D – B, H, T in German)
            const std::string width = tr("W##width"), height = tr("H##height"), depth = tr("D##depth");
            const char* const axes[3] = {width.c_str(), height.c_str(), depth.c_str()};
            float* const values[3] = {&e->size.x, &e->size.y, &e->size.z};
            // (a map in 2D: no depth to set)
            if (const int axis = vectorRow(axes, values, x, y, w, rowH, flatScene() ? 2 : 3); axis >= 0) {
                *values[axis] = std::clamp(*values[axis], 0.1f, 4000.0f);
                moved = true;
            }
        }
        y += rowH + gap;
        if (def && def->kind == AssetKind::Volume) { // (a box of mist is seen, and the logic does not ask about it)
            y += wrappedText(*overlay_, x, y, w,
                             tr("Invisible in the game. The logic asks about it by the name above: events \"Player "
                                "enters a volume\" and \"Player leaves a volume\", value \"Player is in the volume\"."),
                             th().textDim, S * 0.9f) + gap;
            drawRuneUses("volume", e->name, {}, x, y, w); // where the logic uses it: a click opens the rune there
            if (workspace_ != Workspace::Scene) return;
        }
    }
    if (marker) {
        y += wrappedText(*overlay_, x, y, w,
                         tr("Not seen in the game. The rules read where it stands and how large it is (\"Object of a scene\") and put "
                            "there what its template means."), th().textDim, S * 0.9f) + gap;
        if (workspace_ != Workspace::Scene) return;
    }
    if (def && def->kind == AssetKind::Road) {
        // A road: width of the driving surface, closed loop; its points are the objects below it in the list
        if (numberField(tr("Width"), e->roadWidth, x, y, w, rowH)) {
            e->roadWidth = std::clamp(e->roadWidth, 1.0f, 60.0f);
            moved = true;
        }
        y += rowH + gap;
        if (ui_->checkbox(tr("Closed loop"), e->roadClosed, x, y, w, rowH, e->roadClosed ? tr("back to the start") : tr("open ends"))) {
            e->roadClosed = !e->roadClosed;
            moved = true;
        }
        y += rowH + gap;
        int points = 0;
        for (const SceneEntity& other : scene_->entities)
            points += other.parent == e->id && other.asset == "road.point";
        if (ui_->button(tr("Add point"), x, y, w, rowH)) {
            addRoadPoint(e->id);
            return; // (the new point is selected now)
        }
        y += rowH + gap;
        y += wrappedText(*overlay_, x, y, w,
                         points < 2 ? tr("A straight piece until it has two points. \"Add point\" puts them below the road in "
                                         "the list; move them like objects.")
                                    : trf("{} points below it in the list, in their order: move, duplicate, delete or drag "
                                          "them in the list like objects. Driving beside the road is slower.", points),
                         th().textDim, S * 0.9f) + gap;
    }
    if (shape || e->gridModel() || (def && def->kind == AssetKind::Block)) {
        // Collision: players stand on it and cannot walk through it – off, it is only to look at
        if (ui_->checkbox(tr("Collision"), e->solid, x, y, w, rowH, e->solid ? tr("solid") : tr("walk through"))) {
            e->solid = !e->solid;
            for (uint32_t id : alsoSelected_)
                if (SceneEntity* other = scene_->find(id)) other->solid = e->solid;
            moved = true;
        }
        y += rowH + gap;
    }
    if (def && def->kind == AssetKind::Loose) {
        // Loose object: shoved by the figures (physics), standing fixed like a block, or a decoration nobody touches
        // (short words: the value has little room in a narrow inspector)
        static const char* const kKinds[3] = {trKey("loose"), trKey("fixed"), trKey("decor")};
        const int kind = !e->solid ? 2 : e->fixed ? 1 : 0;
        if (const int step = ui_->choice(tr("Collision"), tr(kKinds[kind]), x, y, w, rowH, kind, 3)) {
            const int next = std::clamp(kind + step, 0, 2);
            e->solid = next != 2;
            e->fixed = next == 1;
            for (uint32_t id : alsoSelected_)
                if (SceneEntity* other = scene_->find(id)) {
                    other->solid = next != 2;
                    other->fixed = next == 1;
                }
            moved = true;
        }
        y += rowH + gap;
        y += wrappedText(*overlay_, x, y, w,
                         kind == 0   ? tr("Figures shove it away; on a map in 2D they also stand on it.")
                         : kind == 1 ? tr("Stands like a block: a wall from the side, you stand on top, nothing moves it.")
                                     : tr("Only to look at: you walk through it, nothing moves it."),
                         th().textDim, S * 0.9f) + gap;
    }
    if (!e->prefab.empty()) { // an instance of a prefab: update the prefab from it, reset, unlink (EditorPrefabs.cpp)
        const uint32_t before = e->id;
        const size_t   count = scene_->entities.size();
        drawPrefabInspector(*e, x, y, w);
        e = scene_->find(before); // (its objects may have been replaced: the list has moved in memory)
        if (!e || count != scene_->entities.size()) return;
    }
    if (def && (shape || def->kind == AssetKind::Volume || def->kind == AssetKind::Block || def->kind == AssetKind::Group || def->kind == AssetKind::Model ||
                def->kind == AssetKind::Light || def->kind == AssetKind::Banner)) {
        // Live object: the logic of the match can move, turn and hide it (with everything below it in the tree); with
        // a rune of its own it does so by itself (a door, a lift, a trap)
        y += gap;
        overlay_->text(x, y, tr("Logic"), th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
        const bool live = e->live || !e->rune.empty();
        if (ui_->checkbox(tr("Live object"), live, x, y, w, rowH, live ? tr("the logic moves it") : tr("stands still"))) {
            e->live = !live;
            if (!e->live) e->rune.clear(), e->usable = false;
            moved = true;
        }
        y += rowH + gap;
        if (live) {
            if (ui_->checkbox(tr("Can be used (E)"), e->usable, x, y, w, rowH)) {
                e->usable = !e->usable;
                moved = true;
            }
            y += rowH + gap;
            if (e->usable) { // what the player is told at it: "E: Open the door"
                std::string hint = e->hint;
                ui_->textField(tr("Hint"), hint, 60, x, y, w, rowH, 70 * S);
                if (hint != e->hint) {
                    e->hint = hint;
                    changed_ = true;
                }
                y += rowH + gap;
                y += wrappedText(*overlay_, x, y, w, tr("What using it does, shown to who stands at it (empty: \"use\")."),
                                 th().textDim, S * 0.9f) + gap;
            }
            const std::string before = e->rune;
            runeChoice(tr("Rune"), e->rune, RuneKind::Logic, tr("(none)").c_str(), x, y, w);
            if (e->rune != before) moved = true;
            y += wrappedText(*overlay_, x, y, w,
                             tr("The logic names it by the name above (\"Move object\", \"Player uses an object\"). Its "
                                "own rune runs once per object, with its own variables; an empty object pin there means "
                                "this object."),
                             th().textDim, S * 0.9f) + gap;
            drawRuneUses("object", e->name, e->rune, x, y, w);
            if (workspace_ != Workspace::Scene) return;
        }
    }
    if (shape) {
        static const char* kLooks[(int)ShapeLook::Count] = {trKey("Stone"), trKey("Wood"), trKey("Grass"), trKey("Sand"),
                                                            trKey("Metal"), trKey("Plaster"), trKey("Brick"),
                                                            trKey("Asphalt"), trKey("Red paint")};
        // A material of the project covers it (a template of the base type "material": its own images); without one,
        // or while the project has none of that name, it shows one of the built-in looks
        std::vector<std::string> materials;
        for (const MaterialDef& material : materialDefs_) materials.push_back(material.name);
        if (!materials.empty() || !e->material.empty())
            if (pickName(tr("Material"), e->material, materials, tr("(none: a look)").c_str(), x, y, w, {}, "materials " + project_.name))
                moved = true;
        if (materials_.find(e->material) < 0) {
            const int look = std::clamp((int)e->look, 0, (int)ShapeLook::Count - 1);
            if (const int lookStep = ui_->choice(tr("Look"), tr(kLooks[look]), x, y, w, rowH, look, (int)ShapeLook::Count)) {
                e->look = (uint8_t)std::clamp(look + lookStep, 0, (int)ShapeLook::Count - 1);
                moved = true;
            }
            y += rowH + gap;
        }
        if (shapeKind == ShapeKind::Stairs) {
            float steps = (float)e->steps;
            const float rise = e->size.y * e->scale / (float)std::max(e->steps, 1);
            if (ui_->slider(tr("Steps"), steps, (float)kMinSteps, (float)kMaxSteps, trf("{} ({:.2f} m each)", e->steps, rise),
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
                if (ui_->slider(tr(kCorners[i]), percent, 0.0f, 100.0f, std::format("{:.0f} %", percent), x, y, w, 40 * S, 5.0f)) {
                    e->corners[i] = std::clamp(percent / 100.0f, 0.0f, 1.0f);
                    moved = true;
                }
                y += 40 * S + gap;
            }
            if (ui_->button(tr("Flat top"), x, y, w, rowH)) {
                std::fill(std::begin(e->corners), std::end(e->corners), 1.0f);
                moved = true;
            }
            y += rowH + gap;
        }
        y += wrappedText(*overlay_, x, y, w,
                         tr("R (scale): drag the squares at its sides and corners. Ctrl at a golden corner raises or "
                            "lowers only that one. Front = the side the gizmo \"Rotate\" points to."),
                         th().textDim, S * 0.9f) + gap;
    }
    if (e->hasSize() && (!flatScene() || (def && (def->kind == AssetKind::Volume || def->kind == AssetKind::Marker))))
        y += wrappedText(*overlay_, x, y, w,
                         flatScene() ? tr("Drag the squares at its sides to change its size.")
                                     : tr("Click the selected object once more: that side or corner lights up and gets "
                                          "arrows to move it. Esc: the whole object again."),
                         th().textDim, S * 0.9f) + gap;
    if (tree || (def && def->kind == AssetKind::Light && def->sub == 0)) {
        if (ui_->slider(tree ? tr("Growth") : tr("Flicker"), e->variant, 0.0f, 1.0f, std::format("{:.2f}", e->variant), x, y, w,
                       40 * S, 0.01f))
            moved = true;
        y += 40 * S + gap;
    }
    if (moved) {
        // While a slider is dragged, the trees stand at the new spot via TreeMotion (buildDragMotions); uploading anew
        // happens on release
        const bool trees = tree || (def && def->kind == AssetKind::Group) || !alsoSelected_.empty();
        if (trees && window_->input().isMouseDown()) {
            changed_ = true;
            treesPending_ = true;
        } else {
            markChanged(trees);
        }
    }
    // Position in the world (for orientation)
    const WorldPlacement p = scene_->placement(*e, world_->terrain());
    overlay_->text(x, y, trf("World: {:.1f}, {:.1f}, {:.1f}", p.position.x, p.position.y, p.position.z),
                  th().textDim, S);
    y += 24 * S;
    const float half = (w - gap) * 0.5f;
    if (ui_->button(tr("Duplicate"), x, y, half, rowH)) {
        duplicateSelection();
    } else if (ui_->button(tr("Look at it (F)"), x + half + gap, y, half, rowH)) {
        focusSelected();
    }
    if (enemy && def->kind == AssetKind::Structure) {
        y += rowH + 2 * gap;
        y += wrappedText(*overlay_, x, y, w,
                         tr("Structure: a thing with health. The rules of the project know it by its name - they can send "
                            "enemies to attack it and hear when it is hit or destroyed. In the game: scene as the map of "
                            "a project (F5)."),
                         th().textDim, S * 0.9f) + 2 * S;
    } else if (enemy) {
        y += rowH + 2 * gap;
        const char* help[] = {trKey("Guard: stays at this spot and"), trKey("attacks whoever enters the red"),
                              trKey("circle; chases up to the outer one."), trKey("In the game: scene as the map of a"),
                              trKey("project (area Logic, F5).")};
        for (const char* text : help) {
            y += wrappedText(*overlay_, x, y, w, tr(text), th().textDim, S * 0.9f) + 2 * S;
        }
    }
}

// Icon of an enemy template made of rectangles: torso, head, arms and legs in the body color, two eyes; a brute with
// growth on head and shoulders and antlers by their size, an upright figure with skin and hair. Width and size of the
// template shape it too. A custom model (file) cannot
// be shown this way – then a gray block
void Editor::drawTemplateIcon(float x, float y, float size, const MonsterStyle& style) {
    auto rgba = [](uint32_t rgb) { return (rgb << 8) | 0xFFu; };
    const bool file = !style.model.empty(), figure = !file && style.look == EnemyLook::Figure;
    const uint32_t body = rgba(file ? 0x5A5A60 : style.body), growth = rgba(file ? 0x6E6E76 : style.growth),
                   eyes = rgba(file ? 0xC9C2B0 : figure && !style.glowingEyes ? 0x2A2420 : style.eyes);
    const uint32_t skin = figure ? rgba(style.skin) : body;
    const float k = size * (0.70f + 0.15f * std::clamp(style.scale, 0.4f, 2.0f)); // height of the figure
    const float wide = file ? 1.2f : std::clamp(style.width, 0.6f, 1.8f);
    const float cx = x + size * 0.5f, foot = y + size * 0.97f;
    auto box = [&](float left, float top, float w, float h, uint32_t color) { // dimensions in shares of the figure height
        overlay_->rect(cx + left * k, foot - top * k, w * k, h * k, color);
    };
    const float torso = (figure ? 0.28f : 0.34f) * wide, head = figure ? 0.19f : 0.24f;
    box(-0.15f * wide, 0.16f, 0.11f * wide, 0.16f, body);          // legs
    box(0.04f * wide, 0.16f, 0.11f * wide, 0.16f, body);
    box(-torso * 0.5f, 0.58f, torso, 0.44f, body);                 // torso
    box(-torso * 0.5f - 0.09f, 0.56f, 0.08f, 0.36f, skin);         // arms
    box(torso * 0.5f + 0.01f, 0.56f, 0.08f, 0.36f, skin);
    box(-head * 0.5f, 0.80f, head, 0.22f, skin);                   // head
    if (figure) {
        box(-torso * 0.5f - 0.09f, 0.57f, torso + 0.18f, 0.12f, body); // short sleeves
        box(-head * 0.5f - 0.01f, 0.84f, head + 0.02f, 0.07f, rgba(style.hair));
    } else {
        box(-torso * 0.5f - 0.10f, 0.62f, torso + 0.20f, 0.07f, growth); // growth: shoulders, crown
        box(-head * 0.5f - 0.02f, 0.84f, head + 0.04f, 0.06f, growth);
    }
    box(-0.075f, 0.72f, 0.045f, 0.045f, eyes);
    box(0.03f, 0.72f, 0.045f, 0.045f, eyes);
    if (!file && !figure && style.antlers > 0.05f) {
        const float reach = 0.10f * std::clamp(style.antlers, 0.0f, 2.0f);
        box(-head * 0.5f - 0.01f, 0.84f + reach, 0.03f, reach, body);
        box(head * 0.5f - 0.02f, 0.84f + reach, 0.03f, reach, body);
        box(-head * 0.5f - 0.01f - reach * 0.6f, 0.84f + reach, reach * 0.6f, 0.03f, body);
        box(head * 0.5f + 0.01f, 0.84f + reach, reach * 0.6f, 0.03f, body);
    }
}

// A point at the end of the road (a road without points first gets the two ends of its straight piece): 8 m further
// in the direction of its last piece, selected, so it can be dragged right away
void Editor::addRoadPoint(uint32_t roadId) {
    const SceneEntity* road = scene_ ? scene_->find(roadId) : nullptr;
    if (!road || road->asset != "road") return;
    const std::string roadName = road->name; // (adding moves the objects in memory: no pointer into them afterwards)
    std::vector<Vec3> points; // positions relative to the road (as the points store them)
    for (const SceneEntity& e : scene_->entities)
        if (e.parent == roadId && e.asset == "road.point") points.push_back(e.position);
    auto add = [&](const Vec3& at) {
        const uint32_t id = scene_->add("road.point", roadId, at, 0);
        if (SceneEntity* p = scene_->find(id)) p->name = std::format("{} {}", roadName, points.size() + 1);
        points.push_back(at);
        return id;
    };
    uint32_t id = 0;
    if (points.size() < 2) {
        points.clear();
        for (const SceneEntity& e : std::vector<SceneEntity>(scene_->entities)) // (the straight piece becomes two points)
            if (e.parent == roadId && e.asset == "road.point") scene_->remove(e.id);
        add({0, 0, -6});
        id = add({0, 0, 6});
    } else {
        const Vec3 last = points.back(), before = points[points.size() - 2];
        Vec3 dir{last.x - before.x, 0, last.z - before.z};
        dir = length(dir) > 1e-3f ? normalize(dir) : Vec3{0, 0, 1};
        id = add({last.x + dir.x * 8.0f, 0, last.z + dir.z * 8.0f});
    }
    select(id);
    markChanged(false);
}
