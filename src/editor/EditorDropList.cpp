// Drop-down list – see Editor.h (dropField).
//
// Behaves like the <select> of a web page or the combo box of other editors: the field shows the value and an arrow,
// a click opens the list right below it, over the panels (nothing is pushed aside). The value that applies has a
// check mark and is under the keys at first. With many entries a search field sits on top and has the keyboard at
// once: typing narrows the list. Up/down, Page up/down, Home/End and Enter choose with the keys, the wheel scrolls,
// Esc, Tab, a right click or a click beside the list closes it without a change. Entries marked as an action (a
// command such as "Pick in the scene") stand above the values and stay while searching.
#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLayout.h"
#include "editor/EditorLogicDetail.h"
#include "platform/Keys.h"

namespace {
constexpr float kDropRowH = 22, kDropHeadH = 28, kDropMinW = 220, kDropPad = 4, kDropGap = 7; // units
constexpr int   kDropRows = 10;       // values visible at once, more scroll
constexpr size_t kSearchFrom = 8; // values from which on the list has a search field
} // namespace

std::vector<size_t> Editor::dropVisible() const {
    std::vector<size_t> shown;
    for (size_t i = 0; i < dropItems_.size(); ++i) // actions first, whatever the order they came in
        if (dropItems_[i].action) shown.push_back(i);
    for (size_t i = 0; i < dropItems_.size(); ++i) {
        const DropItem& item = dropItems_[i];
        if (item.action) continue;
        using logic_ui::containsIgnoreCase;
        if (containsIgnoreCase(item.label.empty() ? item.value : item.label, dropSearch_) ||
            containsIgnoreCase(item.detail, dropSearch_))
            shown.push_back(i);
    }
    return shown;
}

// The list below its field (above where there is no room below), at least as wide as the field and its widest entry
void Editor::dropLayout(float& x, float& y, float& w, float& h, float& listTop, size_t count) const {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight();
    size_t actions = 0, values = 0;
    float widest = 0;
    for (const DropItem& item : dropItems_) {
        (item.action ? actions : values) += 1;
        const float detail = item.detail.empty() ? 0 : Overlay::textWidth(item.detail, S * 0.9f) + 16 * S;
        widest = std::max(widest, Overlay::textWidth(item.label.empty() ? item.value : item.label, S) + detail);
    }
    const size_t shownValues = count - std::min(count, actions);
    const bool search = values >= kSearchFrom;
    w = std::min(std::max({dropRect_[2], kDropMinW * S, widest + 2 * (kDropRowH + 6) * S}), W - 8 * S);
    float noteH = 0;
    if (!dropEmpty_.empty()) {
        const float lines = std::ceil(Overlay::textWidth(dropEmpty_, S * 0.9f) / std::max(1.0f, w - 24 * S)) + 0.4f;
        noteH = lines * Overlay::lineHeight(S * 0.9f) + 8 * S;
    }
    const float actionsH = (float)actions * kDropRowH * S + (actions && values ? kDropGap * S : 0);
    const float listH = (float)std::clamp((int)shownValues, values || search ? 1 : 0, kDropRows) * kDropRowH * S;
    h = 2 * kDropPad * S + (search ? kDropHeadH * S : 0) + actionsH + listH + noteH;
    x = std::clamp(dropRect_[0], 4 * S, std::max(4 * S, W - w - 4 * S));
    y = dropRect_[1] + dropRect_[3] + 2 * S;
    if (y + h > H - 4 * S && dropRect_[1] - h - 2 * S >= 0) y = dropRect_[1] - h - 2 * S;
    listTop = y + kDropPad * S + (search ? kDropHeadH * S : 0) + actionsH;
}

