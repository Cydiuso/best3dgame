// Tabs of the editor – see Editor.h (DocTab).
//
// The main bar shows the open documents as tabs, as in the editors of Unreal or Visual Studio: the project always first
// and only as its icon, the scene always, behind them every rune and template opened – a double click on its card in
// the asset browser or a click in the lists of the page Project – and the translations of the project. Project and scene cannot be closed. Every tab but the
// project can be dragged to another place (it moves as soon as the mouse passes the middle of a neighbor). The active
// tab decides what the workspace shows; a rune tab keeps the section of its canvas while another one is active, and a
// rune opened again shows the spot it was left at (runeViews_, kept with the settings).
// A project opens with the tabs it was left with (Session).
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <sstream>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

void Editor::openTab(Workspace kind, const std::string& name) {
    if (const int window = kind == Workspace::Logic ? tabWindowOf(name) : -1; window >= 0) {
        tabWindows_[(size_t)window]->window.raise(); // it has its own window: that one comes to the front
        return;
    }
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].kind == kind && (kind == Workspace::Scene || kind == Workspace::Project || tabs_[i].name == name)) {
            activateTab(i);
            return;
        }
    DocTab tab{.kind = kind, .name = name};
    if (const auto kept = runeViews_.find(project_.name + '\t' + name); kind == Workspace::Logic && kept != runeViews_.end())
        tab.viewX = kept->second.x, tab.viewY = kept->second.y, tab.zoom = kept->second.zoom; // where it was left
    tabs_.push_back(tab);
    activateTab(tabs_.size() - 1);
}

void Editor::keepRuneView(const std::string& rune, float x, float y, int zoom) {
    if (!project_.findRune(rune)) return; // (a tab of another project on its way out)
    runeViews_[project_.name + '\t' + rune] = {x, y, zoom};
}

void Editor::keepOpenRuneViews(std::map<std::string, RuneView>& into) const {
    auto keep = [&](const std::string& rune, float x, float y, int zoom) {
        if (project_.findRune(rune)) into[project_.name + '\t' + rune] = {x, y, zoom};
    };
    // While a tab window is drawn its set is in the members and the main window's waits in its LogicView
    const LogicView* mainWaits = drawingWindow_ ? &drawingWindow_->view : nullptr;
    for (size_t i = 0; i < tabs_.size(); ++i) {
        const DocTab& tab = tabs_[i];
        if (tab.kind != Workspace::Logic) continue;
        const bool active = i == activeTab_ && (mainWaits ? mainWaits->workspace : workspace_) == Workspace::Logic;
        if (!active) keep(tab.name, tab.viewX, tab.viewY, tab.zoom);
        else if (mainWaits) keep(tab.name, mainWaits->x, mainWaits->y, mainWaits->zoom);
        else keep(tab.name, logicX_, logicY_, logicZoom_);
    }
    for (const auto& window : tabWindows_) {
        if (window.get() == drawingWindow_) keep(window->rune, logicX_, logicY_, logicZoom_);
        else keep(window->rune, window->view.x, window->view.y, window->view.zoom);
    }
}

void Editor::activateTab(size_t index) {
    const MainViewScope main(*this); // (called from a tab window: this is about the main window)
    if (index >= tabs_.size()) return;
    if (tabs_[index].kind == Workspace::Templates) sharesShown_.clear(); // (its form is wanted, not the list of the weights)
    if (index == activeTab_ && workspace_ == tabs_[index].kind) {
        scenesOpen_ = false; // a click on the active scene tab closes the list of the scenes
        return;
    }
    if (activeTab_ < tabs_.size() && tabs_[activeTab_].kind == Workspace::Logic) { // keep the section of the canvas
        DocTab& leaving = tabs_[activeTab_];
        leaving.viewX = logicX_;
        leaving.viewY = logicY_;
        leaving.zoom = logicZoom_;
        keepRuneView(leaving.name, logicX_, logicY_, logicZoom_);
    }
    enterTab(index);
}

void Editor::enterTab(size_t index) {
    const MainViewScope main(*this);
    activeTab_ = std::min(index, tabs_.size() - 1);
    flushScript();
    const DocTab& tab = tabs_[activeTab_];
    workspace_ = tab.kind;
    scenesOpen_ = false;
    ui_->focus(-1);
    editLabel_.clear();
    logicSelected_ = 0;
    commentSelected_ = 0;
    variableSelected_ = -1;
    suggestOpen_ = false;
    if (tab.kind == Workspace::Scene) followLandscape();
    if (tab.kind != Workspace::Scene) volumePick_ = {}; // (picking a volume ends where the scene is left)
    logicDrag_ = LogicDrag::None;
    runeOpen_ = tab.kind == Workspace::Logic ? tab.name : std::string();
    if (tab.kind == Workspace::Logic) {
        logicX_ = tab.viewX;
        logicY_ = tab.viewY;
        logicZoom_ = tab.zoom;
    }
    if (tab.kind == Workspace::Templates) templateSelected_ = project_.templateIndex(tab.name);
    if (tab.kind == Workspace::Translations) translationShownFor_.clear(); // (filtered anew)
    compileProject();
}

