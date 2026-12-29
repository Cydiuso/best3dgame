// Autosave and recovery – see Editor.h.
//
// While there is unsaved work the editor writes a copy of it every kAutosaveSeconds into
// userDataDir()/editor/recovery/PROJECT: the project (folder "project", as Project::save writes it), the open scene
// (folder "scene") and info.txt with the time. The files of the project itself stay untouched – the copy is not a
// save. Saving, or leaving the project or the editor in the normal way, removes it; so it only remains after a crash
// or a kill. A project opened with such a copy shows a strip: "Restore" takes the copy as the unsaved state of the
// editor, "Discard" deletes it. Until the user has answered nothing overwrites or removes the copy.
//
// Cost: saving a scene with its heights (a custom map of 2.4 km: ~3.6 MB) takes some ten milliseconds – only written
// when something has changed since the last copy and no mouse button is held or text typed.
#include <algorithm>
#include <chrono>
#include <ctime>
#include <format>
#include <fstream>

#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Clock.h"

namespace {
constexpr double kAutosaveSeconds = 120; // between two copies
constexpr float  kBannerH = 30;          // units: the strip that offers a copy found

std::string localTimeText() {
    const std::time_t now = std::time(nullptr);
    std::tm           local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    char text[32] = {};
    std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local);
    return text;
}
} // namespace

std::filesystem::path Editor::recoveryDir() const {
    return userDataDir() / "editor" / "recovery" / projectFolderName(project_.name);
}

void Editor::updateAutosave() {
    if (options_.maxFrames > 0 || recoveryFound_ || game_) return; // (test runs write nothing on their own)
    if (!(scene_ && changed_) && !projectDirty_) return;
    if (editCount_ == autosavedCount_ || time_ < autosaveAt_) return;
    const Input& in = window_->input();
    if (in.isMouseDown() || in.isRightMouseDown() || (ui_->typing() && !scriptPending_) || writingScript() || logicDrag_ != LogicDrag::None || gizmoDrag_ != Handle::None)
        return; // in the middle of something: right after it
    writeRecovery();
}

void Editor::writeRecovery() {
    Clock clock;
    const std::filesystem::path dir = recoveryDir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    std::string error;
    bool ok = true;
    if (projectDirty_) ok &= project_.save(dir / "project", error);
    else std::filesystem::remove_all(dir / "project", ec);
    if (scene_ && changed_) ok &= scene_->save(dir / "scene", error);
    else std::filesystem::remove_all(dir / "scene", ec);
    if (ok) {
        std::ofstream info(dir / "info.txt", std::ios::trunc);
        info << "time " << localTimeText() << "\n";
        if (scene_ && changed_) info << "scene " << scene_->name << "\n";
    }
    autosavedCount_ = editCount_;
    autosaveAt_ = time_ + kAutosaveSeconds;
    if (ok) logInfo("Editor: autosave written in {:.0f} ms ({})", clock.tick() * 1000.0f, pathToUtf8(dir));
    else logInfo("Editor: autosave failed: {}", error);
}

void Editor::clearRecovery() {
    std::error_code ec;
    std::filesystem::remove_all(recoveryDir(), ec);
    recoveryFound_ = false;
}

// After saving: with nothing unsaved left the copy is not needed any more
void Editor::recoveryAfterSave() {
    if (recoveryFound_ || (scene_ && changed_) || projectDirty_) return;
    clearRecovery();
    autosavedCount_ = editCount_;
}

// A project was opened: is there a copy of unsaved work from a session that did not end properly?
void Editor::checkRecovery() {
    recoveryFound_ = false;
    recoveryTime_.clear();
    recoveryScene_.clear();
    std::ifstream info(recoveryDir() / "info.txt");
    std::string   line;
    while (std::getline(info, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.starts_with("time ")) recoveryTime_ = line.substr(5), recoveryFound_ = true;
        else if (line.starts_with("scene ")) recoveryScene_ = line.substr(6);
    }
    if (recoveryFound_) logInfo("Editor: unsaved work of {} found for the project \"{}\"", recoveryTime_, project_.name);
}

