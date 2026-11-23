#include "ui/Ui.h"

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>

#include "platform/Input.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"

namespace {
// Shorten a value to maxWidth pixels (bold), then end it with "..."
std::string fitValue(std::string_view value, float maxWidth, float s) {
    std::string text(value);
    if (Overlay::textWidth(text, s, FontStyle::Bold) <= maxWidth) return text;
    while (!text.empty() && Overlay::textWidth(text + "...", s, FontStyle::Bold) > maxWidth) {
        // remove the last UTF-8 character (take the continuation bytes 10xxxxxx along)
        while (!text.empty() && ((unsigned char)text.back() & 0xC0) == 0x80) text.pop_back();
        if (!text.empty()) text.pop_back();
    }
    return text + "...";
}
} // namespace

void Ui::begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time) {
    overlay_ = &overlay;
    input_ = &input;
    window_ = &window;
    scale_ = scale;
    time_ = time;
    count_ = 0;
    // The highlight moved to another element (mouse or keyboard): tick quietly once
    if (hot_ >= 0 && hot_ != lastHot_) ++hovers_;
    lastHot_ = hot_;
    hot_ = -1;

    bool shift = input.isKeyHeld(VK_SHIFT);
    move_ = 0;
    if (input.wasKeyPressed(VK_DOWN) || (input.wasKeyPressed(VK_TAB) && !shift)) move_ = 1;
    if (input.wasKeyPressed(VK_UP) || (input.wasKeyPressed(VK_TAB) && shift)) move_ = -1;
    enter_ = input.wasKeyPressed(VK_RETURN);
    sideways_ = input.wasKeyPressed(VK_LEFT) ? -1 : input.wasKeyPressed(VK_RIGHT) ? 1 : 0;

    if (move_ != 0) keyboardMode_ = true;
    const bool mouseMoved = input.mouseX() != lastMouseX_ || input.mouseY() != lastMouseY_;
    if ((mouseMoved && lastMouseX_ >= 0) || input.wasMouseClicked()) keyboardMode_ = false;
    lastMouseX_ = input.mouseX();
    lastMouseY_ = input.mouseY();
}

void Ui::end() {
    typing_ = typingNow_;
    typingNow_ = false;
    if (count_ == 0) return;
    if (focus_ < 0 && move_ == 0) return; // nothing selected (editor: click into the scene) stays that way
    focus_ = ((focus_ + move_) % count_ + count_) % count_;
}

bool Ui::report(int index, bool hot, bool triggered) {
    if (hot) hot_ = index;
    if (triggered) ++clicks_;
    return triggered;
}

bool Ui::hovered(float x, float y, float w, float h) const {
    float mx = input_->mouseX(), my = input_->mouseY();
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

bool Ui::takeFocusAndClick(int index, float x, float y, float w, float h) {
    if (input_->wasMouseClicked() && hovered(x, y, w, h)) {
        focus_ = index;
        move_ = 0;
        return true;
    }
    return false;
}

bool Ui::button(std::string_view label, float x, float y, float w, float h, bool primary) {
    const int index = count_++;
    record(label, "", x, y, w, h);
    bool clicked = takeFocusAndClick(index, x, y, w, h);
    bool focused = keyboardFocus(index);
    bool hot = focused || hovered(x, y, w, h);

    if (primary) {
        overlay_->rect(x, y, w, h, theme_.accent);
        if (hot) overlay_->rect(x, y, w, h, 0xFFFFFF30); // a little lighter under the mouse
    } else {
        overlay_->rect(x, y, w, h, hot ? theme_.buttonHot : theme_.button);
    }
    if (focused) overlay_->outline(x, y, w, h, std::max(1.0f, scale_), theme_.fieldBorderFocus);
    overlay_->textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(scale_)) * 0.5f, label,
                           primary ? theme_.onAccent : theme_.text, scale_, !primary, FontStyle::Bold);
    return report(index, hot, clicked || (focus_ == index && enter_)); // Enter even without visible focus
}

bool Ui::menuItem(std::string_view label, float x, float y, float w, float h, bool selected) {
    const int index = count_++;
    record(label, selected ? "selected" : "", x, y, w, h);
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float s = scale_;

    // Highlight: bar on the left in accent color, the text moves in a little
    if (hot) overlay_->rect(x, y, w, h, theme_.rowHot); // flat, no gradients in the menu
    if (hot || selected) overlay_->rect(x, y + h * 0.2f, std::max(2.0f, 3 * s), h * 0.6f, theme_.accent);
    const float textScale = 1.5f * s;
    const float indent = (hot || selected ? 18 : 12) * s;
    const uint32_t color = selected ? theme_.accent : hot ? theme_.text : theme_.textDim;
    overlay_->text(x + indent, y + (h - Overlay::lineHeight(textScale)) * 0.5f, label, color, textScale, true,
                   FontStyle::Bold);
    return report(index, hot, clicked || (focus_ == index && enter_)); // Enter even without visible focus
}

