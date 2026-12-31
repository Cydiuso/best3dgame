// Frame of the editor window: title bar, main bar, status bar, the draggable edges between areas and the settings
// file. See Editor.h for the layout.
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <format>
#include <fstream>
#include <sstream>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

// Wrap text onto several lines (at spaces); returns the height
float wrappedText(Overlay& o, float x, float y, float width, std::string_view text, uint32_t color, float scale) {
    const float line = Overlay::lineHeight(scale) + 2 * scale;
    float used = 0;
    std::string current;
    std::istringstream words{std::string(text)};
    for (std::string word; words >> word;) {
        const std::string candidate = current.empty() ? word : current + " " + word;
        if (!current.empty() && Overlay::textWidth(candidate, scale) > width) {
            o.text(x, y + used, current, color, scale);
            used += line;
            current = word;
        } else {
            current = candidate;
        }
    }
    if (!current.empty()) {
        o.text(x, y + used, current, color, scale);
        used += line;
    }
    return used;
}

std::string fitPath(std::string_view path, float maxWidth, float scale) {
    std::string_view shown = path;
    if (Overlay::textWidth(shown, scale) <= maxWidth) return std::string(shown);
    while (!shown.empty() && Overlay::textWidth("..." + std::string(shown), scale) > maxWidth) {
        size_t pos = 0;
        nextCodepoint(shown, pos);
        shown.remove_prefix(pos);
    }
    return "..." + std::string(shown);
}

std::string fitText(std::string_view text, float maxWidth, float scale, FontStyle style) {
    return Overlay::fitted(text, maxWidth, scale, style);
}

// Scale of the interface (pixels per unit). A fixed size as in other tools: the scale of the display times the option
// "Interface size" – a larger window shows more, it does not make the widgets larger. Only a window too small for the
// layout (kMinLayoutW x kMinLayoutH units) shrinks it
float Editor::s() const {
    constexpr float kMinLayoutW = 900, kMinLayoutH = 520;
    const float H = (float)window_->clientHeight(), W = (float)window_->clientWidth();
    const float wanted = displayScale_ * (float)uiScalePercent_ / 100.0f;
    return std::max(0.4f, std::min({wanted, W / kMinLayoutW, H / kMinLayoutH}));
}
// (a tab window has the title bar of the system: its content begins at the top with its own strip)
float Editor::titleBottom() const { return drawingWindow_ ? 0.0f : std::round(kTitleH * s()); }
float Editor::contentTop() const { return titleBottom() + std::round(kBarH * s()); }
// (the search in the project takes the lower end of every workspace)
float Editor::contentBottom() const { return (float)window_->clientHeight() - std::round(kStatusBarH * s()) - searchHeight(); }
float Editor::viewLeft() const { return std::round(size_[SceneLeft] * s()); }
float Editor::viewRight() const { return (float)window_->clientWidth() - std::round(size_[SceneRight] * s()); }
float Editor::viewTop() const { return contentTop() + std::round(kViewBarH * s()); }
float Editor::viewBottom() const { return contentBottom() - std::round(size_[SceneBottom] * s()); }

// ---------------------------------------------------------------------------------------------------------------------
// Draggable edges
// ---------------------------------------------------------------------------------------------------------------------
const char* Editor::sizeName(Size size) {
    static constexpr const char* kNames[kSizeCount] = {"scene-left",     "scene-right",    "scene-bottom",
                                                       "logic-left",     "logic-right",    "logic-problems",
                                                       "logic-variables", "templates-list", "templates-values",
                                                       "assets-tree",    "search-panel",   "scripts-list"};
    return kNames[size];
}

void Editor::resetSizes() {
    static constexpr float kDefaults[kSizeCount] = {230, 270, 150, 230, 290, 96, 210, 230, 440, 170, 210, 200}; // order of Size
    std::copy(std::begin(kDefaults), std::end(kDefaults), std::begin(size_));
}

