// The names in scripts, in the editor - see Editor.h and logic/ScriptIndex.h, which reads the sources.
//
// While someone types, a list below the caret offers what fits there: names known at that place, the fields behind
// "Common.", events, functions of the engine with their values, and in a text what the value can name (sounds, images,
// templates, scripts ...). Above the call the caret stands in its values are named, the one being written brighter.
// F12 or a click with Ctrl leads to where a name was made, in another script too, Alt+Left back again. And one list
// over the text (ScriptPicker) finds functions, lines, scripts, every use of a name and any text in all scripts.
//
// Nothing here is compiled. A key press reads the one script again (about a millisecond for a thousand lines), the
// others only when they changed.
#include <algorithm>
#include <cmath>
#include <deque>
#include <format>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "game/ScreenGraph.h"
#include "logic/LogicNodes.h"
#include "logic/Script.h"
#include "platform/Keys.h"

namespace {
constexpr float kListW = 460, kListRowH = 19, kPickW = 760, kPickRowH = 20; // units
constexpr int   kListRows = 9, kPickRows = 18;
constexpr size_t kMostHits = 1000;

// "who: player, points -> total" or "sound: text = "", loudness: number = 1": its parts
std::vector<std::string> partsOf(std::string_view values) {
    std::vector<std::string> parts;
    values = values.substr(0, values.find(" -> "));
    int  depth = 0;
    char quote = 0;
    std::string part;
    for (const char c : values) {
        if (quote) quote = c == quote ? (char)0 : quote;
        else if (c == '"') quote = c;
        else if (c == '(' || c == '{') ++depth;
        else if (c == ')' || c == '}') --depth;
        else if (c == ',' && depth == 0) {
            parts.push_back(std::move(part));
            part.clear();
            continue;
        }
        if (!part.empty() || c != ' ') part += c;
    }
    if (!part.empty()) parts.push_back(std::move(part));
    return parts;
}

std::string helpOf(const ScriptBasic* basic) { return basic && *basic->help ? tr(basic->help) : std::string(); }
const ScriptBasic* basicOf(std::string_view key) {
    const auto it = std::ranges::find_if(scriptBasics(), [&](const ScriptBasic& b) { return key == b.key; });
    return it == scriptBasics().end() ? nullptr : &*it;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// What there is to name
// ---------------------------------------------------------------------------------------------------------------------
void Editor::indexScripts() {
    if (scriptIndexRevision_ == projectRevision_ && scriptIndexOf_ == project_.name && scriptIndexCount_ == project_.runes.size()) return;
    scriptIndexRevision_ = projectRevision_, scriptIndexOf_ = project_.name, scriptIndexCount_ = project_.runes.size();
    std::vector<ScriptIndex::Source> sources;
    std::deque<std::string>          clean; // (as CodeEdit has it)
    for (const std::vector<Rune>* runes : {&project_.runes, &project_.packageRunes})
        for (const Rune& rune : *runes) {
            if (!rune.isScript()) continue;
            std::string_view text = rune.script;
            if (text.find('\r') != std::string_view::npos) {
                std::string& own = clean.emplace_back(text);
                std::erase(own, '\r');
                text = own;
            }
            sources.push_back({rune.path, text, rune.kind == RuneKind::Screen});
        }
    scriptIndex_.update(sources);
}

ScriptSurroundings Editor::scriptSurroundings(bool screen) {
    ScriptSurroundings around;
    for (const std::vector<Rune>* runes : {&project_.runes, &project_.packageRunes})
        for (const Rune& rune : *runes) {
            if (rune.kind != (screen ? RuneKind::Screen : RuneKind::Logic)) continue;
            around.paths.push_back(rune.path);
            if (runes != &project_.runes) continue; // (of a package only what is used)
            for (const LogicVariable& v : rune.graph.variables)
                if (std::ranges::find(around.variables, v.name) == around.variables.end()) around.variables.push_back(v.name);
            for (const LogicNode& node : rune.graph.nodes)
                if (node.type == "event.custom" && !node.values.empty() && !node.values[0].text.empty())
                    around.events.emplace_back(node.values[0].text, node.param);
        }
    around.names = [this, screen](const NodeDef* def, size_t pin, const std::string& first) {
        std::vector<std::string> names;
        if (!def) { // files, in any text
            names = projectImages();
            findModelChoices();
            names.insert(names.end(), modelChoices_.begin(), modelChoices_.end());
            const std::vector<std::string> sounds = soundChoices();
            names.insert(names.end(), sounds.begin(), sounds.end());
            for (const AssetTemplate& t : project_.templates) names.push_back(t.name);
            return names;
        }
        const PinDef&          p = def->in[pin];
        const std::string_view key = p.key, node = def->key;
        const LogicContext     context = project_.context();
        switch (p.type) {
        case PinType::Template: return context.templates;
        case PinType::Phase: return context.phases;
        case PinType::Setting: return context.settings;
        case PinType::Item:
            for (const auto& [item, number] : context.items) names.push_back(item);
            return names;
        case PinType::Text: break;
        default: return names;
        }
        if (key == "sound" || key == "music") return soundChoices();
        if (key == "image") return std::vector<std::string>(projectImages());
        if (key == "model") {
            findModelChoices();
            return modelChoices_;
        }
        if (key == "character" || key == "camera") return project_.runesOfKind(key == "character" ? RuneKind::Character : RuneKind::Camera);
        if (key == "volume") {
            std::string none;
            return volumeNames(none);
        }
        if (key == "object" && scene_) {
            for (const SceneEntity& e : scene_->entities)
                if (e.live || !e.rune.empty()) names.push_back(e.name);
        } else if (key == "setting" && screen) {
            names.assign(std::begin(ScreenSettings::kKeys), std::end(ScreenSettings::kKeys));
            for (const ProjectSetting& setting : project_.settings) names.push_back("world:" + setting.name);
        } else if (def->kind == NodeKind::Table) {
            for (const AssetTemplate& t : project_.templates) {
                if (key == "type") names.push_back(t.base);
                else if (first.empty() || t.name == first)
                    for (const TemplateProperty& property : t.properties) names.push_back(property.name);
            }
        } else if (screen && (node == "screen.value" || node == "screen.entry" || key == "name" || key == "value")) { // what the rules show
            for (const Rune& rune : project_.runes) {
                if (rune.kind != RuneKind::Logic) continue;
                for (const LogicVariable& v : rune.graph.variables) names.push_back(v.name);
                if (const ScriptOutline* outline = scriptIndex_.outline(rune.path))
                    for (const ScriptSymbol& s : outline->symbols)
                        if (s.kind == ScriptSymbol::Kind::Variable) names.push_back(s.name);
            }
        }
        return names;
    };
    return around;
}

// ---------------------------------------------------------------------------------------------------------------------
// Suggestions
// ---------------------------------------------------------------------------------------------------------------------
// After the text has read its input: what fits at the caret now. typed: the text was changed in this frame
void Editor::refreshScriptHelp(CodeEdit& code, bool typed) {
    ScriptHelp& help = scriptHelp_;
    if (help.path != runeOpen_) help = {.path = runeOpen_, .step = help.step};
    typed = std::exchange(help.step, false) || typed;
    if (help.revision == code.revision() && help.caret == code.caret() && !help.asked) return;
    const bool moved = help.revision == code.revision() && !help.asked;
    help.revision = code.revision(), help.caret = code.caret();
    help.place = scriptPlace(code.text(), code.caret());
    if (typed) help.tip = true;
    // Moving on inside the word that is typed keeps the list, anywhere else it goes
    const bool wanted = std::exchange(help.asked, false);
    if (wanted) help.tip = true;
    if ((typed && !help.quiet) || wanted) {
        const bool before = help.open;
        help.list = scriptIndex_.choices(runeOpen_, help.place, code.caret(), wanted, scriptSurroundings(scriptIndex_.screen(runeOpen_)));
        const bool only = help.list.size() == 1 && help.list[0].insert == help.place.word;
        const bool whole = !wanted && std::ranges::any_of(help.list, [&](const ScriptChoice& c) { return c.kind == ScriptChoice::Kind::Word && c.label == help.place.word; });
        help.open = !help.list.empty() && !only && !whole && code.focused();
        help.index = 0, help.scroll = 0, help.stepped = false;
        if (!before && help.open) help.mouseX = window_->input().mouseX(), help.mouseY = window_->input().mouseY();
        if (wanted && help.list.empty()) say(tr("Nothing is known here"), 2);
    } else if (moved || !typed) {
        help.open = false;
        if (moved) help.tip = false;
    }
    help.quiet = false;
    // The values of the call around the caret
    help.callee.clear();
    help.values.clear();
    const ScriptCall& call = help.place.call;
    if (!call.callee.empty() && !call.byName) {
        std::vector<std::string> chain;
        for (size_t at = 0; at <= call.callee.size();) {
            const size_t end = std::min(call.callee.find('.', at), call.callee.size());
            chain.push_back(call.callee.substr(at, end - at));
            at = end + 1;
        }
        const ScriptIndex::Found found = scriptIndex_.find(runeOpen_, chain, call.at);
        if (found.symbol && found.symbol->function) help.values = partsOf(found.symbol->values);
        else if (const ScriptWord* word = scriptWord(found.engine, false, scriptIndex_.screen(runeOpen_))) {
            const size_t first = word->line.find('('), last = word->line.find(") -> ");
            help.values = partsOf(std::string_view(word->line).substr(first + 1, (last == std::string::npos ? word->line.rfind(')') : last) - first - 1));
        } else if (const ScriptBasic* basic = basicOf(found.engine); basic && basic->values) help.values = partsOf(basic->values);
        if (!help.values.empty()) help.callee = call.callee;
    }
    // What the name at the caret is, for the panel beside the text
    help.told = {};
    const ScriptIndex::Found at = scriptIndex_.findAt(runeOpen_, code.caret());
    if (at.symbol) {
        const ScriptSymbol& s = *at.symbol;
        help.told.title = s.owner.empty() ? s.name : s.owner + "." + s.name;
        help.told.line = s.function ? std::format("{}({})", help.told.title, s.values) : s.values.empty() ? std::string() : std::format("{} = {}", help.told.title, s.values);
        help.told.help = s.help;
        help.told.where = trf("{}, line {}", at.path, s.line + 1);
    } else if (at.file) {
        help.told.title = at.path;
        help.told.help = tr("F12 opens it");
    } else if (const ScriptBasic* basic = basicOf(at.engine); basic && !scriptWord(at.engine, false, scriptIndex_.screen(runeOpen_))) {
        help.told.title = basic->key;
        if (basic->values) help.told.line = std::format("{}({})", basic->key, basic->values);
        help.told.help = helpOf(basic);
    } else {
        help.told.engine = at.engine;
    }
}

void Editor::scriptListRect(const CodeEdit& code, float& x, float& y, float& w, float& h) const {
    const float S = s(), rows = (float)std::min((int)scriptHelp_.list.size(), kListRows);
    w = std::min(kListW * S, (float)window_->clientWidth() - 8 * S);
    h = (rows * kListRowH + 4 + kListHelpH) * S;
    const auto [cx, cy] = code.pixelOf(scriptHelp_.place.from);
    x = std::clamp(cx - 24 * S, 2 * S, std::max(2 * S, (float)window_->clientWidth() - w - 2 * S));
    y = cy + code.lineHeight();
    if (y + h > contentBottom() && cy - h > contentTop()) y = cy - h; // (no room below the line: above it)
}

void Editor::takeSuggestion(CodeEdit& code, size_t index) {
    ScriptHelp& help = scriptHelp_;
    if (index >= help.list.size()) return;
    const ScriptChoice& choice = help.list[index];
    size_t              to = code.caret();
    if (choice.insert.find('\n') != std::string::npos) // (a whole rule: what is left of the text it began in goes)
        while (to < code.text().size() && code.text()[to] != '\n') ++to;
    help.open = false;
    help.quiet = choice.insert.back() != '.'; // (nothing is offered for what was just taken)
    if (choice.insert.ends_with("\"\"") || choice.insert.ends_with("\"\")")) help.quiet = false;
    const std::string insert = choice.insert;
    code.replaceAt(help.place.from, to, insert, choice.back);
}

// Before the text reads its input: the open list has the keys for choosing and the mouse over it. True: the text was changed
bool Editor::updateScriptHelp(CodeEdit& code) {
    ScriptHelp& help = scriptHelp_;
    if (help.path != runeOpen_ || !code.focused()) {
        if (help.path == runeOpen_) help.open = help.tip = false;
        return false;
    }
    Input&     in = window_->input();
    const bool ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU);
    if (ctrl && in.wasKeyPressed(VK_SPACE)) help.asked = true;
    if (!help.open) {
        if (in.wasKeyPressed(VK_ESCAPE) && help.tip && !help.callee.empty()) help.tip = false, help.escape = true;
        return false;
    }
    const float S = s(), rowH = kListRowH * S;
    const int   count = (int)help.list.size();
    float       x, y, w, h;
    scriptListRect(code, x, y, w, h);
    const float mx = in.mouseX(), my = in.mouseY(), listH = rowH * (float)std::min(count, kListRows);
    const bool  inside = mx >= x && mx < x + w && my >= y && my < y + h;
    const int   by = (in.wasKeyPressed(VK_DOWN) ? 1 : 0) - (in.wasKeyPressed(VK_UP) ? 1 : 0) +
                   (kListRows - 1) * ((in.wasKeyPressed(VK_NEXT) ? 1 : 0) - (in.wasKeyPressed(VK_PRIOR) ? 1 : 0));
    if (by != 0) {
        help.index = std::abs(by) == 1 ? (help.index + by + count) % count : std::clamp(help.index + by, 0, count - 1);
        help.stepped = true;
        help.scroll = std::clamp(help.scroll, (float)(help.index - kListRows + 1) * rowH, (float)help.index * rowH);
    }
    if (inside) help.scroll -= in.wheel() * rowH * 3;
    help.scroll = std::clamp(help.scroll, 0.0f, std::max((float)(count - kListRows) * rowH, 0.0f));
    const int hovered = inside && my < y + 2 * S + listH ? std::clamp((int)((my - y - 2 * S + help.scroll) / rowH), 0, count - 1) : -1;
    if (hovered >= 0 && (mx != help.mouseX || my != help.mouseY)) help.index = hovered;
    help.mouseX = mx, help.mouseY = my;

    if (in.wasKeyPressed(VK_ESCAPE)) {
        help.open = false, help.escape = true;
        return false;
    }
    // Enter is a new line where nothing was typed yet or the word stands there already
    const bool there = help.index == 0 && !help.stepped && help.list[0].insert == help.place.word;
    const bool enter = in.wasKeyPressed(VK_RETURN) && (help.stepped || (!help.place.word.empty() && !there));
    const bool clicked = in.wasMouseClicked() && inside;
    if (in.wasKeyPressed(VK_RETURN) && !enter) help.open = false;
    if (!(enter || in.wasKeyPressed(VK_TAB) || (clicked && hovered >= 0))) {
        if (inside && (clicked || in.wheel() != 0)) in.swallowFrame();
        return false;
    }
    takeSuggestion(code, (size_t)(clicked ? hovered : help.index));
    in.swallowFrame();
    return true;
}

// Above the text and everything beside it
void Editor::drawScriptHelp(const CodeEdit& code) {
    ScriptHelp& help = scriptHelp_;
    if (help.path != runeOpen_ || !code.focused()) return;
    const float S = s(), line = std::max(1.0f, std::round(S)), small = S * 0.9f;
    if (help.tip && !help.callee.empty()) { // the values of the call
        const auto [cx, cy] = code.pixelOf(help.place.call.at);
        const std::string name = help.callee + "(";
        float             w = Overlay::textWidth(name + ")", small, FontStyle::Mono);
        for (size_t i = 0; i < help.values.size(); ++i) w += Overlay::textWidth((i ? ", " : "") + help.values[i], small, FontStyle::Mono);
        const float room = (float)window_->clientWidth() - 16 * S, h = Overlay::lineHeight(small) + 6 * S;
        const int   now = std::min(help.place.call.value, (int)help.values.size() - 1);
        size_t      first = 0; // (a long list: from the one being written on)
        const bool  wide = w > room;
        if (wide) first = (size_t)now, w = room;
        const auto [ox, caretY] = code.pixelOf(code.caret());
        const float x = std::clamp(cx - 6 * S, 4 * S, std::max(4 * S, room - w)), above = std::min(cy, caretY) - h - 2 * S;
        const float y = above >= contentTop() + kRowH * S ? above : caretY + code.lineHeight() + 2 * S;
        if (!(help.open && y > caretY)) {
            overlay_->rect(x, y, w + 12 * S, h, th().tooltip);
            overlay_->outline(x, y, w + 12 * S, h, line, th().ui.fieldBorder);
            overlay_->setClip(x, y, w + 12 * S, h);
            float tx = x + 6 * S;
            tx += overlay_->text(tx, y + 3 * S, name + (first ? "... " : ""), th().textDim, small, false, FontStyle::Mono);
            for (size_t i = first; i < help.values.size(); ++i) {
                if (i > first) tx += overlay_->text(tx, y + 3 * S, ", ", th().textDim, small, false, FontStyle::Mono);
                tx += overlay_->text(tx, y + 3 * S, help.values[i], (int)i == now ? th().accent : th().text, small, false, FontStyle::Mono);
            }
            overlay_->text(tx, y + 3 * S, ")", th().textDim, small, false, FontStyle::Mono);
            overlay_->noClip();
        }
    }
    if (!help.open) return;
    const float rowH = kListRowH * S;
    float       x, y, w, h;
    scriptListRect(code, x, y, w, h);
    overlay_->rect(x + 3 * S, y + 3 * S, w, h, 0x00000050); // a hint of a shadow, like the menus
    overlay_->rect(x, y, w, h, th().header);
    overlay_->outline(x, y, w, h, line, th().ui.fieldBorder);
    const int   count = (int)help.list.size();
    const float top = y + 2 * S, listH = rowH * (float)std::min(count, kListRows);
    overlay_->setClip(x + line, top, w - 2 * line, listH);
    for (int i = (int)(help.scroll / rowH); i < count; ++i) {
        const float ry = top + (float)i * rowH - help.scroll;
        if (ry > top + listH) break;
        const ScriptChoice& c = help.list[(size_t)i];
        if (i == help.index) overlay_->rect(x + line, ry, w - 2 * line, rowH, th().selection);
        using Kind = ScriptChoice::Kind;
        const int color = c.kind == Kind::Engine || c.kind == Kind::Library || c.kind == Kind::Value ? 5
                          : c.kind == Kind::Word || c.kind == Kind::Event                            ? 6
                          : c.kind == Kind::Text                                                     ? 3
                          : c.kind == Kind::Function                                                 ? 4
                          : c.kind == Kind::Variable                                                 ? 1
                                                                                                     : 2;
        overlay_->rect(x + 6 * S, ry + 4 * S, 3 * S, rowH - 8 * S, CodeEdit::sourceColor(th(), color));
        const float ty = ry + (rowH - Overlay::lineHeight(S)) * 0.5f;
        const float labelW = overlay_->text(x + 16 * S, ty, fitText(c.label, w - 28 * S, S, FontStyle::Mono), th().text, S, false, FontStyle::Mono);
        const std::string values = c.kind == Kind::Function || c.kind == Kind::Engine || c.kind == Kind::Event ? "(" + c.values + ")" : c.values;
        if (const float room = w - labelW - 34 * S; !c.values.empty() && room > 30 * S)
            overlay_->text(x + 24 * S + labelW, ty + S, fitText(values, room, small, FontStyle::Mono), th().textDim, small, false, FontStyle::Mono);
    }
    overlay_->noClip();
    if (count > kListRows)
        overlay_->rect(x + w - 4 * S, top + help.scroll / rowH / (float)count * listH, 2 * S, listH * (float)kListRows / (float)count, th().textDim);
    // What the chosen one does
    const float hy = top + listH + 2 * S;
    overlay_->rect(x + line, hy, w - 2 * line, line, th().border);
    const ScriptChoice& c = help.list[(size_t)std::clamp(help.index, 0, count - 1)];
    std::string         text;
    if (c.node) text = tr(c.node->name) + (c.node->help && *c.node->help ? ": " + tr(c.node->help) : "");
    else if (!c.help.empty()) text = basicOf(c.label) && helpOf(basicOf(c.label)) != "" ? helpOf(basicOf(c.label)) : c.help;
    overlay_->setClip(x + line, hy, w - 2 * line, y + h - hy - line);
    if (text.empty()) text = c.values;
    if (text.empty()) overlay_->text(x + 10 * S, hy + 4 * S, tr("Tab or Enter: take it  ·  Esc: close"), th().textDim, small, false);
    else wrappedText(*overlay_, x + 10 * S, hy + 4 * S, w - 20 * S, text, th().textDim, small);
    overlay_->noClip();
}

// ---------------------------------------------------------------------------------------------------------------------
// Where a name was made
// ---------------------------------------------------------------------------------------------------------------------
void Editor::goToDefinition(CodeEdit& code, size_t at) {
    const ScriptIndex::Found found = scriptIndex_.findAt(runeOpen_, at);
    if (found.symbol) {
        if (found.path == runeOpen_ && found.symbol->at <= at && at <= found.symbol->at + found.symbol->name.size()) {
            openScriptPicker(ScriptPicker::Everywhere, found.symbol->name); // (on it already: where it is used)
            scriptPicker_.words = true;
            findScriptRows();
            return;
        }
        const std::string& text = *scriptIndex_.text(found.path);
        const size_t       line = text.rfind('\n', found.symbol->at > 0 ? found.symbol->at - 1 : 0);
        noteScriptVisit();
        goToScript({found.path, found.symbol->line, (int)(found.symbol->at - (line == std::string::npos ? 0 : line + 1)), (int)found.symbol->name.size()});
        return;
    }
    if (found.file) {
        const Rune* rune = project_.findRune(found.path);
        if (!rune) return say(trf("The rune \"{}\" does not exist", found.path));
        noteScriptVisit();
        if (rune->isScript()) goToScript({found.path, 0, 0, 0});
        else scriptRune_ = found.path;
        return;
    }
    // A variable or a custom event of a rune
    const ScriptPlace place = scriptPlace(code.text(), at);
    size_t            end = at;
    const std::string& text = code.text();
    while (end < text.size() && text[end] != '"' && text[end] != '\n' && (place.in == ScriptPlace::In::Text || std::isalnum((unsigned char)text[end]) || text[end] == '_')) ++end;
    const std::string word = text.substr(place.from, end - place.from);
    for (const Rune& rune : project_.runes) {
        const bool variable = place.chain.empty() && rune.graph.variable(word);
        const bool event = place.call.callee == "trigger" && std::ranges::any_of(rune.graph.nodes, [&](const LogicNode& n) {
                               return n.type == "event.custom" && !n.values.empty() && n.values[0].text == word;
                           });
        if (word.empty() || (!variable && !event)) continue;
        noteScriptVisit();
        scriptRune_ = rune.path;
        return;
    }
    if (!found.engine.empty()) say(trf("\"{}\" belongs to the engine: what it does stands at the right", found.engine));
    else say(tr("It is not known where this name was made"));
}

// Where one was, for Alt+Left
void Editor::noteScriptVisit() {
    if (const Rune* rune = project_.findRune(runeOpen_); !rune || !rune->isScript()) return;
    const CodeEdit&  code = codeOf(runeOpen_);
    const ScriptSpot spot{runeOpen_, code.line(), (int)(code.caret() - code.startOf(code.line())), 0};
    if (scriptBack_.empty() || scriptBack_.back().path != spot.path || scriptBack_.back().line != spot.line) scriptBack_.push_back(spot);
    if (scriptBack_.size() > 100) scriptBack_.erase(scriptBack_.begin());
    scriptForward_.clear();
}

void Editor::scriptGoBack(bool forward) {
    std::vector<ScriptSpot>& from = forward ? scriptForward_ : scriptBack_;
    std::vector<ScriptSpot>& to = forward ? scriptBack_ : scriptForward_;
    while (!from.empty() && !project_.findRune(from.back().path)) from.pop_back();
    if (from.empty()) return;
    const ScriptSpot spot = from.back();
    from.pop_back();
    if (const Rune* rune = project_.findRune(runeOpen_); rune && rune->isScript()) {
        const CodeEdit& code = codeOf(runeOpen_);
        to.push_back({runeOpen_, code.line(), (int)(code.caret() - code.startOf(code.line())), 0});
    }
    goToScript(spot);
}

// ---------------------------------------------------------------------------------------------------------------------
// The list over the text: functions, lines, scripts, a text in all scripts
// ---------------------------------------------------------------------------------------------------------------------
void Editor::openScriptPicker(ScriptPicker::Kind kind, std::string text) {
    ScriptPicker& p = scriptPicker_;
    const bool    again = kind == ScriptPicker::Everywhere && text.empty() && !p.searched.empty();
    p.kind = kind;
    p.window = window_;
    p.words = false;
    p.text = again ? p.searched : std::move(text);
    p.index = 0, p.scroll = 0;
    p.edit.start(p.text, 1e6f, s(), true);
    scriptHelp_.open = false;
    indexScripts();
    findScriptRows();
}

void Editor::findScriptRows() {
    ScriptPicker& p = scriptPicker_;
    p.rows.clear();
    const auto fits = [&](const std::string& text) {
        return p.text.empty() || !std::ranges::search(text, p.text, [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }).empty();
    };
    if (p.kind == ScriptPicker::Everywhere) {
        p.searched = p.text;
        if (p.text.size() >= 2 || p.words)
            for (ScriptIndex::Hit& hit : scriptIndex_.search(p.text, p.words, kMostHits))
                p.rows.push_back({std::move(hit.text), std::format("{}:{}", hit.path, hit.line + 1), {hit.path, hit.line, hit.column, (int)p.text.size()}});
        return;
    }
    if (p.kind == ScriptPicker::Scripts) {
        for (const Rune& rune : project_.runes)
            if (rune.isScript() && fits(rune.path))
                p.rows.push_back({rune.path, trn("{} line", "{} lines", (long long)std::ranges::count(rune.script, '\n')), {rune.path, -1, 0, 0}});
        std::ranges::stable_sort(p.rows, {}, [&](const ScriptPicker::Row& row) { return fits(pathName(row.text)) ? 0 : 1; });
        return;
    }
    if (p.kind == ScriptPicker::Line) {
        const int line = std::atoi(p.text.c_str());
        if (line > 0) p.rows.push_back({trf("Line {}", std::min(line, openCode().lines())), "", {runeOpen_, line - 1, 0, 0}});
        return;
    }
    const auto add = [&](const std::string& path, bool named) {
        const ScriptOutline* outline = scriptIndex_.outline(path);
        const std::string*   text = scriptIndex_.text(path);
        if (!outline || !text) return;
        for (const ScriptSymbol& symbol : outline->symbols) {
            if (!symbol.made) continue;
            using Kind = ScriptSymbol::Kind;
            const std::string shown = symbol.kind == Kind::Rule     ? std::format("on \"{}\"", symbol.name)
                                      : symbol.kind == Kind::Export ? std::format("export \"{}\"", symbol.name)
                                                                    : (symbol.owner.empty() ? symbol.name : symbol.owner + "." + symbol.name);
            if (!fits(shown)) continue;
            const size_t start = text->rfind('\n', symbol.at);
            p.rows.push_back({std::format("{}({})", shown, symbol.values), named ? std::format("{}:{}", path, symbol.line + 1) : std::to_string(symbol.line + 1),
                              {path, symbol.line, (int)(symbol.at - (start == std::string::npos ? 0 : start + 1)), (int)symbol.name.size()}});
        }
    };
    if (p.kind == ScriptPicker::Functions) return add(runeOpen_, false);
    for (const Rune& rune : project_.runes)
        if (rune.isScript() && p.rows.size() < kMostHits) add(rune.path, true);
}

void Editor::scriptPickerRect(float& x, float& y, float& w, float& h) const {
    const float S = s(), W = (float)window_->clientWidth();
    w = std::min(kPickW * S, W - 16 * S);
    x = std::round((W - w) * 0.5f);
    y = contentTop() + 30 * S;
    const float most = std::floor((contentBottom() - y - (kPickHeadH + 10) * S) / (kPickRowH * S));
    h = (kPickHeadH + 6 + kPickRowH * std::clamp((float)scriptPicker_.rows.size(), 1.0f, std::max(std::min((float)kPickRows, most), 1.0f))) * S;
}

// First in the frame, like a menu: it takes mouse and keys, then hides them from everything below - the keys of the
// editor (undo, F5, F1) and the widget that has the keyboard too
void Editor::updateScriptPicker() {
    ScriptPicker& p = scriptPicker_;
    if (p.kind == ScriptPicker::None || p.window != window_ || optionsOpen_ || helpOpen_ || popupOpen_) return;
    const Rune* rune = project_.findRune(runeOpen_);
    if (page_ != Page::Editor || workspace_ != Workspace::Logic || !rune || !rune->isScript()) { // (another tab came to the front)
        p.kind = ScriptPicker::None;
        return;
    }
    Input&      in = window_->input();
    const float S = s(), rowH = kPickRowH * S;
    float       x, y, w, h;
    scriptPickerRect(x, y, w, h);
    const float mx = in.mouseX(), my = in.mouseY(), top = y + kPickHeadH * S;
    const bool  inside = mx >= x && mx < x + w && my >= y && my < y + h, head = inside && my < top;
    window_->requestTextInput();
    const std::string before = p.text;
    p.edit.edit(p.text, 200, in, *window_, x + 14 * S + iconSize(), S, head && in.wasMouseClicked(), (float)time_);
    if (p.text != before) p.words = false, p.index = 0, p.scroll = 0, findScriptRows();
    const int count = (int)p.rows.size(), shown = std::max((int)((h - kPickHeadH * S) / rowH), 1);
    int       by = (in.wasKeyPressed(VK_DOWN) ? 1 : 0) - (in.wasKeyPressed(VK_UP) ? 1 : 0) +
             (shown - 1) * ((in.wasKeyPressed(VK_NEXT) ? 1 : 0) - (in.wasKeyPressed(VK_PRIOR) ? 1 : 0));
    p.index = std::clamp(p.index + by, 0, std::max(count - 1, 0));
    if (by != 0) p.scroll = std::clamp(p.scroll, (float)(p.index - shown + 1) * rowH, (float)p.index * rowH);
    if (inside) p.scroll -= in.wheel() * rowH * 3;
    p.scroll = std::clamp(p.scroll, 0.0f, std::max((float)(count - shown) * rowH, 0.0f));
    const int hovered = inside && !head && count > 0 ? std::min((int)((my - top + p.scroll) / rowH), count) : count;
    if (hovered < count && (mx != p.mouseX || my != p.mouseY || in.wheel() != 0)) p.index = hovered;
    p.mouseX = mx, p.mouseY = my;
    const bool clicked = in.wasMouseClicked(), close = in.wasKeyPressed(VK_ESCAPE) || (clicked && !inside) || in.wasRightClicked();
    const bool chosen = count > 0 && (in.wasKeyPressed(VK_RETURN) || (clicked && hovered < count));
    in.swallowFrame();
    if (close) {
        p.kind = ScriptPicker::None;
        openCode().takeKeyboard();
    } else if (chosen) {
        takeScriptRow(p.index);
    }
}

void Editor::takeScriptRow(int index) {
    ScriptPicker& p = scriptPicker_;
    if (index < 0 || index >= (int)p.rows.size()) return;
    p.index = index;
    p.kind = ScriptPicker::None;
    noteScriptVisit();
    const ScriptSpot spot = p.rows[(size_t)index].spot;
    if (spot.line >= 0) return goToScript(spot);
    openRune(spot.path); // (a script by its name: where one was in it)
    codeOf(spot.path).takeKeyboard();
}

// The next place of what was searched last in all scripts (F4), without its list
void Editor::stepScriptHit(int by) {
    ScriptPicker& p = scriptPicker_;
    if (p.searched.empty()) return say(tr("Search in all scripts first (Ctrl+Shift+F)"));
    p.text = p.searched;
    p.kind = ScriptPicker::Everywhere;
    const int index = p.index;
    findScriptRows(); // (the texts may have changed since)
    p.kind = ScriptPicker::None;
    const int count = (int)p.rows.size();
    if (count == 0) return say(trf("\"{}\" is in no script", p.searched));
    takeScriptRow((index + by + count) % count);
    say(trf("Place {} of {} of \"{}\"", p.index + 1, count, p.searched), 3);
}

void Editor::drawScriptPicker() {
    ScriptPicker& p = scriptPicker_;
    if (p.kind == ScriptPicker::None || p.window != window_) return;
    const float S = s(), rowH = kPickRowH * S, line = std::max(1.0f, std::round(S)), small = S * 0.9f;
    float       x, y, w, h;
    scriptPickerRect(x, y, w, h);
    overlay_->rect(x + 4 * S, y + 4 * S, w, h, 0x00000050);
    overlay_->rect(x, y, w, h, th().header);
    overlay_->outline(x, y, w, h, line, th().ui.fieldBorder);
    const float headH = kPickHeadH * S, textX = x + 14 * S + iconSize(), textY = y + (headH - Overlay::lineHeight(S)) * 0.5f;
    overlay_->rect(x + 5 * S, y + 4 * S, w - 10 * S, headH - 8 * S, th().ui.field);
    overlay_->outline(x + 5 * S, y + 4 * S, w - 10 * S, headH - 8 * S, line, th().ui.fieldBorderFocus);
    iconCentered(Icon::Search, x + 10 * S + iconSize() * 0.5f, y + headH * 0.5f, th().textDim);
    const std::string what = p.kind == ScriptPicker::Everywhere  ? tr("A text in all scripts")
                             : p.kind == ScriptPicker::Scripts   ? tr("A script of the project")
                             : p.kind == ScriptPicker::Line      ? tr("Number of the line")
                             : p.kind == ScriptPicker::Functions ? tr("A function of this script")
                                                                 : tr("A function of any script");
    const std::string count = p.rows.size() >= kMostHits ? std::format("{}+", kMostHits) : std::to_string(p.rows.size());
    const float       countW = Overlay::textWidth(count, small), room = w - (textX - x) - countW - 24 * S;
    if (p.text.empty()) overlay_->text(textX, textY, fitText(what, room, S), th().textDim, S, false);
    p.edit.draw(*overlay_, p.text, textX, textY, room, S, true, (float)time_, th().text, (th().accent & 0xFFFFFF00u) | 0x70);
    if (!p.text.empty()) overlay_->text(x + w - 12 * S - countW, textY + S, count, th().textDim, small, false);
    const float top = y + headH, listH = h - headH - 4 * S;
    if (p.rows.empty())
        overlay_->text(x + 14 * S, top + (rowH - Overlay::lineHeight(S)) * 0.5f, p.text.empty() ? tr("Type to search") : tr("Nothing fits"), th().textDim, S, false);
    overlay_->setClip(x + line, top, w - 2 * line, listH);
    for (int i = (int)(p.scroll / rowH); i < (int)p.rows.size(); ++i) {
        const float ry = top + (float)i * rowH - p.scroll;
        if (ry > top + listH) break;
        const ScriptPicker::Row& row = p.rows[(size_t)i];
        if (i == p.index) overlay_->rect(x + line, ry, w - 2 * line, rowH, th().selection);
        const float ty = ry + (rowH - Overlay::lineHeight(S)) * 0.5f, placeW = std::min(Overlay::textWidth(row.place, small), w * 0.4f);
        const std::string text = fitText(row.text, w - placeW - 34 * S, S, FontStyle::Mono);
        if (p.kind == ScriptPicker::Everywhere) { // what was found, in the line
            const auto at = std::ranges::search(text, p.text, [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); });
            if (!at.empty()) {
                const float bx = Overlay::textWidth(std::string_view(text).substr(0, (size_t)(at.begin() - text.begin())), S, FontStyle::Mono);
                overlay_->rect(x + 12 * S + bx, ry + 2 * S, Overlay::textWidth(p.text, S, FontStyle::Mono), rowH - 4 * S, (th().accent & 0xFFFFFF00u) | 0x38);
            }
        }
        overlay_->text(x + 12 * S, ty, text, th().text, S, false, FontStyle::Mono);
        overlay_->text(x + w - 12 * S - placeW, ty + S, fitPath(row.place, placeW + S, small), th().textDim, small, false);
    }
    overlay_->noClip();
    if (const float all = (float)p.rows.size() * rowH; all > listH + 1)
        overlay_->rect(x + w - 4 * S, top + p.scroll / all * listH, 2 * S, std::max(listH * listH / all, 8 * S), th().textDim);
}

