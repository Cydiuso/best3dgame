#include "ui/TextEdit.h"

#include <algorithm>
#include <cmath>

#include "platform/Input.h"
#include "platform/Keys.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"

namespace {
float widthTo(const std::string& value, size_t bytes, float s) {
    return Overlay::textWidth(std::string_view(value).substr(0, bytes), s);
}
size_t before(const std::string& value, size_t pos) { // start of the character in front of pos
    if (pos == 0) return pos;
    --pos;
    while (pos > 0 && ((unsigned char)value[pos] & 0xC0) == 0x80) --pos;
    return pos;
}
size_t after(const std::string& value, size_t pos) { // start of the character behind the one at pos
    if (pos >= value.size()) return value.size();
    ++pos;
    while (pos < value.size() && ((unsigned char)value[pos] & 0xC0) == 0x80) ++pos;
    return pos;
}
size_t positionAt(const std::string& value, float width, float s) { // the position whose left edge lies nearest
    size_t best = 0;
    float bestDistance = std::abs(width);
    for (size_t pos = 0; pos < value.size();) {
        pos = after(value, pos);
        const float distance = std::abs(widthTo(value, pos, s) - width);
        if (distance < bestDistance) bestDistance = distance, best = pos;
    }
    return best;
}
size_t wordStep(const std::string& value, size_t pos, bool forward) { // over the spaces, then to the edge of the word
    if (forward) {
        while (pos < value.size() && value[pos] == ' ') ++pos;
        while (pos < value.size() && value[pos] != ' ') ++pos;
    } else {
        while (pos > 0 && value[pos - 1] == ' ') --pos;
        while (pos > 0 && value[pos - 1] != ' ') --pos;
    }
    return pos;
}
} // namespace

void TextEdit::start(const std::string& value, float room, float scale, bool selectAll) {
    caret_ = anchor_ = value.size(); // (as shown: its end is visible)
    if (selectAll) anchor_ = 0;
    scroll_ = std::max(0.0f, widthTo(value, value.size(), scale) - room);
    drag_ = false;
}

