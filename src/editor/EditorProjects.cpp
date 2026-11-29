// Project selection (the page the editor starts with) and the list of the scenes of the workspace Scene.
//
// As in the project browsers of Unreal, Unity Hub and Godot: first you choose what you work on, everything else –
// scenes, logic, templates – belongs to the open project. A project plays on one scene, its map; the scenes themselves
// lie in one folder shared by all projects (scene/Scene.h), so the list shows all of them and marks the map.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <format>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"
#include "world/WorldSettings.h"

namespace {
constexpr float kMapSizes[] = {64.0f, 128.0f, 256.0f, 512.0f}; // half edge length (m) of a new custom map
constexpr const char* kMapSizeNames[] = {"128 m", "256 m", "512 m", "1024 m"};

std::string utf8Of(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}

std::string trimmed(std::string text) {
    text.erase(0, text.find_first_not_of(' '));
    text.erase(text.find_last_not_of(' ') + 1);
    return text;
}

// "3 days ago" – how long ago a file was changed
std::string ageText(std::filesystem::file_time_type time) {
    const auto age = std::filesystem::file_time_type::clock::now() - time;
    const long long minutes = std::chrono::duration_cast<std::chrono::minutes>(age).count();
    if (minutes < 60) return tr("changed just now");
    if (minutes < 60 * 24) return trn("changed {} hour ago", "changed {} hours ago", minutes / 60);
    return trn("changed {} day ago", "changed {} days ago", minutes / (60 * 24));
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Projects
// ---------------------------------------------------------------------------------------------------------------------
void Editor::refreshProjects() {
    const std::string selected =
        projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size() ? projectList_[(size_t)projectSelected_].name
                                                                               : lastProject_;
    const std::vector<std::string> own = listProjects();
    projectList_.clear();
    for (const std::string& name : projectNames()) {
        std::string note;
        const Project p = Project::forName(name, note);
        ProjectEntry e;
        e.name = name;
        e.map = p.map;
        e.sideView = p.playStyles({}, {}).character(0).movement == Movement::Side;
        e.templates = (int)p.templates.size();
        for (const Rune& rune : p.runes) e.nodes += (int)rune.graph.nodes.size();
        e.example = std::find(own.begin(), own.end(), name) == own.end();
        if (!e.example) {
            std::error_code ec;
            for (const char* file : {"project.txt", "templates.txt"}) {
                const auto time = std::filesystem::last_write_time(projectDirFor(name) / file, ec);
                if (!ec) e.time = std::max(e.time, time);
            }
            e.changed = ageText(e.time);
        }
        projectList_.push_back(std::move(e));
    }
    // The one opened last first, then the own ones (newest first), then the untouched examples
    std::stable_sort(projectList_.begin(), projectList_.end(), [&](const ProjectEntry& a, const ProjectEntry& b) {
        if ((a.name == lastProject_) != (b.name == lastProject_)) return a.name == lastProject_;
        if (a.example != b.example) return !a.example;
        return a.time > b.time;
    });
    projectSelected_ = 0;
    for (size_t i = 0; i < projectList_.size(); ++i)
        if (projectList_[i].name == selected) projectSelected_ = (int)i;
}

void Editor::openProject(const std::string& name) {
    whenReady([this, name] {
        // (another project straight from the open one: the copy of its unsaved work is not needed, EditorRecovery.cpp)
        if (page_ == Page::Editor && options_.maxFrames <= 0 && !recoveryFound_) clearRecovery();
        loadProject(name);
        project_.name = name; // a name without files: a copy of the example under this name
        checkRecovery();      // (by this name)
        page_ = Page::Editor;
        resetTabs(); // the tabs of the project before go
        scenesOpen_ = false;
        scene_.reset();
        world_.reset();
        changed_ = false;
        select(0);
        placing_.clear();
        tool_ = Tool::Select;
        lastProject_ = name;
        std::erase(recent_, name);
        recent_.insert(recent_.begin(), name);
        if (recent_.size() > 8) recent_.resize(8);
        saveSettings();
        if (!project_.map.empty()) openScene(project_.map, false);
        sceneList_ = listScenes(project_.name);
        ui_->focus(-1);
    });
}

void Editor::closeProject() {
    if ((projectDirty_ || (scene_ && changed_)) &&
        !confirmed("close-project", tr("Unsaved changes - save first (Ctrl+S), or click again to discard them")))
        return;
    if (!recoveryFound_) clearRecovery(); // (left in the normal way: the copy of the unsaved work is not needed)
    recoveryFound_ = false;
    scene_.reset();
    world_.reset();
    changed_ = projectDirty_ = false;
    select(0);
    placing_.clear();
    page_ = Page::Projects;
    projectSelected_ = -1; // select the one just closed
    refreshProjects();
    ui_->focus(-1);
}

void Editor::createProject() {
    const std::string name = trimmed(newProjectName_);
    if (name.empty()) {
        say(tr("Give the new project a name"));
        return;
    }
    for (const ProjectEntry& e : projectList_)
        if (e.name == name || projectDirFor(e.name) == projectDirFor(name)) {
            say(trf("A project named {} exists already", name));
            return;
        }
    Project p = newProjectBase_ == 1   ? Project::builtinDefense()
                : newProjectBase_ == 2 ? Project::builtinSideScroller()
                : newProjectBase_ == 3 ? Project::builtinRunes()
                : newProjectBase_ == 4 ? Project::builtinRace()
                                       : Project::empty(name);
    p.name = name;
    std::string error;
    // The example brings its map: the new project gets a copy of its own, otherwise both would edit the same scene
    if (!p.map.empty()) {
        const std::vector<std::string> scenes = listScenes(name);
        if (std::find(scenes.begin(), scenes.end(), name) != scenes.end()) {
            p.map = name; // a scene of this name is there already: it becomes the map
        } else if (std::optional<Scene> scene = loadSceneNamed(p.map, error)) {
            scene->name = name;
            if (scene->save(sceneDirFor(name, name), error)) p.map = name; // (in the folder of the new project)
        }
    }
    if (!p.save(projectDirFor(name), error)) {
        say(tr("Saving failed: ") + error);
        return;
    }
    newProjectName_.clear();
    openProject(name);
}

void Editor::drawProjectsPage() {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight();
    const Input& in = window_->input();
    overlay_->rect(0, 0, W, H, th().window);
    const float w = std::min(W - 48 * S, 1120 * S), x0 = std::round((W - w) * 0.5f), y0 = titleBottom() + 26 * S;
    overlay_->text(x0, y0, tr("Projects"), th().text, 1.7f * S, true, FontStyle::Bold);
    overlay_->text(x0, y0 + 36 * S, tr("Choose what you work on. Scenes, logic and templates belong to the project."), th().textDim, S);
    const float top = y0 + 68 * S, bottom = H - 44 * S, gap = 16 * S;
    const float sideW = std::clamp(w * 0.36f, 300 * S, 400 * S), listW = w - sideW - gap;
    const float line = std::max(1.0f, std::round(S));

    // --- Left: the projects ---
    panelGround(x0, top, listW, bottom - top);
    overlay_->outline(x0, top, listW, bottom - top, line, th().border);
    const float rowH = 56 * S, listTop = top + line, listBottom = bottom - line;
    const bool overList = in.mouseX() >= x0 && in.mouseX() < x0 + listW && in.mouseY() >= listTop && in.mouseY() < listBottom;
    if (overList && in.wheel() != 0) projectScroll_ -= in.wheel() * rowH;
    projectScroll_ = std::clamp(projectScroll_, 0.0f, std::max(0.0f, (float)projectList_.size() * rowH - (listBottom - listTop)));
    std::string open;
    for (size_t i = 0; i < projectList_.size(); ++i) {
        const ProjectEntry& e = projectList_[i];
        const float ry = listTop + (float)i * rowH - projectScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue; // only whole rows
        const bool selected = (int)i == projectSelected_;
        const bool hot = overList && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (selected) overlay_->rect(x0 + line, ry, listW - 2 * line, rowH, th().selection);
        else if (hot) overlay_->rect(x0 + line, ry, listW - 2 * line, rowH, th().hover);
        overlay_->rect(x0 + line, ry + rowH - line, listW - 2 * line, line, th().border);
        // Button first: a click on it must not count as a click on the row behind it
        const std::string openLabel = tr("Open");
        const float bw = Overlay::textWidth(openLabel, S, FontStyle::Bold) + 34 * S, bh = 28 * S;
        const float bx = x0 + listW - bw - 12 * S, by = ry + (rowH - bh) * 0.5f;
        const bool overButton = in.mouseX() >= bx && in.mouseX() < bx + bw && in.mouseY() >= by && in.mouseY() < by + bh;
        if (ui_->button(openLabel, bx, by, bw, bh, selected)) open = e.name;
        if (hot && !overButton && in.wasMouseClicked()) {
            projectSelected_ = (int)i;
            ui_->focus(-1);
        }
        const float textW = bx - x0 - 30 * S;
        overlay_->text(x0 + 14 * S, ry + 9 * S, fitText(e.name, textW, 1.15f * S, FontStyle::Bold), th().text, 1.15f * S, true,
                      FontStyle::Bold);
        const std::string details =
            std::format("{}  ·  {}  ·  {}  ·  {}", e.sideView ? tr("Side view") : tr("Free (3D)"),
                        e.map.empty() ? tr("Valley from seed") : trf("Map: {}", e.map), trn("{} template", "{} templates", e.templates),
                        trn("{} node", "{} nodes", e.nodes));
        const std::string& state = e.example ? tr("Example") : e.changed;
        const float stateW = Overlay::textWidth(state, S * 0.9f);
        overlay_->text(x0 + 14 * S, ry + 32 * S, fitText(details, textW - stateW - 16 * S, S * 0.9f), th().textDim, S * 0.9f);
        overlay_->text(bx - 16 * S - stateW, ry + 32 * S, state, e.example ? th().accent : th().textDim, S * 0.9f);
    }
    if (!ui_->typing() && in.wasKeyPressed(VK_RETURN) && projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size())
        open = projectList_[(size_t)projectSelected_].name;

    // --- Right: new project, the selected one, settings ---
    const float sx = x0 + listW + gap, rh = kRowH * 1.15f * S, rg = 8 * S, inner = sideW - 24 * S;
    float y = top;
    auto section = [&](std::string_view title, float height) { // framed block, returns the y of its content
        panelGround(sx, y, sideW, height);
        overlay_->outline(sx, y, sideW, height, line, th().border);
        const float content = panelHeader(sx + line, y + line, sideW - 2 * line, title) + 10 * S;
        y += height + gap;
        return content;
    };
    const float headH = std::round(kHeaderH * S) + 20 * S;
    {
        float cy = section(tr("New project"), headH + 3 * (rh + rg));
        ui_->textField(tr("Name"), newProjectName_, 40, sx + 12 * S, cy, inner, rh, 84 * S);
        cy += rh + rg;
        // Empty (nothing of the built-in game: everything comes from its runes), or a copy of a built-in example
        static const char* kBases[] = {trKey("Empty##project"), trKey("Defense"), trKey("Jump and run"), trKey("Runes"),
                                       trKey("Race##game")};
        constexpr int kBaseCount = (int)std::size(kBases);
        if (const int step = ui_->choice(tr("Start from"), tr(kBases[newProjectBase_]), sx + 12 * S, cy, inner, rh, newProjectBase_, kBaseCount))
            newProjectBase_ = std::clamp(newProjectBase_ + step, 0, kBaseCount - 1);
        cy += rh + rg;
        if (ui_->button(tr("Create project"), sx + 12 * S, cy, inner, rh, true)) createProject();
    }
    if (projectSelected_ >= 0 && (size_t)projectSelected_ < projectList_.size()) {
        const ProjectEntry e = projectList_[(size_t)projectSelected_];
        float cy = section(e.name, headH + (e.example ? 44 * S : 2 * (rh + rg) - 4 * S));
        if (e.example)
            wrappedText(*overlay_, sx + 12 * S, cy, inner, tr("Built-in example. Your changes are saved as your own copy."),
                        th().textDim, S * 0.9f);
        else overlay_->text(sx + 12 * S, cy + 4 * S, fitPath(utf8Of(projectDirFor(e.name)), inner, S * 0.9f), th().textDim, S * 0.9f);
        cy += rh;
        if (!e.example) {
            // A changed example goes back to the built-in one, another project is gone
            const bool builtIn = isBuiltinProject(e.name);
            if (ui_->button(builtIn ? tr("Reset to the example") : tr("Delete project"), sx + 12 * S, cy, inner, rh) &&
                confirmed("delete-project " + e.name, trf("Click again to delete the files of the project {} for good", e.name))) {
                // Only a folder directly below the projects folder that holds a project
                const std::filesystem::path dir = projectDirFor(e.name);
                std::error_code ec;
                if (dir.parent_path() == projectsDir() && std::filesystem::exists(dir / "project.txt", ec)) {
                    std::filesystem::remove_all(dir, ec);
                    say(ec ? trf("Cannot delete: {}", ec.message()) : trf("Project {} deleted", e.name));
                    refreshProjects();
                }
            }
        }
    }
    // Theme, language, sizes, graphics of the preview: the options (also in the menu of the title bar)
    if (ui_->button(tr("Options ..."), sx, y, sideW, rh)) {
        optionsOpen_ = true;
        optionsScroll_ = 0;
        ui_->focus(-1);
    }

    // --- Bottom: where the files lie; while the thumbnails are rendered, how far they are ---
    const float footY = H - 30 * S;
    if (thumbnailsPending() && thumbTotal_ > 0) {
        const int done = thumbTotal_ - (int)thumbQueue_.size();
        const std::string text = waiting_.empty() ? trf("Rendering the previews of the assets: {} of {}", done, thumbTotal_)
                                                  : trf("Opening as soon as the previews are rendered: {} of {}", done, thumbTotal_);
        const float tw = overlay_->text(x0, footY, text, th().accent, S * 0.9f);
        const float barX = x0 + tw + 14 * S, barW = 160 * S, barH = std::max(2.0f, 4 * S);
        overlay_->rect(barX, footY + 7 * S, barW, barH, th().ui.fieldBorder);
        overlay_->rect(barX, footY + 7 * S, barW * (float)done / (float)thumbTotal_, barH, th().accent);
    } else if (time_ < statusUntil_ && !status_.empty()) {
        overlay_->text(x0, footY, fitText(status_, w, S, FontStyle::Bold), th().accent, S, true, FontStyle::Bold);
    } else {
        overlay_->text(x0, footY, fitText(trf("Projects lie in {}", utf8Of(projectsDir())), w, S * 0.9f), th().textDim, S * 0.9f);
    }
    if (!open.empty()) openProject(open);
}

// ---------------------------------------------------------------------------------------------------------------------
// Scenes of the workspace Scene: open one, create a new one. Shown when no scene is open or via the button
// "Scene: NAME" above the scene.
// ---------------------------------------------------------------------------------------------------------------------
void Editor::closeScene() {
    scenesOpen_ = true;
    sceneList_ = listScenes(project_.name);
    sceneListScroll_ = 0;
    ui_->focus(-1);
}

void Editor::drawScenesPage(float px0, float py0, float px1, float py1) {
    const float S = s();
    const Input& in = window_->input();
    overlay_->rect(px0, py0, px1 - px0, py1 - py0, th().window);
    const float w = std::min(px1 - px0 - 48 * S, 1000 * S), x0 = std::round(px0 + (px1 - px0 - w) * 0.5f), y0 = py0 + 22 * S;
    const float line = std::max(1.0f, std::round(S)), gap = 16 * S;
    overlay_->text(x0, y0, tr("Scenes"), th().text, 1.5f * S, true, FontStyle::Bold);
    const std::string mapText = project_.map.empty()
                                    ? trf("The project {} has no map: its matches play in the valley from the seed.", project_.name)
                                    : trf("The project {} plays on the scene {} - its map.", project_.name, project_.map);
    overlay_->text(x0, y0 + 32 * S, fitText(mapText, w, S), th().textDim, S);
    const float top = y0 + 62 * S, bottom = py1 - 20 * S;
    const float sideW = std::clamp(w * 0.42f, 300 * S, 430 * S), listW = w - sideW - gap;
    const float rh = kRowH * 1.15f * S, rg = 8 * S;

    // --- Left: existing scenes ---
    float listTop = top;
    if (scene_ && !thumbnails()) { // back to the open one
        const std::string back = "\xC2\xAB " + trf("Back to {}", scene_->name);
        const float bw = std::min(listW, Overlay::textWidth(back, S, FontStyle::Bold) + 28 * S);
        if (ui_->button(back, x0, listTop, bw, rh)) scenesOpen_ = false;
        listTop += rh + rg;
    }
    panelGround(x0, listTop, listW, bottom - listTop);
    overlay_->outline(x0, listTop, listW, bottom - listTop, line, th().border);
    const float rowsTop = panelHeader(x0 + line, listTop + line, listW - 2 * line, tr("Open a scene")), rowsBottom = bottom - line;
    const float rowH = 34 * S;
    const bool overList = in.mouseX() >= x0 && in.mouseX() < x0 + listW && in.mouseY() >= rowsTop && in.mouseY() < rowsBottom;
    if (overList && in.wheel() != 0) sceneListScroll_ -= in.wheel() * rowH * 2;
    sceneListScroll_ = std::clamp(sceneListScroll_, 0.0f, std::max(0.0f, (float)sceneList_.size() * rowH - (rowsBottom - rowsTop)));
    if (sceneList_.empty()) overlay_->text(x0 + 14 * S, rowsTop + 10 * S, tr("(none saved yet)"), th().textDim, S);
    std::string open;
    for (size_t i = 0; i < sceneList_.size(); ++i) {
        const std::string& name = sceneList_[i];
        const float ry = rowsTop + (float)i * rowH - sceneListScroll_;
        if (ry < rowsTop - 1 || ry + rowH > rowsBottom + 1) continue;
        const bool current = scene_ && !thumbnails() && scene_->name == name;
        const bool hot = overList && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (current) overlay_->rect(x0 + line, ry, listW - 2 * line, rowH, th().selection);
        else if (hot) overlay_->rect(x0 + line, ry, listW - 2 * line, rowH, th().hover);
        overlay_->rect(x0 + line, ry + rowH - line, listW - 2 * line, line, th().border);
        const float textY = ry + (rowH - Overlay::lineHeight(S)) * 0.5f;
        float right = x0 + listW - 14 * S;
        if (name == project_.map) {
            const std::string& badge = tr("Map of the project");
            right -= Overlay::textWidth(badge, S * 0.9f);
            overlay_->text(right, textY + S, badge, th().ok, S * 0.9f);
            right -= 14 * S;
        }
        overlay_->text(x0 + 14 * S, textY, fitText(name, right - x0 - 14 * S, S, FontStyle::Bold), th().text, S, true, FontStyle::Bold);
        if (hot && in.wasMouseClicked()) open = name;
    }
    if (!open.empty()) {
        if (scene_ && scene_->name == open) {
            scenesOpen_ = false;
        } else if (!(scene_ && changed_) ||
                   confirmed("open-scene " + open, trf("{} has unsaved changes - save first (Ctrl+S), or click again to discard them", scene_->name))) {
            if (openScene(open, false)) scenesOpen_ = false;
        }
        ui_->focus(-1);
    }

    // --- Right: new scene ---
    const float sx = x0 + listW + gap, inner = sideW - 24 * S, fx = sx + 12 * S;
    const int rows = newMode_ == 0 ? 5 : 9;
    const float formH = std::min(bottom - top, std::round(kHeaderH * S) + 20 * S + (float)rows * (rh + rg));
    panelGround(sx, top, sideW, formH);
    overlay_->outline(sx, top, sideW, formH, line, th().border);
    float y = panelHeader(sx + line, top + line, sideW - 2 * line, tr("New scene")) + 10 * S;
    ui_->textField(tr("Name"), newName_, 48, fx, y, inner, rh, 84 * S);
    y += rh + rg;
    static const char* kModes[] = {trKey("Custom map"), trKey("Seed (valley)")};
    if (const int st = ui_->choice(tr("Terrain"), tr(kModes[newMode_]), fx, y, inner, rh, newMode_, 2))
        newMode_ = std::clamp(newMode_ + st, 0, 1);
    y += rh + rg;
    if (newMode_ == 0) {
        if (const int st = ui_->choice(tr("Size"), kMapSizeNames[newSize_], fx, y, inner, rh, newSize_, 4))
            newSize_ = std::clamp(newSize_ + st, 0, 3);
        y += rh + rg;
    } else {
        ui_->textField(tr("Seed"), newSeed_, 10, fx, y, inner, rh, 84 * S);
        y += rh + rg;
        auto level = [&](std::string_view label, uint8_t& v, const char* (*name)(int)) {
            if (const int st = ui_->choice(label, tr(name(v)), fx, y, inner, rh, v, WorldSettings::kLevels))
                v = (uint8_t)std::clamp((int)v + st, 0, WorldSettings::kLevels - 1);
            y += rh + rg;
        };
        level(tr("Mountains"), newSettings_.mountains, mountainsName);
        level(tr("In the valley"), newSettings_.valleyMountains, valleyMountainsName);
        level(tr("Lakes"), newSettings_.lakes, lakesName);
        level(tr("Rivers"), newSettings_.rivers, riversName);
        level(tr("Forest"), newSettings_.trees, treesName);
    }
    if (ui_->checkbox(tr("Use as the map of the project"), newSceneAsMap_, fx, y, inner, rh)) newSceneAsMap_ = !newSceneAsMap_;
    y += rh + rg;
    if (ui_->button(tr("Create scene"), fx, y, inner, rh, true)) {
        const std::string name = trimmed(newName_).empty() ? tr("New scene") : trimmed(newName_);
        if (std::find(sceneList_.begin(), sceneList_.end(), name) != sceneList_.end()) {
            say(trf("A scene named {} exists already", name));
        } else if (!(scene_ && changed_) ||
                   confirmed("new-scene", trf("{} has unsaved changes - save first (Ctrl+S), or click again to discard them", scene_->name))) {
            if (newMode_ == 0) newCustomScene(name, kMapSizes[newSize_]);
            else newSeedScene(name, (uint32_t)std::strtoul(newSeed_.c_str(), nullptr, 10), newSettings_);
            if (newSceneAsMap_) {
                project_.map = name;
                projectDirty_ = true;
            }
            scenesOpen_ = false;
            say(newSceneAsMap_ ? trf("Scene {} created as the map of the project - save with Ctrl+S", name)
                               : trf("Scene {} created - save with Ctrl+S", name));
            ui_->focus(-1);
        }
    }
    hint_ = trf("Scenes lie in {}", utf8Of(scenesDirOf(project_.name)));
}
