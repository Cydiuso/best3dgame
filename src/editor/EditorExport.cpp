// The window "Export" of the editor (docs/export.md): name, icon and version of the finished game, the folder it goes
// into, and the export itself, which runs in a thread of its own (GameExport.cpp) while the editor goes on.
#include <algorithm>
#include <cstring>
#include <format>
#include <thread>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/GameExport.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

namespace {
std::string utf8Of(const std::filesystem::path& p) {
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
}
std::filesystem::path pathOf(std::string_view utf8) { return std::filesystem::path(std::u8string(utf8.begin(), utf8.end())); }
std::string trimmed(std::string text) {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.pop_back();
    text.erase(0, std::min(text.find_first_not_of(" \t"), text.size()));
    return text;
}
} // namespace

struct Editor::ExportRun {
    ExportProgress    progress;
    ExportResult      result; // (read only when finished)
    std::atomic<bool> finished = false;
    bool              told = false; // the editor has said how it ended
    std::jthread      thread;       // (declared last: joined first)

    ~ExportRun() { progress.cancel = true; } // (the editor closes: what was written so far is taken back)
};

bool Editor::exporting() const { return export_ && !export_->told; }

std::filesystem::path Editor::exportParent() const {
    const std::string typed = trimmed(exportFolder_);
    return typed.empty() ? homeDir() / "Exported games" : pathOf(typed).make_preferred();
}

void Editor::openExport() {
    if (page_ != Page::Editor) return;
    if (exportFolder_.empty()) exportFolder_ = utf8Of(exportParent());
    if (!exporting()) export_.reset(); // (the result of the last one belongs to that visit)
    exportProblem_.clear();
    exportScroll_ = 0;
    exportOpen_ = true;
    optionsOpen_ = false;
    ui_->focus(-1);
}

void Editor::startExport() {
    if (exporting()) return;
    exportProblem_.clear();
    export_.reset();
    // It copies the files of the project: they have to be what the editor shows
    if (projectDirty_ || (scene_ && changed_)) saveAll();
    if (projectDirty_ || (scene_ && changed_)) {
        exportProblem_ = tr("The project could not be saved, so nothing was exported.");
        logInfo("Export: the project could not be saved");
        return;
    }
    saveSettings();
    export_ = std::make_shared<ExportRun>();
    const GameExport wish{.project = project_.name, .folder = gameFolder(exportParent(), project_), .server = exportServer_};
    ExportRun* run = export_.get(); // (it outlives the thread: its end waits for it)
    run->thread = std::jthread([run, wish] {
        try {
            run->result = exportGame(wish, run->progress);
        } catch (const std::exception& error) { // (a name the system cannot write, no memory)
            run->result = {.problem = packText("The export failed: {}", error.what()), .folder = wish.folder};
        }
        run->finished = true;
    });
}

// Per frame: whether the export has ended
void Editor::updateExport() {
    if (!exporting() || !export_->finished) return;
    export_->told = true;
    export_->thread.join();
    const ExportResult& result = export_->result;
    for (const std::string& note : result.notes) logInfo("Export: {}", plainText(note));
    if (!result.problem.empty()) {
        logInfo("Export failed: {}", plainText(result.problem));
        say(trText(result.problem), 8);
        return;
    }
    say(trf("Game exported: {}", utf8Of(result.folder)), 8);
    if (options_.maxFrames == 0) showFolder(result.folder); // (not in a test run)
}

// Name and icon of the finished game
float Editor::drawGameFields(float x, float y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S, labelW = 60 * S;
    // The icon at the right of both rows, as the program will show it
    const float iconW = 2 * rowH + gap, fieldW = w - iconW - 10 * S;
    const float iconX = x + w - iconW;
    if (!drawImageThumb(kGameIconMedia, iconX, y, iconW, iconW)) overlay_->rect(iconX, y, iconW, iconW, th().ui.field);
    const Project::GameInfo before = project_.game;
    std::string title = project_.gameTitle();
    ui_->textField(tr("Name"), title, 48, x, y, fieldW, rowH, labelW);
    project_.game.title = title == project_.name ? std::string() : title; // (empty: the name of the project, also a later one)
    y += rowH + gap;

    std::vector<DropItem> images{{.value = std::string(), .label = tr("Picture of the project")}};
    bool known = project_.game.icon.empty();
    for (const std::string& name : projectImages()) {
        if (name.ends_with(".pix")) continue; // (pixel pictures are for maps in 2D)
        images.push_back({.value = name});
        known |= name == project_.game.icon;
    }
    std::string chosen;
    overlay_->text(x, y + (rowH - Overlay::lineHeight(S)) * 0.5f, tr("Icon"), th().textDim, S);
    if (dropField("game icon", project_.game.icon.empty() ? tr("Picture of the project") : project_.game.icon, project_.game.icon,
                  std::move(images), x + labelW, y, fieldW - labelW, rowH, chosen, !known, {}, "images " + project_.name))
        project_.game.icon = chosen;
    if (!(project_.game == before)) projectChanged();
    return y + rowH + gap;
}