void Editor::beginDividers() {
    dividerHot_ = -1;
    if (scrollDrag_ && scrollDragWindow_ == drawingWindow_ && !window_->input().isMouseDown()) scrollDrag_ = nullptr;
}

void Editor::divider(Size which, bool vertical, float edge, float from, float to, float grows, float lo, float hi) {
    const Input& in = window_->input();
    const float  S = s(), across = vertical ? in.mouseX() : in.mouseY(), along = vertical ? in.mouseY() : in.mouseX();
    float&       size = size_[which];
    hi = std::max(lo, hi);
    if (dividerDrag_ == which) {
        if (!in.isMouseDown()) {
            dividerDrag_ = -1;
            saveSettings();
        } else {
            size += grows * ((across - dividerGrab_) - edge) / S; // edge is where the size of this frame puts it
        }
    }
    size = std::clamp(size, lo, hi);
    const bool free = dividerDrag_ < 0 && dividerHot_ < 0 && !looking_ && gizmoDrag_ == Handle::None &&
                      logicDrag_ == LogicDrag::None;
    // (not while the mouse is held for something else: a slider dragged across an edge must not light it up)
    const bool hot = dividerDrag_ == which || (free && (!in.isMouseDown() || in.wasMouseClicked()) &&
                                               std::abs(across - edge) <= kGrip && along >= from && along < to);
    if (!hot) return;
    dividerHot_ = which;
    dividerVertical_ = vertical;
    const float t = std::max(2.0f, 3 * S);
    if (vertical) dividerRect_[0] = edge - t * 0.5f, dividerRect_[1] = from, dividerRect_[2] = t, dividerRect_[3] = to - from;
    else dividerRect_[0] = from, dividerRect_[1] = edge - t * 0.5f, dividerRect_[2] = to - from, dividerRect_[3] = t;
    if (dividerDrag_ < 0 && in.wasMouseClicked()) {
        dividerDrag_ = which;
        dividerGrab_ = across - edge;
        ui_->focus(-1);
    }
}

void Editor::drawDividers() {
    if (dividerHot_ < 0) return;
    overlay_->rect(dividerRect_[0], dividerRect_[1], dividerRect_[2], dividerRect_[3],
                  dividerDrag_ >= 0 ? th().accent : th().splitter);
}

// ---------------------------------------------------------------------------------------------------------------------
// Scrolling areas
// ---------------------------------------------------------------------------------------------------------------------
float Editor::scrollArea(float& scroll, float content, float x, float y, float w, float h, float wheelStep) {
    const Input& in = window_->input();
    const float  S = s(), most = std::max(0.0f, content - h); // how far it goes
    const bool   dragging = scrollDrag_ && scrollDragWindow_ == drawingWindow_;
    const bool   over = !dragging && !dividerBusy() && !looking_ && in.mouseX() >= x && in.mouseX() < x + w &&
                      in.mouseY() >= y && in.mouseY() < y + h;
    if (over) scroll -= in.wheel() * (wheelStep > 0 ? wheelStep : std::max(3 * kRowH * S, h * 0.2f));
    scroll = std::clamp(scroll, 0.0f, most);
    if (most < 1 || h < 1) return 0;

    // The thumb is as long as the share that is visible, but never too small to grab
    const float barW = std::round(kScrollBarW * S), barX = x + w - barW;
    const float thumbH = std::min(h, std::max(h * h / content, 28 * S)), travel = std::max(1.0f, h - thumbH);
    const bool  overBar = over && in.mouseX() >= barX;
    if (overBar && in.wasMouseClicked()) {
        const float onThumb = in.mouseY() - (y + travel * scroll / most);
        scrollGrab_ = onThumb >= 0 && onThumb < thumbH ? onThumb : thumbH * 0.5f; // (beside it: its middle comes here)
        scrollDrag_ = &scroll;
        scrollDragWindow_ = drawingWindow_;
        ui_->focus(-1);
    }
    const bool held = scrollDrag_ == &scroll && scrollDragWindow_ == drawingWindow_;
    if (held) scroll = std::clamp((in.mouseY() - scrollGrab_ - y) / travel * most, 0.0f, most);

    const float inset = std::max(1.0f, std::round(2 * S));
    overlay_->rect(barX, y, barW, h, th().window);
    overlay_->rect(barX + inset, y + travel * scroll / most, barW - 2 * inset, thumbH,
                  held ? th().accent : overBar ? th().textDim : (th().textDim & 0xFFFFFF00u) | 0x90);
    return barW;
}

