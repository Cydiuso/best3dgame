// Tabs in their own window – see Editor.h (TabWindow).
//
// A rune tab can leave the main window: right click on the tab -> "Open in its own window", or drag it down out of
// the bar. It then has a window of the system (move it to a second screen, next to the scene) and is drawn there by
// the same code as in the main window: for the time its window is drawn, window_, overlay_ and ui_ point to the
// window's own and the state of its canvas (LogicView) is swapped into the members the logic workspace works on.
// Project, history and messages are shared – it is one editor. "Into the main window" puts the tab back into the bar;
// closing the window closes the tab, as its cross in the bar would (the rune stays in the project).
//
// Only runes: the renderer shows nothing but the interface in such a window (Renderer::addOverlayWindow), the scene
// and the preview of a template need the main window.
#include <algorithm>
#include <cmath>
#include <utility>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

// The set of a window against the members of the editor (called twice around drawing a tab window)
void Editor::swapLogicView(LogicView& v) {
    using std::swap;
    swap(v.workspace, workspace_);
    swap(v.runeOpen, runeOpen_);
    swap(v.program, logicProgram_);
    swap(v.errors, logicErrors_);
    swap(v.compiledRevision, compiledRevision_);
    swap(v.selected, logicSelected_);
    swap(v.also, logicAlso_);
    swap(v.alsoFor, logicAlsoFor_);
    swap(v.commentSelected, commentSelected_);
    swap(v.frameX, logicFrameX_);
    swap(v.frameY, logicFrameY_);
    swap(v.variableSelected, variableSelected_);
    swap(v.x, logicX_);
    swap(v.y, logicY_);
    swap(v.view, logicView_);
    swap(v.zoom, logicZoom_);
    swap(v.drag, logicDrag_);
    swap(v.linkFrom, linkFrom_);
    swap(v.mouseX, logicMouseX_);
    swap(v.mouseY, logicMouseY_);
    swap(v.nodeSearch, nodeSearch_);
    swap(v.sideRulesOpen, sideRulesOpen_);
    swap(v.styleGraph, styleGraph_);
    swap(v.paletteScroll, paletteScroll_);
    swap(v.styleScroll, styleScroll_);
    swap(v.styleHeight, styleHeight_);
    swap(v.suggestOpen, suggestOpen_);
    swap(v.suggestFrom, suggestFrom_);
    swap(v.suggestX, suggestX_);
    swap(v.suggestY, suggestY_);
    swap(v.suggestScroll, suggestScroll_);
    swap(v.suggestMouseX, suggestMouseX_);
    swap(v.suggestMouseY, suggestMouseY_);
    swap(v.suggestSearch, suggestSearch_);
    swap(v.suggestIndex, suggestIndex_);
    swap(v.editLabel, editLabel_);
    swap(v.editText, editText_);
    swap(v.scrubKey, scrubKey_);
    swap(v.dividerHot, dividerHot_);
    swap(v.dividerDrag, dividerDrag_);
    swap(v.dividerGrab, dividerGrab_);
    swap(v.dividerRect, dividerRect_);
    swap(v.dividerVertical, dividerVertical_);
    swap(v.hint, hint_);
    swap(v.figures, figures_);
    swap(v.panelHint, panelHint_);
    swap(v.figuresColor, figuresColor_);
}

int Editor::tabWindowOf(std::string_view rune) const {
    for (size_t i = 0; i < tabWindows_.size(); ++i)
        if (tabWindows_[i]->rune == rune) return (int)i;
    return -1;
}

bool Editor::tabWindowsBusy() const {
    for (const auto& tab : tabWindows_)
        if (tab->window.input().isMouseDown() || (tab->ui.typing() && !scriptPending_) || tab->view.drag != LogicDrag::None || tab->view.dividerDrag >= 0)
            return true;
    return false;
}

