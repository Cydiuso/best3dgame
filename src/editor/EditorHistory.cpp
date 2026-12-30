// Undo and redo – see Editor.h.
//
// As in other editors every change can be taken back (Ctrl+Z) and brought back (Ctrl+Y, Ctrl+Shift+Z). The tools do
// not report their changes: the editor notices them itself. Whenever input has come to rest (mouse released, a key
// pressed, a text field left) it writes scene and project as text – the same text that gets saved – and compares it
// with the one of the last step. If it differs, the state before becomes a step. Writing large graphs can be
// expensive, so only editor input should trigger this work.
//
// A step holds the scene (its objects and settings) and the project (templates, runes, folders, assets) as they were;
// what did not change is shared with the steps around it. The heights of a custom map are too many for that: sculpting
// marks the terrain as touched, and the step keeps only the patch that differs (before and after).
#include <algorithm>
#include <cstring>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "platform/Keys.h"

void Editor::resetHistory() {
    undo_.clear();
    redo_.clear();
    historyNow_ = {};
    historySceneText_.clear();
    historyProjectText_.clear();
    historyHeights_.clear();
    historyPixels_ = {};
    historyChanges_ = 0;
    ground_.points.clear(); // (what was begun on another scene)
    ground_.before = {};
    ground_.down = ground_.lineStarted = false;
    historyPending_ = false;
    terrainTouched_ = false;
    historyDocuments_ = documents_;
    if (scene_) {
        snapshotScene();
        historySceneText_ = scene_->text(false);
        historyPixels_.keep(scene_->ground);
        historyChanges_ = scene_->ground.changes();
        if (scene_->grid) historyHeights_ = scene_->grid->heights;
    }
    historyNow_.project = std::make_shared<const Project>(project_);
    historyProjectText_ = projectStateText();
}

// The project as text to see whether it changed: project.txt does not hold its translations (files of their own)
std::string Editor::projectStateText() const {
    std::string text = project_.text();
    for (const Project::Language& language : project_.languages)
        for (size_t i = 0; i < language.own && i < language.texts.size(); ++i)
            text += std::format("{}\t{}\t{}\n", language.code, language.texts[i].first, language.texts[i].second);
    return text;
}

void Editor::snapshotScene() {
    auto copy = std::make_shared<Scene>(*scene_);
    copy->ground.dropMapPixels(); // (a large ground is megabytes: the steps keep what changed of it, runs of pixels)
    historyNow_.scene = std::move(copy);
}

void Editor::noteInput() {
    // Called before updatePlayInEditor consumes the game's clicks, holds and keys.
    if (gameOwnsInput()) return;
    const Input& in = window_->input();
    if (in.wasMouseClicked() || in.wasMouseReleased() || in.wasRightClicked() || in.isMouseDown() || in.anyKeyPressed() ||
        in.wheel() != 0 || !in.typedText().empty())
        historyPending_ = true;
    // A click ends whatever was typed before it: that is a step of its own, not part of what the click begins
    if (in.wasMouseClicked() && page_ == Page::Editor && historyDocuments_ == documents_) updateHistory(true);
}

