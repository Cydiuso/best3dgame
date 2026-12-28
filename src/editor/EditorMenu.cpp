// Menu of the title bar ("Project") and the options of the editor – see Editor.h.
#include <algorithm>
#include <cmath>
#include <format>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

namespace {
constexpr float kItemH = 26, kMenuMinW = 250; // units
constexpr float kItemIconX = 12;               // left edge of the icon of an item
constexpr float kItemTextX = kItemIconX + kIconSize + 10; // its label begins behind the icon

std::string utf8Of(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Menu
// ---------------------------------------------------------------------------------------------------------------------
std::vector<Editor::MenuItem> Editor::menuItems() const {
    std::vector<MenuItem> items;
    const bool open = page_ == Page::Editor;
    if (open) {
        const bool unsaved = projectDirty_ || (scene_ && changed_);
        items.push_back({.label = tr("Save"), .key = "Ctrl+S", .icon = Icon::Save, .action = MenuAction::Save,
                         .enabled = unsaved});
        items.push_back({.label = tr("Undo"), .key = "Ctrl+Z", .action = MenuAction::Undo, .enabled = !undo_.empty()});
        items.push_back({.label = tr("Redo"), .key = "Ctrl+Y", .action = MenuAction::Redo, .enabled = !redo_.empty()});
        items.push_back({.label = tr("Search in the project"), .key = "Ctrl+Shift+F", .icon = Icon::Search, .action = MenuAction::Search});
        items.push_back({.separator = true});
        items.push_back({.label = tr("Play"), .key = "F5", .icon = Icon::Play, .action = MenuAction::Play});
        items.push_back({.separator = true});
        items.push_back({.label = tr("Project selection ..."), .icon = Icon::Projects, .action = MenuAction::Projects});
    }
    // The projects opened last (without the open one), at most five
    int listed = 0;
    for (const std::string& name : recent_) {
        if ((open && name == project_.name) || listed == 5) continue;
        if (listed++ == 0) items.push_back({.label = tr("Opened last"), .heading = true});
        items.push_back({.label = name, .icon = Icon::Project, .action = MenuAction::Recent, .project = name});
    }
    if (!items.empty()) items.push_back({.separator = true}); // (nothing above it: start page without recent projects)
    if (open)
        items.push_back({.label = tr("Show the folder of the project"), .icon = Icon::Folder, .action = MenuAction::Folder});
    if (open) items.push_back({.label = tr("Export game ..."), .action = MenuAction::Export});
    items.push_back({.label = tr("Options ..."), .icon = Icon::Options, .action = MenuAction::Options});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Quit"), .icon = Icon::Quit, .action = MenuAction::Quit});
    for (MenuItem& item : items) item.key = shortcutText(std::move(item.key));
    return items;
}

void Editor::menuLayout(const std::vector<MenuItem>& items, float& w, float& h) const {
    const float S = s();
    w = kMenuMinW * S;
    h = 8 * S;
    for (const MenuItem& item : items) {
        h += (item.separator ? 9 : item.heading ? 22 : kItemH) * S;
        if (item.separator) continue;
        const float keyW = item.key.empty() ? 0 : Overlay::textWidth(item.key, S * 0.9f) + 28 * S;
        w = std::max(w, Overlay::textWidth(item.label, S, item.heading ? FontStyle::Bold : FontStyle::Regular) +
                            (kItemTextX + 18) * S + keyW);
    }
    w = std::min(w, (float)window_->clientWidth() - 4 * S);
}

// First thing in the frame: the open menu reads the mouse and the keys, then hides them from everything below it
void Editor::updateMenu() {
    if (!menuOpen_) return;
    Input& in = window_->input();
    const float S = s(), mx = in.mouseX(), my = in.mouseY(), top = titleBottom();
    const std::vector<MenuItem> items = menuItems();
    float w, h;
    menuLayout(items, w, h);
    menuHot_ = -1;
    float y = top + 4 * S;
    for (size_t i = 0; i < items.size(); ++i) {
        const float ih = (items[i].separator ? 9 : items[i].heading ? 22 : kItemH) * S;
        if (items[i].action != MenuAction::None && items[i].enabled && mx >= 0 && mx < w && my >= y && my < y + ih)
            menuHot_ = (int)i;
        y += ih;
    }
    const bool   clicked = in.wasMouseClicked() || in.wasRightClicked();
    const bool   escape = in.wasKeyPressed(VK_ESCAPE);
    const bool   inside = mx >= 0 && mx < w && my >= top && my < top + h;
    in.swallowFrame();
    if (escape || (clicked && menuHot_ < 0 && !inside)) { // also a click on the button in the title bar: it closes it
        menuOpen_ = false;
    } else if (clicked && menuHot_ >= 0) {
        menuOpen_ = false;
        runMenu(items[(size_t)menuHot_]);
    }
}

// Last thing in the frame: above everything else
void Editor::drawMenu() {
    if (!menuOpen_) return;
    const float S = s(), top = titleBottom(), line = std::max(1.0f, std::round(S));
    const std::vector<MenuItem> items = menuItems();
    float w, h;
    menuLayout(items, w, h);
    overlay_->rect(3 * S, top + 3 * S, w, h, 0x00000050); // a hint of a shadow sets it off from the areas below
    overlay_->rect(0, top - line, w, h + line, th().header);
    overlay_->outline(0, top - line, w, h + line, line, th().ui.fieldBorder);
    float y = top + 4 * S;
    for (size_t i = 0; i < items.size(); ++i) {
        const MenuItem& item = items[i];
        if (item.separator) {
            overlay_->rect(10 * S, y + 4 * S, w - 20 * S, line, th().ui.fieldBorder);
            y += 9 * S;
            continue;
        }
        if (item.heading) {
            overlay_->text(12 * S, y + 4 * S, item.label, th().textDim, S * 0.9f, false, FontStyle::Bold);
            y += 22 * S;
            continue;
        }
        const float ih = kItemH * S, textY = y + (ih - Overlay::lineHeight(S)) * 0.5f;
        const bool  hot = (int)i == menuHot_;
        if (hot) overlay_->rect(line, y, w - 2 * line, ih, th().selection);
        const float keyW = item.key.empty() ? 0 : Overlay::textWidth(item.key, S * 0.9f);
        // Disabled: icon and label pale (the dim color once more at half strength for the icon)
        const uint32_t color = item.enabled ? th().text : th().textDim;
        if (item.icon != Icon::Count)
            iconCentered(item.icon, (kItemIconX + kIconSize * 0.5f) * S, y + ih * 0.5f,
                         item.enabled ? (hot ? th().text : th().textDim) : ((th().textDim & 0xFFFFFF00u) | 0x80));
        overlay_->text(kItemTextX * S, textY, fitText(item.label, w - (kItemTextX + 18) * S - keyW, S), color, S, false);
        if (!item.key.empty()) overlay_->text(w - 14 * S - keyW, textY + S, item.key, th().textDim, S * 0.9f, false);
        y += ih;
    }
}

void Editor::runMenu(const MenuItem& item) {
    switch (item.action) {
    case MenuAction::Save: saveAll(); break;
    case MenuAction::Undo: undo(); break;
    case MenuAction::Redo: redo(); break;
    case MenuAction::Search:
        optionsOpen_ = exportOpen_ = false;
        openSearch({});
        break;
    case MenuAction::Play: play(); break;
    case MenuAction::Projects:
        optionsOpen_ = exportOpen_ = false;
        closeProject();
        break;
    case MenuAction::Recent:
        // Another project: the open one must be saved, or the click repeated to discard its changes
        if (page_ == Page::Editor && (projectDirty_ || (scene_ && changed_)) &&
            !confirmed("open-recent " + item.project,
                       tr("Unsaved changes - save first (Ctrl+S), or choose the project again to discard them")))
            break;
        optionsOpen_ = exportOpen_ = false;
        changed_ = projectDirty_ = false;
        openProject(item.project);
        break;
    case MenuAction::Folder: showProjectFolder(); break;
    case MenuAction::Export: openExport(); break;
    case MenuAction::Options:
        optionsOpen_ = true;
        exportOpen_ = false;
        optionsScroll_ = 0;
        ui_->focus(-1);
        break;
    case MenuAction::Quit: window_->requestClose(); break;
    case MenuAction::None: break;
    }
}

// Opens the folder of the project in the file manager of the system (there the models of the templates belong, and
// the files can be copied or sent on). A project never saved has no folder yet
void Editor::showProjectFolder() { showFolder(projectDirFor(project_.name)); }

void Editor::showFolder(const std::filesystem::path& dir) {
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        say(tr("The project has no folder yet - save it first"));
        return;
    }
#ifdef _WIN32
    const std::filesystem::path program = findProgram("explorer.exe");
#else
    const std::filesystem::path program = findProgram("xdg-open");
#endif
    std::string error;
    processRunning(folderProcess_); // clean up the one from last time
    if (program.empty() || !startProcess(program, {utf8Of(dir)}, userDataDir() / "editor" / "open.log", folderProcess_, error))
        say(trf("The folder is {}", utf8Of(dir)), 10); // no file manager found: at least name the place
    else say(trf("Folder opened: {}", utf8Of(dir)));
}

// ---------------------------------------------------------------------------------------------------------------------
// Graphics of the scene in the editor
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr int kRenderScales[] = {Renderer::kAutoRenderScale, 50, 60, 70, 80, 90, 100}; // percent, automatic first
} // namespace