void Editor::detachTab(size_t index) {
    if (index >= tabs_.size() || tabs_[index].kind != Workspace::Logic) {
        say(tr("Only a rune can have a window of its own - the scene and templates need the main window"));
        return;
    }
    if ((int)tabWindows_.size() >= Renderer::kMaxOverlayWindows) {
        say(trf("At most {} tabs can have their own window", Renderer::kMaxOverlayWindows));
        return;
    }
    const DocTab tab = tabs_[index];
    auto opened = std::make_unique<TabWindow>();
    opened->rune = tab.name;
    opened->ui.focus(-1); // (no field has the keyboard until one is clicked)
    opened->window.setHidden(options_.hidden && options_.maxFrames > 0);
    opened->window.createExtra((pathName(tab.name) + " - best3dgame Editor").c_str(), (int)std::lround(kTabWindowW * displayScale_),
                               (int)std::lround(kTabWindowH * displayScale_));
    opened->shown = renderer_.addOverlayWindow(opened->window);
    if (opened->shown < 0) {
        opened->window.destroy();
        say(tr("The window cannot be opened - the tab stays in the main window"));
        return;
    }
    // Its canvas as the tab showed it (the active tab: as it is right now)
    LogicView& view = opened->view;
    view.runeOpen = tab.name;
    const bool active = index == activeTab_ && workspace_ == Workspace::Logic;
    view.x = active ? logicX_ : tab.viewX;
    view.y = active ? logicY_ : tab.viewY;
    view.zoom = active ? logicZoom_ : tab.zoom;
    if (active) view.styleGraph = styleGraph_;
    closeTab(index); // (the main window shows its neighbor)
    tabWindows_.push_back(std::move(opened));
    say(trf("{} has its own window now - \"Into the main window\" puts the tab back", pathName(tab.name)));
}

void Editor::closeTabWindow(size_t index) {
    if (index >= tabWindows_.size()) return;
    const TabWindow& tab = *tabWindows_[index];
    if (&tab != drawingWindow_) keepRuneView(tab.rune, tab.view.x, tab.view.y, tab.view.zoom); // (for opening it again)
    if (scrollDragWindow_ == &tab) scrollDrag_ = nullptr; // (its bar was held)
    renderer_.removeOverlayWindow(tabWindows_[index]->shown);
    tabWindows_[index]->window.destroy();
    tabWindows_.erase(tabWindows_.begin() + (std::ptrdiff_t)index);
}

void Editor::closeTabWindows() {
    while (!tabWindows_.empty()) closeTabWindow(tabWindows_.size() - 1);
}

void Editor::dockTabWindow(size_t index, bool activate) {
    if (index >= tabWindows_.size()) return;
    const TabWindow& tab = *tabWindows_[index];
    DocTab back{.kind = Workspace::Logic, .name = tab.rune, .viewX = tab.view.x, .viewY = tab.view.y, .zoom = tab.view.zoom};
    closeTabWindow(index);
    if (!project_.findRune(back.name)) return;
    tabs_.push_back(back);
    if (activate) activateTab(tabs_.size() - 1);
}

// The strip at the top of a tab window: which rune it is ("*" = the project has unsaved changes), on the right the
// way back into the main window and "Save"
void Editor::drawTabWindowBar(TabWindow& tab) {
    const float S = s(), W = (float)window_->clientWidth(), H = contentTop();
    const float line = std::max(1.0f, std::round(S));
    overlay_->rect(0, 0, W, H, th().header);
    overlay_->rect(0, H - line, W, line, th().border);
    const float y = kBarGap * S, h = H - 2 * kBarGap * S - line;
    auto width = [&](std::string_view label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 2 * (kButtonPad + 2) * S; };
    const std::string saveLabel = tr("Save"), backLabel = tr("Into the main window");
    float rx = W - 4 * S - width(saveLabel);
    if (ui_->button(saveLabel, rx, y, width(saveLabel), h)) saveAll();
    if (projectDirty_ || (scene_ && changed_)) {
        const float dot = std::round(5 * S);
        overlay_->rect(rx + width(saveLabel) - dot - 3 * S, y + 3 * S, dot, dot, th().accent);
    }
    rx -= width(backLabel) + 4 * S;
    const bool back = ui_->button(backLabel, rx, y, width(backLabel), h);
    const Rune* rune = project_.findRune(tab.rune);
    iconCentered(rune ? runeIcon(*rune) : Icon::Rune, 8 * S + iconSize() * 0.5f, (H - line) * 0.5f, th().accent);
    overlay_->text(12 * S + iconSize(), (H - line - Overlay::lineHeight(S)) * 0.5f,
                   fitPath(tab.rune + (projectDirty_ ? " *" : ""), rx - 24 * S - iconSize(), S), th().text, S, true, FontStyle::Bold);
    if (back) tab.dock = true; // (handled at the start of the next frame, like closing the window)
}

