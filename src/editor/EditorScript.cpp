// Scripts in the editor - see Editor.h, logic/Script.h and docs/scripts.md.
//
// The tab of a script (runes/NAME.luau) shows its text (editor/ui/CodeEdit) instead of a canvas; on the right stand the
// events and functions of the engine to look up and to insert, below the mistakes with their lines. While someone types
// (what is offered for the names while typing: EditorScriptNames.cpp)
// only this script is compiled, after a short pause; the rest of the project follows when the keyboard leaves the text,
// and before saving and playing (flushScript). Undo inside the text is its own; the undo of the editor has a step
// whenever the typing rests.
#include <algorithm>
#include <cmath>
#include <format>
#include <functional>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "editor/ui/EditorHints.h"
#include "editor/ui/EditorLayout.h"
#include "logic/LogicNodes.h"
#include "logic/Script.h"
#include "platform/Keys.h"

using namespace logic_ui;

namespace {
constexpr double kCompileAfter = 0.5; // s without a change
constexpr double kStepAfter = 2.0;    // ... until it is a step of undo and can be saved by itself

std::string pinNames(const std::vector<PinDef>& pins) {
    std::string names;
    for (const PinDef& pin : pins) names += (names.empty() ? "" : ", ") + std::string(pin.key);
    return names;
}

bool containsWord(std::string_view text, std::string_view lower) {
    return std::ranges::search(text, lower, [](char a, char b) { return (a >= 'A' && a <= 'Z' ? (char)(a - 'A' + 'a') : a) == b; }).begin() !=
               text.end() || lower.empty();
}
} // namespace

std::string Editor::newScriptText(RuneKind kind) {
    if (kind == RuneKind::Screen)
        return std::format("--!screen\n-- {}\non(\"screen.frame\", function(delta, time)\n    screen.text({{ text = \"Hello\", y = 40, anchor = 2 }})\nend)\n",
                           tr("Draws the screen for every picture, as text: on the right stand all events and functions"));
    return std::format("-- {}\nvar \"Points\" {{ value = 0 }}\n\non(\"match_start\", function()\n    Points = 0\nend)\n",
                       tr("What happens in a match, as text: on the right stand all events and functions"));
}

CodeEdit& Editor::codeOf(const std::string& path) {
    CodeEdit& code = codes_[path];
    if (const Rune* rune = project_.findRune(path)) { // (changed elsewhere: undo of the editor, another project)
        std::string text = rune->script;
        std::erase(text, '\r');
        if (text != code.text() && !(code.text().empty() && text == "\n")) code.setText(text);
    }
    return code;
}

// Another project: what was open, looked for and wrong in the scripts of the one before
void Editor::forgetScripts() {
    codes_.clear();
    scriptPending_ = scriptCompile_ = false;
    scriptBack_.clear(), scriptForward_.clear();
    scriptJump_.reset(), scriptRune_.clear();
    scriptPicker_ = {}, scriptHelp_ = {};
    scriptIndexOf_.clear(); // (read anew)
    scriptTouched_.clear();
    scriptsFolded_.clear(), scriptsSearch_.clear(), scriptsScroll_ = 0;
    templateSearch_.clear();
    search_.rows.clear(), search_.revision = ~0ull, search_.index = -1;
    LogicWatch::problems(scriptFaultsSeen_, scriptFaults_); // (what it still tells is of that match)
    scriptFaults_.clear();
    scriptFaultsKnown_ = 0;
}

// Takes over what was typed: into the project right away, compiled after a pause
void Editor::scriptTyped(const CodeEdit& code) {
    Rune* rune = project_.findRune(runeOpen_);
    if (!rune) return;
    rune->script = code.text().empty() ? "\n" : code.text(); // (an empty text would make it a rune)
    rune->readHead();
    projectDirty_ = true;
    scriptPending_ = historyPending_ = true;
    scriptCompile_ = true;
    scriptTypedAt_ = time_;
    scriptTypedIn_ = runeOpen_;
    scriptIndex_.update(runeOpen_, code.text());
    if (scriptTouched_.insert(runeOpen_).second) std::erase_if(scriptFaults_, [&](const auto& fault) { return fault.path == runeOpen_; });
}

void Editor::flushScript() {
    if (!scriptPending_) return;
    scriptPending_ = scriptCompile_ = false;
    projectChanged();
}

// The keyboard is in the text of a script and the typing has not come to rest yet
bool Editor::writingScript() const { return scriptPending_ && time_ - scriptTypedAt_ < kStepAfter; }