const char* Editor::gfxName(Gfx g) {
    static constexpr const char* kNames[kGfxCount] = {"gfx-shadows", "gfx-antialiasing", "gfx-render-scale", "gfx-reflections",
                                                      "gfx-clouds",  "gfx-light-shafts", "gfx-bloom",        "gfx-occlusion"};
    return kNames[g];
}

int Editor::gfxLevels(Gfx g) const {
    switch (g) {
    case GfxShadows: return 4; // off, shadow maps low, shadow maps, ray tracing
    case GfxMsaa: return 3;    // off, 2x, 4x
    case GfxScale: return (int)std::size(kRenderScales);
    case GfxReflections:
    case GfxClouds:
    case GfxShafts: return 3;
    default: return 2;
    }
}

int Editor::gfxLevel(Gfx g) const {
    switch (g) {
    case GfxShadows:
        return renderer_.shadowMode() == ShadowMode::Off   ? 0
               : renderer_.shadowMode() == ShadowMode::Ray ? 3
               : renderer_.lowShadowDetail()               ? 1
                                                           : 2;
    case GfxMsaa: return renderer_.msaaSamples() >= 4 ? 2 : renderer_.msaaSamples() >= 2 ? 1 : 0;
    case GfxScale:
        for (int i = 0; i < (int)std::size(kRenderScales); ++i)
            if (kRenderScales[i] == renderer_.renderScale()) return i;
        return (int)std::size(kRenderScales) - 1;
    case GfxReflections: return (int)renderer_.reflections();
    case GfxClouds: return (int)renderer_.cloudQuality();
    case GfxShafts: return (int)renderer_.lightShafts();
    case GfxBloom: return renderer_.bloom() ? 1 : 0;
    case GfxOcclusion: return renderer_.ambientOcclusion() ? 1 : 0;
    default: return 0;
    }
}