bool Ui::tab(std::string_view label, float x, float y, float w, float h, bool selected) {
    const int index = count_++;
    record(label, selected ? "selected" : "", x, y, w, h);
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float s = scale_;
    if (hot) overlay_->rect(x, y, w, h, theme_.rowHot); // flat, no gradients in the menu
    const float line = std::max(2.0f, 2 * s);
    overlay_->rect(x, y + h - line, w, line, selected ? theme_.accent : theme_.fieldBorder);
    const uint32_t color = selected ? theme_.accent : hot ? theme_.text : theme_.textDim;
    overlay_->textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(s)) * 0.5f, label, color, s, true,
                           FontStyle::Bold);
    return report(index, hot, clicked || (focus_ == index && enter_));
}

float Ui::choiceArrowWidth() const { return Overlay::textWidth(">", scale_, FontStyle::Bold) + 18 * scale_; }

int Ui::choice(std::string_view label, std::string_view value, float x, float y, float w, float h, int position,
               int count, float valueWidth) {
    const int index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    // Level dots need a row of full height (the menus of the game); in the low rows of the editor they would lie on
    // the value
    const bool steps = count > 1 && position >= 0 && h >= 29.5f * scale_;
    // With a level display the text sits somewhat higher, the dots below it
    const float s = scale_, textY = y + (h - Overlay::lineHeight(s)) * 0.5f - (steps ? 3 * s : 0);

    overlay_->rect(x, y, w, h, theme_.field);
    if (hot) overlay_->rect(x, y, w, h, theme_.rowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? theme_.fieldBorderFocus : theme_.fieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? theme_.text : theme_.textDim, s);

    // On the right the value between two arrow buttons "<" (back) and ">" (forward). The buttons are separate areas:
    // lighter under the mouse, filled when pressed, after switching (also by key) the used one flashes briefly – so you
    // can see where you click. Only the buttons switch; a click on the rest of the row just selects it for the keys.
    // The buttons sit at fixed positions (fixed width for the value, depending only on the row width): rows below each
    // other form a grid, and the arrows do not jump when the value gets longer or shorter
    const float arrowW = Overlay::textWidth(">", s, FontStyle::Bold);
    const float pad = 4 * s, boxW = arrowW + 18 * s, boxH = h - 2 * pad;
    const float labelW = Overlay::textWidth(label, s);
    // Room for the value between the buttons; narrower only if the label would otherwise reach into it (narrow panels)
    const float labelRoom = w - 12 * s - labelW - 10 * s - 2 * boxW - pad;
    const float areaW = valueWidth > 0 ? valueWidth
                                       : std::max(std::min(std::clamp(w * 0.4f - 18 * s, 80 * s, 190 * s), labelRoom), 50 * s);
    const float rightBoxX = x + w - pad - boxW;
    const float leftBoxX = rightBoxX - areaW - boxW;
    const std::string shown = fitValue(value, areaW - 8 * s, s);    // too long: shortened
    const float valueW = Overlay::textWidth(shown, s, FontStyle::Bold);
    const float valueRight = leftBoxX + boxW + (areaW + valueW) * 0.5f; // centered between the buttons
    const float boxY = y + pad, arrowY = y + (h - Overlay::lineHeight(s)) * 0.5f;
    const float mx = input_->mouseX(), my = input_->mouseY();
    // Clickable is the button plus the thin margin around it (up to the edge of the row), nothing else
    auto inside = [&](float bx) { return mx >= bx - pad && mx < bx + boxW + pad && my >= y && my < y + h; };
    const bool overLeft = inside(leftBoxX);
    const bool overRight = inside(rightBoxX);
    const bool flashing = flashIndex_ == index && time_ < flashUntil_;
    auto arrowButton = [&](float bx, const char* glyph, bool over, int side) {
        const bool lit = flashing && flashSide_ == side;
        const bool pressed = over && input_->isMouseDown();
        uint32_t fill = 0, ink = hot ? theme_.text : theme_.textDim;
        if (pressed || lit) {
            fill = theme_.accent;
            ink = theme_.onAccent;
        } else if (over) {
            fill = theme_.buttonHot;
            ink = theme_.accent;
        }
        if (fill) overlay_->rect(bx, boxY, boxW, boxH, fill);
        overlay_->outline(bx, boxY, boxW, boxH, std::max(1.0f, s), over || lit ? theme_.fieldBorderFocus : theme_.arrowBox);
        // The arrow in the middle of its button – not at the height of the value, which moves up for the level dots
        overlay_->text(bx + (boxW - arrowW) * 0.5f, arrowY, glyph, ink, s, true, FontStyle::Bold);
    };
    arrowButton(leftBoxX, "<", overLeft, -1);
    arrowButton(rightBoxX, ">", overRight, 1);
    overlay_->text(valueRight - valueW, textY, shown, theme_.text, s, true, FontStyle::Bold);
    record(label, value, x, y, w, h, leftBoxX + boxW * 0.5f, rightBoxX + boxW * 0.5f);

    if (steps) {
        // Below the value: one dot per level (the current one bright and larger) – so you see right away whether it
        // goes higher or lower. With more than 12 levels a narrow bar with a marker instead of the dots.
        const float centerX = valueRight - valueW * 0.5f, dotY = y + h - 8 * s;
        const int at = std::min(position, count - 1);
        if (count <= 12) {
            const float gap = 7 * s, dot = std::max(2.0f, 3 * s);
            const float startX = centerX - gap * (float)(count - 1) * 0.5f;
            for (int i = 0; i < count; ++i) {
                const float d = i == at ? dot * 1.6f : dot;
                overlay_->rect(startX + gap * (float)i - d * 0.5f, dotY - d * 0.5f, d, d,
                               i == at ? theme_.accent : theme_.stepDot);
            }
        } else {
            const float barW = std::max(valueW, 44 * s), lineH = std::max(1.0f, 2 * s);
            const float barX = centerX - barW * 0.5f, t = (float)at / (float)(count - 1);
            overlay_->rect(barX, dotY - lineH * 0.5f, barW, lineH, theme_.stepDot);
            const float mark = std::max(2.0f, 4 * s);
            overlay_->rect(barX + barW * t - mark * 0.5f, dotY - mark * 0.5f, mark, mark, theme_.accent);
        }
    }

    int step = 0;
    if (clicked && (overLeft || overRight)) {
        step = overLeft ? -1 : 1;
    } else if (focus_ == index && enter_) { // Enter even without visible focus
        step = 1;
    } else if (focused && sideways_ != 0) {
        step = sideways_;
    }
    if (step != 0) { // let the used arrow light up briefly
        flashIndex_ = index;
        flashSide_ = step;
        flashUntil_ = time_ + 0.15f;
    }
    report(index, hot, step != 0);
    return step;
}

