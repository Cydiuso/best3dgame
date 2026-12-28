// Searching the whole project - see Editor.h (ProjectSearch).
//
// Ctrl+Shift+F opens a panel along the lower edge, under whatever tab is shown: every place of a text in the scripts,
// the values and names of the templates, the fields of the project's own types and the nodes of the runes, grouped by
// where they are. A click leads there and the list stays; F4 and Shift+F4 go on to the next and the previous place, in
// any tab. "Replace" puts another text in its place, in one line or everywhere at once - in scripts and in texts of
// templates; names, numbers and nodes are only found (names have their own renaming, which what uses them follows).
//
// The list is looked up anew when the project has changed. The panel lies over the lower end of the workspace
// (contentBottom), so its fields are its own: those of the workspace are counted anew with every tab (Ui).
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <optional>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "editor/ui/EditorHints.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

using namespace logic_ui;

namespace {
constexpr size_t kMostRows = 100000; // (the list only draws the rows in view)
constexpr double kSettled = 0.3;       // seconds without a change until everything is looked up anew
constexpr float  kRowUnits = 20;
constexpr size_t kShownBefore = 40; // bytes of a long line that are shown in front of the place

// A long line begins shortly before the place, so that the place is in view
std::string aroundPlace(std::string text, size_t at) {
    if (at < 2 * kShownBefore) return text;
    size_t from = at - kShownBefore;
    while (from < at && ((unsigned char)text[from] & 0xC0) == 0x80) ++from; // (never inside a character)
    return "... " + text.substr(from);
}

std::string replaced(const std::string& text, const TextSearch& search, const std::string& with, int& count) {
    std::string next;
    size_t      from = 0;
    for (const size_t at : placesOf(text, search)) {
        next.append(text, from, at - from).append(with);
        from = at + search.what.size();
        ++count;
    }
    return next.append(text, from);
}
} // namespace

bool Editor::searchShown() const {
    return search_.open && !drawingWindow_ && page_ == Page::Editor && !coveredByPage() && !(game_ && gameFullscreen_);
}

// Pixels it takes from the workspace above it
float Editor::searchHeight() const {
    if (!searchShown()) return 0;
    const float S = s(), room = (float)window_->clientHeight() / S - kTitleH - kBarH - kStatusBarH;
    return std::round(std::clamp(size_[SearchPanel], kLeastSearchH, std::max(room - 220, kLeastSearchH)) * S);
}

void Editor::openSearch(const std::string& text, bool words) {
    ProjectSearch& p = search_;
    if (!text.empty()) p.find.what = text, p.find.words = words;
    p.open = true;
    p.field = 0;
    p.edit.start(p.find.what, 1e6f, s(), true);
    ui_->focus(-1);
    p.index = -1, p.scroll = 0;
    findInProject();
}