void Editor::drawTabWindows() {
    windowOverlays_.clear();
    if (page_ != Page::Editor) closeTabWindows(); // (the project was closed)
    // Windows that were closed (so is the tab), whose rune is gone (deleted, undone, another project) or whose tab
    // goes back into the bar
    for (size_t i = tabWindows_.size(); i-- > 0;) {
        if (!project_.findRune(tabWindows_[i]->rune) || tabWindows_[i]->window.closeRequested()) closeTabWindow(i);
        else if (tabWindows_[i]->dock) dockTabWindow(i, true);
    }
    for (auto& held : tabWindows_) {
        TabWindow& tab = *held;
        if (tab.window.consumeResized()) renderer_.overlayWindowResized(tab.shown);
        if (tab.window.isMinimized() || tab.window.clientWidth() <= 0 || tab.window.clientHeight() <= 0) continue;

        // From here on the code of the editor draws into this window, with the state of its canvas
        window_ = &tab.window;
        overlay_ = &tab.overlay;
        ui_ = &tab.ui;
        drawingWindow_ = &tab;
        swapLogicView(tab.view);
        workspace_ = Workspace::Logic;
        runeOpen_ = tab.rune;
        ui_->setTheme(theme_->ui);
        overlay_->setShadows(theme_->textShadows);
        ui_->newFrame();
        overlay_->clear();
        noteInput();
        updateScriptPicker();
        updateDropList();
        updateKeyWait();
        ui_->begin(*overlay_, window_->input(), *window_, s(), (float)time_);
        beginDividers();
        hint_.clear();
        panelHint_.clear();
        figures_.clear();
        figuresColor_ = 0;
        overlay_->rect(0, 0, (float)window_->clientWidth(), (float)window_->clientHeight(), th().window);
        Input& in = window_->input();
        if (!ui_->typing()) { // the same keys as in the main window
            const bool ctrl = in.isKeyHeld(VK_CONTROL);
            if (ctrl && in.wasKeyPressed('S')) saveAll();
            if (in.wasKeyPressed(VK_F1 + 4)) play(); // F5
            if (!in.isMouseDown() && logicDrag_ == LogicDrag::None) {
                if (ctrl && in.wasKeyPressed('Z') && in.isKeyHeld(VK_SHIFT)) redo();
                else if (ctrl && in.wasKeyPressed('Z')) undo();
                else if (ctrl && in.wasKeyPressed('Y')) redo();
            }
        }
        if (project_.findRune(runeOpen_)) { // (undo may just have taken it away)
            if (compiledRevision_ != projectRevision_) compileProject();
            // (... or what was selected in it)
            if (logicSelected_ && !logicGraph().find(logicSelected_)) logicSelected_ = 0;
            if (variableSelected_ >= (int)logicGraph().variables.size()) variableSelected_ = -1;
            drawLogicWorkspace();
        }
        drawTabWindowBar(tab);
        drawStatusBar();
        drawDividers();
        drawDropList();
        ui_->end();
        window_->setCursor(dividerBusy() ? (dividerVertical_ ? CursorShape::ResizeHorizontal : CursorShape::ResizeVertical)
                           : scrubCursor_ ? CursorShape::ResizeHorizontal
                                          : CursorShape::Arrow);
        scrubCursor_ = false;
        tab.rune = runeOpen_; // (renamed in its inspector)

        swapLogicView(tab.view);
        drawingWindow_ = nullptr;
        window_ = &mainWindow_;
        overlay_ = &mainOverlay_;
        ui_ = &mainUi_;
        windowOverlays_.push_back({tab.shown, &tab.overlay});
    }
}