bool Ui::checkbox(std::string_view label, bool checked, float x, float y, float w, float h, std::string_view note) {
    const int index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float s = scale_, textY = y + (h - Overlay::lineHeight(s)) * 0.5f;

    overlay_->rect(x, y, w, h, theme_.field);
    if (hot) overlay_->rect(x, y, w, h, theme_.rowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? theme_.fieldBorderFocus : theme_.fieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? theme_.text : theme_.textDim, s);

    // Box on the right, square; checked with a filled core in accent color. Lighter border under the mouse, filled when
    // pressed and shortly after toggling (like the arrows of the choice rows)
    const float box = std::min(h - 12 * s, 18 * s), boxX = x + w - 10 * s - box, boxY = y + (h - box) * 0.5f;
    const bool pressed = hovered(x, y, w, h) && input_->isMouseDown();
    const bool lit = flashIndex_ == index && time_ < flashUntil_;
    overlay_->rect(boxX, boxY, box, box, pressed || lit ? theme_.buttonHot : theme_.field);
    overlay_->outline(boxX, boxY, box, box, std::max(1.0f, 1.5f * s), hot ? theme_.fieldBorderFocus : theme_.arrowBox);
    if (checked) {
        const float inset = std::max(2.0f, 4 * s);
        overlay_->rect(boxX + inset, boxY + inset, box - 2 * inset, box - 2 * inset, theme_.accent);
    }
    if (!note.empty()) { // left out if it would run into the label (narrow row, long texts)
        const float noteW = Overlay::textWidth(note, s), noteX = boxX - 10 * s - noteW;
        if (noteX >= x + 12 * s + Overlay::textWidth(label, s) + 8 * s) overlay_->text(noteX, textY, note, theme_.textDim, s);
    }
    record(label, checked ? "on" : "off", x, y, w, h);

    const bool toggled = clicked || (focus_ == index && enter_) || (focused && sideways_ != 0);
    if (toggled) {
        flashIndex_ = index;
        flashUntil_ = time_ + 0.15f;
    }
    report(index, hot, toggled);
    return toggled;
}