// ---------------------------------------------------------------------------------------------------------------------
// Finding
// ---------------------------------------------------------------------------------------------------------------------
void Editor::findInProject() {
    ProjectSearch& p = search_;
    // The chosen row stays the same place, wherever it stands afterwards
    std::optional<SearchRow> chosen;
    if (p.index >= 0 && p.index < (int)p.rows.size()) chosen = p.rows[(size_t)p.index];
    p.index = -1, p.cut = false;
    indexScripts();
    p.revision = projectRevision_, p.typedAt = scriptTypedAt_, p.done = p.find;
    p.rows.clear();
    p.places = p.changeable = p.files = 0;
    if (p.find.what.empty() || (p.find.what.size() < 2 && !p.find.words)) return;

    std::vector<SearchRow> hits; // of one file, before its heading is known
    const auto add = [&](SearchRow row, const std::string& text) {
        const std::vector<size_t> at = placesOf(text, p.find);
        if (at.empty()) return;
        row.text = aroundPlace(text, at.front());
        row.places = (int)at.size();
        hits.push_back(std::move(row));
    };
    const auto close = [&](Icon icon, const std::string& path, const std::string& title) {
        if (hits.empty()) return;
        SearchRow head{.kind = SearchRow::File, .path = path, .text = title, .places = 0, .icon = icon};
        for (const SearchRow& hit : hits) {
            head.places += hit.places;
            if (!hit.fixed) p.changeable += (size_t)hit.places;
        }
        p.places += (size_t)head.places, ++p.files;
        p.rows.push_back(std::move(head));
        p.rows.insert(p.rows.end(), hits.begin(), hits.end());
        hits.clear();
    };

    // Scripts; those of packages behind those of the project
    std::vector<ScriptIndex::Hit> found = scriptIndex_.search(p.find, kMostRows);
    p.cut = found.size() >= kMostRows;
    std::ranges::stable_partition(found, [](const ScriptIndex::Hit& hit) { return !hit.path.starts_with(kPackageMark); });
    for (size_t i = 0; i < found.size(); ++i) {
        const ScriptIndex::Hit&   hit = found[i];
        const std::vector<size_t> at = placesOf(hit.text, p.find);
        hits.push_back({.kind = SearchRow::Line, .path = hit.path, .text = aroundPlace(hit.text, at.empty() ? 0 : at.front()),
                        .line = hit.line, .column = hit.column, .places = hit.places, .fixed = hit.path.starts_with(kPackageMark)});
        if (i + 1 == found.size() || found[i + 1].path != hit.path) close(Icon::Script, hit.path, hit.path);
    }

    // Types of the project: their fields. Once for all templates of the type - each of them has the field
    for (const TemplateType& type : project_.types) {
        for (const PropertyDef& def : type->properties)
            add({.kind = SearchRow::Field, .path = type->key, .key = def.key, .fixed = true},
                std::format("{} ({}){}", typeText(def.name), def.key, def.help.empty() ? "" : ": " + typeText(def.help)));
        close(Icon::Template, type->key, trf("Type \"{}\"", typeText(type->name)));
    }

    // Templates: name, texts, choices, colors and numbers
    double     number = 0;
    const bool isNumber = parseNumberText(p.find.what, number);
    for (const AssetTemplate& t : project_.templates) {
        if (p.rows.size() > kMostRows) {
            p.cut = true;
            break;
        }
        const BaseTypeDef* type = t.def();
        add({.kind = SearchRow::Value, .path = t.name, .fixed = true}, trf("Name: {}", shownName(t.name)));
        if (!hits.empty() && placesOf(shownName(t.name), p.find).empty()) hits.clear(); // (only the word "Name")
        for (const TemplateProperty& property : t.properties) {
            const PropertyDef* def = nullptr;
            for (size_t i = 0; type && !def && i < type->properties.size(); ++i)
                if (type->properties[i].key == property.name) def = &type->properties[i];
            if (def && !fieldShown(t, *def)) continue;
            const std::string label = !def ? property.name : t.type ? typeText(def->name) : tr(def->name);
            std::string       value;
            bool              fits = false;
            if (!def || def->kind == PropertyKind::Number) {
                value = std::format("{:g}{}{}", property.value, def && !def->unit.empty() ? " " : "", def ? def->unit : "");
                fits = isNumber && std::abs(property.value - number) < 1e-9;
            } else {
                if (propertyHasText(def->kind)) value = property.text;
                else if (def->kind == PropertyKind::Color) value = colorText((uint32_t)std::clamp(property.value, 0.0, 16777215.0));
                else if (def->kind == PropertyKind::Choice && !def->options.empty()) {
                    const std::string& name = def->options[(size_t)std::clamp((int)property.value, 0, (int)def->options.size() - 1)].name;
                    value = t.type ? typeText(name) : std::string(tr(name));
                }
                fits = !placesOf(value, p.find).empty();
            }
            if (!fits) continue;
            const std::vector<size_t> at = placesOf(value, p.find);
            hits.push_back({.kind = SearchRow::Value, .path = t.name, .text = label + ": " + aroundPlace(value, at.empty() ? 0 : at.front()),
                            .key = property.name, .places = std::max((int)at.size(), 1),
                            .fixed = t.ofPackage() || !def || def->kind != PropertyKind::Text});
        }
        close(Icon::Template, t.name, std::format("{}  ·  {}", shownName(t.name), type ? t.type ? typeText(type->name) : tr(type->name) : t.base));
    }

    // Runes: their nodes with what is entered at them, and their variables
    for (const Rune& rune : project_.runes) {
        if (rune.isScript()) continue;
        if (p.rows.size() > kMostRows) {
            p.cut = true;
            break;
        }
        for (const LogicVariable& variable : rune.graph.variables)
            add({.kind = SearchRow::Node, .path = rune.path, .fixed = true}, trf("Variable \"{}\"", variable.name));
        for (const LogicNode& node : rune.graph.nodes) {
            const NodeDef* def = findNodeDef(node.type);
            std::string    text = def ? tr(def->name) : node.type;
            std::string    values = node.param;
            for (const PinValue& value : node.values)
                if (!value.text.empty()) values += (values.empty() ? "" : ", ") + value.text;
            if (!values.empty()) text += ": " + values;
            add({.kind = SearchRow::Node, .path = rune.path, .node = node.id, .fixed = true}, text);
        }
        close(runeIcon(rune), rune.path, rune.path);
    }
    if (chosen) p.index = rowOf(*chosen);
}