void Editor::drawScriptWorkspace() {
    const float S = s(), W = (float)window_->clientWidth(), rowH = kRowH * S, pad = kPad * S, gap = 6 * S;
    const float top = contentTop(), bottom = contentBottom(), unitsW = W / S, unitsH = (bottom - top) / S;
    const bool  problems = !logicErrors_.empty() || !scriptFaults_.empty();
    const bool  listShown = !drawingWindow_; // (a window of its own is for the text)
    float       x0 = listShown ? std::round(size_[ScriptsList] * S) : 0, x1 = W - std::round(size_[LogicRight] * S);
    if (listShown) divider(ScriptsList, true, x0, top, bottom, 1, 130, unitsW - kMinCanvas - size_[LogicRight]);
    divider(LogicRight, true, x1, top, bottom, -1, kMinSideW + 60, unitsW - kMinCanvas - (listShown ? size_[ScriptsList] : 0));
    float y1 = problems ? bottom - std::round(size_[LogicProblems] * S) : bottom;
    if (problems) divider(LogicProblems, false, y1, x0, x1, -1, 60, unitsH - 160);
    x0 = listShown ? std::round(size_[ScriptsList] * S) : 0;
    x1 = W - std::round(size_[LogicRight] * S);
    y1 = problems ? bottom - std::round(size_[LogicProblems] * S) : bottom;

    indexScripts();
    const Input& in = window_->input();
    CodeEdit&    code = openCode();
    const Rune*  shown = project_.findRune(runeOpen_);
    const bool   screen = shown && shown->kind == RuneKind::Screen;
    const bool   readOnly = runeOpen_.starts_with(kPackageMark), ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU);
    const bool   had = code.focused();
    if (scriptKeys(code) && (scriptJump_ || !scriptRune_.empty())) window_->input().swallowFrame();
    const bool taken = !readOnly && updateScriptHelp(code), listed = scriptHelp_.path == runeOpen_ && scriptHelp_.open;

    // The text first: its number among the widgets stays the same whatever stands beside it
    std::vector<CodeEdit::Note> notes;
    for (const LogicError& e : logicErrors_)
        if (e.line > 0) { // (without "Line 5: ")
            const std::string text = trText(e.text);
            const size_t      at = text.find(": ");
            notes.push_back({e.line, text.substr(at == std::string::npos ? 0 : at + 2)});
        }
    for (const LogicWatchProblem& fault : scriptFaults_)
        if (fault.path == runeOpen_ && fault.line > 0) notes.push_back({fault.line, trf("While playing: {}", faultText(fault))});
    const float bar = (codeReplaceShown_ && !readOnly ? 2 : 1) * (rowH + gap) + gap;
    std::pair<size_t, size_t> link; // with Ctrl held the name under the mouse is underlined
    if (ctrl && !dividerBusy())
        if (const auto under = code.placeUnder(in.mouseX(), in.mouseY()))
            if (scriptIndex_.findAt(runeOpen_, *under)) {
                const ScriptPlace place = scriptPlace(code.text(), *under);
                size_t            end = *under;
                while (end < code.text().size() && (std::isalnum((unsigned char)code.text()[end]) || code.text()[end] == '_')) ++end;
                link = {place.from, end};
            }
    const bool  changed = code.draw({.ui = *ui_, .overlay = *overlay_, .input = in, .window = *window_, .theme = th(), .x = x0,
                                     .y = top + bar, .w = x1 - x0, .h = y1 - top - bar, .scale = S, .time = (float)time_, .notes = notes,
                                     .known = [screen](std::string_view name) { return scriptWord(name, false, screen) != nullptr; }, .readOnly = readOnly,
                                     .marked = codeFind_, .link = link, .whole = scriptReadable, .keysTaken = listed}) || taken;
    if (changed) scriptTyped(code);
    refreshScriptHelp(code, changed);
    if (const auto at = code.takeLinkClick()) goToDefinition(code, *at);
    if (in.wasRightClicked() && !drawingWindow_ && code.placeUnder(in.mouseX(), in.mouseY())) {
        if (!code.selected()) code.select(*code.placeUnder(in.mouseX(), in.mouseY()), *code.placeUnder(in.mouseX(), in.mouseY()));
        openScriptMenu(code, readOnly);
    }
    if (code.focused()) {
        if (in.wasKeyPressed(VK_ESCAPE) && !std::exchange(scriptHelp_.escape, false)) ui_->focus(-1);
        if (ctrl && in.wasKeyPressed('S')) saveAll();
        if (in.wasKeyPressed(VK_F1 + 4) && !game_) {
            flushScript();
            play(); // F5
            return;
        }
    }
    if (ctrl && (in.wasKeyPressed('F') || (in.wasKeyPressed('H') && !readOnly)) && !in.isKeyHeld(VK_SHIFT)) {
        codeReplaceShown_ = in.wasKeyPressed('H') || (codeReplaceShown_ && !code.focused());
        if (const std::string chosen = code.selectedText(); !chosen.empty() && chosen.find('\n') == std::string::npos) codeFind_ = chosen;
        codeFindFocus_ = true;
    }
    const bool next = in.wasKeyPressed(VK_F1 + 2); // F3, Shift: back
    if (scriptCompile_ && scriptTypedIn_ == runeOpen_ && time_ - scriptTypedAt_ > kCompileAfter) { // only this one: the project may be large
        scriptCompile_ = false;
        logicErrors_.clear();
        if (const Rune* rune = project_.findRune(runeOpen_)) logicProgram_ = project_.compileRune(*rune, logicErrors_);
        if (const auto own = std::ranges::count(logicErrors_, std::string(), &LogicError::script); own > 0) runeErrors_[runeOpen_] = (int)own;
        else runeErrors_.erase(runeOpen_);
    }
    if (scriptPending_ && scriptTypedIn_ == runeOpen_ && had && !code.focused()) flushScript();

    // Above it: finding
    panelGround(x0, top, x1 - x0, bar);
    const float buttonW = 34 * S, findW = std::min(300 * S, x1 - x0 - 2 * pad - 2 * (buttonW + gap)), fx = x0 + pad;
    if (codeFindFocus_) {
        ui_->focusNextText(true);
        codeFindFocus_ = false;
    }
    const bool found = ui_->textField(tr("Find"), codeFind_, 80, fx, top + gap, findW, rowH);
    float      bx = fx + findW + gap;
    const bool back = ui_->button("<", bx, top + gap, buttonW, rowH), on = ui_->button(">", bx + buttonW + gap, top + gap, buttonW, rowH);
    if (found || back || on || next) {
        if (!code.find(codeFind_, !(back || (next && in.isKeyHeld(VK_SHIFT)))) && !codeFind_.empty()) say(trf("\"{}\" is not in this script", codeFind_));
    }
    bx += 2 * (buttonW + gap) + gap;
    if (!codeFind_.empty()) { // "3 of 17"
        const auto [at, count] = code.foundAt(codeFind_);
        const std::string places = count == 0 ? tr("not there") : at > 0 ? trf("{} of {}", at, count) : std::to_string(count);
        bx += overlay_->text(bx, top + gap + (rowH - Overlay::lineHeight(S)) * 0.5f, places, count ? th().textDim : th().error, S) + 2 * gap;
    }
    if (codeReplaceShown_ && !readOnly) {
        const float       ry = top + 2 * gap + rowH;
        const std::string one = tr("Replace"), all = tr("Replace all");
        const float       w1 = Overlay::textWidth(one, S, FontStyle::Bold) + 20 * S, w2 = Overlay::textWidth(all, S, FontStyle::Bold) + 20 * S;
        const bool        entered = ui_->textField(tr("Replace with"), codeReplace_, 200, fx, ry, findW, rowH);
        if (ui_->button(one, fx + findW + gap, ry, w1, rowH) || entered) {
            const unsigned before = code.revision();
            if (!code.replaceFound(codeFind_, codeReplace_) && !codeFind_.empty()) say(trf("\"{}\" is not in this script", codeFind_));
            if (code.revision() != before) scriptTyped(code);
        }
        if (ui_->button(all, fx + findW + 2 * gap + w1, ry, w2, rowH)) {
            const int count = code.replaceAll(codeFind_, codeReplace_);
            if (count > 0) scriptTyped(code);
            say(count > 0 ? trn("{} place replaced", "{} places replaced", count) : trf("\"{}\" is not in this script", codeFind_));
        }
    }
    const std::string where = trf("Line {}, column {}", code.line() + 1, code.column() + 1);
    if (const float w = Overlay::textWidth(where, S); bx + w < x1 - pad)
        overlay_->text(x1 - pad - w, top + gap + (rowH - Overlay::lineHeight(S)) * 0.5f, where, th().textDim, S);

    drawScriptWords(code, x1, top, W - x1, bottom - top, readOnly);
    if (problems) drawScriptProblems(x0, y1, x1 - x0, bottom - y1);
    if (listShown) drawScriptList(0, top, x0, bottom - top);
    drawScriptHelp(code);
    drawScriptPicker();

    hint_ = readOnly ? tr("A script of a package: it can be read here, not changed")
                     : tr(kHintScript);
    if (!logicErrors_.empty()) {
        figures_ = trn("{} error in the script - it does not run like this", "{} errors in the script - it does not run like this",
                       (long long)logicErrors_.size());
        figuresColor_ = th().error;
    } else {
        figures_ = trf("Script in order: {}, {}", trn("{} line", "{} lines", (long long)code.lines()), trn("{} rule", "{} rules", (long long)logicProgram_.entries.size()));
        figuresColor_ = th().ok;
    }
}

