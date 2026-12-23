// Editing a text of many lines - see CodeEdit.h.
#include "editor/ui/CodeEdit.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "editor/ui/EditorTheme.h"
#include "platform/Input.h"
#include "platform/Keys.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

namespace {
constexpr int    kIndent = 4;
constexpr size_t kMaxUndo = 500;
constexpr size_t kMaxText = 1u << 20;

bool isWord(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (unsigned char)c >= 0x80;
}
bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool continues(char c) { return ((unsigned char)c & 0xC0) == 0x80; } // (not the first byte of a character)

constexpr std::string_view kKeywords[] = {"and",   "break", "continue", "do",  "else", "elseif", "end",    "export", "false", "for", "function",
                                          "if",    "in",    "local",    "nil", "not",  "or",     "repeat", "return", "then",  "true", "until",
                                          "while", "on",    "var",      "call"};
bool isKeyword(std::string_view word) { return std::ranges::find(kKeywords, word) != std::end(kKeywords); }

// A long comment or text begins at pos ("[[", "[==["): its level, -1 = none does
int longBracket(std::string_view text, size_t pos) {
    if (pos >= text.size() || text[pos] != '[') return -1;
    size_t at = pos + 1;
    while (at < text.size() && text[at] == '=') ++at;
    return at < text.size() && text[at] == '[' ? (int)(at - pos - 1) : -1;
}
size_t longEnd(std::string_view text, size_t from, int level) { // behind its "]]", npos = it does not end here
    const std::string close = "]" + std::string((size_t)level, '=') + "]";
    const size_t      at = text.find(close, from);
    return at == std::string_view::npos ? at : at + close.size();
}

enum class Token { Plain, Keyword, Text, Number, Comment, Engine };

// Cuts a line into colored pieces. open: as CodeEdit::open_ at its beginning; returns that of the next line
template <typename Piece>
int pieces(std::string_view line, int open, const std::function<bool(std::string_view)>* known, Piece&& piece) {
    size_t at = 0;
    if (open >= 0) {
        const size_t end = longEnd(line, 0, open / 2);
        piece(0, std::min(end, line.size()), open % 2 ? Token::Comment : Token::Text);
        if (end == std::string_view::npos) return open;
        at = end;
    }
    while (at < line.size()) {
        const char   c = line[at];
        const size_t from = at;
        if (const bool comment = line.substr(at, 2) == "--"; comment || longBracket(line, at) >= 0) {
            const int level = longBracket(line, comment ? at + 2 : at);
            if (level < 0) {
                piece(from, line.size(), Token::Comment);
                return -1;
            }
            const size_t end = longEnd(line, at + (comment ? 2 : 0) + (size_t)level + 2, level);
            piece(from, std::min(end, line.size()), comment ? Token::Comment : Token::Text);
            if (end == std::string_view::npos) return level * 2 + (comment ? 1 : 0);
            at = end;
        } else if (c == '"' || c == '\'' || c == '`') {
            for (++at; at < line.size() && line[at] != c; ++at)
                if (line[at] == '\\') ++at;
            at = std::min(at + 1, line.size());
            piece(from, at, Token::Text);
        } else if (isDigit(c)) {
            while (at < line.size() && (isWord(line[at]) || line[at] == '.')) ++at;
            piece(from, at, Token::Number);
        } else if (isWord(c)) {
            while (at < line.size() && isWord(line[at])) ++at;
            Token token = isKeyword(line.substr(from, at - from)) ? Token::Keyword : Token::Plain;
            if (known && *known && token == Token::Plain && at < line.size() && line[at] == '.' && (from == 0 || line[from - 1] != '.')) {
                size_t end = at + 1;
                while (end < line.size() && isWord(line[end])) ++end;
                if ((*known)(line.substr(from, end - from))) at = end, token = Token::Engine;
            }
            piece(from, at, token);
        } else {
            while (at < line.size() && !isWord(line[at]) && line[at] != '"' && line[at] != '\'' && line[at] != '`' && line[at] != '[' &&
                   line.substr(at, 2) != "--")
                ++at;
            if (at == from) ++at; // (a single "[")
            piece(from, at, Token::Plain);
        }
    }
    return -1;
}

// The line begins a block: what follows stands further in
bool opensBlock(std::string_view line) {
    const size_t comment = line.find("--");
    line = line.substr(0, comment);
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
    if (line.empty()) return false;
    if (line.back() == '{' || line.back() == '(') return true;
    const auto endsWith = [&](std::string_view word) {
        return line.ends_with(word) && (line.size() == word.size() || !isWord(line[line.size() - word.size() - 1]));
    };
    if (endsWith("then") || endsWith("do") || endsWith("else") || endsWith("repeat")) return true;
    const size_t function = line.rfind("function");
    return function != std::string_view::npos && line.back() == ')' && line.find("end", function) == std::string_view::npos;
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Text, lines, positions
// ---------------------------------------------------------------------------------------------------------------------
void CodeEdit::setText(std::string_view text) {
    const int line = lineAt(caret_), column = columnOf(caret_);
    text_ = text;
    std::erase(text_, '\r');
    undo_.clear();
    redo_.clear();
    joins_ = false;
    changed();
    caret_ = anchor_ = posAt(std::min(line, lines() - 1), column);
}

void CodeEdit::changed() {
    starts_.assign(1, 0);
    for (size_t i = 0; i < text_.size(); ++i)
        if (text_[i] == '\n') starts_.push_back(i + 1);
    open_.assign(starts_.size(), -1);
    for (int i = 0; i + 1 < lines(); ++i)
        open_[(size_t)i + 1] = pieces(lineText(i), open_[(size_t)i], nullptr, [](size_t, size_t, Token) {});
}

int CodeEdit::lineAt(size_t pos) const { return (int)(std::ranges::upper_bound(starts_, pos) - starts_.begin()) - 1; }
size_t CodeEdit::lineEnd(int line) const { return line + 1 < lines() ? starts_[(size_t)line + 1] - 1 : text_.size(); }
std::string_view CodeEdit::lineText(int line) const {
    return std::string_view(text_).substr(starts_[(size_t)line], lineEnd(line) - starts_[(size_t)line]);
}
int CodeEdit::columnOf(size_t pos) const {
    int column = 0;
    for (size_t i = starts_[(size_t)lineAt(pos)]; i < pos; ++i)
        if (text_[i] == '\t') column += kIndent - column % kIndent;
        else if (!continues(text_[i])) ++column;
    return column;
}
size_t CodeEdit::posAt(int line, int column) const {
    size_t       pos = starts_[(size_t)line];
    const size_t end = lineEnd(line);
    int          at = 0;
    while (pos < end) {
        const int width = text_[pos] == '\t' ? kIndent - at % kIndent : 1;
        if (at + (width + 1) / 2 > column) break;
        at += width;
        for (++pos; pos < end && continues(text_[pos]);) ++pos;
    }
    return pos;
}
int CodeEdit::indentOf(int line) const {
    int column = 0;
    for (const char c : lineText(line))
        if (c == '\t') column += kIndent - column % kIndent;
        else if (c == ' ') ++column;
        else break;
    return column;
}

std::string CodeEdit::selectedText() const { return text_.substr(low(), high() - low()); }

std::string CodeEdit::wordAtCaret() const {
    const auto part = [&](char c) { return isWord(c) || c == '.'; };
    const size_t first = starts_[(size_t)lineAt(caret_)];
    size_t       from = caret_, to = caret_;
    while (from > first && part(text_[from - 1])) --from;
    while (to < text_.size() && part(text_[to])) ++to;
    if (text_.find('.', from) < to) return text_.substr(from, to - from);
    int depth = 0; // the call the caret stands in
    for (size_t i = caret_; i-- > first;) {
        if (text_[i] == ')') ++depth;
        else if (text_[i] == '(' && depth-- == 0) {
            to = from = i;
            while (from > first && part(text_[from - 1])) --from;
            return text_.substr(from, to - from);
        }
    }
    return text_.substr(from, to - from);
}

// ---------------------------------------------------------------------------------------------------------------------
// Changes
// ---------------------------------------------------------------------------------------------------------------------
void CodeEdit::replace(size_t from, size_t to, std::string_view with, bool joins) {
    if (from == to && with.empty()) return;
    if (text_.size() - (to - from) + with.size() > kMaxText) return;
    if (joins && joins_ && from == to && !undo_.empty() && undo_.back().pos + undo_.back().added.size() == from) {
        undo_.back().added += with;
    } else {
        undo_.push_back({from, text_.substr(from, to - from), std::string(with), caret_, anchor_});
        if (undo_.size() > kMaxUndo) undo_.erase(undo_.begin());
    }
    joins_ = joins;
    redo_.clear();
    text_.replace(from, to - from, with);
    changed();
    caret_ = anchor_ = from + with.size();
    wantedColumn_ = -1;
    show_ = true;
}

void CodeEdit::undo() {
    if (undo_.empty()) return;
    Edit edit = std::move(undo_.back());
    undo_.pop_back();
    text_.replace(edit.pos, edit.added.size(), edit.removed);
    changed();
    caret_ = edit.caret, anchor_ = edit.anchor;
    redo_.push_back(std::move(edit));
    joins_ = false, show_ = true, wantedColumn_ = -1;
}

void CodeEdit::redo() {
    if (redo_.empty()) return;
    Edit edit = std::move(redo_.back());
    redo_.pop_back();
    text_.replace(edit.pos, edit.removed.size(), edit.added);
    changed();
    caret_ = anchor_ = edit.pos + edit.added.size();
    undo_.push_back(std::move(edit));
    joins_ = false, show_ = true, wantedColumn_ = -1;
}

void CodeEdit::insert(std::string_view text, int caretBack) {
    std::string clean(text);
    std::erase(clean, '\r');
    replace(low(), high(), clean);
    caret_ = anchor_ = caret_ - std::min((size_t)std::max(caretBack, 0), clean.size());
}

void CodeEdit::append(std::string_view text, int caretBack) {
    size_t end = text_.size();
    while (end > 0 && (text_[end - 1] == '\n' || text_[end - 1] == ' ')) --end;
    replace(end, text_.size(), (end > 0 ? "\n\n" : "") + std::string(text));
    caret_ = anchor_ = caret_ - std::min((size_t)std::max(caretBack, 0), text.size());
}

uint32_t CodeEdit::sourceColor(const EditorTheme& theme, int row) {
    const uint32_t own = kRowColors[row];
    if ((theme.canvas >> 16 & 0xFF) < 0x80) return own;
    uint32_t dark = own & 0xFF;
    for (int shift = 8; shift <= 24; shift += 8) dark |= ((own >> shift & 0xFF) * 58 / 100) << shift;
    return dark;
}

void CodeEdit::typed(std::string_view text) {
    const bool selected = caret_ != anchor_;
    replace(low(), high(), text, !selected && text != " ");
    // "end", "else", "until" and "}" at the beginning of a line go back to where their block began
    const int              line = lineAt(caret_);
    std::string_view       own = lineText(line);
    const size_t           space = std::min(own.find_first_not_of(" \t"), own.size());
    const std::string_view word = own.substr(space);
    if (caret_ != lineEnd(line) || line == 0 || (word != "end" && word != "else" && word != "until" && word != "}")) return;
    int above = line - 1;
    while (above > 0 && lineText(above).find_first_not_of(" \t") == std::string_view::npos) --above;
    const int wanted = std::max(indentOf(above) + (opensBlock(lineText(above)) ? 0 : -kIndent), 0);
    if (indentOf(line) != wanted + kIndent) return; // (someone put it there on purpose)
    const std::string moved = std::string((size_t)wanted, ' ') + std::string(word);
    replace(starts_[(size_t)line], lineEnd(line), moved);
}

void CodeEdit::enter() {
    const int              line = lineAt(low());
    const std::string_view before = std::string_view(text_).substr(starts_[(size_t)line], low() - starts_[(size_t)line]);
    int                    column = std::min(indentOf(line), columnOf(low()));
    if (opensBlock(before)) column += kIndent;
    replace(low(), high(), "\n" + std::string((size_t)column, ' '));
}

void CodeEdit::indent(bool back) {
    const int first = lineAt(low());
    int       last = lineAt(high());
    if (!back && first == last) { // to the next step
        replace(low(), high(), std::string((size_t)(kIndent - columnOf(low()) % kIndent), ' '));
        return;
    }
    if (last > first && high() == starts_[(size_t)last]) --last; // (nothing of the last line is selected)
    std::string moved;
    for (int i = first; i <= last; ++i) {
        const std::string_view own = lineText(i);
        const size_t           space = std::min(own.find_first_not_of(" \t"), own.size());
        const int              column = std::max(indentOf(i) + (back ? -kIndent : kIndent), 0);
        if (space < own.size() || first == last) moved += std::string((size_t)column, ' ') + std::string(own.substr(space));
        if (i < last) moved += '\n';
    }
    const size_t from = starts_[(size_t)first];
    if (moved == std::string_view(text_).substr(from, lineEnd(last) - from)) return;
    replace(from, lineEnd(last), moved);
    if (first != last) anchor_ = from;
}

void CodeEdit::goTo(int line) {
    line = std::clamp(line, 0, lines() - 1);
    caret_ = anchor_ = starts_[(size_t)line] + std::min(lineText(line).find_first_not_of(" \t"), lineText(line).size());
    top_ = (float)std::max(line - rows_ / 3, 0);
    show_ = wantFocus_ = true;
    joins_ = false;
}

bool CodeEdit::find(std::string_view what, bool forward) {
    if (what.empty()) return false;
    auto lower = [](std::string_view text) {
        std::string all(text);
        for (char& c : all)
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        return all;
    };
    const std::string all = lower(text_), wanted = lower(what);
    size_t            at = forward ? all.find(wanted, high()) : low() == 0 ? std::string::npos : all.rfind(wanted, low() - 1);
    if (at == std::string::npos) at = forward ? all.find(wanted) : all.rfind(wanted);
    if (at == std::string::npos) return false;
    anchor_ = at, caret_ = at + wanted.size();
    show_ = true;
    joins_ = false;
    return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Keys, mouse, picture
// ---------------------------------------------------------------------------------------------------------------------
void CodeEdit::moveTo(size_t pos, bool select) {
    caret_ = pos;
    if (!select) anchor_ = pos;
    joins_ = false, show_ = true;
}

void CodeEdit::keys(const Frame& f) {
    const Input& in = f.input;
    // AltGr is Ctrl + Alt under Windows: it types { [ ] } @ \ on many keyboards
    const bool ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU), shift = in.isKeyHeld(VK_SHIFT);
    const bool selected = caret_ != anchor_;
    const auto step = [&](size_t pos, bool forward) { // one character, Ctrl: to the edge of the word
        if (forward) {
            if (pos >= text_.size()) return pos;
            const bool word = isWord(text_[pos]);
            for (++pos; pos < text_.size() && continues(text_[pos]);) ++pos;
            if (ctrl) {
                while (word && pos < text_.size() && isWord(text_[pos])) ++pos;
                while (pos < text_.size() && text_[pos] == ' ') ++pos;
            }
        } else {
            if (pos == 0) return pos;
            for (--pos; pos > 0 && continues(text_[pos]);) --pos;
            if (ctrl) {
                while (pos > 0 && text_[pos] == ' ') --pos;
                while (pos > 0 && isWord(text_[pos]) && isWord(text_[pos - 1])) --pos;
            }
        }
        return pos;
    };
    const auto vertical = [&](int by) {
        if (wantedColumn_ < 0) wantedColumn_ = columnOf(caret_);
        const int line = lineAt(caret_) + by, column = wantedColumn_;
        moveTo(line < 0 ? 0 : line >= lines() ? text_.size() : posAt(line, column), shift);
        wantedColumn_ = column;
    };
    const auto sideways = [&](size_t pos) {
        moveTo(pos, shift);
        wantedColumn_ = -1;
    };
    const size_t before = caret_, length = text_.size();
    if (in.wasKeyPressed(VK_LEFT)) sideways(selected && !shift ? low() : step(caret_, false));
    if (in.wasKeyPressed(VK_RIGHT)) sideways(selected && !shift ? high() : step(caret_, true));
    if (in.wasKeyPressed(VK_UP)) vertical(-1);
    if (in.wasKeyPressed(VK_DOWN)) vertical(1);
    if (in.wasKeyPressed(VK_PRIOR)) vertical(-std::max(rows_ - 1, 1));
    if (in.wasKeyPressed(VK_NEXT)) vertical(std::max(rows_ - 1, 1));
    if (in.wasKeyPressed(VK_HOME)) { // first to the text of the line, then to its edge
        const size_t start = starts_[(size_t)lineAt(caret_)];
        const size_t text = start + std::min(lineText(lineAt(caret_)).find_first_not_of(" \t"), lineText(lineAt(caret_)).size());
        sideways(ctrl ? 0 : caret_ == text ? start : text);
    }
    if (in.wasKeyPressed(VK_END)) sideways(ctrl ? text_.size() : lineEnd(lineAt(caret_)));
    if (ctrl && in.wasKeyPressed('A')) anchor_ = 0, caret_ = text_.size(), joins_ = false;
    if (ctrl && (in.wasKeyPressed('C') || in.wasKeyPressed('X'))) { // (nothing selected: the whole line)
        const int    line = lineAt(caret_);
        const size_t from = selected ? low() : starts_[(size_t)line], to = selected ? high() : std::min(lineEnd(line) + 1, text_.size());
        if (to > from) f.window.setClipboardText(text_.substr(from, to - from));
        if (in.wasKeyPressed('X') && !f.readOnly) replace(from, to, {});
    }
    if (!f.readOnly) {
        if (ctrl && in.wasKeyPressed('V')) insert(f.window.clipboardText());
        if (ctrl && in.wasKeyPressed('Z')) shift ? redo() : undo();
        if (ctrl && in.wasKeyPressed('Y')) redo();
        if (in.wasKeyPressed(VK_BACK)) {
            size_t from = caret_ == anchor_ ? step(caret_, false) : low();
            const size_t to = high();
            const int    line = lineAt(caret_);
            if (caret_ == anchor_ && !ctrl && columnOf(caret_) == indentOf(line) && columnOf(caret_) > 0) // a step of the indent
                from = posAt(line, (columnOf(caret_) - 1) / kIndent * kIndent);
            replace(from, to, {});
        }
        if (in.wasKeyPressed(VK_DELETE)) {
            const size_t from = low(), to = caret_ == anchor_ ? step(caret_, true) : high();
            replace(from, to, {});
        }
        if (in.wasKeyPressed(VK_RETURN)) enter();
        if (in.wasKeyPressed(VK_TAB)) indent(shift);
        if (!ctrl)
            if (const std::string& text = in.typedText(); !text.empty()) {
                std::string clean;
                for (const char c : text)
                    if ((unsigned char)c >= 0x20 && c != 0x7F) clean += c;
                if (!clean.empty()) typed(clean);
            }
    }
    if (caret_ != before || text_.size() != length) blinkFrom_ = f.time;
}

bool CodeEdit::draw(const Frame& f) {
    const size_t undoBefore = undo_.size(), redoBefore = redo_.size(), sizeBefore = text_.size();
    const float  s = f.scale, charW = std::max(Overlay::textWidth("0", s, FontStyle::Mono), 1.0f);
    const float  lineH = std::round(Overlay::lineHeight(s) + 2 * s), pad = 6 * s, barW = std::round(10 * s);
    const int    digits = std::max((int)std::to_string(lines()).size(), 3);
    const float  gutter = std::round((float)digits * charW + 2 * pad), textX = f.x + gutter + pad;
    const int    columns = std::max((int)((f.x + f.w - barW - textX) / charW), 1);
    rows_ = std::max((int)(f.h / lineH), 1);

    if (wantFocus_) f.ui.focus(f.ui.nextIndex());
    wantFocus_ = false;
    const bool clicked = f.ui.editArea("Code", f.x, f.y, f.w, f.h, focused_);
    const Input& in = f.input;
    const bool   inside = in.mouseX() >= f.x && in.mouseX() < f.x + f.w && in.mouseY() >= f.y && in.mouseY() < f.y + f.h;
    const float  maxTop = (float)std::max(lines() - rows_ + 2, 0);
    if (inside && in.wheel() != 0) top_ -= std::round(in.wheel() * 3);
    if (focused_) keys(f);

    // Mouse: the bar at the right scrolls, a click sets the caret, dragging selects, a double click takes the word
    if (clicked && in.mouseX() >= f.x + f.w - barW) dragBar_ = maxTop > 0;
    if (dragBar_) top_ = std::round((in.mouseY() - f.y) / f.h * (float)lines() - (float)rows_ * 0.5f);
    const auto under = [&] {
        const int line = std::clamp((int)std::floor((in.mouseY() - f.y) / lineH) + (int)top_, 0, lines() - 1);
        return posAt(line, std::max((int)std::lround((in.mouseX() - textX) / charW) + left_, 0));
    };
    if (clicked && !dragBar_) {
        const bool twice = f.time - lastClickAt_ < 0.4f && under() == caret_;
        lastClickAt_ = twice ? -10 : f.time;
        moveTo(under(), in.isKeyHeld(VK_SHIFT) && !twice);
        wantedColumn_ = -1;
        blinkFrom_ = f.time;
        drag_ = !twice;
        if (twice) {
            while (anchor_ > 0 && isWord(text_[anchor_ - 1])) --anchor_;
            while (caret_ < text_.size() && isWord(text_[caret_])) ++caret_;
        }
    } else if (drag_ && in.isMouseDown() && under() != caret_) {
        moveTo(under(), true);
        wantedColumn_ = -1;
    }
    if (!in.isMouseDown()) drag_ = dragBar_ = false;

    // The section shown follows the caret when that moved
    if (show_) {
        const int line = lineAt(caret_), column = columnOf(caret_);
        top_ = std::clamp(top_, (float)(line - rows_ + 1), (float)line);
        left_ = std::clamp(left_, std::max(column - columns + 2, 0), column);
        if (column < columns - 1) left_ = 0;
    }
    show_ = false;
    top_ = std::clamp(top_, 0.0f, std::max(maxTop, (float)(lineAt(caret_) - rows_ + 1)));
    top_ = std::min(top_, (float)(lines() - 1));

    const EditorTheme& th = f.theme;
    f.overlay.rect(f.x, f.y, f.w, f.h, th.canvas);
    f.overlay.rect(f.x, f.y, gutter, f.h, th.panel);
    f.overlay.setClip(f.x, f.y, f.w, f.h);
    const int first = (int)top_, last = std::min(first + rows_ + 1, lines());
    const int caretLine = lineAt(caret_);
    for (int i = first; i < last; ++i) {
        const float y = f.y + (float)(i - first) * lineH;
        const bool  broken = std::ranges::find(f.errorLines, i + 1) != f.errorLines.end();
        if (broken) f.overlay.rect(f.x, y, f.w - barW, lineH, (th.error & 0xFFFFFF00u) | 0x30);
        else if (i == caretLine && focused_) f.overlay.rect(f.x + gutter, y, f.w - gutter - barW, lineH, (th.textDim & 0xFFFFFF00u) | 0x20);
        const std::string number = std::to_string(i + 1);
        f.overlay.text(f.x + gutter - pad - (float)number.size() * charW, y + s, number,
                       broken ? th.error : i == caretLine ? th.text : th.textDim, s, false, FontStyle::Mono);
    }
    f.overlay.setClip(f.x + gutter, f.y, f.w - gutter - barW, f.h);
    for (int i = first; i < last; ++i) {
        const float  y = f.y + (float)(i - first) * lineH;
        const size_t from = std::max(low(), starts_[(size_t)i]), to = std::min(high(), lineEnd(i));
        if (caret_ != anchor_ && low() <= lineEnd(i) && high() > starts_[(size_t)i]) {
            const float x0 = textX + (float)(columnOf(from) - left_) * charW;
            const float x1 = textX + (float)(columnOf(to) - left_) * charW + (high() > lineEnd(i) ? charW * 0.5f : 0);
            f.overlay.rect(x0, y, x1 - x0, lineH, (th.accent & 0xFFFFFF00u) | (focused_ ? 0x60u : 0x30u));
        }
        drawLine(f, i, textX, y + s, charW, left_, columns);
    }
    if (focused_ && std::fmod(f.time - blinkFrom_, 1.0f) < 0.55f)
        f.overlay.rect(textX + (float)(columnOf(caret_) - left_) * charW, f.y + (float)(caretLine - first) * lineH + s,
                       std::max(1.0f, std::round(1.5f * s)), lineH - 2 * s, th.text);
    f.overlay.noClip();
    if (maxTop > 0) { // the bar: the section shown, and where the errors are
        const float x = f.x + f.w - barW, all = (float)std::max(lines(), rows_);
        f.overlay.rect(x, f.y, barW, f.h, th.panel);
        f.overlay.rect(x + 2 * s, f.y + top_ / all * f.h, barW - 4 * s, std::max((float)rows_ / all * f.h, 12 * s),
                       dragBar_ ? th.accent : th.border);
        for (const int line : f.errorLines) f.overlay.rect(x, f.y + (float)(line - 1) / all * f.h, barW, 2 * s, th.error);
    }
    return undo_.size() != undoBefore || redo_.size() != redoBefore || text_.size() != sizeBefore;
}

void CodeEdit::drawLine(const Frame& f, int line, float x, float y, float charW, int firstColumn, int columns) const {
    const EditorTheme&     th = f.theme;
    const std::string_view own = lineText(line);
    int                    column = 0;
    pieces(own, open_[(size_t)line], &f.known, [&](size_t from, size_t to, Token token) {
        const uint32_t color = token == Token::Keyword ? sourceColor(th, 6)
                               : token == Token::Text  ? sourceColor(th, 3)
                               : token == Token::Number ? sourceColor(th, 1)
                               : token == Token::Engine ? sourceColor(th, 5)
                               : token == Token::Comment ? th.textDim
                                                         : th.text;
        std::string shown; // tabs as spaces, only the columns in view
        int         begin = -1;
        for (size_t i = from; i < to;) {
            const size_t start = i;
            for (++i; i < to && continues(own[i]);) ++i;
            const int width = own[start] == '\t' ? kIndent - column % kIndent : 1;
            if (column >= firstColumn && column <= firstColumn + columns) {
                if (begin < 0) begin = column;
                if (own[start] == '\t') shown.append((size_t)width, ' ');
                else shown.append(own, start, i - start);
            }
            column += width;
        }
        if (begin >= 0) f.overlay.text(x + (float)(begin - firstColumn) * charW, y, shown, color, f.scale, false, FontStyle::Mono);
    });
}