// The row of the same place. A line may have moved a little: then the nearest one with the same text
int Editor::rowOf(const SearchRow& wanted) const {
    int nearest = -1, away = 0;
    for (size_t i = 0; i < search_.rows.size(); ++i) {
        const SearchRow& row = search_.rows[i];
        if (row.kind != wanted.kind || row.path != wanted.path || row.key != wanted.key || row.node != wanted.node) continue;
        if (row.kind == SearchRow::Line ? row.line == wanted.line && row.text == wanted.text : row.node || !row.key.empty() || row.text == wanted.text)
            return (int)i;
        if (row.kind != SearchRow::Line || row.text != wanted.text) continue;
        if (const int off = std::abs(row.line - wanted.line); nearest < 0 || off < away) nearest = (int)i, away = off;
    }
    return nearest;
}

// ---------------------------------------------------------------------------------------------------------------------
// Going there
// ---------------------------------------------------------------------------------------------------------------------
void Editor::goToHit(int index) {
    ProjectSearch& p = search_;
    if (index < 0 || index >= (int)p.rows.size()) return;
    p.index = index, p.reveal = true;
    // (a heading: to its first place. A copy: opening a tab may look everything up anew)
    const bool      head = p.rows[(size_t)index].kind == SearchRow::File;
    const SearchRow row = p.rows[(size_t)(head ? index + 1 : index)];
    if (head) p.index = index + 1;
    noteScriptVisit();
    switch (row.kind) {
    case SearchRow::File: break;
    case SearchRow::Line: {
        p.field = -1; // (whoever goes into a script wants to write there)
        goToScript({row.path, row.line, row.column, (int)p.find.what.size()});
        break;
    }
    case SearchRow::Value:
        openTab(Workspace::Templates, row.path);
        templateJump_ = row.key, templateJumpAt_ = time_, templateJumps_ = true;
        break;
    case SearchRow::Field:
        for (const AssetTemplate& t : project_.templates) {
            if (!t.type || t.type->key != row.path) continue;
            openTab(Workspace::Templates, t.name);
            typeFieldsShown_ = true;
            for (size_t i = 0; i < t.type->properties.size(); ++i)
                if (t.type->properties[i].key == row.key) typeField_ = (int)i;
            break;
        }
        break;
    case SearchRow::Node:
        if (row.node) openRuneAt(row.path, row.node);
        else openRune(row.path);
        break;
    }
}