bool Editor::dropField(const std::string& id, std::string_view shown, const std::string& current,
                       std::vector<DropItem> items, float x, float y, float w, float h, std::string& chosen, bool problem,
                       std::string_view empty) {
    const float S = s(), line = std::max(1.0f, std::round(S));
    const Input& in = window_->input();
    const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + w && in.mouseY() >= y && in.mouseY() < y + h;
    bool open = dropOpen(id) && dropWindow_ == window_;
    if ((hot && in.wasMouseClicked() && !open) || dropRequest_ == id) { // open it
        dropRequest_.clear();
        dropId_ = id;
        dropWindow_ = window_;
        dropSearch_.clear();
        dropScroll_ = 0;
        dropMouseX_ = in.mouseX(); // (the row under the mouse takes the keys only once the mouse moves)
        dropMouseY_ = in.mouseY();
        dropIndex_ = -1;
        ui_->focus(-1);
        open = true;
    }
    if (open) { // the list works with what the field has now
        const bool fresh = dropIndex_ < 0;
        dropItems_ = std::move(items);
        dropCurrent_ = current;
        dropEmpty_ = std::string(empty);
        dropRect_[0] = x, dropRect_[1] = y, dropRect_[2] = w, dropRect_[3] = h;
        dropSeen_ = frameNo_;
        if (fresh) { // at first the keys point at the value that applies (or the first value), and it is in view
            const std::vector<size_t> shownRows = dropVisible();
            dropIndex_ = 0;
            int firstValue = -1;
            for (size_t k = 0; k < shownRows.size(); ++k) {
                const DropItem& item = dropItems_[shownRows[k]];
                if (!item.action && firstValue < 0) firstValue = (int)k;
                if (!item.action && item.value == current) dropIndex_ = (int)k;
            }
            if (dropIndex_ == 0 && firstValue >= 0 && dropItems_[shownRows[0]].action &&
                dropItems_[shownRows[0]].value != current)
                dropIndex_ = firstValue;
            const int actions = (int)std::ranges::count_if(dropItems_, [](const DropItem& i) { return i.action; });
            dropScroll_ = std::max(0.0f, (float)(dropIndex_ - actions - kDropRows + 1) * kDropRowH * S);
        }
    }

    // The field: like a text field with the value and an arrow on the right; open, its border has the accent color
    overlay_->rect(x, y, w, h, th().ui.field);
    if (hot && !open) overlay_->rect(x, y, w, h, th().hover);
    overlay_->outline(x, y, w, h, line, problem ? th().error : open ? th().ui.fieldBorderFocus : th().ui.fieldBorder);
    const float arrow = iconSize();
    overlay_->text(x + 8 * S, y + (h - Overlay::lineHeight(S)) * 0.5f, fitText(shown, w - 20 * S - arrow, S),
                   problem ? th().error : th().text, S, false);
    iconCentered(Icon::ChevronDown, x + w - 6 * S - arrow * 0.5f, y + h * 0.5f + S, hot || open ? th().text : th().textDim);

    if (dropChosenId_ == id) {
        dropChosenId_.clear();
        chosen = std::exchange(dropChosen_, {});
        return true;
    }
    return false;
}

