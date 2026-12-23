// Scripts in the editor - see Editor.h, logic/Script.h and docs/scripts.md.
//
// The tab of a script (runes/NAME.luau) shows its text (editor/ui/CodeEdit) instead of a canvas; on the right stand the
// events and functions of the engine to look up and to insert, below the mistakes with their lines. While someone types
// only this script is compiled, after a short pause; the rest of the project follows when the keyboard leaves the text,
// and before saving and playing (flushScript). Undo inside the text is its own; the undo of the editor has a step
// whenever the typing rests.
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <unordered_map>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "editor/ui/EditorLayout.h"
#include "logic/LogicNodes.h"
#include "logic/Script.h"
#include "platform/Keys.h"

using namespace logic_ui;

namespace {
constexpr double kCompileAfter = 0.5; // s without a change
constexpr double kStepAfter = 2.0;    // ... until it is a step of undo and can be saved by itself

// What the engine offers to scripts: a line of scriptReference() each
struct ScriptWord {
    std::string    key, line; // "enemy.nearest" or the name of an event; the line with the values
    const NodeDef* def = nullptr;
    bool           event = false;
};
const std::vector<ScriptWord>& scriptWords(bool screen) {
    auto read = [](NodeDomain side) {
        std::vector<ScriptWord> words;
        const std::string       text = scriptReference(side);
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            ScriptWord   word{.line = text.substr(at, end - at)};
            at = end + 1;
            word.event = word.line.starts_with("on \"");
            word.key = word.event ? word.line.substr(4, word.line.find('"', 4) - 4) : word.line.substr(0, word.line.find('('));
            word.def = word.event ? findNodeDef("event." + word.key) : nullptr;
            if (!word.def) word.def = findNodeDef(word.key);
            if (word.def) words.push_back(std::move(word));
        }
        return words;
    };
    static const std::vector<ScriptWord> rules = read(NodeDomain::Match), drawing = read(NodeDomain::Screen);
    return screen ? drawing : rules;
}
const ScriptWord* scriptWord(std::string_view key, bool event, bool screen) {
    static const auto numbers = [] { // (asked for every word of every line drawn)
        std::array<std::unordered_map<std::string_view, const ScriptWord*>, 4> all;
        for (const bool side : {false, true})
            for (const ScriptWord& word : scriptWords(side)) all[word.event + 2 * side].try_emplace(word.key, &word);
        return all;
    }();
    const auto& known = numbers[event + 2 * screen];
    const auto  it = known.find(key);
    return it == known.end() ? nullptr : it->second;
}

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