void Editor::stepSearch(int by) {
    ProjectSearch& p = search_;
    if (p.find.what.empty()) return openSearch({});
    if (p.revision != projectRevision_ || p.typedAt != scriptTypedAt_ || !(p.done == p.find)) findInProject();
    const int count = (int)p.rows.size();
    if (count == 0) return say(trf("\"{}\" is nowhere in the project", p.find.what));
    int at = p.index < 0 && by < 0 ? 0 : p.index;
    do at = (at + by + count) % count;
    while (p.rows[(size_t)at].kind == SearchRow::File);
    goToHit(at);
    size_t nth = 1; // the first place of this line; a line may have several
    for (int i = 0; i < p.index; ++i)
        if (p.rows[(size_t)i].kind != SearchRow::File) nth += (size_t)p.rows[(size_t)i].places;
    say(trf("Place {} of {} of \"{}\"", nth, p.places, p.find.what), 3);
}

// ---------------------------------------------------------------------------------------------------------------------
// Replacing: one step of undo for everything, and scripts that are open keep their own undo
// ---------------------------------------------------------------------------------------------------------------------
void Editor::replaceInProject(int only) {
    ProjectSearch& p = search_;
    if (p.find.what.empty() || p.find.what == p.with) return;
    flushScript();
    updateHistory(true);
    if (only >= (int)p.rows.size()) return;
    if (only >= 0) p.index = only;
    findInProject(); // (exactly what is there now)
    if (only >= 0 && (only = p.index) < 0) return say(trf("\"{}\" stands nowhere where it can be replaced", p.find.what));
    if (only < 0 && p.cut) return say(tr("Too many places to replace them all: look for a longer text"));
    const SearchRow begun = only >= 0 ? p.rows[(size_t)only] : SearchRow();
    int count = 0, files = 0;
    std::string last;
    const auto noteFile = [&](const std::string& path) { files += path != last ? 1 : 0, last = path; };
    for (size_t i = 0; i < p.rows.size(); ++i) {
        const SearchRow& row = p.rows[i];
        if ((only >= 0 && (int)i != only) || row.fixed || row.kind == SearchRow::File) continue;
        if (row.kind == SearchRow::Value) {
            const int at = project_.templateIndex(row.path);
            if (at < 0) continue;
            for (TemplateProperty& property : project_.templates[(size_t)at].properties)
                if (property.name == row.key) property.text = replaced(property.text, p.find, p.with, count);
            noteFile(row.path);
            continue;
        }
        if (row.kind != SearchRow::Line || (only < 0 && row.path == last)) continue; // (a whole script at once)
        Rune*              rune = project_.findRune(row.path);
        const std::string* text = scriptIndex_.text(row.path);
        if (!rune || !text) continue;
        // One line, or from the first changed place to the end
        size_t from = 0, to = text->size();
        if (only >= 0) {
            for (int line = 0; line < row.line; ++line) from = text->find('\n', from) + 1;
            to = std::min(text->find('\n', from), text->size());
        }
        const std::string part = replaced(text->substr(from, to - from), p.find, p.with, count);
        CodeEdit&         code = codeOf(row.path);
        const size_t      caret = std::clamp(code.caret(), from, from + part.size()) - from; // (it stays where it was)
        code.replaceAt(from, to, part, (int)(part.size() - caret));
        rune->script = code.text().empty() ? "\n" : code.text(); // (an empty text would make it a rune)
        rune->readHead();
        scriptTouched_.insert(row.path);
        std::erase_if(scriptFaults_, [&](const LogicWatchProblem& fault) { return fault.path == row.path; });
        noteFile(row.path);
    }
    if (count == 0) return say(trf("\"{}\" stands nowhere where it can be replaced", p.find.what));
    projectChanged();
    updateHistory(true);
    ui_->focus(-1);
    p.field = -1; // (Ctrl+Z is for the project again)
    p.index = -1;
    findInProject();
    if (only >= 0) { // on to the next - also if the new text contains the one that is looked for
        const auto isBegun = [&](const SearchRow& row) {
            return row.kind == begun.kind && row.path == begun.path && row.key == begun.key && row.line == begun.line;
        };
        if (only < (int)p.rows.size() && isBegun(p.rows[(size_t)only])) ++only;
        p.index = std::min(only, (int)p.rows.size() - 1);
        if (p.index >= 0 && p.rows[(size_t)p.index].kind == SearchRow::File) ++p.index;
        p.reveal = true;
    }
    say(trn("{} place replaced", "{} places replaced", count) + "  ·  " + tr("Ctrl+Z takes it back"), 6);
}

