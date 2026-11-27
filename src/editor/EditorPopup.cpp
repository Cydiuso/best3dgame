// Context menus and renaming in place – see Editor.h.
#include <algorithm>
#include <cmath>
#include <utility>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"
#include "platform/Keys.h"

namespace {
constexpr float kPopupItemH = 22, kPopupMinW = 150; // units
constexpr float kPopupTextX = 10;
constexpr float kSwatch = 16, kSwatchGap = 4;        // a color to pick: edge and distance to the next
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Context menu
// ---------------------------------------------------------------------------------------------------------------------
void Editor::openPopup(std::vector<PopupItem> items) {
    const Input& in = window_->input();
    popup_ = std::move(items);
    popupOpen_ = !popup_.empty();
    popupHot_ = popupHotSwatch_ = -1;
    // At the mouse, moved back into the window where it would stick out
    float w, h;
    popupLayout(w, h);
    popupX_ = std::clamp(in.mouseX(), 0.0f, std::max(0.0f, (float)window_->clientWidth() - w));
    popupY_ = std::clamp(in.mouseY(), 0.0f, std::max(0.0f, (float)window_->clientHeight() - h));
    ui_->focus(-1);
}

void Editor::popupLayout(float& w, float& h) const {
    const float S = s();
    w = kPopupMinW * S;
    h = 6 * S;
    for (const PopupItem& item : popup_) {
        h += (item.separator ? 7 : kPopupItemH) * S;
        if (item.separator) continue;
        if (!item.swatches.empty()) {
            w = std::max(w, (2 * kPopupTextX + (float)item.swatches.size() * (kSwatch + kSwatchGap) - kSwatchGap) * S);
            continue;
        }
        const float keyW = item.key.empty() ? 0 : Overlay::textWidth(item.key, S * 0.9f) + 20 * S;
        w = std::max(w, Overlay::textWidth(item.label, S, item.run ? FontStyle::Regular : FontStyle::Bold) +
                            2 * kPopupTextX * S + keyW);
    }
}

// First thing in the frame: the open menu reads the mouse and the keys, then hides them from everything below it
void Editor::updatePopup() {
    if (!popupOpen_) return;
    Input& in = window_->input();
    const float S = s(), mx = in.mouseX(), my = in.mouseY();
    float w, h;
    popupLayout(w, h);
    popupHot_ = popupHotSwatch_ = -1;
    float y = popupY_ + 3 * S;
    for (size_t i = 0; i < popup_.size(); ++i) {
        const PopupItem& item = popup_[i];
        const float ih = (item.separator ? 7 : kPopupItemH) * S;
        const bool  over = mx >= popupX_ && mx < popupX_ + w && my >= y && my < y + ih;
        if (over && !item.swatches.empty()) {
            const float at = (mx - popupX_ - kPopupTextX * S) / ((kSwatch + kSwatchGap) * S);
            if (at >= 0 && at < (float)item.swatches.size()) {
                popupHot_ = (int)i;
                popupHotSwatch_ = (int)at;
            }
        } else if (over && item.run && item.enabled) {
            popupHot_ = (int)i;
        }
        y += ih;
    }
    const bool clicked = in.wasMouseClicked() || in.wasRightClicked();
    const bool escape = in.wasKeyPressed(VK_ESCAPE);
    const bool inside = mx >= popupX_ && mx < popupX_ + w && my >= popupY_ && my < popupY_ + h;
    in.swallowFrame();
    if (escape || (clicked && !inside)) {
        popupOpen_ = false;
    } else if (clicked && popupHot_ >= 0) {
        // (a copy: what it runs may open the next menu, which replaces the list)
        const PopupItem item = popup_[(size_t)popupHot_];
        const int swatch = popupHotSwatch_;
        popupOpen_ = false;
        historyPending_ = true;
        if (!item.swatches.empty()) {
            if (item.pick) item.pick(swatch);
        } else {
            item.run();
        }
    }
}

// Last thing in the frame: above everything else
void Editor::drawPopup() {
    if (!popupOpen_) return;
    const float S = s(), line = std::max(1.0f, std::round(S)), x = popupX_;
    float w, h;
    popupLayout(w, h);
    overlay_->rect(x + 3 * S, popupY_ + 3 * S, w, h, 0x00000050); // a hint of a shadow
    overlay_->rect(x, popupY_, w, h, th().header);
    overlay_->outline(x, popupY_, w, h, line, th().ui.fieldBorder);
    float y = popupY_ + 3 * S;
    for (size_t i = 0; i < popup_.size(); ++i) {
        const PopupItem& item = popup_[i];
        if (item.separator) {
            overlay_->rect(x + 6 * S, y + 3 * S, w - 12 * S, line, th().ui.fieldBorder);
            y += 7 * S;
            continue;
        }
        const float ih = kPopupItemH * S, textY = y + (ih - Overlay::lineHeight(S)) * 0.5f;
        if (!item.swatches.empty()) {
            // Colors side by side; the one that applies has a frame, "none" is an empty box with a stroke through it
            for (size_t k = 0; k < item.swatches.size(); ++k) {
                const float sx = x + (kPopupTextX + (float)k * (kSwatch + kSwatchGap)) * S, sy = y + (ih - kSwatch * S) * 0.5f;
                const float edge = kSwatch * S;
                if (item.swatches[k] != 0) {
                    overlay_->rect(sx, sy, edge, edge, item.swatches[k]);
                } else {
                    overlay_->outline(sx, sy, edge, edge, line, th().textDim);
                    overlay_->rect(sx + 3 * S, sy + edge * 0.5f - line * 0.5f, edge - 6 * S, line, th().textDim);
                }
                const bool hot = (int)i == popupHot_ && (int)k == popupHotSwatch_;
                if (hot || (int)k == item.marked)
                    overlay_->outline(sx - 2 * line, sy - 2 * line, edge + 4 * line, edge + 4 * line, line,
                                     hot ? th().text : th().accent);
            }
            y += ih;
            continue;
        }
        if (!item.run) { // heading
            overlay_->text(x + kPopupTextX * S, textY + S, item.label, th().textDim, S * 0.9f, false, FontStyle::Bold);
            y += ih;
            continue;
        }
        if ((int)i == popupHot_) overlay_->rect(x + line, y, w - 2 * line, ih, th().selection);
        const float keyW = item.key.empty() ? 0 : Overlay::textWidth(item.key, S * 0.9f);
        overlay_->text(x + kPopupTextX * S, textY, item.label, item.enabled ? th().text : th().textDim, S, false);
        if (!item.key.empty()) overlay_->text(x + w - kPopupTextX * S - keyW, textY + S, item.key, th().textDim, S * 0.9f, false);
        y += ih;
    }
}

// ---------------------------------------------------------------------------------------------------------------------
// Renaming in place
// ---------------------------------------------------------------------------------------------------------------------
void Editor::beginRename(std::string key, std::string text) {
    renameKey_ = std::move(key);
    renameText_ = std::move(text);
    renameFresh_ = true;
}

bool Editor::renameField(std::string_view key, float x, float y, float w, float h, std::string& name) {
    if (!renaming(key)) return false;
    const Input& in = window_->input();
    auto done = [&](bool take) {
        name = renameText_;
        renameKey_.clear();
        ui_->focus(-1);
        return take;
    };
    if (in.wasKeyPressed(VK_ESCAPE)) return done(false);
    // A click elsewhere takes the name over, like leaving the field in a file manager
    const bool inside = in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + h;
    if ((in.wasMouseClicked() || in.wasRightClicked()) && !inside) return done(true);
    // The keyboard stays in it, whatever the widgets around it do; at first the whole name is selected
    ui_->focusNextText(std::exchange(renameFresh_, false));
    if (ui_->textField("", renameText_, 60, x, y, w, h, 0.001f)) return done(true);
    return false;
}
