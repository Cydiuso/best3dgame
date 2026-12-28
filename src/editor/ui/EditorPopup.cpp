// Things that hover above everything – context menus, a key to choose, explanations at the mouse – and renaming in
// place. See Editor.h (the drop-down list: EditorDropList.cpp).
#include <algorithm>
#include <cmath>
#include <utility>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

namespace {
constexpr float kPopupItemH = 22, kPopupMinW = 150; // units
constexpr float kPopupTextX = 10;
constexpr float kSwatch = 16, kSwatchGap = 4;        // a color to pick: edge and distance to the next
constexpr double kTipDelay = 0.45; // s the mouse rests on a thing before its explanation appears
constexpr double kTipWarm = 0.35;  // s after an explanation in which the next thing shows its own at once
constexpr float  kTipMaxW = 340;   // widest text of an explanation (units)
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Context menu
// ---------------------------------------------------------------------------------------------------------------------
// The keys behind an entry as they are called in the language of the editor ("Ctrl+Shift+F" -> "Strg+Umschalt+F")
std::string Editor::shortcutText(std::string keys) {
    const std::pair<std::string_view, std::string> names[] = {{"Ctrl", tr("Ctrl")}, {"Shift", tr("Shift##shortcut")}, {"Del", tr("Del##shortcut")}};
    for (const auto& [english, name] : names)
        if (const size_t at = keys.find(english); at != std::string::npos) keys.replace(at, english.size(), name);
    return keys;
}

void Editor::openPopup(std::vector<PopupItem> items) {
    for (PopupItem& item : items) item.key = shortcutText(std::move(item.key));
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
// A key to choose
// ---------------------------------------------------------------------------------------------------------------------
void Editor::updateKeyWait() {
    keyWaitDone_ = false;
    if (keyWait_.empty() || window_ != keyWaitWindow_) return;
    if (frameNo_ > keyWaitSeen_ + 1) { // its button is no longer shown (another tab)
        keyWait_.clear();
        return;
    }
    Input& in = window_->input();
    // (gamepads report to the main window, whichever window the button is in)
    const InputCode pressed = keyWaitPad_ ? mainWindow_.input().pressedCode() : in.pressedCode();
    if (in.wasKeyPressed(VK_ESCAPE)) {
        keyWait_.clear();
    } else if (in.wasKeyPressed(VK_BACK)) {
        keyWaitDone_ = true;
        keyWaitGot_ = input::kNone;
    } else if (pressed && findInputCode(pressed) && input::isPad(pressed) == keyWaitPad_) {
        keyWaitDone_ = true;
        keyWaitGot_ = pressed;
    } else if (keyWaitPad_ && in.wasMouseClicked()) { // a click elsewhere: leave it (and let the click through)
        keyWait_.clear();
        return;
    } else {
        return; // (nothing pressed, or something that cannot be bound: keep waiting)
    }
    in.swallowFrame(); // the key meant this button alone
}

bool Editor::keyButton(const std::string& id, InputCode& code, bool pad, float x, float y, float w, float h) {
    const bool waiting = keyWait_ == id;
    if (waiting) keyWaitSeen_ = frameNo_;
    if (waiting && keyWaitDone_) {
        keyWait_.clear();
        keyWaitDone_ = false;
        if (code == keyWaitGot_) return false;
        code = keyWaitGot_;
        return true;
    }
    const std::string label = waiting ? std::string("...") : code ? inputCodeLabel(code) : std::string("-");
    if (ui_->button(fitText(label, w - 8 * s(), s(), FontStyle::Bold), x, y, w, h, waiting)) {
        keyWait_ = id;
        keyWaitWindow_ = window_;
        keyWaitPad_ = pad;
        keyWaitSeen_ = frameNo_;
        ui_->focus(-1);
    }
    if (waiting) hint_ = pad ? tr("Press a button of the gamepad  ·  Backspace: none  ·  Esc: leave it")
                             : tr("Press a key or a mouse button  ·  Backspace: none  ·  Esc: leave it");
    return false;
}

// ---------------------------------------------------------------------------------------------------------------------
// Explanation at the mouse
// ---------------------------------------------------------------------------------------------------------------------
void Editor::tip(std::string_view key, std::string title, std::vector<TipLine> lines) {
    tipKey_ = key;
    tipTitle_ = std::move(title);
    tipLines_ = std::move(lines);
}

void Editor::drawTip() {
    const Input& in = window_->input();
    const std::string key = std::exchange(tipKey_, {});
    const bool pinned = std::exchange(tipPinned_, false);
    const bool held = in.isMouseDown() || popupOpen_ || menuOpen_;
    if (key.empty() || (held && !pinned)) {
        tipOver_.clear();
        return;
    }
    // The wait begins anew with another thing and while the mouse still moves – unless an explanation was just on
    // the screen: then the mouse wanders along a row of things and the next one follows without a wait
    const bool moved = in.mouseX() != tipMouseX_ || in.mouseY() != tipMouseY_;
    tipMouseX_ = in.mouseX();
    tipMouseY_ = in.mouseY();
    const bool warm = time_ - tipShownAt_ < kTipWarm;
    if (key != tipOver_) {
        tipOver_ = key;
        tipSince_ = warm ? time_ - kTipDelay : time_;
    } else if (moved && time_ - tipSince_ < kTipDelay) {
        tipSince_ = time_;
    }
    if (!pinned && time_ - tipSince_ < kTipDelay) return;
    tipShownAt_ = time_;

    // A small panel: the name in bold, below it the lines; as wide as its longest line (long ones are shortened)
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight();
    const float line = std::max(1.0f, std::round(S)), padX = 8 * S, padY = 6 * S;
    const float small = S * 0.9f, titleH = Overlay::lineHeight(S) + 3 * S, rowH = Overlay::lineHeight(small) + 2 * S;
    const float maxText = std::min(kTipMaxW * S, W - 2 * padX - 8 * S);
    const std::string title = fitText(tipTitle_, maxText, S, FontStyle::Bold);
    float textW = Overlay::textWidth(title, S, FontStyle::Bold);
    std::vector<std::string> rows;
    for (const TipLine& row : tipLines_) {
        rows.push_back(fitText(row.text, maxText, small));
        textW = std::max(textW, Overlay::textWidth(rows.back(), small));
    }
    const float w = std::ceil(textW) + 2 * padX, h = 2 * padY + titleH + (float)rows.size() * rowH - (rows.empty() ? 3 * S : 0);
    // Below the mouse to its right; where it would leave the window, to the left of / above the mouse
    float x = pinned ? 8 * S : in.mouseX() + 14 * S, y = pinned ? titleBottom() + 8 * S : in.mouseY() + 20 * S;
    if (x + w > W - 4 * S) x = std::max(4 * S, W - 4 * S - w);
    if (y + h > H - 4 * S) y = std::max(4 * S, in.mouseY() - 8 * S - h);
    x = std::round(x);
    y = std::round(y);
    overlay_->rect(x, y, w, h, th().tooltip);
    overlay_->outline(x, y, w, h, line, th().ui.fieldBorder);
    overlay_->text(x + padX, y + padY, title, th().text, S, false, FontStyle::Bold);
    float ry = y + padY + titleH;
    for (size_t i = 0; i < rows.size(); ++i, ry += rowH)
        overlay_->text(x + padX, ry, rows[i], tipLines_[i].color ? tipLines_[i].color : th().textDim, small, false);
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