// ---------------------------------------------------------------------------------------------------------------------
// The panel
// ---------------------------------------------------------------------------------------------------------------------
// Before the workspace of the tab is drawn: opens it, and hides from the workspace what belongs to the panel that will
// lie over its lower end. True: something was hidden (the caller gives it back)
bool Editor::hideInputOfSearch() {
    ProjectSearch& p = search_;
    Input&         in = window_->input();
    if (!in.isMouseCaptured() && !gameOwnsInput()) {
        const bool ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU), shift = in.isKeyHeld(VK_SHIFT);
        if (ctrl && shift && in.wasKeyPressed('F')) {
            std::string  chosen;
            const Rune*  rune = workspace_ == Workspace::Logic ? project_.findRune(runeOpen_) : nullptr;
            if (rune && rune->isScript()) chosen = codeOf(runeOpen_).selectedText();
            openSearch(chosen.find('\n') == std::string::npos ? chosen : std::string());
            in.swallowFrame();
        } else if (in.wasKeyPressed(VK_F1 + 3) && !in.isKeyHeld(VK_MENU)) { // F4
            stepSearch(shift ? -1 : 1);
        }
    }
    if (!searchShown()) return false;
    if (in.isMouseCaptured()) { // (the game has it)
        p.field = -1;
        return false;
    }
    const float bottom = (float)window_->clientHeight() - std::round(kStatusBarH * s()), top = contentBottom() + kGrip;
    bool        over = in.mouseY() >= top && in.mouseY() < bottom && !dividerBusy();
    if (in.isMouseDown() && !in.wasMouseClicked() && !p.pressed) over = false; // (dragged here from the workspace)
    const bool ours = over || p.pressed;
    p.pressed = in.isMouseDown() && ours;
    if (in.wasMouseClicked() && !over) p.field = -1;
    if (p.field < 0 && !ours) return false;
    if (p.field >= 0) in.swallowKeys();
    if (ours) in.swallowMouse();
    return true;
}

void Editor::closeSearch() {
    search_.open = false;
    search_.field = -1;
    if (const Rune* rune = project_.findRune(runeOpen_); rune && rune->isScript() && workspace_ == Workspace::Logic) openCode().takeKeyboard();
}

// One of its two text fields; true: the text was changed
bool Editor::searchField(int which, std::string& text, const std::string& empty, float x, float y, float w, float h) {
    ProjectSearch& p = search_;
    const Input&   in = window_->input();
    const float    S = s(), left = which == 0 ? iconSize() + 6 * S : 0, textX = x + left + 6 * S, textY = y + (h - Overlay::lineHeight(S)) * 0.5f;
    const bool     clicked = in.wasMouseClicked() && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + h;
    if (clicked && p.field != which) {
        p.field = which;
        p.edit.start(text, 1e6f, S, false);
        ui_->focus(-1);
    }
    const bool        focused = p.field == which;
    const std::string before = text;
    if (focused) {
        window_->requestTextInput();
        p.edit.edit(text, 200, in, *window_, textX, S, clicked, (float)time_);
    }
    overlay_->rect(x, y, w, h, th().ui.field);
    overlay_->outline(x, y, w, h, std::max(1.0f, S), focused ? th().ui.fieldBorderFocus : th().ui.fieldBorder);
    if (which == 0) iconCentered(Icon::Search, x + 5 * S + iconSize() * 0.5f, y + h * 0.5f, th().textDim);
    const float room = w - left - 12 * S;
    if (text.empty()) overlay_->text(textX, textY, fitText(empty, room, S), th().textDim, S);
    if (focused) p.edit.draw(*overlay_, text, textX, textY, room, S, true, (float)time_, th().text, (th().accent & 0xFFFFFF00u) | 0x70);
    else overlay_->text(textX, textY, fitText(text, room, S), th().text, S);
    return text != before;
}