void Editor::closeExport() {
    exportOpen_ = false;
    ui_->focus(-1); // (the workspace below counts its fields anew)
}

// A window over the workspace, as high as what is in it
void Editor::drawExportWindow() {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight(), top = titleBottom();
    const float line = std::max(1.0f, std::round(S)), rowH = kRowH * S, gap = 6 * S, headH = 52 * S, margin = 16 * S;
    const float colW = std::min(W - 2 * margin, 520 * S), colX = std::round((W - colW) * 0.5f);
    // It stands where one with a result below the button is in the middle, so it only grows downwards
    const float most = H - top - 2 * margin, winH = std::min(std::ceil(headH + exportHeight_ + line), most);
    const float winY = std::round(top + margin + std::max(0.0f, std::min((most - 480 * S) * 0.5f, most - winH)));
    ui_->onlyFromHere();
    const Input& in = window_->input();
    const bool   outside = in.wasMouseClicked() && in.mouseY() >= top && (in.mouseX() < colX || in.mouseX() >= colX + colW ||
                                                                       in.mouseY() < winY || in.mouseY() >= winY + winH);
    if ((!ui_->typing() && in.wasKeyPressed(VK_ESCAPE)) || (outside && !exporting())) closeExport();

    overlay_->rect(0, top, W, H - top, 0x00000090);
    overlay_->rect(colX, winY, colW, winH, th().panel);
    overlay_->rect(colX, winY, colW, headH, th().header);
    overlay_->rect(colX, winY + headH - line, colW, line, th().border);
    overlay_->outline(colX, winY, colW, winH, line, th().border);
    const float x = colX + 18 * S, w = colW - 36 * S, listTop = winY + headH, listH = winH - headH - line;
    overlay_->text(x, winY + (headH - Overlay::lineHeight(1.35f * S)) * 0.5f, tr("Export##game"), th().text, 1.35f * S, true, FontStyle::Bold);
    const std::string close = tr("Close");
    const float closeW = Overlay::textWidth(close, S, FontStyle::Bold) + 28 * S;
    if (ui_->button(close, x + w - closeW, winY + (headH - 26 * S) * 0.5f, closeW, 26 * S)) closeExport();

    float y = listTop + 14 * S - exportScroll_;
    ui_->setClip(x, listTop, w, listH); // (what does not fit takes no click and is not seen)
    overlay_->setClip(colX + line, listTop, colW - 2 * line, listH);

    const bool running = exporting();
    y += wrappedText(*overlay_, x, y, w,
                     tr("Makes a folder with everything the game needs. Send it as a zip file: whoever plays it needs neither the "
                        "editor nor the project."), th().textDim, S * 0.95f) + 14 * S;
    y = drawGameFields(x, y, w);
    const Project::GameInfo before = project_.game;
    const float half = std::floor((w - 2 * gap) * 0.5f);
    ui_->textField(tr("Version"), project_.game.version, 16, x, y, half, rowH, 60 * S);
    ui_->textField(tr("Made by"), project_.game.author, 48, x + half + 2 * gap, y, half, rowH, 60 * S);
    if (!(project_.game == before)) projectChanged();
    y += rowH + 16 * S;

    const std::string choose = tr("Choose ...");
    const float chooseW = Overlay::textWidth(choose, S, FontStyle::Bold) + 24 * S;
    ui_->textField(tr("Folder"), exportFolder_, 400, x, y, w - chooseW - gap, rowH, 60 * S);
    if (ui_->button(choose, x + w - chooseW, y, chooseW, rowH)) window_->chooseFolder(tr("Folder for the game"));
    y += rowH + gap;
    const std::filesystem::path folder = gameFolder(exportParent(), project_);
    overlay_->text(x + 60 * S, y, fitPath(utf8Of(folder), w - 60 * S, S * 0.9f), th().textDim, S * 0.9f);
    y += 24 * S;
    if (ui_->checkbox(tr("With a server program"), exportServer_, x, y, w, rowH)) exportServer_ = !exportServer_;
    y += rowH + 16 * S;

    if (!projectPlayable()) {
        y += wrappedText(*overlay_, x, y, w, tr("The project does not run like this - see the runes and phases"), th().error, S) + gap;
    }
    const float buttonH = rowH * 1.3f;
    if (running) {
        // How far it is; the page can be left meanwhile
        const std::string cancel = tr("Cancel");
        const float cancelW = Overlay::textWidth(cancel, S, FontStyle::Bold) + 28 * S, barW = w - cancelW - 12 * S;
        overlay_->text(x, y, trText(export_->progress.text()), th().text, S);
        overlay_->rect(x, y + 20 * S, barW, 6 * S, th().ui.field);
        overlay_->rect(x, y + 20 * S, barW * std::clamp(export_->progress.share.load(), 0.0f, 1.0f), 6 * S, th().accent);
        if (ui_->button(cancel, x + w - cancelW, y, cancelW, buttonH)) export_->progress.cancel = true;
        y += buttonH + 10 * S;
    } else {
        const std::string label = tr("Export##game");
        const float buttonW = std::max(120 * S, Overlay::textWidth(label, S, FontStyle::Bold) + 40 * S);
        if (ui_->button(label, x, y, buttonW, buttonH, true)) startExport();
        y += buttonH + 14 * S;
        y = drawExportResult(x, y, w);
    }
    ui_->noClip();
    overlay_->noClip();
    exportHeight_ = y + exportScroll_ - listTop + 12 * S;
    exportScroll_ = std::max(exportScroll_, 0.0f);
    scrollArea(exportScroll_, exportHeight_, colX, listTop, colW, listH);
}