void Editor::resetTabs() {
    if (!drawingWindow_) closeTabWindows(); // (another project: its tab windows go)
    tabs_ = {{.kind = Workspace::Project}, {.kind = Workspace::Scene}};
    tabDrag_ = -1;
    tabDragging_ = false;
    enterTab(1);
}

void Editor::moveTab(size_t from, size_t to) {
    if (from == 0 || to == 0 || from >= tabs_.size() || to >= tabs_.size() || from == to) return; // the project stays first
    const DocTab moved = tabs_[from];
    tabs_.erase(tabs_.begin() + (std::ptrdiff_t)from);
    tabs_.insert(tabs_.begin() + (std::ptrdiff_t)to, moved);
    // The active tab stays the same document wherever it lands
    if (activeTab_ == from) activeTab_ = to;
    else if (from < activeTab_ && to >= activeTab_) --activeTab_;
    else if (from > activeTab_ && to <= activeTab_) ++activeTab_;
}

void Editor::closeTab(size_t index) {
    if (index >= tabs_.size() || !tabClosable(tabs_[index])) return; // scene and project stay
    const bool wasActive = index == activeTab_;
    if (const DocTab& tab = tabs_[index]; tab.kind == Workspace::Logic) { // where it was left, for opening it again
        const MainViewScope main(*this);
        if (wasActive && workspace_ == Workspace::Logic) keepRuneView(tab.name, logicX_, logicY_, logicZoom_);
        else keepRuneView(tab.name, tab.viewX, tab.viewY, tab.zoom);
    }
    tabs_.erase(tabs_.begin() + (std::ptrdiff_t)index);
    if (activeTab_ > index) --activeTab_;
    if (wasActive) enterTab(std::min(index, tabs_.size() - 1)); // the neighbor (the closed one keeps nothing)
}

void Editor::renameTabs(Workspace kind, const std::string& before, const std::string& after) {
    for (DocTab& tab : tabs_)
        if (tab.kind == kind && tab.name == before) tab.name = after;
    if (kind == Workspace::Logic) // the spot it was left at goes with it
        if (const auto kept = runeViews_.find(project_.name + '\t' + before); kept != runeViews_.end()) {
            const RuneView view = kept->second;
            runeViews_.erase(kept);
            runeViews_[project_.name + '\t' + after] = view;
        }
    if (kind == Workspace::Logic && runeOpen_ == before) runeOpen_ = after;
    if (kind == Workspace::Logic) // tab windows that show it (and the rune of whatever set waits in them)
        for (auto& window : tabWindows_) {
            if (window->rune == before) window->rune = after;
            if (window->view.runeOpen == before) window->view.runeOpen = after;
        }
}

void Editor::closeTabsOf(Workspace kind, const std::string& name) {
    for (size_t i = tabs_.size(); i-- > 0;)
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
        if (tabs_[i].kind == Workspace::Scene) index = i;
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].kind == active && tabs_[i].name == activeName) index = i;
    tabDrag_ = -1;
    tabDragging_ = false;
    enterTab(index);
}

// Right click on a tab: a rune can have a window of its own
void Editor::tabMenu(size_t index) {
    if (index >= tabs_.size() || !tabClosable(tabs_[index])) return;
    const DocTab tab = tabs_[index];
    auto at = [this, tab]() -> size_t { // (until the click the tabs may have moved)
        for (size_t i = 0; i < tabs_.size(); ++i)
            if (tabs_[i].kind == tab.kind && tabs_[i].name == tab.name) return i;
        return tabs_.size();
    };
    std::vector<PopupItem> items;
    if (tab.kind == Workspace::Logic)
        items.push_back({.label = tr("Open in its own window"), .run = [this, at] { detachTab(at()); }});
    items.push_back({.label = tr("Close"), .run = [this, at] { closeTab(at()); }});
    openPopup(std::move(items));
}