void Editor::drawSearch() {
    if (!searchShown()) return;
    ProjectSearch& p = search_;
    const Input&   in = window_->input();
    const float    S = s(), W = (float)window_->clientWidth(), y0 = contentBottom(), bottom = (float)window_->clientHeight() - std::round(kStatusBarH * S);
    const float    line = std::max(1.0f, std::round(S)), rowH = kRowH * S, pad = kPad * S, gap = 6 * S, small = S * 0.9f;
    if (p.seen != projectRevision_) p.seen = projectRevision_, p.seenAt = time_; // (a value being dragged changes it in every frame)
    const bool stale = p.revision != projectRevision_ || p.typedAt != scriptTypedAt_;
    if (stale && time_ - std::max(scriptTypedAt_, p.seenAt) > kSettled) findInProject();
    panelGround(0, y0, W, bottom - y0);
    overlay_->rect(0, y0, W, line, th().border);

    // The strip: how much was found, and the cross
    const bool        looked = p.find.what.size() >= 2 || (p.find.words && !p.find.what.empty());
    const std::string found = p.places == 0 ? tr("nothing found")
                                            : trf("{} in {}", trn("{} place", "{} places##found", (long long)p.places), trn("{} file", "{} files", (long long)p.files)) +
                                                  (p.cut ? " +" : "");
    float             y = panelHeader(0, y0 + line, W, tr("Search in the project") + (looked ? "  ·  " + found : ""));
    const float       crossX = W - pad - iconSize(), headMid = y0 + line + (y - y0 - line) * 0.5f;
    const bool        overCross = in.mouseX() >= crossX - 4 * S && in.mouseY() >= y0 + kGrip && in.mouseY() < y;
    iconCentered(Icon::Close, crossX + iconSize() * 0.5f, headMid, overCross ? th().text : th().textDim);
    if (overCross && in.wasMouseClicked()) return closeSearch();

    // The fields and buttons, in one line; the fields share what the buttons leave
    y += gap;
    const std::string caseText = tr("Match case"), wordsText = tr("Whole name"), one = tr("Replace"),
                      all = p.changeable > 0 && looked ? trf("Replace all ({})", p.changeable) : tr("Replace all");
    const auto        width = [&](const std::string& text) { return Overlay::textWidth(text, S, FontStyle::Bold) + 16 * S; };
    const float       fields = W - 2 * pad - width(caseText) - width(wordsText) - width(one) - width(all) - 5 * gap;
    const float       findW = std::max(std::min(fields * 0.55f, 460 * S), 60 * S), withW = std::max(std::min(fields * 0.45f, 380 * S), 60 * S);
    float             x = pad;
    bool              anew = searchField(0, p.find.what, tr("A text in scripts, templates and runes"), x, y, findW, rowH);
    x += findW + gap;
    const auto toggle = [&](const std::string& label, bool& value) {
        if (ui_->button(label, x, y, width(label), rowH, value)) value = !value, anew = true, ui_->focus(-1);
        x += width(label) + gap;
    };
    toggle(caseText, p.find.matchCase);
    toggle(wordsText, p.find.words);
    searchField(1, p.with, tr("Replace with"), x, y, withW, rowH);
    x += withW + gap;
    const bool can = p.index >= 0 && p.index < (int)p.rows.size() && !p.rows[(size_t)p.index].fixed && p.rows[(size_t)p.index].kind != SearchRow::File;
    if (ui_->button(one, x, y, width(one), rowH)) {
        if (can) return replaceInProject(p.index);
        say(p.index < 0 ? tr("Choose a place in the list first") : tr("Names, numbers and nodes are only found: change them where they are"));
    }
    x += width(one) + gap;
    if (ui_->button(all, x, y, width(all), rowH)) return replaceInProject(-1);
    if (anew) {
        p.index = -1, p.scroll = 0;
        findInProject();
    }

    // Keys while one of the fields has the keyboard
    if (p.field >= 0) {
        ui_->focus(-1);
        const bool ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU);
        if (in.wasKeyPressed(VK_ESCAPE)) return closeSearch();
        if (ctrl && in.wasKeyPressed('S')) saveAll();
        const bool shift = in.isKeyHeld(VK_SHIFT);
        if (ctrl && in.wasKeyPressed('Z') && !shift) return undo();
        if (ctrl && (in.wasKeyPressed('Y') || (in.wasKeyPressed('Z') && shift))) return redo();
        if (in.wasKeyPressed(VK_F1 + 4) && !game_) return play(); // F5
        if (in.wasKeyPressed(VK_TAB)) {
            p.field = 1 - p.field;
            const std::string& text = p.field == 0 ? p.find.what : p.with;
            p.edit.start(text, 1e6f, S, true);
        }
        if (const int by = (in.wasKeyPressed(VK_DOWN) ? 1 : 0) - (in.wasKeyPressed(VK_UP) ? 1 : 0); by != 0) {
            int at = p.index + by;
            while (at >= 0 && at < (int)p.rows.size() && p.rows[(size_t)at].kind == SearchRow::File) at += by;
            if (at >= 0 && at < (int)p.rows.size()) p.index = at, p.reveal = true;
        }
        if (in.wasKeyPressed(VK_RETURN)) return p.index < 0 ? stepSearch(1) : goToHit(p.index);
    }

    // The list
    y += rowH + gap;
    overlay_->rect(0, y - line, W, line, th().border);
    const float listH = bottom - y, step = kRowUnits * S;
    if (p.reveal && p.index >= 0) {
        const float at = (float)p.index * step;
        // (with its heading, if it is the first; a very low panel has no room for that)
        p.scroll = std::max(std::min(p.scroll, std::max(at - step, 0.0f)), at + step - listH);
        p.scroll = std::max(p.scroll, 0.0f);
        p.reveal = false;
    }
    const float bar = scrollArea(p.scroll, (float)p.rows.size() * step, 0, y, W, listH, 3 * step), right = W - bar;
    const bool  over = in.mouseX() < right && in.mouseY() >= y && in.mouseY() < bottom && !dividerBusy() && !scrollDrag_;
    if (p.rows.empty())
        overlay_->text(pad, y + 3 * S, looked ? tr("Nothing fits") : tr("Type at least two characters"), th().textDim, S);
    overlay_->setClip(0, y, W, listH);
    const float numberW = 46 * S;
    int         clicked = -1;
    for (int i = (int)(p.scroll / step); i < (int)p.rows.size(); ++i) {
        const float ry = y + (float)i * step - p.scroll;
        if (ry >= bottom) break;
        const SearchRow& row = p.rows[(size_t)i];
        const bool       hot = over && in.mouseY() >= ry && in.mouseY() < ry + step, head = row.kind == SearchRow::File;
        if (i == p.index) overlay_->rect(2 * S, ry, right - 4 * S, step, th().selection);
        else if (hot) overlay_->rect(2 * S, ry, right - 4 * S, step, th().hover);
        if (hot && in.wasMouseClicked()) clicked = i;
        const float ty = ry + (step - Overlay::lineHeight(S)) * 0.5f;
        if (head) {
            iconCentered(row.icon, pad + iconSize() * 0.5f, ry + step * 0.5f, th().textDim);
            const float tx = pad + iconSize() + 6 * S;
            const float w = overlay_->text(tx, ty, fitText(row.text, right - tx - 60 * S, S, FontStyle::Bold), th().text, S, true, FontStyle::Bold);
            overlay_->text(tx + w + 10 * S, ty + S, std::to_string(row.places), th().textDim, small);
            continue;
        }
        const FontStyle style = row.kind == SearchRow::Line ? FontStyle::Mono : FontStyle::Regular;
        const float     tx = pad + iconSize() + numberW;
        if (row.kind == SearchRow::Line) {
            const std::string number = std::to_string(row.line + 1);
            overlay_->text(tx - 10 * S - Overlay::textWidth(number, small, FontStyle::Mono), ty + S, number, th().textDim, small, false, FontStyle::Mono);
        }
        const std::string text = fitText(row.text, right - tx - pad, S, style);
        for (const size_t at : placesOf(text, p.done)) {
            const float bx = tx + Overlay::textWidth(std::string_view(text).substr(0, at), S, style);
            overlay_->rect(bx, ry + 2 * S, Overlay::textWidth(std::string_view(text).substr(at, p.done.what.size()), S, style), step - 4 * S, (th().accent & 0xFFFFFF00u) | 0x38);
        }
        overlay_->text(tx, ty, text, row.fixed && row.kind == SearchRow::Line ? th().textDim : th().text, S, false, style);
    }
    overlay_->noClip();
    if (p.field >= 0 || in.mouseY() >= y0) hint_ = tr(kHintSearch);
    if (clicked >= 0) {
        p.index = clicked;
        if (stale) findInProject();
        goToHit(p.index);
    }
}