CodeEdit& Editor::openCode() {
    CodeEdit& code = codes_[runeOpen_];
    if (const Rune* rune = project_.findRune(runeOpen_)) { // (changed elsewhere: undo of the editor, another project)
        std::string text = rune->script;
        std::erase(text, '\r');
        if (text != code.text() && !(code.text().empty() && text == "\n")) code.setText(text);
    }
    return code;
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
    const bool  problems = !logicErrors_.empty();
    float       x1 = W - std::round(size_[LogicRight] * S);
    divider(LogicRight, true, x1, top, bottom, -1, kMinSideW + 60, unitsW - kMinCanvas);
    float y1 = problems ? bottom - std::round(size_[LogicProblems] * S) : bottom;
    if (problems) divider(LogicProblems, false, y1, 0, x1, -1, 60, unitsH - 160);
    x1 = W - std::round(size_[LogicRight] * S);
    y1 = problems ? bottom - std::round(size_[LogicProblems] * S) : bottom;

    const Input& in = window_->input();
    CodeEdit&    code = openCode();
    const Rune*  shown = project_.findRune(runeOpen_);
    const bool   screen = shown && shown->kind == RuneKind::Screen;
    const bool   readOnly = runeOpen_.starts_with(kPackageMark), ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU);
    const bool   had = code.focused();

    // The text first: its number among the widgets stays the same whatever stands beside it
    std::vector<int> broken;
    for (const LogicError& e : logicErrors_)
        if (e.line > 0) broken.push_back(e.line);
    const float bar = rowH + 2 * gap;
    const bool  changed = code.draw({.ui = *ui_, .overlay = *overlay_, .input = in, .window = *window_, .theme = th(), .x = 0,
                                     .y = top + bar, .w = x1, .h = y1 - top - bar, .scale = S, .time = (float)time_, .errorLines = broken,
                                     .known = [screen](std::string_view name) { return scriptWord(name, false, screen) != nullptr; }, .readOnly = readOnly});
    if (changed) scriptTyped(code);
    if (code.focused()) {
        if (in.wasKeyPressed(VK_ESCAPE)) ui_->focus(-1);
        if (ctrl && in.wasKeyPressed('S')) saveAll();
        if (in.wasKeyPressed(VK_F1 + 4) && !game_) {
            flushScript();
            play(); // F5
            return;
        }
    }
    if (ctrl && in.wasKeyPressed('F')) {
        if (const std::string chosen = code.selectedText(); !chosen.empty() && chosen.find('\n') == std::string::npos) codeFind_ = chosen;
        codeFindFocus_ = true;
    }
    const bool next = in.wasKeyPressed(VK_F1 + 2); // F3, Shift: back
    if (scriptCompile_ && scriptTypedIn_ == runeOpen_ && time_ - scriptTypedAt_ > kCompileAfter) { // only this one: the project may be large
        scriptCompile_ = false;
        logicErrors_.clear();
        if (const Rune* rune = project_.findRune(runeOpen_)) logicProgram_ = project_.compileRune(*rune, logicErrors_);
    }
    if (scriptPending_ && scriptTypedIn_ == runeOpen_ && had && !code.focused()) flushScript();

    // Above it: finding
    panelGround(0, top, x1, bar);
    const float buttonW = 34 * S, findW = std::min(300 * S, x1 - 2 * pad - 2 * (buttonW + gap));
    if (codeFindFocus_) {
        ui_->focusNextText(true);
        codeFindFocus_ = false;
    }
    const bool found = ui_->textField(tr("Find"), codeFind_, 80, pad, top + gap, findW, rowH);
    float      bx = pad + findW + gap;
    const bool back = ui_->button("<", bx, top + gap, buttonW, rowH), on = ui_->button(">", bx + buttonW + gap, top + gap, buttonW, rowH);
    if (found || back || on || next) {
        if (!code.find(codeFind_, !(back || (next && in.isKeyHeld(VK_SHIFT)))) && !codeFind_.empty()) say(trf("\"{}\" is not in this script", codeFind_));
    }
    bx += 2 * (buttonW + gap) + gap;
    const std::string where = trf("Line {}, column {}", code.line() + 1, code.column() + 1);
    if (const float w = Overlay::textWidth(where, S); bx + w < x1 - pad)
        overlay_->text(x1 - pad - w, top + (bar - Overlay::lineHeight(S)) * 0.5f, where, th().textDim, S);

    drawScriptWords(code, x1, top, W - x1, bottom - top, readOnly);
    if (problems) drawLogicStatus(0, y1, x1, bottom - y1);

    hint_ = readOnly ? tr("A script of a package: it can be read here, not changed")
                     : tr("Ctrl+Z / Ctrl+Y: undo, redo  ·  Tab: indent  ·  Ctrl+F, F3: find  ·  F5: play");
    if (problems) {
        figures_ = trn("{} error in the script - it does not run like this", "{} errors in the script - it does not run like this",
                       (long long)logicErrors_.size());
        figuresColor_ = th().error;
    } else {
        figures_ = trf("Script in order: {} lines, {} rules", code.lines(), logicProgram_.entries.size());
        figuresColor_ = th().ok;
    }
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
    const ScriptWord* told = hot ? hot : scriptWord(at, false, screen) ? scriptWord(at, false, screen) : scriptWord(at, true, screen);
    overlay_->setClip(x0, y, w0, y0 + h0 - y);
    if (told) {
        overlay_->text(x, y, fitText(tr(told->def->name), w, S, FontStyle::Bold), th().accent, S, true, FontStyle::Bold);
        y += 22 * S;
        y += wrappedText(*overlay_, x, y, w, told->line, th().text, S * 0.9f) + gap;
        if (told->def->help) wrappedText(*overlay_, x, y, w, tr(told->def->help), th().textDim, S * 0.9f);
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
// script-search TEXT · script-find TEXT · script-undo · script-log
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
    if (!w[0].starts_with("script-")) return false;
    const Rune* rune = project_.findRune(runeOpen_);
    if (!rune || !rune->isScript()) return false;
    CodeEdit& code = openCode();
    if (w[0] == "script-type" && w.size() > 1) {
        std::string text = w[1];
        for (size_t at = 0; (at = text.find("\\n", at)) != std::string::npos; ++at) text.replace(at, 2, "\n");
        code.insert(text);
        scriptTyped(code);
    } else if (w[0] == "script-line" && w.size() > 1) {
        code.goTo(std::atoi(w[1].c_str()) - 1);
    } else if (w[0] == "script-search") {
        codeSearch_ = w.size() > 1 ? w[1] : std::string();
    } else if (w[0] == "script-find" && w.size() > 1) {
        codeFind_ = w[1];
        logInfo("Editor: \"{}\" {}", codeFind_, code.find(codeFind_, true) ? std::format("found in line {}", code.line() + 1) : "not found");
    } else if (w[0] == "script-undo") {
        code.undo();
        scriptTyped(code);
    } else if (w[0] == "script-log") {
        flushScript();
        logInfo("Editor: script \"{}\": {} lines, {} rules, {} errors", runeOpen_, code.lines(), logicProgram_.entries.size(), logicErrors_.size());
        for (const LogicError& e : logicErrors_) logInfo("  {}", plainText(e.text));
    } else {
        return false;
    }
    return true;
}
