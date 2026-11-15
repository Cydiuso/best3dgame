#include "ui/Ui.h"

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>

#include "platform/Input.h"
#include "platform/Window.h"
#include "renderer/overlay/Overlay.h"

namespace {
using UiColor::kButton;
using UiColor::kButtonHot;
constexpr uint32_t kField = 0x0B0907F0;
constexpr uint32_t kFieldBorder = 0x5A4A38FF;
constexpr uint32_t kFieldBorderFocus = 0xD9A85AFF;
constexpr uint32_t kRowHot = 0xFFE6B414;      // Hervorhebung von Menüeinträgen und Zeilen (warmes Licht)
constexpr uint32_t kCard = 0x1C1712E0;
constexpr uint32_t kCardSelected = 0x3A2A18F0; // warm getönt, passend zur Akzentfarbe
} // namespace

void Ui::begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time) {
    overlay_ = &overlay;
    input_ = &input;
    window_ = &window;
    scale_ = scale;
    time_ = time;
    count_ = 0;
    // Hervorhebung ist auf ein anderes Element gewandert (Maus oder Tastatur): einmal leise ticken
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
    if (count_ == 0) return;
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

bool Ui::button(std::string_view label, float x, float y, float w, float h) {
    const int index = count_++;
    record(label, "", x, y, w, h);
    bool clicked = takeFocusAndClick(index, x, y, w, h);
    bool focused = keyboardFocus(index);
    bool hot = focused || hovered(x, y, w, h);

    overlay_->rect(x, y, w, h, hot ? kButtonHot : kButton);
    if (focused) overlay_->outline(x, y, w, h, std::max(1.0f, scale_), kFieldBorderFocus);
    overlay_->textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(scale_)) * 0.5f, label, UiColor::kText, scale_,
                           true, FontStyle::Bold);
    return report(index, hot, clicked || (focus_ == index && enter_)); // Enter auch ohne sichtbaren Fokus
}

bool Ui::menuItem(std::string_view label, float x, float y, float w, float h, bool selected) {
    const int index = count_++;
    record(label, selected ? "gewählt" : "", x, y, w, h);
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float s = scale_;

    // Hervorhebung: Balken links in Akzentfarbe, Text rückt ein Stück ein
    if (hot) overlay_->rect(x, y, w, h, kRowHot); // flach, keine Verläufe im Menü
    if (hot || selected) overlay_->rect(x, y + h * 0.2f, std::max(2.0f, 3 * s), h * 0.6f, UiColor::kAccent);
    const float textScale = 1.5f * s;
    const float indent = (hot || selected ? 18 : 12) * s;
    const uint32_t color = selected ? UiColor::kAccent : hot ? UiColor::kText : UiColor::kTextDim;
    overlay_->text(x + indent, y + (h - Overlay::lineHeight(textScale)) * 0.5f, label, color, textScale, true,
                   FontStyle::Bold);
    return report(index, hot, clicked || (focus_ == index && enter_)); // Enter auch ohne sichtbaren Fokus
}

bool Ui::tab(std::string_view label, float x, float y, float w, float h, bool selected) {
    const int index = count_++;
    record(label, selected ? "gewählt" : "", x, y, w, h);
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float s = scale_;
    if (hot) overlay_->rect(x, y, w, h, kRowHot); // flach, keine Verläufe im Menü
    const float line = std::max(2.0f, 2 * s);
    overlay_->rect(x, y + h - line, w, line, selected ? UiColor::kAccent : kFieldBorder);
    const uint32_t color = selected ? UiColor::kAccent : hot ? UiColor::kText : UiColor::kTextDim;
    overlay_->textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(s)) * 0.5f, label, color, s, true,
                           FontStyle::Bold);
    return report(index, hot, clicked || (focus_ == index && enter_));
}

int Ui::choice(std::string_view label, std::string_view value, float x, float y, float w, float h) {
    const int index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float s = scale_, textY = y + (h - Overlay::lineHeight(s)) * 0.5f;

    overlay_->rect(x, y, w, h, kField);
    if (hot) overlay_->rect(x, y, w, h, kRowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? kFieldBorderFocus : kFieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? UiColor::kText : UiColor::kTextDim, s);
    // Wert rechts mit Pfeilen: "<" schaltet zurück, alles andere vor
    const float arrowW = Overlay::textWidth(">", s, FontStyle::Bold);
    const float valueRight = x + w - 10 * s - arrowW - 10 * s;
    const float valueW = Overlay::textWidth(value, s, FontStyle::Bold);
    const float leftArrowX = valueRight - valueW - 10 * s - arrowW;
    overlay_->text(valueRight - valueW, textY, value, UiColor::kText, s, true, FontStyle::Bold);
    const uint32_t arrow = hot ? UiColor::kAccent : UiColor::kTextDim;
    overlay_->text(leftArrowX, textY, "<", arrow, s, true, FontStyle::Bold);
    record(label, value, x, y, w, h, leftArrowX + arrowW * 0.5f);
    overlay_->text(x + w - 10 * s - arrowW, textY, ">", arrow, s, true, FontStyle::Bold);

    int step = 0;
    if (clicked) {
        // Zurück: vom Bereich links neben "<" (etwas großzügiger als das Zeichen) bis zum Wert
        const float mx = input_->mouseX();
        step = mx >= leftArrowX - 14 * s && mx < valueRight - valueW ? -1 : 1;
    } else if (focus_ == index && enter_) { // Enter auch ohne sichtbaren Fokus
        step = 1;
    } else if (focused && sideways_ != 0) {
        step = sideways_;
    }
    report(index, hot, step != 0);
    return step;
}