void Editor::restoreRecovery() {
    const std::filesystem::path dir = recoveryDir();
    std::string error;
    bool        any = false;
    if (std::optional<Project> saved = Project::load(dir / "project", error)) {
        saved->name = project_.name;
        saved->exampleDir = project_.exampleDir; // (a copy of an example nobody saved: its files are still there)
        project_ = std::move(*saved);
        dropEngineAssets();
        keepValidTabs();
        reloadProjectModels(true);
        projectChanged();
        any = true;
    }
    if (std::optional<Scene> saved = Scene::load(dir / "scene", error)) {
        rememberSceneView();
        scene_ = std::move(*saved);
        select(0);
        loadSceneWorld();
        restoreSceneView();
        scenesOpen_ = false;
        changed_ = true;
        any = true;
    }
    ++documents_; // (nothing to undo: the steps before belong to another state)
    recoveryFound_ = false; // (the copy itself stays until the work is saved – a second crash would still have it)
    autosavedCount_ = editCount_;
    autosaveAt_ = time_ + kAutosaveSeconds;
    logInfo("Editor: unsaved work of {} restored{}", recoveryTime_, any ? "" : " (nothing could be read)");
    say(any ? trf("The unsaved work of {} is back - save it with Ctrl+S", recoveryTime_) : tr("The copy could not be read"), 6);
}

// The strip that offers the copy: at the top of the workspace, above it. Its input first in the frame (what lies
// below must not react to a click on it), drawn at the end
void Editor::recoveryBannerRect(float& x, float& y, float& w, float& h) const {
    const float S = s(), W = (float)window_->clientWidth();
    w = std::min(W - 24 * S, 860 * S);
    h = std::round(kBannerH * S);
    x = std::round((W - w) * 0.5f);
    y = contentTop() + 6 * S;
}

void Editor::updateRecoveryBanner() {
    Input& in = window_->input();
    float x, y, w, h;
    recoveryBannerRect(x, y, w, h);
    const float S = s();
    const std::string restore = tr("Restore"), discard = tr("Discard");
    const float bw1 = Overlay::textWidth(restore, S, FontStyle::Bold) + 20 * S, bw2 = Overlay::textWidth(discard, S, FontStyle::Bold) + 20 * S;
    const float b2 = x + w - 6 * S - bw2, b1 = b2 - 6 * S - bw1;
    const bool over = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + h;
    recoveryHot_ = !over ? 0 : in.mouseX() >= b1 && in.mouseX() < b1 + bw1 ? 1 : in.mouseX() >= b2 && in.mouseX() < b2 + bw2 ? 2 : 0;
    const bool clicked = in.wasMouseClicked();
    if (over) in.swallowFrame();
    if (clicked && recoveryHot_ == 1) restoreRecovery();
    else if (clicked && recoveryHot_ == 2) {
        clearRecovery();
        say(tr("The copy of the unsaved work is deleted"), 4);
    }
}

void Editor::drawRecoveryBanner() {
    if (!recoveryFound_) return;
    float x, y, w, h;
    recoveryBannerRect(x, y, w, h);
    const float S = s(), line = std::max(1.0f, std::round(S));
    overlay_->rect(x, y, w, h, th().tooltip);
    overlay_->outline(x, y, w, h, std::max(2.0f, 2 * S), th().accent);
    const std::string restore = tr("Restore"), discard = tr("Discard");
    const float bw1 = Overlay::textWidth(restore, S, FontStyle::Bold) + 20 * S, bw2 = Overlay::textWidth(discard, S, FontStyle::Bold) + 20 * S;
    const float b2 = x + w - 6 * S - bw2, b1 = b2 - 6 * S - bw1, by = y + 4 * S, bh = h - 8 * S;
    const float textY = y + (h - Overlay::lineHeight(S)) * 0.5f;
    overlay_->text(x + 10 * S, textY,
                  fitText(trf("The editor did not close properly. Restore the unsaved work of {}?", recoveryTime_), b1 - x - 20 * S, S),
                  th().text, S);
    auto button = [&](float bx, float bw, const std::string& label, bool hot, bool primary) {
        overlay_->rect(bx, by, bw, bh, primary ? th().accent : hot ? th().hover : th().header);
        overlay_->outline(bx, by, bw, bh, line, hot ? th().text : th().border);
        overlay_->textCentered(bx + bw * 0.5f, by + (bh - Overlay::lineHeight(S)) * 0.5f, label, primary ? th().window : th().text, S,
                              false, FontStyle::Bold);
    };
    button(b1, bw1, restore, recoveryHot_ == 1, true);
    button(b2, bw2, discard, recoveryHot_ == 2, false);
}

// Script steps (--script): autosave (write the copy now), recover (as "Restore"), recover-discard (as "Discard").
// A test run ends like a crash: the copy a step "autosave" wrote stays for the next run
bool Editor::runRecoveryScript(const std::vector<std::string>& w) {
    if (w[0] == "autosave") writeRecovery();
    else if (w[0] == "recover") {
        checkRecovery();
        if (recoveryFound_) restoreRecovery();
    } else if (w[0] == "recover-discard") clearRecovery();
    else return false;
    return true;
}