// Left of the text: the runes and scripts of the project. A click opens one; those the project itself names (the rules of
// every match, its screen) have a colored icon
void Editor::drawScriptList(float x, float y, float w, float h) {
    const float  S = s(), line = std::max(1.0f, std::round(S)), step = 20 * S, bottom = y + h, pad = 6 * S, buttonH = kRowH * S;
    const Input& in = window_->input();
    panelGround(x, y, w, h);
    overlay_->rect(x + w - line, y, line, h, th().border);
    y = panelHeader(x, y, w - line, tr("Runes and scripts")) + 3 * S;
    listSearch(scriptsSearch_, x + 5 * S, y, w - 10 * S - line);
    y += 23 * S;
    std::string wanted = scriptsSearch_;
    for (char& c : wanted) c = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
    if (scriptsRevealed_ != runeOpen_) // opened from anywhere: the folders around it unfold
        for (std::string f = pathFolder(runeOpen_); !f.empty(); f = pathFolder(f)) scriptsFolded_.erase(f);

    struct Row {
        std::string path;
        int         depth = 0;
        const Rune* rune = nullptr; // none: a folder
    };
    std::vector<Row> rows;
    const std::function<void(const std::string&, int)> add = [&](const std::string& folder, int depth) {
        const size_t start = folder.empty() ? 0 : folder.size() + 1;
        std::string  last;
        for (const Rune& rune : project_.runes) { // (sorted by their paths)
            if (start > 0 && !(rune.path.starts_with(folder) && rune.path.size() > start && rune.path[start - 1] == '/')) continue;
            const size_t slash = rune.path.find('/', start);
            if (slash == std::string::npos) continue;
            const std::string inside = rune.path.substr(0, slash);
            if (inside == last || std::ranges::any_of(rows, [&](const Row& row) { return !row.rune && row.path == inside; })) continue;
            last = inside;
            rows.push_back({inside, depth});
            if (!scriptsFolded_.contains(inside)) add(inside, depth + 1);
        }
        for (const Rune& rune : project_.runes)
            if (pathFolder(rune.path) == folder) rows.push_back({rune.path, depth, &rune});
    };
    if (wanted.empty()) add({}, 0);
    else
        for (const Rune& rune : project_.runes)
            if (containsWord(rune.path, wanted)) rows.push_back({rune.path, 0, &rune});

    const float buttonY = bottom - buttonH - 6 * S, listH = buttonY - 6 * S - y;
    if (scriptsRevealed_ != runeOpen_) {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].rune && rows[i].path == runeOpen_)
                if (const float at = (float)i * step; at < scriptsScroll_ || at + step > scriptsScroll_ + listH) scriptsScroll_ = std::max(at - listH * 0.4f, 0.0f);
        scriptsRevealed_ = runeOpen_;
    }
    const float bar = scrollArea(scriptsScroll_, (float)rows.size() * step, x, y, w - kGrip, listH), right = x + w - (bar > 0 ? kGrip + bar : 0) - 3 * S;
    const bool  over = !dividerBusy() && !scrollDrag_ && in.mouseX() >= x && in.mouseX() < right && in.mouseY() >= y && in.mouseY() < y + listH;
    std::string clicked;
    overlay_->setClip(x, y, w - line, listH);
    for (size_t i = (size_t)(scriptsScroll_ / step); i < rows.size(); ++i) {
        const Row&  row = rows[i];
        const float ry = y + (float)i * step - scriptsScroll_, ty = ry + (step - Overlay::lineHeight(S)) * 0.5f;
        if (ry >= y + listH) break;
        const bool hot = over && in.mouseY() >= ry && in.mouseY() < ry + step, open = row.rune && row.path == runeOpen_;
        if (open || hot) overlay_->rect(x + 2 * S, ry, right - x - 2 * S, step, open ? th().selection : th().hover);
        const float ix = x + pad + (float)row.depth * 12 * S + iconSize() * 0.5f, tx = ix + iconSize() * 0.5f + 5 * S;
        if (!row.rune) {
            iconCentered(scriptsFolded_.contains(row.path) ? Icon::ChevronRight : Icon::ChevronDown, ix, ry + step * 0.5f, th().textDim);
            overlay_->text(tx, ty, fitText(pathName(row.path), right - tx - 4 * S, S), hot ? th().text : th().textDim, S);
            if (hot && in.wasMouseClicked()) {
                ui_->focus(-1);
                if (!scriptsFolded_.erase(row.path)) scriptsFolded_.insert(row.path);
            }
            continue;
        }
        const bool runs = row.path == project_.screenRune || project_.runsInProject(row.path);
        const bool wrong = runeErrors_.contains(row.path) || std::ranges::any_of(scriptFaults_, [&](const LogicWatchProblem& f) { return f.path == row.path; });
        iconCentered(runeIcon(*row.rune), ix, ry + step * 0.5f, runs ? th().accent : th().textDim);
        if (const std::string key = "script " + row.path; renaming(key)) {
            std::string name;
            if (renameField(key, tx - 4 * S, ry, right - tx, step - line, name) && !name.empty() && name != row.rune->name()) {
                if (!renameRune(std::string(row.path), name)) say(trf("\"{}\" does not work as a name: not valid, or taken already", name));
                overlay_->noClip();
                return; // (the list has changed)
            }
            continue;
        }
        overlay_->text(tx, ty, fitText(wanted.empty() ? row.rune->name() : row.path, right - tx - (wrong ? 14 : 4) * S, S), wrong ? th().error : th().text, S);
        if (wrong) overlay_->rect(right - 11 * S, ry + 7 * S, 6 * S, 6 * S, th().error);
        if (hot && in.wasRightClicked()) scriptListMenu(row.path);
        if (hot && in.wasMouseClicked()) clicked = row.path;
    }
    overlay_->noClip();
    if (rows.empty()) overlay_->text(x + 8 * S, y + 3 * S, tr("Nothing fits"), th().textDim, S);
    if (ui_->button(tr("+ New script"), x + pad, buttonY, w - 2 * pad - line, buttonH)) {
        const std::string folder = runeOpen_.starts_with(kPackageMark) ? std::string() : pathFolder(runeOpen_);
        openPopup({{.label = folder.empty() ? tr("(top level)") : folder},
                   {.label = tr("Script (rules as text)"), .run = [this, folder] { newScriptBeside(folder, RuneKind::Logic); }},
                   {.label = tr("Script (screen as text)"), .run = [this, folder] { newScriptBeside(folder, RuneKind::Screen); }}});
    }
    if (!clicked.empty() && clicked != runeOpen_) {
        noteScriptVisit();
        scriptRune_ = clicked; // (its tab opens at the start of the next frame)
    }
}

