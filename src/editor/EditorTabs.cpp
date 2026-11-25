// Tabs of the editor – see Editor.h (DocTab).
//
// The main bar shows the open documents as tabs, as in the editors of Unreal or Visual Studio: the scene and the project
// always (first and second, they cannot be closed), behind them every rune and template opened – a double click on its
// card in the asset browser or a click in the lists of the page Project. The active tab decides what the workspace
// shows; a rune tab keeps the section of its canvas while another one is active.
#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"

void Editor::openTab(Workspace kind, const std::string& name) {
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].kind == kind && (kind == Workspace::Scene || kind == Workspace::Project || tabs_[i].name == name)) {
            activateTab(i);
            return;
        }
    tabs_.push_back({.kind = kind, .name = name});
    activateTab(tabs_.size() - 1);
}

void Editor::activateTab(size_t index) {
    if (index >= tabs_.size()) return;
    if (index == activeTab_ && workspace_ == tabs_[index].kind) {
        scenesOpen_ = false; // a click on the active scene tab closes the list of the scenes
        return;
    }
    if (activeTab_ < tabs_.size() && tabs_[activeTab_].kind == Workspace::Logic) { // keep the section of the canvas
        DocTab& leaving = tabs_[activeTab_];
        leaving.viewX = logicX_;
        leaving.viewY = logicY_;
        leaving.zoom = logicZoom_;
    }
    enterTab(index);
}

void Editor::enterTab(size_t index) {
    activeTab_ = std::min(index, tabs_.size() - 1);
    const DocTab& tab = tabs_[activeTab_];
    workspace_ = tab.kind;
    scenesOpen_ = false;
    ui_.focus(-1);
    editLabel_.clear();
    logicSelected_ = 0;
    variableSelected_ = -1;
    volumeListNode_ = 0;
    suggestOpen_ = false;
    logicDrag_ = LogicDrag::None;
    runeOpen_ = tab.kind == Workspace::Logic ? tab.name : std::string();
    if (tab.kind == Workspace::Logic) {
        logicX_ = tab.viewX;
        logicY_ = tab.viewY;
        logicZoom_ = tab.zoom;
    }
    if (tab.kind == Workspace::Templates) templateSelected_ = project_.templateIndex(tab.name);
    compileProject();
}

void Editor::closeTab(size_t index) {
    if (index < 2 || index >= tabs_.size()) return; // scene and project stay
    const bool wasActive = index == activeTab_;
    tabs_.erase(tabs_.begin() + (std::ptrdiff_t)index);
    if (activeTab_ > index) --activeTab_;
    if (wasActive) enterTab(std::min(index, tabs_.size() - 1)); // the neighbor (the closed one keeps nothing)
}

void Editor::renameTabs(Workspace kind, const std::string& before, const std::string& after) {
    for (DocTab& tab : tabs_)
        if (tab.kind == kind && tab.name == before) tab.name = after;
    if (kind == Workspace::Logic && runeOpen_ == before) runeOpen_ = after;
}

void Editor::closeTabsOf(Workspace kind, const std::string& name) {
    for (size_t i = tabs_.size(); i-- > 2;)
        if (tabs_[i].kind == kind && tabs_[i].name == name) closeTab(i);
}

void Editor::keepValidTabs() {
    const Workspace active = activeTab_ < tabs_.size() ? tabs_[activeTab_].kind : Workspace::Scene;
    const std::string activeName = activeTab_ < tabs_.size() ? tabs_[activeTab_].name : std::string();
    std::erase_if(tabs_, [&](const DocTab& tab) {
        return (tab.kind == Workspace::Logic && !project_.findRune(tab.name)) ||
               (tab.kind == Workspace::Templates && project_.templateIndex(tab.name) < 0);
    });
    size_t index = 0; // the same tab as before if it is still there, otherwise the scene
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].kind == active && tabs_[i].name == activeName) index = i;
    enterTab(index);
}

std::string Editor::tabLabel(const DocTab& tab) const {
    switch (tab.kind) {
    case Workspace::Scene: return scene_ ? scene_->name + (changed_ ? " *" : "") : tr("Scene");
    case Workspace::Project: return tr("Project");
    case Workspace::Logic: return tab.name.substr(tab.name.rfind('/') == std::string::npos ? 0 : tab.name.rfind('/') + 1);
    case Workspace::Templates: return tab.name;
    }
    return {};
}