bool Ui::slider(std::string_view label, float& value, float min, float max, std::string_view valueText, float x,
                float y, float w, float h) {
    const int index = count_++;
    record(label, valueText, x, y, w, h);
    const float s = scale_, textY = y + 3 * s;
    // Oben Name und Wert, darunter die Schiene über die ganze Breite (passt auch in schmale Leisten)
    const float trackX = x + 12 * s, trackW = w - 24 * s, trackY = y + h - 10 * s;
    if (takeFocusAndClick(index, x, y, w, h)) dragging_ = index;
    if (!input_->isMouseDown() && dragging_ == index) dragging_ = -1;
    bool changed = false;
    if (dragging_ == index) {
        const float t = std::clamp((input_->mouseX() - trackX) / trackW, 0.0f, 1.0f);
        const float next = min + t * (max - min);
        changed = next != value;
        value = next;
    }
    const bool focused = keyboardFocus(index);
    const bool hot = focused || dragging_ == index || hovered(x, y, w, h);

    overlay_->rect(x, y, w, h, kField);
    if (hot) overlay_->rect(x, y, w, h, kRowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? kFieldBorderFocus : kFieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? UiColor::kText : UiColor::kTextDim, s);
    const float t = std::clamp((value - min) / (max - min), 0.0f, 1.0f);
    const float lineH = std::max(2.0f, 3 * s);
    overlay_->rect(trackX, trackY - lineH * 0.5f, trackW, lineH, kFieldBorder);
    overlay_->rect(trackX, trackY - lineH * 0.5f, trackW * t, lineH, UiColor::kAccent);
    const float knob = 7 * s;
    overlay_->rect(trackX + trackW * t - knob * 0.5f, trackY - knob, knob, 2 * knob, hot ? UiColor::kAccent : UiColor::kText);
    const float valueW = Overlay::textWidth(valueText, s, FontStyle::Bold);
    overlay_->text(x + w - 12 * s - valueW, textY, valueText, UiColor::kText, s, true, FontStyle::Bold);
    report(index, hot, false);
    return changed;
}

bool Ui::card(float x, float y, float w, float h, bool selected) {
    const int index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const float t = std::max(1.0f, scale_);

    overlay_->rect(x, y, w, h, selected ? kCardSelected : kCard);
    if (hot && !selected) overlay_->rect(x, y, w, h, kRowHot);
    const uint32_t border = selected ? UiColor::kAccent : focused ? kFieldBorderFocus : kFieldBorder;
    overlay_->outline(x, y, w, h, selected ? 2 * t : t, border);
    return report(index, hot, clicked || (focus_ == index && enter_)); // Enter auch ohne sichtbaren Fokus
}

bool Ui::textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h,
                   float labelWidth) {
    const int index = count_++;
    takeFocusAndClick(index, x, y, w, h);
    const bool focused = focus_ == index;
    record(label, value, x, y, w, h);

    if (focused) {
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
                if ((unsigned char)c >= 0x20 && value.size() < maxBytes) value += c; // Einfügen (meist ASCII)
        }
    }

    // Beschriftung links, Feld rechts
    const float s = scale_;
    const float labelW = labelWidth > 0 ? labelWidth : Overlay::textWidth(label, s) + 12 * s;
    const float textY = y + (h - Overlay::lineHeight(s)) * 0.5f;
    overlay_->text(x, textY, label, UiColor::kTextDim, s);
    const float fx = x + labelW, fw = w - labelW;
    overlay_->rect(fx, y, fw, h, kField);
    overlay_->outline(fx, y, fw, h, std::max(1.0f, s), focused ? kFieldBorderFocus : kFieldBorder);

    // Text rechtsbündig abschneiden, wenn er zu lang ist
    std::string_view shown = value;
    const float maxTextW = fw - 16 * s;
    while (!shown.empty() && Overlay::textWidth(shown, s) > maxTextW) {
        size_t pos = 0;
        nextCodepoint(shown, pos);
        shown.remove_prefix(pos);
    }
    float tw = overlay_->text(fx + 6 * s, textY, shown, UiColor::kText, s);
    if (focused && std::fmod(time_, 1.0f) < 0.55f)
        overlay_->rect(fx + 6 * s + tw + 1, textY + s, std::max(1.0f, s * 2), Overlay::lineHeight(s) - 2 * s, UiColor::kText);

    return focused && enter_;
}