// How the last export ended: what is wrong, or what there is now and what to do with it
float Editor::drawExportResult(float x, float y, float w) {
    const float S = s(), gap = 6 * S;
    if (!exportProblem_.empty()) return y + wrappedText(*overlay_, x, y, w, exportProblem_, th().error, S) + gap;
    if (!export_) return y;
    const ExportResult& result = export_->result;
    if (!result.problem.empty()) return y + wrappedText(*overlay_, x, y, w, trText(result.problem), th().error, S) + gap;
    overlay_->text(x, y, trf("Finished: {} files, {} MB", result.files, (result.bytes + 500'000) / 1'000'000), th().ok, S, true, FontStyle::Bold);
    y += 24 * S;
    for (const std::string& note : result.notes) y += wrappedText(*overlay_, x, y, w, trText(note), th().error, S) + gap;
    float buttonX = x;
    const auto button = [&](const std::string& label) {
        const float width = Overlay::textWidth(label, S, FontStyle::Bold) + 28 * S;
        const bool  clicked = ui_->button(label, buttonX, y, width, kRowH * 1.15f * S);
        buttonX += width + gap;
        return clicked;
    };
    if (button(tr("Show the folder"))) showFolder(result.folder);
    if (button(tr("Start the game"))) startExportedGame();
    y += kRowH * 1.15f * S + 12 * S;
#ifdef _WIN32
    y += wrappedText(*overlay_, x, y, w,
                     tr("Windows may warn at the first start, because the game is not signed: \"More info\", then \"Run anyway\"."),
                     th().textDim, S * 0.95f) + gap;
#endif
    return y;
}

void Editor::startExportedGame() {
    std::string error;
    const std::filesystem::path& program = export_->result.program;
    processRunning(exportedGame_); // clean up the one from last time
    if (!startProcess(program, {}, userDataDir() / "editor" / "exported.log", exportedGame_, error))
        say(trf("{} does not start: {}", utf8Of(program.filename()), error), 8);
}

// Test steps:
//   game title|icon|version|author|without TEXT ("-" = empty; without adds one more path)
//   export-page                                    opens the window
//   export FOLDER [server] [go-on]                 exports into FOLDER/NAME; the next step waits for its end (go-on: not)
//   export-wait                                    waits for it
bool Editor::runExportScript(const std::vector<std::string>& w) {
    if (w[0] == "game" && w.size() > 2) {
        const std::string value = w[2] == "-" ? std::string() : w[2];
        Project::GameInfo& game = project_.game;
        if (w[1] == "title") game.title = value;
        else if (w[1] == "icon") game.icon = value;
        else if (w[1] == "version") game.version = value;
        else if (w[1] == "author") game.author = value;
        else if (w[1] == "without" && value.empty()) game.without.clear();
        else if (w[1] == "without") game.without.push_back(value);
        else logInfo("Editor script: game {} is unknown", w[1]);
        projectChanged();
    } else if (w[0] == "export-page") {
        openExport();
    } else if (w[0] == "export" && w.size() > 1) {
        openExport();
        exportFolder_ = w[1];
        exportServer_ = std::ranges::find(w, "server") != w.end();
        exportHolds_ = std::ranges::find(w, "go-on") == w.end();
        startExport();
    } else if (w[0] == "export-wait") {
        exportHolds_ = true;
    } else {
        return false;
    }
    return true;
}