// Keys of the tab of a script that lead somewhere. True: one was pressed
bool Editor::scriptKeys(CodeEdit& code) {
    const Input& in = window_->input();
    const bool   control = in.isKeyHeld(VK_CONTROL), alt = in.isKeyHeld(VK_MENU), shift = in.isKeyHeld(VK_SHIFT), ctrl = control && !alt;
    const bool   any = code.focused() || !ui_->typing();
    const std::string chosen = code.selectedText().find('\n') == std::string::npos ? code.selectedText() : std::string();
    if (any && (in.wasKeyPressed(VK_XBUTTON1) || (alt && !control && in.wasKeyPressed(VK_LEFT)))) return scriptGoBack(false), true;
    if (any && (in.wasKeyPressed(VK_XBUTTON2) || (alt && !control && in.wasKeyPressed(VK_RIGHT)))) return scriptGoBack(true), true;
    if (in.wasKeyPressed(VK_F1 + 3)) return stepScriptHit(shift ? -1 : 1), true; // F4
    if (in.wasKeyPressed(VK_F1 + 11)) {                                          // F12, with Shift: every use
        if (!shift) return goToDefinition(code, code.caret()), true;
        const std::string word = nameAtCaret(code);
        if (word.empty()) return true;
        openScriptPicker(ScriptPicker::Everywhere, word);
        scriptPicker_.words = true;
        findScriptRows();
        return true;
    }
    if (!ctrl) return false;
    if (shift && in.wasKeyPressed('F')) return openScriptPicker(ScriptPicker::Everywhere, chosen), true;
    if (shift && in.wasKeyPressed('O')) return openScriptPicker(ScriptPicker::Functions, {}), true;
    if (!shift && in.wasKeyPressed('T')) return openScriptPicker(ScriptPicker::AllFunctions, {}), true;
    if (!shift && in.wasKeyPressed('P')) return openScriptPicker(ScriptPicker::Scripts, {}), true;
    if (!shift && in.wasKeyPressed('G')) return openScriptPicker(ScriptPicker::Line, {}), true;
    return false;
}