// First thing in the frame of its window: the open list reads mouse and keys, then hides them from everything below
void Editor::updateDropList() {
    if (dropId_.empty() || window_ != dropWindow_) return;
    if (frameNo_ > dropSeen_ + 1) { // its field is no longer drawn (another tab, node deselected ...)
        dropId_.clear();
        return;
    }
    Input& in = window_->input();
    const float S = s(), rowH = kDropRowH * S;
    const size_t values = (size_t)std::ranges::count_if(dropItems_, [](const DropItem& i) { return !i.action; });
    if (values >= kSearchFrom) { // typing goes into the search field
        window_->requestTextInput();
        if (!in.typedText().empty() || (in.wasKeyPressed(VK_BACK) && !dropSearch_.empty())) {
            if (in.typedText().empty()) popLastCodepoint(dropSearch_);
            else dropSearch_ += in.typedText();
            dropScroll_ = 0;
            dropIndex_ = 0;
            const std::vector<size_t> shown = dropVisible(); // the keys on the first value that fits
            for (size_t k = 0; k < shown.size(); ++k)
                if (!dropItems_[shown[k]].action) {
                    dropIndex_ = (int)k;
                    break;
                }
        }
    }
    const std::vector<size_t> shown = dropVisible();
    const int count = (int)shown.size();
    int actions = 0;
    for (size_t i : shown) actions += dropItems_[i].action ? 1 : 0;
    float x, y, w, h, listTop;
    dropLayout(x, y, w, h, listTop, shown.size());
    const float mx = in.mouseX(), my = in.mouseY();
    const bool inside = mx >= x && mx < x + w && my >= y && my < y + h;
    const float maxScroll = std::max(0.0f, (float)(count - actions - kDropRows) * rowH);

    // Keys: over the entries that can be chosen, the chosen one stays in view
    auto step = [&](int by) {
        if (count == 0) return;
        const int dir = by > 0 ? 1 : -1;
        int at = std::clamp(dropIndex_, 0, count - 1), moved = 0;
        for (int next = at + dir; next >= 0 && next < count && moved < std::abs(by); next += dir)
            if (dropItems_[shown[(size_t)next]].enabled) {
                at = next;
                ++moved;
            }
        dropIndex_ = at;
    };
    const bool keyed = in.wasKeyPressed(VK_DOWN) || in.wasKeyPressed(VK_UP) || in.wasKeyPressed(VK_NEXT) ||
                       in.wasKeyPressed(VK_PRIOR) || in.wasKeyPressed(VK_HOME) || in.wasKeyPressed(VK_END);
    if (in.wasKeyPressed(VK_DOWN)) step(1);
    if (in.wasKeyPressed(VK_UP)) step(-1);
    if (in.wasKeyPressed(VK_NEXT)) step(kDropRows - 1);
    if (in.wasKeyPressed(VK_PRIOR)) step(-(kDropRows - 1));
    if (in.wasKeyPressed(VK_HOME) && dropSearch_.empty()) step(-count);
    if (in.wasKeyPressed(VK_END) && dropSearch_.empty()) step(count);
    if (keyed && dropIndex_ >= actions) {
        const float top = (float)(dropIndex_ - actions) * rowH;
        dropScroll_ = std::clamp(dropScroll_, top - (float)(kDropRows - 1) * rowH, top);
    }
    if (inside && in.wheel() != 0) dropScroll_ -= in.wheel() * rowH * 3;
    dropScroll_ = std::clamp(dropScroll_, 0.0f, maxScroll);

    // The entry under the mouse: an action in the fixed part on top, a value in the scrolling part
    int hovered = -1;
    if (inside) {
        const float actionsTop = listTop - (float)actions * rowH - (actions && values ? kDropGap * S : 0);
        if (my >= actionsTop && my < actionsTop + (float)actions * rowH) hovered = (int)((my - actionsTop) / rowH);
        else if (my >= listTop && my < listTop + (float)std::min(count - actions, kDropRows) * rowH)
            hovered = actions + (int)((my - listTop + dropScroll_) / rowH);
        if (hovered >= count || (hovered >= 0 && !dropItems_[shown[(size_t)hovered]].enabled)) hovered = -1;
    }
    if (hovered >= 0 && (mx != dropMouseX_ || my != dropMouseY_ || in.wheel() != 0)) dropIndex_ = hovered;
    dropMouseX_ = mx;
    dropMouseY_ = my;

    const bool clicked = in.wasMouseClicked();
    const bool close = in.wasKeyPressed(VK_ESCAPE) || in.wasKeyPressed(VK_TAB) || in.wasRightClicked() || (clicked && !inside);
    const bool enter = in.wasKeyPressed(VK_RETURN) && dropIndex_ >= 0 && dropIndex_ < count &&
                       dropItems_[shown[(size_t)dropIndex_]].enabled;
    in.swallowFrame();
    if (close) {
        dropId_.clear();
    } else if ((clicked && hovered >= 0) || enter) {
        dropChosenId_ = dropId_;
        dropChosen_ = dropItems_[shown[(size_t)(clicked ? hovered : dropIndex_)]].value;
        dropId_.clear();
        historyPending_ = true;
    }
}

