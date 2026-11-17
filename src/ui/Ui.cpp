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
constexpr uint32_t kStepDot = 0x8C7A62FF;     // Stufen-Punkte, die nicht gewählt sind (auch auf hervorgehobener Zeile sichtbar)
constexpr uint32_t kArrowBox = 0x7A6650FF;    // Rand der Pfeil-Knöpfe
constexpr uint32_t kCard = 0x1C1712E0;
constexpr uint32_t kCardSelected = 0x3A2A18F0; // warm getönt, passend zur Akzentfarbe
} // namespace

namespace {
// Wert auf maxWidth Pixel kürzen (fett), dann mit "..." enden lassen
std::string fitValue(std::string_view value, float maxWidth, float s) {
    std::string text(value);
    if (Overlay::textWidth(text, s, FontStyle::Bold) <= maxWidth) return text;
    while (!text.empty() && Overlay::textWidth(text + "...", s, FontStyle::Bold) > maxWidth) {
        // letztes UTF-8-Zeichen entfernen (Folgebytes 10xxxxxx mitnehmen)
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
    typing_ = typingNow_;
    typingNow_ = false;
    if (count_ == 0) return;
    if (focus_ < 0 && move_ == 0) return; // nichts gewählt (Editor: Klick in die Szene) bleibt so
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

float Ui::choiceArrowWidth() const { return Overlay::textWidth(">", scale_, FontStyle::Bold) + 18 * scale_; }

int Ui::choice(std::string_view label, std::string_view value, float x, float y, float w, float h, int position,
               int count, float valueWidth) {
    const int index = count_++;
    const bool clicked = takeFocusAndClick(index, x, y, w, h);
    const bool focused = keyboardFocus(index);
    const bool hot = focused || hovered(x, y, w, h);
    const bool steps = count > 1 && position >= 0;
    // Mit Stufenanzeige steht der Text etwas höher, darunter die Punkte
    const float s = scale_, textY = y + (h - Overlay::lineHeight(s)) * 0.5f - (steps ? 3 * s : 0);

    overlay_->rect(x, y, w, h, kField);
    if (hot) overlay_->rect(x, y, w, h, kRowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? kFieldBorderFocus : kFieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? UiColor::kText : UiColor::kTextDim, s);

    // Rechts der Wert zwischen zwei Pfeil-Knöpfen "<" (zurück) und ">" (vor). Die Knöpfe sind eigene Flächen: unter
    // der Maus heller, gedrückt gefüllt, nach dem Schalten (auch per Taste) blitzt der benutzte kurz auf – so sieht man,
    // wohin man klickt. Ein Klick auf den Rest der Zeile schaltet weiter wie ">".
    // Die Knöpfe stehen an festen Stellen (feste Breite für den Wert, nur von der Zeilenbreite abhängig): untereinander
    // liegende Zeilen bilden ein Raster, und die Pfeile springen nicht, wenn der Wert länger oder kürzer wird
    const float arrowW = Overlay::textWidth(">", s, FontStyle::Bold);
    const float pad = 4 * s, boxW = arrowW + 18 * s, boxH = h - 2 * pad;
    const float rightBoxX = x + w - pad - boxW;
    // Platz für den Wert zwischen den Knöpfen; nur wenn die Beschriftung sonst hineinragt (schmale Leisten) schmaler
    const float labelRoom = w - 12 * s - Overlay::textWidth(label, s) - 10 * s - 2 * boxW - pad;
    const float areaW = valueWidth > 0 ? valueWidth
                                       : std::max(std::min(std::clamp(w * 0.4f - 18 * s, 80 * s, 190 * s), labelRoom), 50 * s);
    const float leftBoxX = rightBoxX - areaW - boxW;
    const std::string shown = fitValue(value, areaW - 8 * s, s);    // zu lang: gekürzt
    const float valueW = Overlay::textWidth(shown, s, FontStyle::Bold);
    const float valueRight = leftBoxX + boxW + (areaW + valueW) * 0.5f; // mittig zwischen den Knöpfen
    const float boxY = y + pad;
    const float mx = input_->mouseX(), my = input_->mouseY();
    auto inside = [&](float bx) { return mx >= bx && mx < bx + boxW && my >= boxY && my < boxY + boxH; };
    const bool overLeft = hovered(x, y, w, h) && inside(leftBoxX);
    const bool overRight = hovered(x, y, w, h) && inside(rightBoxX);
    const bool flashing = flashIndex_ == index && time_ < flashUntil_;
    auto arrowButton = [&](float bx, const char* glyph, bool over, int side) {
        const bool lit = flashing && flashSide_ == side;
        const bool pressed = over && input_->isMouseDown();
        uint32_t fill = 0, ink = hot ? UiColor::kText : UiColor::kTextDim;
        if (pressed || lit) {
            fill = UiColor::kAccent;
            ink = 0x16110CFF; // dunkel auf Akzent
        } else if (over) {
            fill = kButtonHot;
            ink = UiColor::kAccent;
        }
        if (fill) overlay_->rect(bx, boxY, boxW, boxH, fill);
        overlay_->outline(bx, boxY, boxW, boxH, std::max(1.0f, s), over || lit ? kFieldBorderFocus : kArrowBox);
        overlay_->text(bx + (boxW - arrowW) * 0.5f, textY, glyph, ink, s, true, FontStyle::Bold);
    };
    arrowButton(leftBoxX, "<", overLeft, -1);
    arrowButton(rightBoxX, ">", overRight, 1);
    overlay_->text(valueRight - valueW, textY, shown, UiColor::kText, s, true, FontStyle::Bold);
    record(label, value, x, y, w, h, leftBoxX + boxW * 0.5f);

    if (steps) {
        // Unter dem Wert: ein Punkt je Stufe (die aktuelle hell und größer) – so sieht man sofort, ob es noch
        // höher oder tiefer geht. Bei mehr als 12 Stufen ein schmaler Balken mit Marke statt der Punkte.
        const float centerX = valueRight - valueW * 0.5f, dotY = y + h - 8 * s;
        const int at = std::min(position, count - 1);
        if (count <= 12) {
            const float gap = 7 * s, dot = std::max(2.0f, 3 * s);
            const float startX = centerX - gap * (float)(count - 1) * 0.5f;
            for (int i = 0; i < count; ++i) {
                const float d = i == at ? dot * 1.6f : dot;
                overlay_->rect(startX + gap * (float)i - d * 0.5f, dotY - d * 0.5f, d, d,
                               i == at ? UiColor::kAccent : kStepDot);
            }
        } else {
            const float barW = std::max(valueW, 44 * s), lineH = std::max(1.0f, 2 * s);
            const float barX = centerX - barW * 0.5f, t = (float)at / (float)(count - 1);
            overlay_->rect(barX, dotY - lineH * 0.5f, barW, lineH, kStepDot);
            const float mark = std::max(2.0f, 4 * s);
            overlay_->rect(barX + barW * t - mark * 0.5f, dotY - mark * 0.5f, mark, mark, UiColor::kAccent);
        }
    }

    int step = 0;
    if (clicked) {
        // Zurück nur über dem "<"-Knopf (etwas großzügiger: bis an den Wert heran), sonst vor
        step = mx >= leftBoxX - 4 * s && mx < leftBoxX + boxW + 4 * s && my >= y && my < y + h ? -1 : 1;
    } else if (focus_ == index && enter_) { // Enter auch ohne sichtbaren Fokus
        step = 1;
    } else if (focused && sideways_ != 0) {
        step = sideways_;
    }
    if (step != 0) { // benutzten Pfeil kurz aufleuchten lassen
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

    overlay_->rect(x, y, w, h, kField);
    if (hot) overlay_->rect(x, y, w, h, kRowHot);
    overlay_->outline(x, y, w, h, std::max(1.0f, s), focused ? kFieldBorderFocus : kFieldBorder);
    overlay_->text(x + 12 * s, textY, label, hot ? UiColor::kText : UiColor::kTextDim, s);

    // Kästchen rechts, quadratisch; angehakt mit gefülltem Kern in Akzentfarbe. Unter der Maus heller Rand, gedrückt
    // und kurz nach dem Umschalten gefüllt (wie die Pfeile der Auswahlzeilen)
    const float box = std::min(h - 12 * s, 18 * s), boxX = x + w - 10 * s - box, boxY = y + (h - box) * 0.5f;
    const bool pressed = hovered(x, y, w, h) && input_->isMouseDown();
    const bool lit = flashIndex_ == index && time_ < flashUntil_;
    overlay_->rect(boxX, boxY, box, box, pressed || lit ? kButtonHot : kField);
    overlay_->outline(boxX, boxY, box, box, std::max(1.0f, 1.5f * s), hot ? kFieldBorderFocus : kArrowBox);
    if (checked) {
        const float inset = std::max(2.0f, 4 * s);
        overlay_->rect(boxX + inset, boxY + inset, box - 2 * inset, box - 2 * inset, UiColor::kAccent);
    }
    if (!note.empty()) {
        const float noteW = Overlay::textWidth(note, s);
        overlay_->text(boxX - 10 * s - noteW, textY, note, UiColor::kTextDim, s);
    }
    record(label, checked ? "an" : "aus", x, y, w, h);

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
    // Oben Name und Wert, darunter die Schiene über die ganze Breite (passt auch in schmale Leisten)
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
    if (focused && step > 0 && sideways_ != 0) { // Pfeiltasten: einen Schritt weiter
        const float next = std::clamp(value + step * (float)sideways_, min, max);
        changed = next != value;
        value = next;
    }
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