void Editor::updateHistory(bool force) {
    if (page_ != Page::Editor || thumbnailsPending()) return;
    if (historyDocuments_ != documents_) { // another scene or project was loaded: start anew
        resetHistory();
        return;
    }
    const Input& in = window_->input();
    // In the middle of something (a drag, typing a name): wait until it is done – Enter in a field counts as done
    const bool busy = in.isMouseDown() || looking_ || gizmoDrag_ != Handle::None || logicDrag_ != LogicDrag::None || dividerDrag_ >= 0 ||
                      (ui_->typing() && !in.wasKeyPressed(VK_RETURN) && !scriptPending_) || writingScript() || (!drawingWindow_ && tabWindowsBusy());
    if (!force && busy) return;
    // Defer the idle safety check during play, but still record pending edits from other windows.
    if (!force && !historyPending_ && (time_ < historyCheckAt_ || gameOwnsInput())) return;
    historyPending_ = false;
    historyCheckAt_ = time_ + 1.0;

    HistoryStep step{.state = historyNow_};
    bool changed = false;
    if (scene_) {
        std::string text = scene_->text(false);
        if (scene_->ground.changes() != historyChanges_) {
            historyChanges_ = scene_->ground.changes();
            step.ground = pixeledit::note(historyPixels_, scene_->ground);
        }
        if (text != historySceneText_ || !step.ground.empty()) {
            historySceneText_ = std::move(text);
            snapshotScene();
            step.what = "scene";
            changed = true;
        }
        // Heights: the patch between what they were at the last step and now
        if (terrainTouched_ && scene_->grid && historyHeights_.size() == scene_->grid->heights.size()) {
            const HeightGrid& g = *scene_->grid;
            int x0 = g.stride, z0 = g.stride, x1 = -1, z1 = -1;
            for (int iz = 0; iz < g.stride; ++iz) {
                const float* now = &g.heights[(size_t)iz * (size_t)g.stride];
                const float* was = &historyHeights_[(size_t)iz * (size_t)g.stride];
                if (std::memcmp(now, was, (size_t)g.stride * sizeof(float)) == 0) continue; // most rows are untouched
                for (int ix = 0; ix < g.stride; ++ix)
                    if (now[ix] != was[ix]) x0 = std::min(x0, ix), x1 = std::max(x1, ix);
                z0 = std::min(z0, iz);
                z1 = iz;
            }
            if (x1 >= x0) {
                TerrainPatch& patch = step.terrain;
                patch = {.x0 = x0, .z0 = z0, .w = x1 - x0 + 1, .h = z1 - z0 + 1};
                for (int iz = z0; iz <= z1; ++iz)
                    for (int ix = x0; ix <= x1; ++ix) {
                        float& was = historyHeights_[(size_t)iz * (size_t)g.stride + (size_t)ix];
                        patch.before.push_back(was);
                        patch.after.push_back(was = g.at(ix, iz));
                    }
                step.what = "terrain";
                changed = true;
            }
        }
        terrainTouched_ = false;
    }
    if (std::string text = projectStateText(); text != historyProjectText_) {
        historyProjectText_ = std::move(text);
        historyNow_.project = std::make_shared<const Project>(project_);
        if (step.what.empty()) step.what = "project";
        changed = true;
    }
    if (!changed) return;
    ++editCount_; // (the autosave writes a new copy: EditorRecovery.cpp)
    undo_.push_back(std::move(step));
    if (undo_.size() > kMaxHistory) undo_.erase(undo_.begin());
    redo_.clear(); // a new change: what was taken back before is gone
}

void Editor::undo() {
    updateHistory(true); // what was just changed is a step too
    if (undo_.empty()) {
        say(tr("Nothing to undo"), 2);
        return;
    }
    HistoryStep step = std::move(undo_.back());
    undo_.pop_back();
    redo_.push_back({.state = historyNow_, .terrain = step.terrain, .ground = step.ground, .what = step.what});
    restoreHistory(step, false);
    say(trn("Undone ({} more step)", "Undone ({} more steps)", (long long)undo_.size()), 2);
}

void Editor::redo() {
    updateHistory(true);
    if (redo_.empty()) {
        say(tr("Nothing to redo"), 2);
        return;
    }
    HistoryStep step = std::move(redo_.back());
    redo_.pop_back();
    undo_.push_back({.state = historyNow_, .terrain = step.terrain, .ground = step.ground, .what = step.what});
    restoreHistory(step, true);
    say(tr("Redone"), 2);
}