std::string Editor::tabLabel(const DocTab& tab) const {
    switch (tab.kind) {
    case Workspace::Scene: return scene_ ? scene_->name + (changed_ ? " *" : "") : screenProject() ? tr("Screen") : tr("Scene");
    case Workspace::Project: return tr("Project");
    case Workspace::Logic: return tab.name.substr(tab.name.rfind('/') == std::string::npos ? 0 : tab.name.rfind('/') + 1);
    case Workspace::Templates: return tab.name;
    case Workspace::Translations: return tr("Translations");
    }
    return {};
}

// Tabs from x to right (pixels) in the main bar: icon, name, a cross to close behind it; the project only as its icon.
// Too many for the room: all get narrower (the names shortened), down to a minimum – what does not fit then stays hidden
// at the end. A tab held with the mouse moves along when it passes the middle of a neighbor
void Editor::drawTabs(float x, float right) {
    const float S = s(), top = titleBottom() + 2 * S, H = contentTop() - top - std::max(1.0f, std::round(S));
    const float iconW = kIconSize * S, closeW = 16 * S, padL = 7 * S, iconGap = 5 * S, gap = 1 * S;
    const Input& in = window_->input();
    auto iconOnly = [](const DocTab& tab) { return tab.kind == Workspace::Project; };
    std::vector<float> widths;
    float total = 0;
    for (const DocTab& tab : tabs_) {
        const float w = iconOnly(tab) ? 2 * padL + iconW
                                      : padL + iconW + iconGap + Overlay::textWidth(tabLabel(tab), S, FontStyle::Bold) +
                                            (tabClosable(tab) ? closeW + 4 * S : padL);
        widths.push_back(w);
        total += w + gap;
    }
    if (total > right - x) { // narrower: every tab gets at most an equal share, short ones keep their width
        const float share = std::max(70 * S, (right - x) / (float)tabs_.size() - gap);
        for (size_t i = 0; i < widths.size(); ++i)
            if (!iconOnly(tabs_[i])) widths[i] = std::min(widths[i], share);
    }

    // Dragging: released ends it; moved a few pixels starts it; while it runs the held tab swaps with a neighbor as soon
    // as the mouse passes the middle of that neighbor (positions of this frame)
    if (tabDrag_ >= 0 && (!in.isMouseDown() || (size_t)tabDrag_ >= tabs_.size())) {
        // Dragged down out of the bar and released there: a rune gets a window of its own
        const bool out = tabDragging_ && (size_t)tabDrag_ < tabs_.size() && tabs_[(size_t)tabDrag_].kind == Workspace::Logic &&
                         in.mouseY() > contentTop() + 40 * S;
        const size_t dragged = (size_t)tabDrag_;
        tabDrag_ = -1;
        tabDragging_ = false;
        if (out) {
            detachTab(dragged);
            return;
        }
    }
    if (tabDrag_ >= 0 && !tabDragging_ && std::abs(in.mouseX() - tabDragX_) > 6 * S) tabDragging_ = true;
    if (tabDragging_) {
        float left = x;
        std::vector<float> middles;
        for (float w : widths) {
            middles.push_back(left + w * 0.5f);
            left += w + gap;
        }
        const size_t held = (size_t)tabDrag_;
        if (held + 1 < tabs_.size() && in.mouseX() > middles[held + 1]) {
            moveTab(held, held + 1);
            ++tabDrag_;
            return; // drawn again in the next frame
        }
        if (held > 1 && in.mouseX() < middles[held - 1]) {
            moveTab(held, held - 1);
            --tabDrag_;
            return;
        }
    }

    for (size_t i = 0; i < tabs_.size(); ++i) {
        const float w = widths[i];
        if (x + w > right) break;
        const DocTab& tab = tabs_[i];
        const bool selected = i == activeTab_;
        const bool held = tabDragging_ && (int)i == tabDrag_;
        const bool hot = held || (tabDrag_ < 0 && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= top &&
                                  in.mouseY() < top + H);
        if (selected) overlay_->rect(x, top, w, H, th().panel);
        else if (hot) overlay_->rect(x, top, w, H, th().hover);
        const float line = std::max(2.0f, 2 * S);
        if (selected) overlay_->rect(x, top + H - line, w, line, th().accent);
        const Icon kind = tab.kind == Workspace::Scene     ? Icon::Scene
                          : tab.kind == Workspace::Project ? Icon::Project
                          : tab.kind == Workspace::Logic   ? (project_.findRune(tab.name) ? runeIcon(*project_.findRune(tab.name)) : Icon::Rune)
                          : tab.kind == Workspace::Translations ? Icon::Translation
                                                                : Icon::Template;
        const uint32_t color = selected ? th().text : hot ? th().text : th().textDim;
        if (iconOnly(tab)) { // the project: only its icon; its name under the mouse
            iconCentered(kind, x + w * 0.5f, top + H * 0.5f, selected ? th().accent : color);
            if (hot) hint_ = trf("Project: {}", project_.name);
            if (hot && in.wasMouseClicked()) {
                activateTab(i);
                return;
            }
            x += w + gap;
            continue;
        }
        iconCentered(kind, x + padL + iconW * 0.5f, top + H * 0.5f, selected ? th().accent : color);
        const bool  closable = tabClosable(tab);
        const float textX = x + padL + iconW + iconGap;
        // (+ 1 pixel: the width above is the text's own width, rounding must not shorten it to "...")
        const float textW = x + w - (closable ? closeW + 4 * S : padL) - textX + 1.0f;
        overlay_->text(textX, top + (H - Overlay::lineHeight(S)) * 0.5f, fitText(tabLabel(tab), textW, S, FontStyle::Bold),
                      color, S, true, FontStyle::Bold);
        const float closeX = x + w - closeW - 2 * S;
        const bool overClose = closable && hot && in.mouseX() >= closeX;
        if (closable && (hot || selected)) {
            if (overClose) overlay_->rect(closeX, top + (H - closeW) * 0.5f, closeW, closeW, th().hover);
            iconCentered(Icon::Close, closeX + closeW * 0.5f, top + H * 0.5f, overClose ? th().text : th().textDim);
        }
        if (hot && in.wasRightClicked() && closable) {
            tabMenu(i);
            return;
        }
        if (hot && closable && in.wasKeyPressed(VK_MBUTTON)) { // the middle button closes it, as in a browser
            closeTab(i);
            return;
        }
        if (hot && in.wasMouseClicked()) {
            if (overClose) {
                closeTab(i);
            } else { // shown at once, and held: dragging moves it
                activateTab(i);
                tabDrag_ = (int)i;
                tabDragX_ = in.mouseX();
                tabDragging_ = false;
            }
            return; // the tabs may have changed
        }
        x += w + gap;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// How a project was left (Session)
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr const char* kTabKinds[] = {"scene", "project", "rune", "template", "translations"}; // in the order of Workspace
constexpr double kSessionSeconds = 5;
} // namespace

Editor::Session Editor::currentSession() const {
    Session now;
    for (const DocTab& tab : tabs_) now.tabs.push_back({tab.kind, tab.name});
    if (activeTab_ < now.tabs.size()) now.active = now.tabs[activeTab_];
    for (const auto& window : tabWindows_) now.windows.push_back(window->rune);
    if (scene_) now.scene = scene_->name;
    now.assetTab = assetTabKey(assetTab_);
    now.assetFolder = assetFolder_;
    if (now.active.kind == Workspace::Templates) now.weights = sharesShown_;
    return now;
}

void Editor::keepSession() {
    // (by the name it was loaded or saved with: one only typed is not yet its name)
    if (page_ == Page::Editor && !savedName_.empty() && !project_.name.empty()) sessions_[savedName_] = currentSession();
}

void Editor::openSessionScene(const Session& session) {
    const std::vector<std::string> scenes = listScenes(project_.name, project_.map);
    const bool there = std::ranges::find(scenes, session.scene) != scenes.end();
    if (const std::string& name = there ? session.scene : project_.map; !name.empty()) openScene(name, false);
}

void Editor::showSession(const Session& session) {
    if (session.tabs.empty()) return;
    // What is gone since (renamed or deleted outside the editor) is left out
    const auto there = [this](const Session::Tab& tab) {
        return tab.kind == Workspace::Logic ? project_.findRune(tab.name) != nullptr
               : tab.kind == Workspace::Templates ? project_.templateIndex(tab.name) >= 0 : true;
    };
    const std::string message = status_;
    const double      until = statusUntil_;
    for (const std::string& rune : session.windows) {
        if (!project_.findRune(rune)) continue;
        openTab(Workspace::Logic, rune);
        detachTab(activeTab_); // (into the bar if it gets no window)
    }
    status_ = message, statusUntil_ = until; // (nobody asked for these windows just now)
    for (const Session::Tab& tab : session.tabs)
        if (there(tab)) openTab(tab.kind, tab.name);
    // In their order: each one to the end, from the first to the last. The project stays first
    for (const Session::Tab& tab : session.tabs)
        for (size_t i = 1; i < tabs_.size(); ++i)
            if (tabs_[i].kind == tab.kind && tabs_[i].name == tab.name) {
                moveTab(i, tabs_.size() - 1);
                break;
            }
    openTab(there(session.active) ? session.active.kind : Workspace::Scene, there(session.active) ? session.active.name : std::string());
    const std::vector<std::string> fields = shareFields();
    if (workspace_ == Workspace::Templates && std::ranges::find(fields, session.weights) != fields.end()) openShares(session.weights);
    for (int i = 0; i < (int)AssetTab::Count; ++i)
        if (session.assetTab == assetTabKey((AssetTab)i)) assetTab_ = (AssetTab)i;
    if (assetFolderThere(session.assetFolder)) assetFolder_ = session.assetFolder;
}

void Editor::updateSession() {
    if (options_.maxFrames > 0 || opening() || time_ < sessionAt_) return; // (test runs write nothing on their own)
    sessionAt_ = time_ + kSessionSeconds;
    Session now = currentSession();
    if (now == sessionSaved_) return;
    sessionSaved_ = std::move(now);
    saveSettings();
}

// "session PROJECT<tab>WHAT<tab>VALUE", one line for everything that is not as in a new project
std::string Editor::sessionLines(const std::string& project, const Session& session) const {
    std::string lines;
    const auto line = [&](std::string_view what, const std::string& value) {
        if (!value.empty()) lines += std::format("session {}\t{}\t{}\n", project, what, value);
    };
    for (const Session::Tab& tab : session.tabs)
        line(tab == session.active ? "active-tab" : "tab", kTabKinds[(size_t)tab.kind] + (tab.name.empty() ? "" : " " + tab.name));
    for (const std::string& rune : session.windows) line("window", rune);
    line("scene", session.scene);
    line("asset-tab", session.assetTab);
    line("asset-folder", session.assetFolder);
    line("weights", session.weights);
    return lines;
}

void Editor::readSessionLine(const std::string& value) {
    const size_t a = value.find('\t'), b = a == std::string::npos ? a : value.find('\t', a + 1);
    if (b == std::string::npos) return;
    Session& session = sessions_[value.substr(0, a)];
    const std::string what = value.substr(a + 1, b - a - 1), rest = value.substr(b + 1);
    if (what == "tab" || what == "active-tab") {
        const size_t gap = rest.find(' ');
        for (size_t kind = 0; kind < std::size(kTabKinds); ++kind)
            if (rest.substr(0, gap) == kTabKinds[kind]) {
                session.tabs.push_back({(Workspace)kind, gap == std::string::npos ? std::string() : rest.substr(gap + 1)});
                if (what == "active-tab") session.active = session.tabs.back();
            }
    } else if (what == "window") session.windows.push_back(rest);
    else if (what == "scene") session.scene = rest;
    else if (what == "asset-tab") session.assetTab = rest;
    else if (what == "asset-folder") session.assetFolder = rest;
    else if (what == "weights") session.weights = rest;
}

// Script steps for the tabs (--script): workspace scene|project|logic|templates|translations (logic: the first rune of the project,
// templates: the template chosen last or the first), close-tab (the active one), move-tab POSITION (the active one),
// detach-tab (the active rune tab into its own window; a test run with --screenshot F also writes F.window.bmp),
// dock-tab (the first tab window back), tab-menu, session (how the project would be left now, into the log: as the lines
// of the settings, written and read once)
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
            openTab(w[1] == "project" ? Workspace::Project : w[1] == "translations" ? Workspace::Translations : Workspace::Scene);
        }
    } else if (w[0] == "close-tab") {
        closeTab(activeTab_);
    } else if (w[0] == "detach-tab") { // the active rune tab into a window of its own
        detachTab(activeTab_);
    } else if (w[0] == "dock-tab") { // the first tab window back into the main window
        dockTabWindow(0, true);
    } else if (w[0] == "session") {
        std::istringstream lines(sessionLines(savedName_, currentSession()));
        sessions_.erase(savedName_);
        for (std::string line; std::getline(lines, line);) {
            logInfo("Editor: {}", line);
            readSessionLine(line.substr(line.find(' ') + 1));
        }
        logInfo("Editor: session {}", sessions_[savedName_] == currentSession() ? "read back the same" : "READ BACK DIFFERENTLY");
    } else if (w[0] == "tab-menu") { // the right click menu of the active tab
        tabMenu(activeTab_);
    } else if (w[0] == "move-tab" && w.size() > 1) { // move-tab POSITION: the active tab to this place (1 = after the project)
        const int to = std::atoi(w[1].c_str());
        if (to >= 1) moveTab(activeTab_, std::min((size_t)to, tabs_.size() - 1));
    } else {
        return false;
    }
    return true;
}