void Editor::setGfxLevel(Gfx g, int level) {
    level = std::clamp(level, 0, gfxLevels(g) - 1);
    switch (g) {
    case GfxShadows:
        renderer_.setLowShadowDetail(level == 1);
        renderer_.setShadowMode(level == 0 ? ShadowMode::Off : level == 3 ? ShadowMode::Ray : ShadowMode::Map);
        // Painted while ray tracing was off: its mesh of the terrain catches up now
        if (terrainShadowStale_ && world_ && renderer_.shadowMode() == ShadowMode::Ray) {
            renderer_.uploadTerrainShadowMesh(world_->buildTerrainShadowMesh());
            terrainShadowStale_ = false;
        }
        break;
    case GfxMsaa: renderer_.setMsaaSamples(1 << level); break;
    case GfxScale: renderer_.setRenderScale(kRenderScales[level]); break;
    case GfxReflections: renderer_.setReflections((Reflections)level); break;
    case GfxClouds: renderer_.setCloudQuality((CloudQuality)level); break;
    case GfxShafts: renderer_.setLightShafts((LightShafts)level); break;
    case GfxBloom: renderer_.setBloom(level != 0); break;
    case GfxOcclusion: renderer_.setAmbientOcclusion(level != 0); break;
    default: break;
    }
    gfx_[g] = gfxLevel(g); // what the renderer made of it (ray tracing or 4x may not exist on this GPU)
}