// ---------------------------------------------------------------------------------------------------------------------
// Settings (userDataDir()/editor/panels.txt)
// ---------------------------------------------------------------------------------------------------------------------
namespace {
std::filesystem::path settingsFile() { return userDataDir() / "editor" / "panels.txt"; }
} // namespace

void Editor::loadSettings() {
    std::ifstream in(settingsFile());
    std::string   line;
    while (std::getline(in, line)) {
        // "KEY VALUE"; names (monitor, project) may contain spaces
        const size_t gap = line.find(' ');
        if (gap == std::string::npos) continue;
        std::string       key = line.substr(0, gap);
        const std::string value = line.substr(gap + 1);
        const float       number = std::strtof(value.c_str(), nullptr);
        if (key == "left" || key == "right" || key == "bottom") key = "scene-" + key; // names before the workspaces
        for (int i = 0; i < kSizeCount; ++i)
            if (key == sizeName((Size)i) && number > 0) size_[i] = number;
        if (key == "maximized") startMaximized_ = editorMaximized_ = number != 0;
        else if (key == "editor-size") { // the window of the editor when it is not maximized (pixels)
            int w = 0, h = 0;
            if (std::sscanf(value.c_str(), "%d %d", &w, &h) == 2 && w >= 640 && h >= 400) editorSize_[0] = w, editorSize_[1] = h;
        }
        else if (key == "monitor") startMonitor_ = value;
        else if (key == "language") language_ = value;
        else if (key == "theme") themeKey_ = value;
        else if ((key == "recent" || key == "project") && // "project": the one opened last, before there was a list
                 std::find(recent_.begin(), recent_.end(), value) == recent_.end())
            recent_.push_back(value);
        // ("ui-scale" of older versions was a share of the window height: not taken over)
        else if (key == "interface-size") uiScalePercent_ = std::clamp((int)number, kMinUiScale, kMaxUiScale);
        else if (key == "font-size") fontPercent_ = std::clamp((int)number, 80, 125);
        else if (key == "export-folder") exportFolder_ = value;
        else if (key == "open-last") openLastAtStart_ = number != 0;
        else if (key == "play-mode") {
            for (int i = 0; i < (int)PlayMode::Count; ++i)
                if (value == playModeKey((PlayMode)i)) playMode_ = (PlayMode)i;
        } else if (key == "scene-view") { // PROJECT<tab>2d|3d<tab>SCENE<tab>X Y Z YAW PITCH (radians)
            const size_t tab = value.rfind('\t');
            if (tab == std::string::npos) continue;
            std::istringstream fields(value.substr(tab + 1));
            Scene::EditorView v;
            if (!(fields >> v.x >> v.y >> v.z >> v.yaw >> v.pitch) || !std::isfinite(v.x + v.y + v.z + v.yaw + v.pitch))
                continue;
            const auto where = value.substr(0, tab);
            if (where.find("\t2d\t") != std::string::npos && (v.z < 1 || v.z > 12)) continue;
            sceneViews_[where] = v;
        } else if (key == "rune-view") { // "rune-view PROJECT<tab>RUNE<tab>X Y ZOOM": where a rune was left
            const size_t a = value.find('\t'), b = a == std::string::npos ? a : value.find('\t', a + 1);
            RuneView view;
            if (b != std::string::npos && std::sscanf(value.c_str() + b + 1, "%f %f %d", &view.x, &view.y, &view.zoom) == 3)
                runeViews_[value.substr(0, b)] = {view.x, view.y, std::clamp(view.zoom, 0, (int)std::size(logic_ui::kZooms) - 1)};
        } else if (key == "used") { // "used KEY<tab>VALUE": recently used in drop-down lists, the last first
            const size_t tab = value.find('\t');
            if (tab != std::string::npos) dropUsed_[value.substr(0, tab)].push_back(value.substr(tab + 1));
        } else if (key == "asset-sort") {
            for (int i = 0; i < (int)AssetSort::Count; ++i)
                if (value == assetSortKey((AssetSort)i)) assetSort_ = (AssetSort)i;
        } else if (key == "snap") {
            snapOn_ = number != 0;
        } else if (key == "snap-move" && number > 0) {
            snapMove_ = std::clamp(number, 0.05f, 100.0f);
        } else if (key == "snap-turn" && number > 0) {
            snapTurn_ = std::clamp(number, 1.0f, 180.0f);
        } else if (key == "asset-tab") {
            for (int i = 0; i < (int)AssetTab::Count; ++i)
                if (value == assetTabKey((AssetTab)i)) assetTab_ = (AssetTab)i;
        }
        for (int i = 0; i < kGfxCount; ++i)
            if (key == gfxName((Gfx)i)) gfx_[i] = (int)number;
    }
    if (!recent_.empty()) lastProject_ = recent_.front();
    // Language not chosen in the editor yet: the one of the game (its settings.txt)
    if (language_.empty()) {
        std::ifstream settings(programConfigDir() / "settings.txt");
        while (std::getline(settings, line))
            if (line.starts_with("language=")) language_ = line.substr(9);
    }
}

