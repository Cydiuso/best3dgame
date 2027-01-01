#include "ui/Ui.h"

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>
#include <utility>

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

int widgetBeside(std::span<const WidgetPlace> places, int from, int dx, int dy) {
    const auto at = std::ranges::find(places, from, &WidgetPlace::index);
    if (at == places.end()) return -1;
    int best = -1;
    float bestWay = 0;
    bool bestInRow = false;
    for (const WidgetPlace& p : places) {
        // Along the arrow: from the edge here to the edge there; they may overlap by a quarter of the smaller one
        const float ahead = dx > 0   ? p.x - (at->x + at->w)
                            : dx < 0 ? at->x - (p.x + p.w)
                            : dy > 0 ? p.y - (at->y + at->h)
                                     : at->y - (p.y + p.h);
        if (p.index == from || ahead < -0.25f * (dx != 0 ? std::min(at->w, p.w) : std::min(at->h, p.h))) continue;
        // Across it: the gap between the two (0 = side by side), and a little for how far the middles are apart
        const float gap = dx != 0 ? std::max({p.y - (at->y + at->h), at->y - (p.y + p.h), 0.0f})
                                  : std::max({p.x - (at->x + at->w), at->x - (p.x + p.w), 0.0f});
        const float aside = dx != 0 ? std::abs(p.y + p.h * 0.5f - at->y - at->h * 0.5f)
                                    : std::abs(p.x + p.w * 0.5f - at->x - at->w * 0.5f);
        const float way = std::max(ahead, 0.0f) + 3 * gap + 0.1f * aside;
        // To the side the row goes first, however wide its gap: only without a button there on to another row
        const bool inRow = dx != 0 && aside < 0.5f * std::max(at->h, p.h);
        if (best < 0 || inRow > bestInRow || (inRow == bestInRow && way < bestWay)) best = p.index, bestWay = way, bestInRow = inRow;
    }
    return best;
}

void Ui::begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time) {
    overlay_ = &overlay;
    input_ = &input;
    window_ = &window;
    scale_ = scale;
    time_ = time;
    count_ = first_ = 0;
    noClip();
    // The highlight moved to another element (mouse or keyboard): tick quietly once
    if (hot_ >= 0 && hot_ != lastHot_) ++hovers_;
    lastHot_ = hot_;
    hot_ = -1;
    pointsAtControl_ = false;

    bool shift = input.isKeyHeld(VK_SHIFT);
    move_ = 0;
    tab_ = input.wasKeyPressed(VK_TAB);
    sidewaysUsed_ = byPlace_ = false;
    places_.clear();
    if (input.wasKeyPressed(VK_DOWN) || (input.wasKeyPressed(VK_TAB) && !shift)) move_ = 1;
    if (input.wasKeyPressed(VK_UP) || (input.wasKeyPressed(VK_TAB) && shift)) move_ = -1;
    enter_ = input.wasKeyPressed(VK_RETURN);
    sideways_ = input.wasKeyPressed(VK_LEFT) ? -1 : input.wasKeyPressed(VK_RIGHT) ? 1 : 0;

    held_ = false;
    for (const int key : {VK_DOWN, VK_UP, VK_LEFT, VK_RIGHT, VK_TAB}) held_ = held_ || input.wasKeyRepeated(key);
    if (inert_) move_ = 0, enter_ = false, sideways_ = 0;
    if (move_ != 0) keyboardMode_ = true;
    const bool mouseMoved = !input.mouseResting() && (input.mouseX() != lastMouseX_ || input.mouseY() != lastMouseY_);
    if ((mouseMoved && lastMouseX_ >= 0) || input.wasMouseClicked()) keyboardMode_ = false;
    lastMouseX_ = input.mouseX();
    lastMouseY_ = input.mouseY();
}

