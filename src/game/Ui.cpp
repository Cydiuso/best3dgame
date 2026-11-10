#include "game/Ui.h"

#include "platform/Keys.h"

#include <algorithm>
#include <cmath>

#include "platform/Input.h"
#include "platform/Window.h"
#include "renderer/Overlay.h"

namespace {
constexpr uint32_t kButton = 0x262E3DF0;
constexpr uint32_t kButtonHot = 0x3A6DB5F8;
constexpr uint32_t kField = 0x080B11F0;
constexpr uint32_t kFieldBorder = 0x46536AFF;
constexpr uint32_t kFieldBorderFocus = 0x78B0FFFF;
} // namespace

void Ui::begin(Overlay& overlay, const Input& input, const Window& window, float scale, float time) {
    overlay_ = &overlay;
    input_ = &input;
    window_ = &window;
    scale_ = scale;
    time_ = time;
    count_ = 0;

    bool shift = input.isKeyHeld(VK_SHIFT);
    move_ = 0;
    if (input.wasKeyPressed(VK_DOWN) || (input.wasKeyPressed(VK_TAB) && !shift)) move_ = 1;
    if (input.wasKeyPressed(VK_UP) || (input.wasKeyPressed(VK_TAB) && shift)) move_ = -1;
    enter_ = input.wasKeyPressed(VK_RETURN);
}

void Ui::end() {
    if (count_ == 0) return;
    focus_ = ((focus_ + move_) % count_ + count_) % count_;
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
    bool clicked = takeFocusAndClick(index, x, y, w, h);
    bool focused = focus_ == index;
    bool hot = focused || hovered(x, y, w, h);

    overlay_->rect(x, y, w, h, hot ? kButtonHot : kButton);
    if (focused) overlay_->outline(x, y, w, h, std::max(1.0f, scale_), kFieldBorderFocus);
    overlay_->textCentered(x + w * 0.5f, y + (h - Overlay::lineHeight(scale_)) * 0.5f, label, UiColor::kText, scale_);
    return clicked || (focused && enter_);
}

bool Ui::textField(std::string_view label, std::string& value, size_t maxBytes, float x, float y, float w, float h) {
    const int index = count_++;
    takeFocusAndClick(index, x, y, w, h);
    const bool focused = focus_ == index;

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
    const float labelW = Overlay::textWidth(label, s) + 12 * s;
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