void Editor::saveSettings() const {
    if (options_.maxFrames > 0) return; // test runs change no settings
    std::error_code ec;
    std::filesystem::create_directories(settingsFile().parent_path(), ec);
    std::ofstream out(settingsFile());
    for (int i = 0; i < kSizeCount; ++i) out << std::format("{} {:.0f}\n", sizeName((Size)i), size_[i]);
    // The window of the editor – while the small window of the project selection is shown, as the editor had it
    const bool maximized = launcherShown_ ? editorMaximized_ : window_->isMaximized();
    int size[2] = {editorSize_[0], editorSize_[1]};
    if (!launcherShown_ && !maximized) size[0] = window_->clientWidth(), size[1] = window_->clientHeight();
    out << std::format("maximized {}\nmonitor {}\neditor-size {} {}\n", maximized ? 1 : 0, window_->monitorName(), size[0],
                       size[1]);
    if (!language_.empty()) out << "language " << language_ << "\n";
    if (!themeKey_.empty()) out << "theme " << themeKey_ << "\n";
    out << std::format("interface-size {}\nfont-size {}\nopen-last {}\nasset-sort {}\nasset-tab {}\n", uiScalePercent_,
                       fontPercent_, openLastAtStart_ ? 1 : 0, assetSortKey(assetSort_), assetTabKey(assetTab_));
    if (!exportFolder_.empty()) out << "export-folder " << exportFolder_ << "\n";
    out << "play-mode " << playModeKey(playMode_) << "\n";
    out << std::format("snap {}\nsnap-move {}\nsnap-turn {}\n", snapOn_ ? 1 : 0, snapMove_, snapTurn_);
    for (int i = 0; i < kGfxCount; ++i)
        if (gfx_[i] >= 0) out << std::format("{} {}\n", gfxName((Gfx)i), gfx_[i]);
    for (const std::string& name : recent_) out << "recent " << name << "\n";
    for (const auto& [where, v] : sceneViews_)
        out << std::format("scene-view {}\t{} {} {} {} {}\n", where, v.x, v.y, v.z, v.yaw, v.pitch);
    std::map<std::string, RuneView> views = runeViews_;
    keepOpenRuneViews(views);
    for (const auto& [where, view] : views) out << std::format("rune-view {}\t{:.0f} {:.0f} {}\n", where, view.x, view.y, view.zoom);
    for (const auto& [listKey, values] : dropUsed_)
        for (const std::string& value : values) out << "used " << listKey << '\t' << value << "\n";
}