// Tabs from x to right (pixels) in the main bar: icon, name, a cross to close behind it. Too many for the room: all
// get narrower (the names shortened), down to a minimum – what does not fit then stays hidden at the end
void Editor::drawTabs(float x, float right) {
    const float S = s(), top = titleBottom() + 3 * S, H = contentTop() - top - std::max(1.0f, std::round(S));
    const float iconW = kIconSize * S, closeW = 18 * S, padL = 10 * S, gap = 2 * S;
    const Input& in = window_.input();
    std::vector<float> widths;
    float total = 0;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        const float w = padL + iconW + 6 * S + Overlay::textWidth(tabLabel(tabs_[i]), S, FontStyle::Bold) +
                        (i >= 2 ? closeW + 4 * S : padL);
        widths.push_back(w);
        total += w + gap;
    }
    if (total > right - x) { // narrower: every tab gets at most an equal share, short ones keep their width
        const float share = std::max(70 * S, (right - x) / (float)tabs_.size() - gap);
        for (float& w : widths) w = std::min(w, share);
    }
    for (size_t i = 0; i < tabs_.size(); ++i) {
        const float w = widths[i];
        if (x + w > right) break;
        const DocTab& tab = tabs_[i];
        const bool selected = i == activeTab_;
        const bool hot = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= top && in.mouseY() < top + H;
        if (selected) overlay_.rect(x, top, w, H, th().panel);
        else if (hot) overlay_.rect(x, top, w, H, th().hover);
        const float line = std::max(2.0f, 2 * S);
        if (selected) overlay_.rect(x, top + H - line, w, line, th().accent);
        const Icon kind = tab.kind == Workspace::Scene     ? Icon::Scene
                          : tab.kind == Workspace::Project ? Icon::Project
                          : tab.kind == Workspace::Logic   ? (project_.findRune(tab.name) ? runeIcon(project_.findRune(tab.name)->kind) : Icon::Rune)
                                                           : Icon::Template;
        const uint32_t color = selected ? th().text : hot ? th().text : th().textDim;
        iconCentered(kind, x + padL + iconW * 0.5f, top + H * 0.5f, selected ? th().accent : color);
        const bool  closable = i >= 2;
        const float textX = x + padL + iconW + 6 * S;
        const float textW = x + w - (closable ? closeW + 4 * S : padL) - textX;
        overlay_.text(textX, top + (H - Overlay::lineHeight(S)) * 0.5f, fitText(tabLabel(tab), textW, S, FontStyle::Bold),
                      color, S, true, FontStyle::Bold);
        const float closeX = x + w - closeW - 2 * S;
        const bool overClose = closable && hot && in.mouseX() >= closeX;
        if (closable && (hot || selected)) {
            if (overClose) overlay_.rect(closeX, top + (H - closeW) * 0.5f, closeW, closeW, th().hover);
            iconCentered(Icon::Close, closeX + closeW * 0.5f, top + H * 0.5f, overClose ? th().text : th().textDim);
        }
        if (hot && in.wasMouseClicked()) {
            if (overClose) closeTab(i);
            else activateTab(i);
            return; // the tabs may have changed
        }
        x += w + gap;
    }
}

// Script steps for the tabs (--script): workspace scene|project|logic|templates (logic: the first rune of the project,
// templates: the template chosen last or the first), close-tab (the active one)
bool Editor::runTabScript(const std::vector<std::string>& w) {
    if (w[0] == "workspace" && w.size() > 1) {
        if (w[1] == "logic") {
            const std::string first = !project_.projectRunes.empty() ? project_.projectRunes.front()
                                      : !project_.runes.empty()      ? project_.runes.front().path
                                                                     : std::string();
            if (project_.findRune(first)) openRune(first);
            else openTab(Workspace::Project);
        } else if (w[1] == "templates") {
            const int index = templateSelected_ >= 0 && (size_t)templateSelected_ < project_.templates.size() ? templateSelected_ : 0;
            if ((size_t)index < project_.templates.size()) openTab(Workspace::Templates, project_.templates[(size_t)index].name);
            else openTab(Workspace::Project);
        } else {
            openTab(w[1] == "project" ? Workspace::Project : Workspace::Scene);
        }
    } else if (w[0] == "close-tab") {
        closeTab(activeTab_);
    } else {
        return false;
    }
    return true;
}