void Ui::end() {
    typing_ = typingNow_;
    typingNow_ = false;
    if (count_ == 0) return;
    if (byPlace_ && !tab_ && !inert_) {
        if (sideways_ != 0 && !sidewaysUsed_) {
            keyboardMode_ = true;
            if (const int to = widgetBeside(places_, focus_, sideways_, 0); to >= 0) focus_ = to;
        } else if (move_ != 0) {
            // (nothing further that way: on in the order, from the last one to the first)
            if (const int to = widgetBeside(places_, focus_, 0, move_); to >= 0) focus_ = to, move_ = 0;
            else if (held_) move_ = 0;
        }
    }
    if (focus_ < 0 && move_ == 0) return; // nothing selected (editor: click into the scene) stays that way
    const int widgets = count_ - first_;
    if (widgets <= 0) return;
    if (focus_ < first_ && move_ == 0) { // (it lies below a window)
        focus_ = -1;
        return;
    }
    if (focus_ < first_) focus_ = move_ > 0 ? first_ - 1 : first_;
    if (held_ && (focus_ + move_ < first_ || focus_ + move_ >= count_)) move_ = 0; // (the end of a long list, not round to its beginning)
    focus_ = first_ + ((focus_ - first_ + move_) % widgets + widgets) % widgets;
}

bool Ui::report(int index, bool hot, bool triggered) {
    if (hot) hot_ = index;
    if (triggered) ++clicks_;
    return triggered;
}

bool Ui::hovered(float x, float y, float w, float h) const {
    if (inert_ || input_->mouseResting()) return false; // (a pointer that is not shown points at nothing)
    float mx = input_->mouseX(), my = input_->mouseY();
    return mx >= x && mx < x + w && my >= y && my < y + h && inClip(mx, my);
}

bool Ui::takeFocusAndClick(int index, float x, float y, float w, float h) {
    places_.push_back({x, y, w, h, index});
    if (!clickable_ || !hovered(x, y, w, h)) return false;
    pointsAtControl_ = true;
    if (!input_->wasMouseClicked()) return false;
    focus_ = index;
    move_ = 0;
    return true;
}

bool Ui::button(std::string_view label, float x, float y, float w, float h, bool primary, float radius) {
    const int index = count_++;
    record(label, "", x, y, w, h);
    bool clicked = takeFocusAndClick(index, x, y, w, h);
    bool focused = keyboardFocus(index);
    bool hot = focused || hovered(x, y, w, h);

    if (radius == 0) radius = theme_.radius * scale_;
    const auto fill = [&](uint32_t color) {
        if (radius > 0) overlay_->roundedRect(x, y, w, h, radius, color);
        else overlay_->rect(x, y, w, h, color);
    };
    fill(primary ? theme_.accent : hot ? theme_.buttonHot : theme_.button);
    if (primary && hot) fill(0xFFFFFF30);
    if (focused) {
        const float edge = std::max(1.0f, scale_);
        if (radius > 0)
            overlay_->roundedRect(x, y, w, h, radius, primary ? theme_.onAccent : theme_.fieldBorderFocus, edge);
        else overlay_->outline(x, y, w, h, edge, theme_.fieldBorderFocus);
    }
    // A label wider than the button: a little smaller (down to 3/4), then cut with "..." - never over its edges (a
    // longer word of another language, a name of a key)
    const float room = w - 8 * scale_;
    const float wanted = scale_ * labelSize_;
    float size = wanted;
    if (const float width = Overlay::textWidth(label, size, FontStyle::Bold); width > room && width > 0)
        size = std::max(wanted * 0.75f, size * room / width);
    const std::string shown = Overlay::textWidth(label, size, FontStyle::Bold) > room
                                  ? Overlay::fitted(label, room, size, FontStyle::Bold) : std::string(label);
    overlay_->textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(size)) * 0.5f, shown,
                           primary ? theme_.onAccent : theme_.text, size, !primary, FontStyle::Bold);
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