// ---------------------------------------------------------------------------------------------------------------------
// Theme, language, messages
// ---------------------------------------------------------------------------------------------------------------------
void Editor::applyTheme(std::string_view key) {
    theme_ = &editorTheme(key);
    ui_->setTheme(theme_->ui);
    overlay_->setShadows(theme_->textShadows);
}

void Editor::say(std::string text, double seconds) {
    status_ = std::move(text);
    statusUntil_ = time_ + seconds;
    logInfo("Editor: {}", status_);
}

bool Editor::confirmed(std::string_view action, std::string_view question) {
    if (confirmAction_ == action && time_ < confirmUntil_) {
        confirmAction_.clear();
        return true;
    }
    confirmAction_ = action;
    confirmUntil_ = time_ + 6;
    say(std::string(question), 6);
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Areas
// ---------------------------------------------------------------------------------------------------------------------
void Editor::panelGround(float x, float y, float w, float h) { overlay_->rect(x, y, w, h, th().panel); }

float Editor::panelHeader(float x, float y, float w, std::string_view title) {
    const float S = s(), h = std::round(kHeaderH * S), line = std::max(1.0f, std::round(S));
    overlay_->rect(x, y, w, h, th().header);
    overlay_->rect(x, y + h - line, w, line, th().border);
    overlay_->text(x + kPad * S, y + (h - line - Overlay::lineHeight(S * 0.9f)) * 0.5f, fitText(title, w - 2 * kPad * S, S * 0.9f, FontStyle::Bold),
                  th().textDim, S * 0.9f, true, FontStyle::Bold);
    return y + h;
}

bool Editor::dropButton(std::string_view label, float x, float y, float maxW, float h, float& w) {
    const float  S = s(), arrow = iconSize(), inner = kButtonPad * S;
    const Input& in = window_->input();
    const std::string shown = fitText(label, maxW - 2 * inner - 3 * S - arrow, S, FontStyle::Bold);
    w = inner + Overlay::textWidth(shown, S, FontStyle::Bold) + 3 * S + arrow + inner - 3 * S;
    const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + h;
    overlay_->rect(x, y, w, h, hot ? th().ui.buttonHot : th().ui.button);
    overlay_->text(x + inner, y + (h - Overlay::lineHeight(S)) * 0.5f, shown, th().text, S, true, FontStyle::Bold);
    iconCentered(Icon::ChevronDown, x + w - inner + 3 * S - arrow * 0.5f, y + h * 0.5f + S, hot ? th().text : th().textDim);
    return hot && in.wasMouseClicked();
}

// ---------------------------------------------------------------------------------------------------------------------
// Title bar
// ---------------------------------------------------------------------------------------------------------------------
// Own title bar at the top edge of the window (the window has no system frame, Window::create ownTitleBar): on the
// left the button of the project menu – it names what is being edited ("*" = unsaved) –, in the middle the name of the
// program, on the right minimize, maximize/restore, close. Dragging the bar between them moves the window, a double
// click maximizes it – the window does that itself (setTitleBarArea).
void Editor::drawTitleBar() {
    const float S = s(), W = (float)window_->clientWidth(), H = titleBottom();
    const float line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    overlay_->rect(0, 0, W, H, th().titleBar);
    overlay_->rect(0, H - line, W, line, th().border); // sets the bar off from the main bar
    const float textY = (H - Overlay::lineHeight(S)) * 0.5f;

    // The menu of the project: only "Project" ("*" = something of it is unsaved, scene or project) – names can be long
    // and would push the bar apart. The name stands in the window's title for the taskbar, on the page Project and
    // under the mouse at the project tab. The scene is named where it is edited ("Scene: NAME" above the picture)
    const bool unsaved = page_ == Page::Editor && (projectDirty_ || (scene_ && changed_));
    const std::string document = tr("Project") + (unsaved ? " *" : "");
    if (const std::string title = page_ == Page::Editor ? trf("Project: {}", project_.name) + (unsaved ? " *" : "") : std::string();
        title != windowDocument_) {
        windowDocument_ = title;
        window_->setTitle(page_ == Page::Editor ? (title + " - best3dgame Editor").c_str() : "best3dgame Editor");
    }
    constexpr int kButtons = 3;
    const float buttonW = std::round(kTitleButtonW * S), buttonsX = W - kButtons * buttonW;

    // Button of the menu: opens it on the press (the menu itself reacts in updateMenu, before everything else)
    const std::string shown = fitText(document, buttonsX * 0.5f - 40 * S, S, FontStyle::Bold);
    const float menuW = std::round(8 * S + Overlay::textWidth(shown, S, FontStyle::Bold) + 3 * S + iconSize() + 5 * S);
    const bool  overMenu = in.mouseX() >= 0 && in.mouseX() < menuW && in.mouseY() >= 0 && in.mouseY() < H;
    if (menuOpen_ || overMenu) overlay_->rect(0, 0, menuW, H - line, th().ui.buttonHot);
    overlay_->text(8 * S, textY, shown, th().text, S, false, FontStyle::Bold);
    // "there is a menu behind it"
    iconCentered(Icon::ChevronDown, menuW - 5 * S - iconSize() * 0.5f, (H - line) * 0.5f + S,
                 menuOpen_ || overMenu ? th().text : th().textDim);
    menuButtonW_ = menuW;
    if (overMenu && in.wasMouseClicked()) {
        menuOpen_ = true;
        menuHot_ = -1;
        ui_->focus(-1);
    }

    // Name of the program in the middle of the window; if that does not fit, between menu and buttons
    const float nameW = Overlay::textWidth("best3dgame Editor", S, FontStyle::Bold);
    const float nameX = std::clamp((W - nameW) * 0.5f, menuW + 16 * S, std::max(menuW + 16 * S, buttonsX - nameW - 8 * S));
    if (nameX + nameW < buttonsX) overlay_->text(nameX, textY, "best3dgame Editor", th().textDim, S, false, FontStyle::Bold);

    // Buttons: act on release over the button that was pressed (a window minimized on the press would never see the
    // release – the mouse would count as held when it comes back)
    const bool maximized = window_->isMaximized();
    int        hot = -1;
    if (in.mouseY() >= 0 && in.mouseY() < H && in.mouseX() >= buttonsX && in.mouseX() < W)
        hot = std::min(kButtons - 1, (int)((in.mouseX() - buttonsX) / buttonW));
    if (in.wasMouseClicked()) titlePressed_ = hot;
    int released = -1;
    if (in.wasMouseReleased()) {
        if (hot == titlePressed_) released = hot;
        titlePressed_ = -1;
    }
    const Icon kIcons[kButtons] = {Icon::Minimize, maximized ? Icon::Restore : Icon::Maximize, Icon::Close};
    for (int i = 0; i < kButtons; ++i) {
        const float bx = buttonsX + (float)i * buttonW;
        const bool  lit = hot == i && (titlePressed_ == -1 || titlePressed_ == i) && !in.isRightMouseDown();
        if (lit) overlay_->rect(bx, 0, buttonW, H, i == kButtons - 1 ? th().closeHot : th().ui.buttonHot);
        const uint32_t color = lit ? (i == kButtons - 1 ? 0xFFFFFFFF : th().text) : th().textDim;
        iconCentered(kIcons[i], bx + buttonW * 0.5f, (H - line) * 0.5f, color);
    }
    if (released == 0) window_->minimize();
    else if (released == 1) window_->toggleMaximized();
    else if (released == 2) window_->requestClose();

    // The window has no frame of the system: a thin line around it sets it off from what lies behind (not maximized)
    if (!maximized) overlay_->outline(0, 0, W, (float)window_->clientHeight(), line, th().border);
    // The strip that moves the window lies between the menu and the window buttons
    window_->setTitleBarArea((int)H, (int)menuW, (int)buttonsX);
}

// ---------------------------------------------------------------------------------------------------------------------
// Main bar: what applies to the whole project. Left its workspaces; right the two actions that always mean the same: save everything, try it in the game.
// ---------------------------------------------------------------------------------------------------------------------
void Editor::drawMainBar() {
    const float S = s(), W = (float)window_->clientWidth(), top = titleBottom(), H = contentTop() - top;
    const float line = std::max(1.0f, std::round(S));
    overlay_->rect(0, top, W, H, th().header);
    overlay_->rect(0, top + H - line, W, line, th().border);
    const float y = top + kBarGap * S, h = H - 2 * kBarGap * S - line;
    float x = 4 * S;
    auto width = [&](std::string_view label) { return Overlay::textWidth(label, S, FontStyle::Bold) + 2 * (kButtonPad + 2) * S; };

    // (the name of the project and the way to the other projects: menu in the title bar)

    // Right: play, left of it save (a dot marks unsaved changes); the tabs take the room before them (EditorTabs.cpp)
    // ... "Play", beside it how it starts the game (and so what F5 does): where and with what. A click there changes it
    const std::string playLabel = game_ ? tr("Stop (Shift+F5)") : tr("Play (F5)"), saveLabel = tr("Save");
    const float joint = std::max(1.0f, std::round(S)), chevronW = std::round(iconSize() + 8 * S);
    const std::string mode = std::format("{}  ·  {}", tr(playModeName(playMode_)), playStartName());
    // (in a narrow window the tabs need the room more)
    const std::string shownMode = fitText(mode, std::min(260 * S, W * 0.2f), S);
    const float arrowW = std::round(8 * S + Overlay::textWidth(shownMode, S) + chevronW);
    float rx = W - 4 * S - arrowW - joint - width(playLabel);
    drawTabs(x, rx - width(saveLabel) - 12 * S);
    if (ui_->button(playLabel, rx, y, width(playLabel), h, true)) {
        if (game_) stopPlayInEditor();
        else play();
    }
    const float ax = rx + width(playLabel) + joint;
    if (ui_->button("", ax, y, arrowW, h, true)) playMenu();
    overlay_->text(ax + 8 * S, y + (h - Overlay::lineHeight(S)) * 0.5f, shownMode, th().ui.onAccent, S, false);
    iconCentered(Icon::ChevronDown, ax + arrowW - chevronW * 0.5f, y + h * 0.5f, th().ui.onAccent);
    if (window_->input().mouseX() >= ax && window_->input().mouseX() < ax + arrowW && window_->input().mouseY() >= y &&
        window_->input().mouseY() < y + h)
        hint_ = trf("How the game starts: {}", mode);
    rx -= width(saveLabel) + 4 * S;
    if (ui_->button(saveLabel, rx, y, width(saveLabel), h)) saveAll();
    if (projectDirty_ || (scene_ && changed_)) {
        const float dot = std::round(5 * S);
        overlay_->rect(rx + width(saveLabel) - dot - 3 * S, y + 3 * S, dot, dot, th().accent);
    }
}

void Editor::drawStatusBar() {
    const float S = s(), W = (float)window_->clientWidth(), y = (float)window_->clientHeight() - std::round(kStatusBarH * S), H = std::round(kStatusBarH * S);
    const float line = std::max(1.0f, std::round(S)), scale = S * 0.9f;
    overlay_->rect(0, y, W, H, th().header);
    overlay_->rect(0, y, W, line, th().border);
    const float textY = y + (H - Overlay::lineHeight(scale)) * 0.5f;
    float room = W - 2 * kPad * S;
    if (!figures_.empty()) {
        const float fw = Overlay::textWidth(figures_, scale);
        overlay_->text(W - kPad * S - fw, textY, figures_, figuresColor_ ? figuresColor_ : th().textDim, scale);
        room -= fw + 24 * S;
    }
    const bool message = time_ < statusUntil_ && !status_.empty();
    overlay_->text(kPad * S, textY, fitText(message ? status_ : hint_, room, scale, message ? FontStyle::Bold : FontStyle::Regular),
                  message ? th().accent : th().textDim, scale, true, message ? FontStyle::Bold : FontStyle::Regular);
}

// ---------------------------------------------------------------------------------------------------------------------
// Save and play: the same in every workspace
// ---------------------------------------------------------------------------------------------------------------------
void Editor::saveAll() {
    wishPicture(PictureWish::Auto); // the view of the scene as the picture of the project (if it is shown)
    const bool scene = scene_ && (changed_ || viewMoved()), project = projectDirty_;
    if (!scene && !project) {
        say(tr("Nothing to save - everything is saved"), 3);
        return;
    }
    if (scene) saveScene();
    if (project && !(scene && changed_)) saveProject(); // after a failed scene its message stays
    if (game_ && !projectDirty_) applyScreenScripts();
}

const char* Editor::playModeName(PlayMode mode) {
    static const char* const kNames[(int)PlayMode::Count] = {trKey("In the editor"), trKey("In a window"),
                                                             trKey("Full screen"), trKey("Online with two players")};
    return kNames[(int)mode];
}

// What the game begins with, as play() decides it: a level or scene that is open, else what the project says
std::string Editor::playStartName() const {
    using Start = Project::PlayStart;
    if (workspace_ == Workspace::Scene && scene_ && !scenesOpen_ &&
        (sceneIsPlan() || (!sceneIsMap() && project_.playStart == Start::Map)))
        return scene_->name;
    return tr(playStartNames[(int)project_.playStart]);
}

const char* Editor::playModeKey(PlayMode mode) {
    static const char* const kKeys[(int)PlayMode::Count] = {"editor", "window", "fullscreen", "two-players"};
    return kKeys[(int)mode];
}

void Editor::playMenu() {
    std::vector<PopupItem> items;
    items.push_back({.label = tr("Start the game")});
    for (int i = 0; i < (int)PlayMode::Count; ++i)
        items.push_back({.label = tr(playModeName((PlayMode)i)), .key = i == (int)playMode_ ? "F5" : "", .run = [this, i] {
                             playMode_ = (PlayMode)i; // the choice is what F5 does from now on
                             saveSettings();
                             play();
                         }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Play starts")});
    using Start = Project::PlayStart;
    for (const Start start : {Start::Map, Start::Title, Start::Save}) {
        if (start == Start::Save && project_.playSave.empty()) continue; // (which one is chosen on the project's page)
        items.push_back({.label = tr(playStartNames[(int)start]), .key = start == project_.playStart ? "F5" : "", .run = [this, start] {
                             if (project_.playStart == start) return;
                             project_.playStart = start;
                             projectChanged();
                         }});
    }
    if (playing()) {
        items.push_back({.separator = true});
        items.push_back({.label = tr("End the game"), .run = [this] {
                             stopPlaying();
                             say(tr("The game was ended"));
                         }});
    }
    openPopup(std::move(items));
}

std::vector<std::string> Editor::playArguments() const {
    std::vector<std::string> args;
    // "In a window" and the two players open in a window even when the game's own setting is fullscreen
    if (playMode_ == PlayMode::Window || playMode_ == PlayMode::TwoPlayers) args.push_back("--windowed");
    // A hidden test run of the editor starts hidden test runs of the game (their output: editor/play*.log)
    if (options_.hidden && options_.maxFrames > 0) args.insert(args.end(), {"--hidden", "--frames", "900"});
    return args;
}

void Editor::stopPlaying() {
    if (game_) stopPlayInEditor();
    stopProcess(playProcess_);
    stopProcess(playSecond_);
    stopProcess(playServer_);
}

bool Editor::playing() {
    if (game_) return true;
    const bool first = processRunning(playProcess_), second = processRunning(playSecond_);
    // The online test is over when both players have left: its server goes too
    if (!first && !second && processRunning(playServer_)) stopProcess(playServer_);
    return first || second;
}

void Editor::play() {
    // A scene that is not the map of the project plays alone (playScene); everything else is the project as a match
    if (workspace_ == Workspace::Scene && scene_ && !scenesOpen_) playScene();
    else playProject();
}