std::string Editor::gfxText(Gfx g) const {
    const int level = gfxLevel(g);
    static const char* kThree[] = {trKey("off"), trKey("simple"), trKey("high")};
    static const char* kQuality[] = {trKey("low"), trKey("medium"), trKey("high")};
    static const char* kShadows[] = {trKey("off"), trKey("Shadow maps low"), trKey("Shadow maps"), trKey("Ray tracing")};
    switch (g) {
    case GfxShadows: return tr(kShadows[level]);
    case GfxMsaa: return level == 0 ? tr("off") : std::format("{}x", 1 << level);
    case GfxScale:
        return kRenderScales[level] == Renderer::kAutoRenderScale ? trf("automatic ({} %)", renderer_.effectiveRenderScale())
                                                                  : std::format("{} %", kRenderScales[level]);
    case GfxClouds: return tr(kQuality[level]);
    default: return tr(kThree[level]);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Options
// ---------------------------------------------------------------------------------------------------------------------
void Editor::drawOptionsPage() {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight(), top = titleBottom();
    const float line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    if (!ui_->typing() && in.wasKeyPressed(VK_ESCAPE)) optionsOpen_ = false;

    // With a scene open: the settings as a column on the left, the scene keeps running next to it. Otherwise the
    // column in the middle of the window
    const bool live = page_ == Page::Editor && scene_ && world_ && !thumbnailsPending();
    const float colW = std::min(W - 40 * S, 470 * S);
    const float colX = live ? 0 : std::round((W - colW) * 0.5f);
    optionsWidth_ = live ? colW : 0;
    if (live) {
        buildSceneMeshes();
        overlay_->rect(0, top, colW, H - top, th().panel);
        overlay_->rect(colW - line, top, line, H - top, th().border);
        const std::string note = tr("The scene as the settings on the left draw it");
        const float nw = Overlay::textWidth(note, S * 0.9f) + 20 * S;
        overlay_->rect(colW + 12 * S, top + 12 * S, nw, 22 * S, (th().header & 0xFFFFFF00u) | 0xD8);
        overlay_->text(colW + 22 * S, top + 15 * S, note, th().text, S * 0.9f, false);
    } else {
        overlay_->rect(0, top, W, H - top, th().window);
        overlay_->rect(colX, top, colW, H - top, th().panel);
        overlay_->rect(colX, top, line, H - top, th().border);
        overlay_->rect(colX + colW - line, top, line, H - top, th().border);
    }

    // Fixed head: title and the way back
    const float x = colX + 18 * S, w = colW - 36 * S - line;
    overlay_->text(x, top + 16 * S, tr("Options"), th().text, 1.5f * S, true, FontStyle::Bold);
    const std::string back = "\xC2\xAB " + tr("Back"); // «
    const float backW = Overlay::textWidth(back, S, FontStyle::Bold) + 28 * S;
    if (ui_->button(back, x + w - backW, top + 16 * S, backW, 26 * S)) optionsOpen_ = false;
    const float listTop = top + 58 * S, listBottom = H - 34 * S;
    overlay_->rect(colX + line, listTop - line, colW - 2 * line, line, th().border);

    // Rows below it: what does not fit is reached with the mouse wheel (a large interface on a small window)
    const float rh = kRowH * 1.15f * S, rg = 7 * S;
    float y = listTop + 12 * S - optionsScroll_;
    auto visible = [&](float height) { return y >= listTop && y + height <= listBottom; };
    auto heading = [&](std::string_view text) {
        if (visible(20 * S)) overlay_->text(x, y, text, th().accent, S, true, FontStyle::Bold);
        y += 24 * S;
    };
    auto choice = [&](std::string_view label, std::string_view value, int at, int count) {
        const int step = visible(rh) ? ui_->choice(label, value, x, y, w, rh, at, count) : 0;
        y += rh + rg;
        return step == 0 ? at : std::clamp(at + step, 0, count - 1);
    };
    auto check = [&](std::string_view label, bool value, float cx, float cw) {
        return visible(rh) && ui_->checkbox(label, value, cx, y, cw, rh) ? !value : value;
    };
    auto button = [&](std::string_view label) {
        const bool clicked = visible(rh) && ui_->button(label, x, y, w, rh);
        y += rh + rg;
        return clicked;
    };
    auto note = [&](std::string_view text) {
        const float height = 2 * Overlay::lineHeight(S * 0.9f) + 6 * S; // room for two lines
        if (visible(height)) wrappedText(*overlay_, x, y, w, text, th().textDim, S * 0.9f);
        y += height;
    };

    heading(tr("Interface"));
    {
        const std::span<const EditorTheme> themes = editorThemes();
        const int at = (int)(theme_ - themes.data());
        if (const int next = choice(tr("Theme"), tr(th().name), at, (int)themes.size()); next != at) {
            themeKey_ = themes[(size_t)next].key;
            applyTheme(themeKey_);
            saveSettings();
        }
        const std::vector<Language>& all = languages();
        int lang = 0;
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i].code == currentLanguage()) lang = (int)i;
        if (const int next = choice(tr("Language"), all[(size_t)lang].name, lang, (int)all.size()); next != lang) {
            language_ = all[(size_t)next].code;
            setLanguage(language_);
            windowDocument_ = "\x01"; // the window title names the project in the new language
            saveSettings();
            refreshProjects(); // the texts of its rows
        }
        // Size of everything (100 % = one unit per pixel, times the scale of the display), and of the text alone (the
        // rows keep their height: more than 125 % does not fit)
        const int sizeAt = (uiScalePercent_ - kMinUiScale) / 10, sizes = (kMaxUiScale - kMinUiScale) / 10 + 1;
        if (const int next = choice(tr("Interface size"), std::format("{} %", uiScalePercent_), sizeAt, sizes); next != sizeAt) {
            uiScalePercent_ = kMinUiScale + next * 10;
            saveSettings();
        }
        static constexpr int kFonts[] = {80, 90, 100, 110, 125};
        int fontAt = 2;
        for (int i = 0; i < 5; ++i)
            if (kFonts[i] == fontPercent_) fontAt = i;
        if (const int next = choice(tr("Font size"), std::format("{} %", fontPercent_), fontAt, 5); next != fontAt) {
            fontPercent_ = kFonts[next];
            Overlay::setTextScale((float)fontPercent_ / 100.0f);
            saveSettings();
        }
        if (button(tr("Reset the sizes of the areas"))) {
            resetSizes();
            saveSettings();
            say(tr("All areas have their original size again"));
        }
    }
    y += 10 * S;

    // What the renderer does for the scene in the middle of the editor. Lower levels keep a large scene fluid while
    // building; the game has its own settings
    heading(tr("Preview (the scene in the editor)"));
    {
        struct Row {
            Gfx         g;
            const char* label;
        };
        static const Row kRows[] = {{GfxShadows, trKey("Shadows")},          {GfxMsaa, trKey("Antialiasing")},
                                    {GfxScale, trKey("Render resolution")}, {GfxReflections, trKey("Water reflection")},
                                    {GfxClouds, trKey("Clouds")},           {GfxShafts, trKey("Light shafts")}};
        bool changedGraphics = false;
        for (const Row& row : kRows) {
            const int at = gfxLevel(row.g);
            if (const int next = choice(tr(row.label), gfxText(row.g), at, gfxLevels(row.g)); next != at) {
                setGfxLevel(row.g, next);
                changedGraphics = true;
            }
        }
        const float half = (w - 6 * S) * 0.5f;
        if (const bool on = renderer_.bloom(); check(tr("Bloom"), on, x, half) != on) {
            setGfxLevel(GfxBloom, on ? 0 : 1);
            changedGraphics = true;
        }
        if (const bool on = renderer_.ambientOcclusion(); check(tr("Occlusion"), on, x + half + 6 * S, half) != on) {
            setGfxLevel(GfxOcclusion, on ? 0 : 1);
            changedGraphics = true;
        }
        y += rh + rg;
        if (changedGraphics) saveSettings();
        note(tr("Only for the picture in the editor. The game has its own options; \"Play\" starts it with those."));
    }
    y += 10 * S;

    heading(tr("Start"));
    if (const bool before = openLastAtStart_; check(tr("Open the last project at the start"), before, x, w) != before) {
        openLastAtStart_ = !before;
        saveSettings();
    }
    y += rh + rg;
    if (button(tr("Render the previews of the assets anew"))) {
        if (page_ == Page::Editor) {
            say(tr("The previews are rendered while no project is open - go to the project selection first"), 6);
        } else if (!thumbnailsPending()) {
            std::fill(hasThumb_.begin(), hasThumb_.end(), false);
            queueAllThumbnails();
            optionsOpen_ = false; // the project selection shows how far they are
        }
    }
    y += 6 * S;

    // Scrolling: as far as the rows reach
    const float contentH = y + optionsScroll_ - listTop, room = listBottom - listTop;
    scrollArea(optionsScroll_, contentH, colX, listTop, colW - line, room);

    // Foot: message, otherwise where the settings lie
    overlay_->rect(colX + line, listBottom, colW - 2 * line, line, th().border);
    const bool message = time_ < statusUntil_ && !status_.empty();
    // (the path shortened at the front so that the sentence around it stays whole)
    const float pathRoom = w - Overlay::textWidth(tr("Saved in {}"), S * 0.9f);
    const std::string foot = message ? fitText(status_, w, S * 0.9f)
                                     : trf("Saved in {}", fitPath(utf8Of(userDataDir() / "editor" / "panels.txt"), pathRoom, S * 0.9f));
    overlay_->text(x, listBottom + (H - listBottom - Overlay::lineHeight(S * 0.9f)) * 0.5f, foot,
                  message ? th().accent : th().textDim, S * 0.9f);
}