bool Ui::tab(std::string_view label, float x, float y, float w, float h, bool selected, bool byKeys) {
    constexpr int kUnnumbered = 1 << 20; // (no place among the widgets: only its highlight has a number)
    const int index = byKeys ? count_++ : kUnnumbered + (int)x;
    record(label, selected ? "selected" : "", x, y, w, h);
    const bool over = hovered(x, y, w, h);
    if (!byKeys && over && clickable_) pointsAtControl_ = true;
    const bool clicked = byKeys ? takeFocusAndClick(index, x, y, w, h) : clickable_ && over && input_->wasMouseClicked();
    const bool focused = byKeys && keyboardFocus(index);
    const bool hot = focused || over;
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

void Ui::fieldRow(float x, float y, float w, float h, bool hot, bool focused) {
    const float radius = theme_.radius * scale_;
    const uint32_t border = focused ? theme_.fieldBorderFocus : theme_.fieldBorder;
    if (radius > 0) {
        overlay_->roundedRect(x, y, w, h, radius, theme_.field);
        if (hot) overlay_->roundedRect(x, y, w, h, radius, theme_.rowHot);
        overlay_->roundedRect(x, y, w, h, radius, border, std::max(1.f, scale_));
    } else {
        overlay_->rect(x, y, w, h, theme_.field);
        if (hot) overlay_->rect(x, y, w, h, theme_.rowHot);
        overlay_->outline(x, y, w, h, std::max(1.f, scale_), border);
    }
}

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

    fieldRow(x, y, w, h, hot, focused);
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
    auto inside = [&](float bx) { return mx >= bx - pad && mx < bx + boxW + pad && my >= y && my < y + h && inClip(mx, my); };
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
            // (closer together where the row is narrow: never under the arrows)
            const float gap = std::min(7 * s, (areaW - 8 * s) / (float)(count - 1)), dot = std::max(2.0f, 3 * s);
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
        sidewaysUsed_ = true;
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

    fieldRow(x, y, w, h, hot, focused);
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

    const bool pushed = focused && sideways_ != 0 && !byPlace_ && !held_;
    if (pushed) sidewaysUsed_ = true;
    const bool toggled = clicked || (focus_ == index && enter_) || pushed;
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
        sidewaysUsed_ = true;
        const float next = std::clamp(value + step * (float)sideways_, min, max);
        changed = next != value;
        value = next;
    }
    const bool hot = focused || dragging_ == index || hovered(x, y, w, h);

    fieldRow(x, y, w, h, hot, focused);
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

// Text field: label on the left, the field on the right; the editing itself is TextEdit (caret, selection, clipboard)
bool Ui::editArea(std::string_view label, float x, float y, float w, float h, bool& focused) {
    const int  index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    record(label, "", x, y, w, h);
    focused = focus_ == index && !inert_;
    if (focused) {
        typingNow_ = sidewaysUsed_ = true;
        tab_ = enter_ = false;
        move_ = 0; // (end() leaves the focus here)
        window_->requestTextInput();
    }
    return clicked;
}

bool Ui::textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h,
                   float labelWidth) {
    const int index = count_++;
    const bool clickedHere = takeFocusAndClick(index, x, y, w, h);
    const bool focused = focus_ == index, replace = std::exchange(replaceNext_, false);
    fieldFocused_ = focused;
    const float s = scale_;
    const float labelW = labelWidth > 0 ? labelWidth : Overlay::textWidth(label, s) + 12 * s;
    const float textY = y + (h - Overlay::lineHeight(s)) * 0.5f;
    const float fx = x + labelW, fw = w - labelW, textX = fx + 6 * s, room = std::max(fw - 14 * s, 1.0f);
    if (focused) {
        typingNow_ = true;
        sidewaysUsed_ = !input_->padActive(); // (left and right move its caret; a gamepad types nothing and goes on)
        window_->requestTextInput();
        const bool fresh = textOwner_ != index; // the keyboard is new in this field
        if (fresh) {
            textOwner_ = index;
            text_.start(value, room, s, selectAllNext_ || replace);
        }
        selectAllNext_ = false;
        text_.edit(value, maxBytes, *input_, *window_, textX, s, clickedHere && !(fresh && replace), time_);
    } else if (textOwner_ == index) {
        textOwner_ = -1; // the keyboard has left this field
    }
    record(label, value, x, y, w, h);

    overlay_->text(x, textY, label, theme_.textDim, s);
    overlay_->rect(fx, y, fw, h, theme_.field);
    overlay_->outline(fx, y, fw, h, std::max(1.0f, s), focused ? theme_.fieldBorderFocus : theme_.fieldBorder);
    if (focused && textOwner_ == index)
        text_.draw(*overlay_, value, textX, textY, room, s, true, time_, theme_.text, (theme_.accent & 0xFFFFFF00u) | 0x70);
    else
        TextEdit().draw(*overlay_, value, textX, textY, room, s, false, time_, theme_.text, 0);
    return focused && enter_;
}