void Editor::newScriptBeside(const std::string& folder, RuneKind kind) {
    const std::string name = freeEntryName(folder, tr("New script"));
    if (!createRune(folder, name, kind, newScriptText(kind))) return;
    const std::string path = runePath(folder, name);
    scriptsSearch_.clear();
    openRune(path);
    beginRename("script " + path, name);
}

void Editor::scriptListMenu(const std::string& path) {
    std::vector<PopupItem> items;
    items.push_back({.label = tr("Open"), .run = [this, path] { openRune(path); }});
    items.push_back({.label = tr("Open in its own window"), .run = [this, path] {
                         openRune(path);
                         if (tabWindowOf(path) < 0) detachTab(activeTab_);
                     }});
    items.push_back({.label = tr("Where it is named"), .key = "Ctrl+Shift+F", .run = [this, path] { openSearch(path, true); }});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Rename"), .run = [this, path] { beginRename("script " + path, pathName(path)); }});
    items.push_back({.label = tr("Delete"), .run = [this, path] {
                         if (AssetEntry entry; findEntry(path, entry)) deleteEntry(entry);
                     }});
    openPopup(std::move(items));
}

// Below, only while there is something wrong: what the compiler says and what ended in the match. A click leads there, in
// another script too
void Editor::drawScriptProblems(float x, float y, float w, float h) {
    const float S = s(), line = std::max(1.0f, std::round(S)), rowH = 19 * S;
    panelGround(x, y, w, h);
    overlay_->rect(x, y, w, line, th().border);
    const size_t count = logicErrors_.size() + scriptFaults_.size();
    const float  top = panelHeader(x, y + line, w, trn("{} problem", "{} problems", (long long)count)) + 3 * S;
    const Input& in = window_->input();
    int          row = 0;
    const auto   show = [&](const std::string& text, const std::string& path, int at) {
        const float ry = top + (float)row++ * rowH;
        if (ry + rowH > y + h) return;
        const bool hot = at > 0 && !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= ry && in.mouseY() < ry + rowH;
        if (hot) overlay_->rect(x + 2 * S, ry, w - 4 * S, rowH, th().hover);
        overlay_->rect(x + kPad * S, ry + 6 * S, 6 * S, 6 * S, th().error);
        overlay_->text(x + kPad * S + 14 * S, ry + 1 * S, fitText(text, w - 2 * kPad * S - 14 * S, S), th().text, S);
        if (hot && in.wasMouseClicked()) goToScript({path, at - 1, 0, -1});
    };
    for (const LogicError& e : logicErrors_) show(trText(e.text), e.script.empty() ? runeOpen_ : e.script, e.script.empty() ? e.line : e.scriptLine);
    for (const LogicWatchProblem& fault : scriptFaults_) {
        std::string text = trf("While playing, \"{}\", line {}: {} (event \"{}\")", fault.path, fault.line, faultText(fault), tr(fault.event));
        if (fault.times > 1) text += "  ·  " + trn("{} time", "{} times", (long long)fault.times);
        show(text, fault.path, fault.line);
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Errors while a match is played in the editor
// ---------------------------------------------------------------------------------------------------------------------
std::string Editor::faultText(const LogicWatchProblem& fault) { return trText(fault.text); }

void Editor::updateScripts() {
    if (!scriptRune_.empty()) openRune(std::exchange(scriptRune_, {}));
    if (scriptJump_) {
        const ScriptSpot spot = *std::exchange(scriptJump_, std::nullopt);
        if (const Rune* rune = project_.findRune(spot.path); rune && rune->isScript()) {
            openRune(spot.path);
            CodeEdit&    code = codeOf(spot.path);
            const size_t from = code.startOf(spot.line) + (size_t)spot.column;
            if (spot.length < 0) code.goTo(spot.line);
            else code.select(from, from + (size_t)spot.length);
        }
    }
    const size_t before = scriptFaults_.size();
    if (LogicWatch::problems(scriptFaultsSeen_, scriptFaults_)) {
        std::erase_if(scriptFaults_, [&](const LogicWatchProblem& fault) { return scriptTouched_.contains(fault.path); });
        for (size_t i = before; i < scriptFaults_.size(); ++i)
            logInfo("Editor: error while playing, script \"{}\", line {}: {}", scriptFaults_[i].path, scriptFaults_[i].line, plainText(scriptFaults_[i].text));
    }
    scriptFaultsKnown_ = std::min(scriptFaultsKnown_, scriptFaults_.size());
    if (scriptFaultsKnown_ >= scriptFaults_.size()) return;
    Input& in = window_->input();
    float  x, y, w, h;
    scriptFaultRect(x, y, w, h);
    const bool over = !in.isMouseCaptured() && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + h;
    scriptFaultHot_ = !over ? 0 : in.mouseX() >= x + w - h ? 2 : 1;
    const bool clicked = in.wasMouseClicked();
    if (over) in.swallowMouse(); // (whoever writes a script goes on typing)
    if (!clicked || !over) return;
    const LogicWatchProblem fault = scriptFaults_[scriptFaultsKnown_];
    if (scriptFaultHot_ == 2) scriptFaultsKnown_ = scriptFaults_.size();
    else if (!fault.path.empty()) goToScript({fault.path, std::max(fault.line - 1, 0), 0, -1}), ++scriptFaultsKnown_;
}

// Saved while a match is played in the editor: the scripts of its screen take their place in it at once, they only draw.
// Rules go on as they began (what they have changed in the world does not fit another version of them)
void Editor::applyScreenScripts() {
    std::vector<std::string> screens, rules;
    for (const std::string& path : scriptTouched_)
        if (const Rune* rune = project_.findRune(path)) (rune->kind == RuneKind::Screen ? screens : rules).push_back(path);
    const Rune* screen = project_.findRune(project_.screenRune);
    if (screens.empty() || !screen || screen->kind != RuneKind::Screen) return;
    Clock clock;
    switch (game_->reloadScreen(project_)) {
    case Game::ScreenReload::Nothing: return say(tr("Saved. The new screen comes with the next start of the game"), 6);
    case Game::ScreenReload::Errors: return say(tr("Saved. The game keeps its screen: the new one does not run"), 6);
    case Game::ScreenReload::Applied: break;
    }
    Project::setScreensInMemory(project_); // (another world of this game, and its title, begin with it too)
    for (const std::string& path : screens) {
        scriptTouched_.erase(path);
        LogicWatch::forgetProblems(path);
    }
    logInfo("Editor: {} scripts of the screen changed in the running game, in {:.0f} ms", screens.size(), clock.tick() * 1000.0f);
    say(rules.empty() ? tr("Saved, and the game shows the new screen") : tr("Saved. The game shows the new screen, changed rules with the next start"), 4);
}

void Editor::scriptFaultRect(float& x, float& y, float& w, float& h) const {
    recoveryBannerRect(x, y, w, h);
    if (recoveryFound_) y += h + 4 * s();
}

void Editor::drawScriptFault() {
    if (scriptFaultsKnown_ >= scriptFaults_.size()) return;
    const LogicWatchProblem& fault = scriptFaults_[scriptFaultsKnown_];
    const size_t             more = scriptFaults_.size() - scriptFaultsKnown_ - 1;
    float                    x, y, w, h;
    scriptFaultRect(x, y, w, h);
    const float S = s(), textY = y + (h - Overlay::lineHeight(S)) * 0.5f;
    overlay_->rect(x, y, w, h, scriptFaultHot_ == 1 ? th().header : th().tooltip);
    overlay_->outline(x, y, w, h, std::max(1.0f, std::round(1.5f * S)), th().error);
    std::string side = fault.path.empty() ? std::string() : tr("Open the script");
    if (more > 0) side = trn("{} more", "{} more##errors", (long long)more) + "  ·  " + side;
    const float sideW = Overlay::textWidth(side, S, FontStyle::Bold);
    overlay_->text(x + w - h - 6 * S - sideW, textY, side, scriptFaultHot_ == 1 ? th().text : th().accent, S, false, FontStyle::Bold);
    iconCentered(Icon::Close, x + w - h * 0.5f, y + h * 0.5f, scriptFaultHot_ == 2 ? th().text : th().textDim);
    const std::string text = fault.path.empty() ? faultText(fault) : trf("Error in \"{}\", line {}: {}", fault.path, fault.line, faultText(fault));
    overlay_->text(x + 10 * S, textY, fitText(text, w - h - sideW - 28 * S, S), th().text, S);
}

// Right: whether it runs in every match, what the word at the caret means, and everything the engine offers
void Editor::drawScriptWords(CodeEdit& code, float x0, float y0, float w0, float h0, bool readOnly) {
    const float  S = s(), rowH = kRowH * S, pad = kPad * S, gap = 6 * S, x = x0 + pad, w = w0 - 2 * pad, line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    panelGround(x0, y0, w0, h0);
    overlay_->rect(x0, y0, line, h0, th().border);
    float y = panelHeader(x0 + line, y0, w0 - line, tr("Events and functions")) + gap;
    const Rune* rune = project_.findRune(runeOpen_);
    const bool  screen = rune && rune->kind == RuneKind::Screen;
    const bool  runs = screen ? project_.screenRune == runeOpen_ : project_.runsInProject(runeOpen_);
    if (screen) {
        if (ui_->checkbox(tr("Is the screen of the project"), runs, x, y, w, rowH)) {
            project_.screenRune = runs ? std::string() : runeOpen_;
            projectChanged();
        }
    } else if (ui_->checkbox(tr("Runs in every match of the project"), runs, x, y, w, rowH)) {
        const std::string path = runeOpen_;
        setRunsInProject(path, !runs);
    }
    y += rowH + gap;
    ui_->textField(tr("Search"), codeSearch_, 40, x, y, w, rowH);
    y += rowH + gap;

    // The rows: events first
    std::string wanted = codeSearch_;
    for (char& c : wanted)
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    std::vector<const ScriptWord*> shown;
    for (const ScriptWord& word : scriptWords(screen))
        if (containsWord(word.key, wanted) || containsWord(tr(word.def->name), wanted)) shown.push_back(&word);
    const float listRow = 20 * S, helpH = std::min(190 * S, h0 * 0.4f), listH = std::max(y0 + h0 - helpH - y, listRow);
    const bool  over = in.mouseX() >= x0 && in.mouseX() < x0 + w0 && in.mouseY() >= y && in.mouseY() < y + listH && !dividerBusy();
    if (over) codeWordsTop_ -= in.wheel() * 3 * listRow;
    codeWordsTop_ = std::clamp(codeWordsTop_, 0.0f, std::max((float)shown.size() * listRow - listH, 0.0f));
    const ScriptWord* hot = nullptr;
    overlay_->setClip(x0, y, w0, listH);
    for (size_t i = (size_t)(codeWordsTop_ / listRow); i < shown.size(); ++i) {
        const ScriptWord& word = *shown[i];
        const float       ry = y + (float)i * listRow - codeWordsTop_;
        if (ry > y + listH) break;
        if (over && in.mouseY() >= ry && in.mouseY() < ry + listRow) {
            hot = &word;
            overlay_->rect(x0 + line, ry, w0 - line, listRow, th().hover);
        }
        const std::string key = word.event ? std::format("on \"{}\"", word.key) : word.key;
        const float       keyW = overlay_->text(x, ry + S, fitText(key, w, S, FontStyle::Mono), CodeEdit::sourceColor(th(), word.event ? 6 : 5), S, false, FontStyle::Mono);
        if (const float room = w - keyW - 10 * S; room > 40 * S)
            overlay_->text(x + keyW + 10 * S, ry + S, fitText(tr(word.def->name), room, S), th().textDim, S);
    }
    overlay_->noClip();
    if (shown.empty()) overlay_->text(x, y, tr("Nothing fits"), th().textDim, S);
    if (hot && in.wasMouseClicked() && !readOnly) {
        if (hot->event) {
            const std::string body = std::format("on(\"{}\", function({})\n    \nend)\n", hot->key, pinNames(hot->def->out));
            code.append(body, 6); // (never into a function; the caret in the empty line)
        } else {
            // (one with many values takes them by name)
            const bool byName = hot->def->in.size() > 5;
            code.insert(byName ? std::format("{}({{ {} = }})", hot->key, hot->def->in[0].key) : std::format("{}({})", hot->key, pinNames(hot->def->in)),
                        byName ? 3 : hot->def->in.empty() ? 0 : 1);
        }
        code.takeKeyboard();
        scriptTyped(code);
    }

    // Below: the word under the mouse, otherwise the one at the caret
    y += listH;
    overlay_->rect(x0, y, w0, line, th().border);
    y += gap;
    const std::string at = code.wordAtCaret();
    const std::string& means = scriptHelp_.path == runeOpen_ ? scriptHelp_.told.engine : at; // (what a local stands for)
    const ScriptWord* told = hot                                  ? hot
                             : scriptWord(means, false, screen)   ? scriptWord(means, false, screen)
                             : scriptHelp_.told.title.empty()     ? (scriptWord(at, false, screen) ? scriptWord(at, false, screen) : scriptWord(at, true, screen))
                                                                  : nullptr;
    overlay_->setClip(x0, y, w0, y0 + h0 - y);
    if (told) {
        overlay_->text(x, y, fitText(tr(told->def->name), w, S, FontStyle::Bold), th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
        y += wrappedText(*overlay_, x, y, w, told->line, th().text, S * 0.9f) + gap;
        if (told->def->help) wrappedText(*overlay_, x, y, w, tr(told->def->help), th().textDim, S * 0.9f);
    } else if (const ScriptHelp::Told& name = scriptHelp_.told; scriptHelp_.path == runeOpen_ && !name.title.empty()) { // made in a script
        overlay_->text(x, y, fitText(name.title, w, S, FontStyle::Bold), th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
        if (!name.line.empty()) y += wrappedText(*overlay_, x, y, w, name.line, th().text, S * 0.9f) + gap;
        if (!name.where.empty()) {
            overlay_->text(x, y, fitPath(name.where, w, S * 0.9f), th().textDim, S * 0.9f);
            y += 20 * S;
        }
        if (!name.help.empty()) wrappedText(*overlay_, x, y, w, name.help, th().textDim, S * 0.9f);
    } else {
        wrappedText(*overlay_, x, y, w, tr("Click: insert a function at the caret, an event at the end. The word at the caret is explained here."), th().textDim, S * 0.9f);
    }
    overlay_->noClip();
}

// Scripts name runes in call("PATH", ...) and use "PATH": renamed with them
void Editor::renameRuneInScripts(const std::string& before, const std::string& after) {
    if (after.empty()) return; // (deleted: the script says that the rune is missing)
    for (Rune& rune : project_.runes) {
        if (!rune.isScript() || rune.path.starts_with(kPackageMark)) continue;
        projectDirty_ = renameInScript(rune.script, before, after) || projectDirty_;
    }
}

// Every function the scripts of the project offer to runes, as flow.call_script names it ("Rules/Score#AddPoints")
std::vector<std::string> Editor::offeredFunctions() const {
    std::vector<std::string> names;
    for (const Rune& rune : project_.runes) {
        if (!rune.isScript() || rune.kind != RuneKind::Logic) continue;
        for (const RunePart& f : rune.functions) names.push_back(rune.path + kScriptFunctionMark + f.path); // (Project::refreshParts)
    }
    return names;
}

// script PATH: opens it, new if there is none · script-type TEXT (\n = new line) · script-line N · script-insert KEY ·
// script-search TEXT · script-find TEXT · script-undo · script-log · names and lists: see the steps below and
// docs/testing/editor.md
bool Editor::runScriptScript(const std::vector<std::string>& w) {
    if (w[0] == "script" && w.size() > 1) {
        if (!project_.findRune(w[1])) {
            const size_t slash = w[1].rfind('/');
            createRune(slash == std::string::npos ? std::string() : w[1].substr(0, slash),
                       slash == std::string::npos ? w[1] : w[1].substr(slash + 1), w.size() > 2 && w[2] == "screen" ? RuneKind::Screen : RuneKind::Logic,
                       newScriptText(w.size() > 2 && w[2] == "screen" ? RuneKind::Screen : RuneKind::Logic));
        }
        openRune(w[1]);
        return true;
    }
    if (w[0] == "script-fault") { // a click on the strip that names an error of the running match
        if (scriptFaultsKnown_ < scriptFaults_.size()) goToScript({scriptFaults_[scriptFaultsKnown_].path, scriptFaults_[scriptFaultsKnown_].line - 1, 0, -1}), ++scriptFaultsKnown_;
        else logInfo("Editor: no error of a script is shown");
        return true;
    }
    if (!w[0].starts_with("script-")) return false;
    const Rune* rune = project_.findRune(runeOpen_);
    if (!rune || !rune->isScript()) return false;
    CodeEdit& code = openCode();
    if (w[0] == "script-type" && w.size() > 1) {
        std::string text = w[1];
        for (size_t at = 0; (at = text.find("\\n", at)) != std::string::npos; ++at) text.replace(at, 2, "\n");
        code.insert(text);
        scriptTyped(code);
        code.takeKeyboard();
        scriptHelp_.step = true;
    } else if (w[0] == "script-line" && w.size() > 1) {
        code.goTo(std::atoi(w[1].c_str()) - 1);
    } else if (w[0] == "script-search") {
        codeSearch_ = w.size() > 1 ? w[1] : std::string();
    } else if (w[0] == "script-find" && w.size() > 1) {
        codeFind_ = w[1];
        logInfo("Editor: \"{}\" {}", codeFind_, code.find(codeFind_, true) ? std::format("found in line {}", code.line() + 1) : "not found");
    } else if (w[0] == "script-caret" && w.size() > 2) { // script-caret LINE COLUMN, from 1 (or LINE TEXT: behind this text)
        const size_t start = code.startOf(std::atoi(w[1].c_str()) - 1), found = code.text().find(w[2], start);
        const size_t at = std::isdigit((unsigned char)w[2][0]) ? start + (size_t)std::atoi(w[2].c_str()) - 1 : found == std::string::npos ? start : found + w[2].size();
        code.select(at, at);
    } else if (w[0] == "script-suggest") { // Ctrl+Space, script-suggest TEXT: takes this one of the open list
        if (w.size() < 2) {
            scriptHelp_.asked = true;
        } else {
            const auto at = std::ranges::find(scriptHelp_.list, w[1], &ScriptChoice::label);
            if (!scriptHelp_.open || at == scriptHelp_.list.end()) logInfo("Editor script: \"{}\" is not offered", w[1]);
            else takeSuggestion(code, (size_t)(at - scriptHelp_.list.begin())), scriptTyped(code);
        }
    } else if (w[0] == "script-suggestions") { // into the log
        logInfo("Editor: {} suggestions{}", scriptHelp_.open ? scriptHelp_.list.size() : 0, scriptHelp_.callee.empty() ? "" : " in " + scriptHelp_.callee);
        for (size_t i = 0; scriptHelp_.open && i < std::min(scriptHelp_.list.size(), (size_t)12); ++i) logInfo("  {} ({})", scriptHelp_.list[i].label, scriptHelp_.list[i].values);
    } else if (w[0] == "script-definition") {
        goToDefinition(code, code.caret());
    } else if (w[0] == "script-back" || w[0] == "script-forward") {
        scriptGoBack(w[0] == "script-forward");
    } else if (w[0] == "script-list" && w.size() > 1) { // script-list functions|all|scripts|line [TEXT]
        const auto kind = w[1] == "functions" ? ScriptPicker::Functions : w[1] == "all" ? ScriptPicker::AllFunctions : w[1] == "line" ? ScriptPicker::Line : ScriptPicker::Scripts;
        openScriptPicker(kind, w.size() > 2 ? w[2] : std::string());
        logInfo("Editor: {} in the list", scriptPicker_.rows.size());
    } else if (w[0] == "script-list-take") { // ... the chosen row, or row N from 1
        takeScriptRow(w.size() > 1 ? std::atoi(w[1].c_str()) - 1 : scriptPicker_.index);
    } else if (w[0] == "script-replace" && w.size() > 2) { // script-replace TEXT WITH: every place in this script
        codeFind_ = w[1], codeReplace_ = w[2], codeReplaceShown_ = true;
        logInfo("Editor: {} places replaced", code.replaceAll(codeFind_, codeReplace_));
        scriptTyped(code);
    } else if (w[0] == "script-lines" && w.size() > 1) { // script-lines comment|up|down|double|delete: the lines of the selection
        if (w[1] == "comment") code.comment();
        else if (w[1] == "up" || w[1] == "down") code.moveLines(w[1] == "up" ? -1 : 1);
        else if (w[1] == "double") code.doubleLines(true);
        else if (w[1] == "delete") code.deleteLines();
        scriptTyped(code);
    } else if (w[0] == "script-menu") { // a right click at the caret
        const auto [x, y] = code.pixelOf(code.caret());
        openScriptMenu(code, runeOpen_.starts_with(kPackageMark));
        popupX_ = x, popupY_ = y + code.lineHeight();
    } else if (w[0] == "script-where") {
        logInfo("Editor: \"{}\", line {}, column {}: {}", runeOpen_, code.line() + 1, code.column() + 1, code.text().substr(code.startOf(code.line()), code.text().find('\n', code.startOf(code.line())) - code.startOf(code.line())));
    } else if (w[0] == "script-save") { // Ctrl+S
        saveAll();
    } else if (w[0] == "script-undo") {
        code.undo();
        scriptTyped(code);
    } else if (w[0] == "script-log") {
        flushScript();
        logInfo("Editor: script \"{}\": {} lines, {} rules, {} errors", runeOpen_, code.lines(), logicProgram_.entries.size(), logicErrors_.size());
        for (const LogicError& e : logicErrors_) logInfo("  {}", plainText(e.text));
    } else if (w[0] == "script-problem" && w.size() > 1) { // a click on row N of the list below, from 1
        const size_t n = (size_t)std::max(std::atoi(w[1].c_str()), 1) - 1;
        if (n < logicErrors_.size()) goToScript({logicErrors_[n].script.empty() ? runeOpen_ : logicErrors_[n].script, logicErrors_[n].line + logicErrors_[n].scriptLine - 1, 0, -1});
        else if (n - logicErrors_.size() < scriptFaults_.size()) goToScript({scriptFaults_[n - logicErrors_.size()].path, scriptFaults_[n - logicErrors_.size()].line - 1, 0, -1});
    } else {
        return false;
    }
    return true;
}