// Last thing in the frame: above everything
void Editor::drawDropList() {
    if (dropId_.empty() || window_ != dropWindow_) return;
    const std::vector<size_t> shown = dropVisible();
    const float S = s(), rowH = kDropRowH * S, line = std::max(1.0f, std::round(S));
    float x, y, w, h, listTop;
    dropLayout(x, y, w, h, listTop, shown.size());
    overlay_->rect(x + 3 * S, y + 3 * S, w, h, 0x00000050); // a hint of a shadow, like the menus
    overlay_->rect(x, y, w, h, th().header);
    overlay_->outline(x, y, w, h, line, th().ui.fieldBorder);
    const size_t values = (size_t)std::ranges::count_if(dropItems_, [](const DropItem& i) { return !i.action; });
    const float iconX = x + 6 * S + iconSize() * 0.5f, textX = x + 12 * S + iconSize();

    // Search field
    float ry = y + kDropPad * S;
    if (values >= kSearchFrom) {
        const float fx = x + kDropPad * S, fw = w - 2 * kDropPad * S, fh = kDropHeadH * S - kDropPad * S;
        overlay_->rect(fx, ry, fw, fh, th().ui.field);
        overlay_->outline(fx, ry, fw, fh, line, th().ui.fieldBorderFocus);
        iconCentered(Icon::Search, fx + 4 * S + iconSize() * 0.5f, ry + fh * 0.5f, th().textDim);
        const float ty = ry + (fh - Overlay::lineHeight(S)) * 0.5f, tx = fx + 10 * S + iconSize();
        if (dropSearch_.empty()) overlay_->text(tx, ty, fitText(tr("Search"), fw - 20 * S - iconSize(), S), th().textDim, S, false);
        else overlay_->text(tx, ty, fitText(dropSearch_ + "_", fw - 20 * S - iconSize(), S), th().text, S, false);
        ry += kDropHeadH * S;
    }

    auto row = [&](size_t k, float top) {
        const DropItem& item = dropItems_[shown[k]];
        if ((int)k == dropIndex_ && item.enabled) overlay_->rect(x + line, top, w - 2 * line, rowH, th().selection);
        const bool current = !item.action && item.value == dropCurrent_;
        const Icon icon = current ? Icon::Check : item.icon;
        if (icon != Icon::Count)
            iconCentered(icon, iconX, top + rowH * 0.5f, !item.enabled ? th().textDim : current || item.action ? th().accent : th().text);
        const float ty = top + (rowH - Overlay::lineHeight(S)) * 0.5f;
        const float detailW = item.detail.empty() ? 0 : std::min(Overlay::textWidth(item.detail, S * 0.9f), w * 0.45f);
        overlay_->text(textX, ty, fitText(item.label.empty() ? item.value : item.label, x + w - textX - detailW - 14 * S, S,
                                          current ? FontStyle::Bold : FontStyle::Regular),
                       item.enabled ? th().text : th().textDim, S, false, current ? FontStyle::Bold : FontStyle::Regular);
        if (detailW > 0)
            overlay_->text(x + w - 8 * S - detailW, ty + S, fitText(item.detail, detailW, S * 0.9f), th().textDim, S * 0.9f, false);
    };
    size_t k = 0;
    for (; k < shown.size() && dropItems_[shown[k]].action; ++k, ry += rowH) row(k, ry);
    if (k > 0 && values > 0) overlay_->rect(x + 6 * S, ry + (kDropGap * S - line) * 0.5f, w - 12 * S, line, th().ui.fieldBorder);

    // The values, scrolled
    const size_t actions = k, valuesShown = shown.size() - actions;
    const float listBottom = listTop + (float)std::min<size_t>(valuesShown, kDropRows) * rowH;
    for (; k < shown.size(); ++k) {
        const float top = listTop + (float)(k - actions) * rowH - dropScroll_;
        if (top < listTop - 1 || top + rowH > listBottom + 1) continue;
        row(k, top);
    }
    if (valuesShown == 0 && values > 0)
        overlay_->text(textX, listTop + (rowH - Overlay::lineHeight(S)) * 0.5f, fitText(tr("Nothing fits"), x + w - textX - 8 * S, S),
                       th().textDim, S, false);
    if (valuesShown > (size_t)kDropRows) { // a thin bar at the right edge shows where the section stands
        const float track = listBottom - listTop, total = (float)valuesShown * rowH;
        overlay_->rect(x + w - 4 * S, listTop + track * dropScroll_ / total, 2 * S, track * track / total, th().textDim);
    }
    if (!dropEmpty_.empty())
        wrappedText(*overlay_, x + 12 * S, std::max(listBottom, listTop) + 4 * S, w - 24 * S, dropEmpty_, th().textDim, S * 0.9f);
}

// Script steps (test runs) for the open list: drop-search TEXT (as typed), drop-pick TEXT (the entry with this label
// or value; else the first containing it), drop-close
bool Editor::runDropScript(const std::vector<std::string>& w) {
    if (w[0] != "drop-search" && w[0] != "drop-pick" && w[0] != "drop-close") return false;
    std::string text;
    for (size_t i = 1; i < w.size(); ++i) text += (i > 1 ? " " : "") + w[i];
    if (dropId_.empty()) {
        logInfo("Editor script: {} - no list is open", w[0]);
    } else if (w[0] == "drop-search") { // as typed: the keys on the first value that fits
        dropSearch_ = text;
        dropIndex_ = 0;
        dropScroll_ = 0;
        const std::vector<size_t> shown = dropVisible();
        while (dropIndex_ + 1 < (int)shown.size() && dropItems_[shown[(size_t)dropIndex_]].action) ++dropIndex_;
    } else if (w[0] == "drop-close") {
        dropId_.clear();
    } else {
        int found = -1;
        for (size_t i : dropVisible()) {
            const DropItem& item = dropItems_[i];
            const std::string& label = item.label.empty() ? item.value : item.label;
            if (!item.enabled) continue;
            if (label == text || item.value == text) {
                found = (int)i;
                break;
            }
            if (found < 0 && logic_ui::containsIgnoreCase(label, text)) found = (int)i;
        }
        if (found < 0) {
            logInfo("Editor script: drop-pick - no entry \"{}\"", text);
        } else {
            dropChosenId_ = dropId_;
            dropChosen_ = dropItems_[(size_t)found].value;
            dropId_.clear();
        }
    }
    return true;
}