// Puts scene and project into the state of the step; forward: its heights after the change, otherwise before it
void Editor::restoreHistory(const HistoryStep& step, bool forward) {
    ++editCount_;
    const bool sceneDiffers = scene_ && step.state.scene && step.state.scene != historyNow_.scene;
    const bool projectDiffers = step.state.project && step.state.project != historyNow_.project;
    renameKey_.clear();
    ui_->focus(-1);
    editLabel_.clear();
    if (projectDiffers) {
        scriptPending_ = scriptCompile_ = false; // (everything is compiled below)
        const std::vector<Project::Language> languages = std::move(project_.languages);
        project_ = *step.state.project;
        for (const Project::Language& was : languages) { // one that has no own text any more: saving empties its file
            if (was.own == 0 && !was.emptied) continue;
            auto now = std::ranges::find(project_.languages, was.code, &Project::Language::code);
            if (now == project_.languages.end()) now = project_.languages.insert(now, Project::Language{.code = was.code});
            now->emptied = now->own == 0;
        }
        projectDirty_ = true;
        keepTabsAfterRestore();
        reloadProjectModels();
    }
    if (sceneDiffers) {
        const std::shared_ptr<HeightGrid> grid = scene_->grid; // the heights stay: they have their own patches
        pixeledit::replay(historyPixels_, step.ground, forward);
        const PixelGround before = scene_->ground; // (shares its pixels)
        *scene_ = *step.state.scene;
        scene_->grid = grid;
        PixelGround& ground = scene_->ground;
        if (!ground.takeMapPixels(before)) {
            ground.setMapPixels(historyPixels_.pixels); // (another size)
        } else if (const pixeledit::Undo& u = step.ground; !u.empty()) { // only the box that changed
            const std::span<uint8_t> pixels = ground.mapPixelsToWrite();
            const size_t width = (size_t)historyPixels_.w;
            for (int r = u.y; r < u.y + u.h; ++r)
                std::memcpy(pixels.data() + (size_t)r * width + u.x, historyPixels_.pixels.data() + (size_t)r * width + u.x, (size_t)u.w);
            ground.noteEdit(u.x, u.y, u.x + u.w, u.y + u.h);
        }
        historyChanges_ = scene_->ground.changes();
        changed_ = true;
        clearPart();
        pruneSelection();
    }
    const TerrainPatch& patch = step.terrain;
    if (scene_ && scene_->grid && patch.w > 0) {
        HeightGrid& g = *scene_->grid;
        const std::vector<float>& heights = forward ? patch.after : patch.before;
        for (int iz = 0; iz < patch.h; ++iz)
            for (int ix = 0; ix < patch.w; ++ix) {
                const float value = heights[(size_t)iz * (size_t)patch.w + (size_t)ix];
                g.at(patch.x0 + ix, patch.z0 + iz) = value;
                historyHeights_[(size_t)(patch.z0 + iz) * (size_t)g.stride + (size_t)(patch.x0 + ix)] = value;
            }
        changed_ = true;
        const float spacing = HeightGrid::kSpacing;
        noteTerrainChange(-g.halfSize + (float)patch.x0 * spacing, -g.halfSize + (float)patch.z0 * spacing,
                          -g.halfSize + (float)(patch.x0 + patch.w - 1) * spacing,
                          -g.halfSize + (float)(patch.z0 + patch.h - 1) * spacing);
        if (world_) uploadTerrain(); // (sets the trees up anew as well)
    } else if (sceneDiffers && world_) {
        uploadTrees();
    }
    historyNow_ = step.state;
    historySceneText_ = scene_ ? scene_->text(false) : std::string();
    historyProjectText_ = projectStateText();
    historyPending_ = false;
    terrainTouched_ = false;
    ++projectRevision_; // (every window that shows a rune compiles anew)
    compileProject();
}

// After the project went back to another state: tabs of runes and templates it does not have are closed; the active
// tab stays as it is if its document is still there (the section of its canvas too)
void Editor::keepTabsAfterRestore() {
    const MainViewScope main(*this); // (undo from a tab window: this is about the tabs of the main window)
    const DocTab active = activeTab_ < tabs_.size() ? tabs_[activeTab_] : DocTab{};
    std::erase_if(tabs_, [&](const DocTab& tab) {
        return (tab.kind == Workspace::Logic && !project_.findRune(tab.name)) ||
               (tab.kind == Workspace::Templates && project_.templateIndex(tab.name) < 0);
    });
    tabDrag_ = -1;
    tabDragging_ = false;
    for (size_t i = 0; i < tabs_.size(); ++i)
        if (tabs_[i].kind == active.kind && tabs_[i].name == active.name) {
            activeTab_ = i;
            if (active.kind == Workspace::Templates) templateSelected_ = project_.templateIndex(active.name);
            if (!logicGraph().find(logicSelected_)) logicSelected_ = 0;
            if (variableSelected_ >= (int)logicGraph().variables.size()) variableSelected_ = -1;
            suggestOpen_ = false;
            logicDrag_ = LogicDrag::None;
            return;
        }
    for (size_t i = 0; i < tabs_.size(); ++i) // its document is gone: the scene
        if (tabs_[i].kind == Workspace::Scene) enterTab(i);
}