// Script steps: search TEXT [words] [case] · search-with TEXT · search-take [N] (row N of the list from 1, headings
// count; without: the chosen one) · search-next, search-back (F4, Shift+F4) · search-replace [N] (row N, otherwise all)
// · search-log · search-close
bool Editor::runSearchScript(const std::vector<std::string>& w) {
    ProjectSearch& p = search_;
    const int      row = w.size() > 1 ? std::atoi(w[1].c_str()) - 1 : -1;
    if (w[0] == "search") {
        p.find.matchCase = std::ranges::find(w, "case") != w.end();
        p.find.words = false;
        openSearch(w.size() > 1 ? w[1] : std::string(), std::ranges::find(w, "words") != w.end());
    } else if (w[0] == "search-with") {
        p.with = w.size() > 1 ? w[1] : std::string();
    } else if (w[0] == "search-take") {
        goToHit(row >= 0 ? row : p.index);
    } else if (w[0] == "search-next" || w[0] == "search-back") {
        stepSearch(w[0] == "search-next" ? 1 : -1);
    } else if (w[0] == "search-replace") {
        replaceInProject(row);
    } else if (w[0] == "search-close") {
        closeSearch();
    } else if (w[0] != "search-log") {
        return false;
    }
    if (w[0] == "search-log") {
        const auto begin = std::chrono::steady_clock::now();
        findInProject();
        logInfo("Editor: searched in {:.1f} ms", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count());
    }
    logInfo("Editor: search \"{}\": {} places in {} files, {} can be replaced", p.find.what, p.places, p.files, p.changeable);
    if (w[0] == "search-log")
        for (size_t i = 0; i < std::min(p.rows.size(), (size_t)40); ++i)
            logInfo("  {}: {}{}", i + 1, p.rows[i].kind == SearchRow::File ? "" : p.rows[i].kind == SearchRow::Line ? std::format("  line {}: ", p.rows[i].line + 1) : "  ", p.rows[i].text);
    return true;
}