std::string Editor::nameAtCaret(const CodeEdit& code) const {
    std::string word = code.wordAtCaret();
    return word.substr(word.rfind('.') == std::string::npos ? 0 : word.rfind('.') + 1);
}

// Right click into the text: what can be done there, with the keys for it
void Editor::openScriptMenu(CodeEdit& code, bool readOnly) {
    const size_t at = code.caret();
    std::vector<PopupItem> items;
    items.push_back({.label = tr("Go to where it was made"), .key = "F12", .run = [this, at] { goToDefinition(openCode(), at); }});
    items.push_back({.label = tr("Every use of the name"), .key = "Shift+F12", .run = [this] {
                         const std::string word = nameAtCaret(openCode());
                         if (word.empty()) return;
                         openScriptPicker(ScriptPicker::Everywhere, word);
                         scriptPicker_.words = true;
                         findScriptRows();
                     }});
    items.push_back({.label = tr("Back"), .key = tr("Alt+Left"), .run = [this] { scriptGoBack(false); }, .enabled = !scriptBack_.empty()});
    items.push_back({.separator = true});
    items.push_back({.label = tr("Functions of this script"), .key = "Ctrl+Shift+O", .run = [this] { openScriptPicker(ScriptPicker::Functions, {}); }});
    items.push_back({.label = tr("Functions of all scripts"), .key = "Ctrl+T", .run = [this] { openScriptPicker(ScriptPicker::AllFunctions, {}); }});
    items.push_back({.label = tr("Open a script"), .key = "Ctrl+P", .run = [this] { openScriptPicker(ScriptPicker::Scripts, {}); }});
    items.push_back({.label = tr("Search in all scripts"), .key = "Ctrl+Shift+F", .run = [this] { openScriptPicker(ScriptPicker::Everywhere, openCode().selectedText()); }});
    items.push_back({.label = tr("Find"), .key = "Ctrl+F", .run = [this] { codeFindFocus_ = true; }});
    if (!readOnly) {
        items.push_back({.label = tr("Replace"), .key = "Ctrl+H", .run = [this] { codeReplaceShown_ = codeFindFocus_ = true; }});
        items.push_back({.separator = true});
        items.push_back({.label = tr("Comment on or off"), .key = tr("Ctrl+# or /"), .run = [this] { openCode().comment(), openCode().takeKeyboard(), scriptTyped(openCode()); }});
        items.push_back({.label = tr("Double the line"), .key = "Ctrl+D", .run = [this] { openCode().doubleLines(true), openCode().takeKeyboard(), scriptTyped(openCode()); }});
    }
    openPopup(std::move(items));
}