bool Ui::slider(std::string_view label, float& value, float min, float max, std::string_view valueText, float x,
                float y, float w, float h, float step) {
    const int index = count_++;
    record(label, valueText, x, y, w, h);
    const float s = scale_, textY = y + 3 * s;
    // Name and value at the top, below them the track across the whole width (also fits into narrow panels)
    const float trackX = x + 12 * s, trackW = w - 24 * s, trackY = y + h - 10 * s;
    if (takeFocusAndClick(index, x, y, w, h)) dragging_ = index;
    if (!input_->isMouseDown() && dragging_ == index) dragging_ = -1;
    bool changed = false;
    if (dragging_ == index) {
        const float t = std::clamp((input_->mouseX() - trackX) / trackW, 0.0f, 1.0f);
        float next = min + t * (max - min);
        if (step > 0) next = std::clamp(min + std::round((next - min) / step) * step, min, max);
        changed = next != value;
        value = next;
    }
    const bool focused = keyboardFocus(index);
    if (focused && step > 0 && sideways_ != 0) { // arrow keys: one step further
        const float next = std::clamp(value + step * (float)sideways_, min, max);
        changed = next != value;
        value = next;
    }
    const bool hot = focused || dragging_ == index || hovered(x, y, w, h);

    overlay_->rect(x, y, w, h, theme_.field);
    if (hot) overlay_->rect(x, y, w, h, theme_.rowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? theme_.fieldBorderFocus : theme_.fieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? theme_.text : theme_.textDim, s);
    const float t = std::clamp((value - min) / (max - min), 0.0f, 1.0f);
    const float lineH = std::max(2.0f, 3 * s);
    overlay_->rect(trackX, trackY - lineH * 0.5f, trackW, lineH, theme_.fieldBorder);
    overlay_->rect(trackX, trackY - lineH * 0.5f, trackW * t, lineH, theme_.accent);
    const float knob = 7 * s;
    overlay_->rect(trackX + trackW * t - knob * 0.5f, trackY - knob, knob, 2 * knob, hot ? theme_.accent : theme_.text);
    const float valueW = Overlay::textWidth(valueText, s, FontStyle::Bold);
    overlay_->text(x + w - 12 * s - valueW, textY, valueText, theme_.text, s, true, FontStyle::Bold);
    report(index, hot, false);
    return changed;
}

bool Ui::card(float x, float y, float w, float h, bool selected) {
    const int index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float t = std::max(1.0f, scale_);

    overlay_->rect(x, y, w, h, selected ? theme_.cardSelected : theme_.card);
    if (hot && !selected) overlay_->rect(x, y, w, h, theme_.rowHot);
    const uint32_t border = selected ? theme_.accent : focused ? theme_.fieldBorderFocus : theme_.fieldBorder;
    overlay_->outline(x, y, w, h, selected ? 2 * t : t, border);
    return report(index, hot, clicked || (focus_ == index && enter_)); // Enter even without visible focus
}

bool Ui::textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h,
                   float labelWidth) {
    const int index = count_++;
    takeFocusAndClick(index, x, y, w, h);
    const bool focused = focus_ == index;
    record(label, value, x, y, w, h);

    if (focused) {
        typingNow_ = true;
        window_->requestTextInput();
        const Input& in = *input_;
        bool ctrl = in.isKeyHeld(VK_CONTROL);
        if (in.wasKeyPressed(VK_BACK)) {
            if (ctrl) value.clear();
            else popLastCodepoint(value);
        }
        std::string typed = in.typedText();
        if (ctrl && in.wasKeyPressed('V')) typed = window_->clipboardText();
        if (!ctrl) {
            for (size_t pos = 0; pos < typed.size();) {
                size_t start = pos;
                char32_t cp = nextCodepoint(typed, pos);
                if (cp < 0x20 || cp == 0x7F) continue;
                if (value.size() + (pos - start) > maxBytes) break;
                value.append(typed, start, pos - start);
            }
        } else {
            for (char c : typed)
                if ((unsigned char)c >= 0x20 && value.size() < maxBytes) value += c; // paste (mostly ASCII)
        }
    }

    // Label on the left, field on the right
    const float s = scale_;
    const float labelW = labelWidth > 0 ? labelWidth : Overlay::textWidth(label, s) + 12 * s;
    const float textY = y + (h - Overlay::lineHeight(s)) * 0.5f;
    overlay_->text(x, textY, label, theme_.textDim, s);
    const float fx = x + labelW, fw = w - labelW;
    overlay_->rect(fx, y, fw, h, theme_.field);
    overlay_->outline(fx, y, fw, h, std::max(1.0f, s), focused ? theme_.fieldBorderFocus : theme_.fieldBorder);

    // Clip the text right-aligned if it is too long
    std::string_view shown = value;
    const float maxTextW = fw - 16 * s;
    while (!shown.empty() && Overlay::textWidth(shown, s) > maxTextW) {
        size_t pos = 0;
        nextCodepoint(shown, pos);
        shown.remove_prefix(pos);
    }
    float tw = overlay_->text(fx + 6 * s, textY, shown, theme_.text, s);
    if (focused && std::fmod(time_, 1.0f) < 0.55f)
        overlay_->rect(fx + 6 * s + tw + 1, textY + s, std::max(1.0f, s * 2), Overlay::lineHeight(s) - 2 * s, theme_.text);

    return focused && enter_;
}