void TextEdit::edit(std::string& value, size_t maxBytes, const Input& in, const Window& window, float textX, float scale,
                    bool clicked, float time) {
    // (AltGr is Ctrl + Alt under Windows: it types { [ ] } @ \\ on many keyboards)
    const bool ctrl = in.isKeyHeld(VK_CONTROL) && !in.isKeyHeld(VK_MENU), shift = in.isKeyHeld(VK_SHIFT);
    caret_ = std::min(caret_, value.size()); // (the value may have been changed from outside)
    anchor_ = std::min(anchor_, value.size());
    auto moveTo = [&](size_t pos) {
        caret_ = pos;
        if (!shift) anchor_ = pos;
    };
    auto eraseSelection = [&] {
        const size_t lo = std::min(caret_, anchor_), hi = std::max(caret_, anchor_);
        value.erase(lo, hi - lo);
        caret_ = anchor_ = lo;
    };
    const bool selected = caret_ != anchor_;
    if (in.wasKeyPressed(VK_LEFT))
        moveTo(selected && !shift ? std::min(caret_, anchor_) : ctrl ? wordStep(value, caret_, false) : before(value, caret_));
    if (in.wasKeyPressed(VK_RIGHT))
        moveTo(selected && !shift ? std::max(caret_, anchor_) : ctrl ? wordStep(value, caret_, true) : after(value, caret_));
    if (in.wasKeyPressed(VK_HOME)) moveTo(0);
    if (in.wasKeyPressed(VK_END)) moveTo(value.size());
    if (ctrl && in.wasKeyPressed('A')) selectAll(value);
    if (ctrl && (in.wasKeyPressed('C') || in.wasKeyPressed('X')) && caret_ != anchor_) {
        window.setClipboardText(value.substr(std::min(caret_, anchor_), std::max(caret_, anchor_) - std::min(caret_, anchor_)));
        if (in.wasKeyPressed('X')) eraseSelection();
    }
    if (in.wasKeyPressed(VK_BACK)) {
        if (ctrl) {
            value.clear();
            caret_ = anchor_ = 0;
        } else if (caret_ != anchor_) {
            eraseSelection();
        } else {
            const size_t from = before(value, caret_);
            value.erase(from, caret_ - from);
            caret_ = anchor_ = from;
        }
    }
    if (in.wasKeyPressed(VK_DELETE)) {
        if (caret_ != anchor_) eraseSelection();
        else value.erase(caret_, after(value, caret_) - caret_);
    }
    // Typed or pasted text replaces the selection and goes in at the caret (without control characters)
    std::string typed = ctrl ? std::string() : in.typedText();
    if (ctrl && in.wasKeyPressed('V')) typed = window.clipboardText();
    std::string insert;
    for (size_t pos = 0; pos < typed.size();) {
        const size_t begin = pos;
        const char32_t cp = nextCodepoint(typed, pos);
        if (cp >= 0x20 && cp != 0x7F) insert.append(typed, begin, pos - begin);
    }
    if (!insert.empty()) {
        if (caret_ != anchor_) eraseSelection();
        size_t fits = 0; // whole characters up to maxBytes
        for (size_t pos = 0; pos < insert.size();) {
            nextCodepoint(insert, pos);
            if (value.size() + pos > maxBytes) break;
            fits = pos;
        }
        value.insert(caret_, insert, 0, fits);
        caret_ = anchor_ = caret_ + fits;
    }
    // Mouse: a click sets the caret (Shift: selects up to it), a second click right after selects all, dragging with
    // the button held selects
    if (clicked) {
        const bool twice = time - lastClickAt_ < 0.4f;
        lastClickAt_ = twice ? -10 : time;
        if (twice) {
            selectAll(value);
        } else {
            moveTo(positionAt(value, in.mouseX() - textX + scroll_, scale));
            drag_ = true;
        }
    } else if (drag_ && in.isMouseDown()) {
        caret_ = positionAt(value, in.mouseX() - textX + scroll_, scale);
    }
    if (!in.isMouseDown()) drag_ = false;
}

void TextEdit::draw(Overlay& overlay, const std::string& value, float textX, float textY, float room, float s, bool focused,
                    float time, uint32_t textColor, uint32_t selection) {
    // Too long for the room: with the keyboard in it the text scrolls so that the caret stays visible, otherwise it is
    // shown from its beginning. Only whole characters inside the room are drawn
    const float total = widthTo(value, value.size(), s);
    float scroll = focused ? std::max(0.0f, total - room) : 0.0f;
    if (focused) {
        const float caretX = widthTo(value, std::min(caret_, value.size()), s);
        scroll_ = std::clamp(scroll_, std::max(0.0f, caretX - room), caretX);
        scroll_ = scroll = std::min(scroll_, scroll);
    }
    size_t first = 0, last = value.size();
    if (total > room) {
        while (first < value.size() && widthTo(value, first, s) < scroll - 0.5f) first = after(value, first);
        last = first;
        while (last < value.size() && widthTo(value, after(value, last), s) - scroll <= room + 0.5f) last = after(value, last);
    }
    if (focused && caret_ != anchor_) { // the selection behind the text
        const size_t lo = std::clamp(std::min(caret_, anchor_), first, last), hi = std::clamp(std::max(caret_, anchor_), first, last);
        if (hi > lo)
            overlay.rect(textX + widthTo(value, lo, s) - scroll, textY - s, widthTo(value, hi, s) - widthTo(value, lo, s),
                         Overlay::lineHeight(s) + 2 * s, selection);
    }
    overlay.text(textX + widthTo(value, first, s) - scroll, textY, std::string_view(value).substr(first, last - first), textColor, s);
    if (focused && std::fmod(time, 1.0f) < 0.55f)
        overlay.rect(textX + widthTo(value, std::min(caret_, value.size()), s) - scroll, textY + s, std::max(1.0f, s * 1.5f),
                     Overlay::lineHeight(s) - 2 * s, textColor);
}
