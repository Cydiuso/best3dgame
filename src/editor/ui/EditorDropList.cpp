// Drop-down list – see Editor.h (dropField).
//
// Behaves like the <select> of a web page or the combo box of other editors: the field shows the value and an arrow,
// a click opens the list right below it, over the panels (nothing is pushed aside). On top a search field that has the
// keyboard at once – a real text field (ui/TextEdit: caret, selection, Ctrl+A/C/X/V, mouse), typing narrows the list –,
// below it the actions (commands such as "Pick in the scene"), then "Recently used" (the values last chosen in lists of
// the same kind, kept with the settings) and then all values; the value that applies has a check mark and is under
// the keys at first. Up/down, Page up/down and Enter choose with the keys, the wheel scrolls the values, Esc, Tab, a right click or a click beside the list closes it
// without a change. While searching only the actions and the values that fit are shown.
#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

namespace {
constexpr float  kDropRowH = 22, kDropHeadH = 28, kDropMinW = 220, kDropPad = 4, kDropGap = 7; // units
constexpr float  kDropHeadingH = 18; // the heading "Recently used"
constexpr int    kDropRows = 10;     // values visible at once, more scroll
constexpr size_t kDropUsedMax = 3;   // values kept as recently used, per kind of list
} // namespace

// The rows in their order: actions, recently used (not while searching), the values that fit
std::vector<size_t> Editor::dropVisible() const {
    std::vector<size_t> shown;
    for (size_t i = 0; i < dropItems_.size(); ++i)
        if (dropItems_[i].action) shown.push_back(i);
    if (dropSearch_.empty())
        for (size_t i = 0; i < dropItems_.size(); ++i)
            if (dropItems_[i].recent) shown.push_back(i);
    for (size_t i = 0; i < dropItems_.size(); ++i) {
        const DropItem& item = dropItems_[i];
        if (item.action || item.recent) continue;
        using logic_ui::containsIgnoreCase;
        if (containsIgnoreCase(item.label.empty() ? item.value : item.label, dropSearch_) ||
            containsIgnoreCase(item.detail, dropSearch_))
            shown.push_back(i);
    }
    return shown;
}

// Where everything stands: the list below its field (above where there is no room below), at least as wide as the
// field and its widest entry. The rows before the values (actions, recently used) stand still, the values scroll
Editor::DropLayout Editor::dropLayout(const std::vector<size_t>& shown) const {
    const float S = s(), W = (float)window_->clientWidth(), H = (float)window_->clientHeight(), rowH = kDropRowH * S;
    DropLayout l;
    float widest = 0;
    for (const DropItem& item : dropItems_) {
        l.values += !item.action && !item.recent ? 1 : 0;
        const float detail = item.detail.empty() ? 0 : Overlay::textWidth(item.detail, S * 0.9f) + 16 * S;
        const float play = item.sound ? iconSize() + 10 * S : 0;
        widest = std::max(widest, Overlay::textWidth(item.label.empty() ? item.value : item.label, S) + detail + play);
    }
    for (size_t i : shown) {
        l.actions += dropItems_[i].action ? 1 : 0;
        l.recent += dropItems_[i].recent ? 1 : 0;
    }
    l.top = l.actions + l.recent;
    l.valuesShown = (int)shown.size() - l.top;
    l.w = std::min(std::max({dropRect_[2], kDropMinW * S, widest + 2 * (kDropRowH + 6) * S}), W - 8 * S);
    float noteH = 0;
    if (!dropEmpty_.empty()) {
        const float lines = std::ceil(Overlay::textWidth(dropEmpty_, S * 0.9f) / std::max(1.0f, l.w - 24 * S)) + 0.4f;
        noteH = lines * Overlay::lineHeight(S * 0.9f) + 8 * S;
    }
    const float searchH = l.values > 0 ? kDropHeadH * S : 0;
    const float topH = (float)l.top * rowH + (l.recent ? kDropHeadingH * S : 0) + (l.top && l.values ? kDropGap * S : 0);
    const float listH = (float)std::clamp(l.valuesShown, l.values ? 1 : 0, kDropRows) * rowH;
    l.h = 2 * kDropPad * S + searchH + topH + listH + noteH;
    l.x = std::clamp(dropRect_[0], 4 * S, std::max(4 * S, W - l.w - 4 * S));
    l.y = dropRect_[1] + dropRect_[3] + 2 * S;
    if (l.y + l.h > H - 4 * S && dropRect_[1] - l.h - 2 * S >= 0) l.y = dropRect_[1] - l.h - 2 * S;
    l.topY = l.y + kDropPad * S + searchH;
    l.listTop = l.topY + topH;
    l.listBottom = l.listTop + (float)std::min(l.valuesShown, kDropRows) * rowH;
    return l;
}

// Top edge of row k of the part that stands still (actions, then the heading and the recently used)
float Editor::DropLayout::rowY(int k, float rowH, float headingH) const {
    return topY + (float)k * rowH + (k >= actions ? headingH : 0);
}

// The search field at the top of the list and where its text stands (pixels)
Editor::DropSearchBox Editor::dropSearchBox(const DropLayout& l) const {
    const float S = s();
    DropSearchBox b;
    b.x = l.x + kDropPad * S;
    b.y = l.y + kDropPad * S;
    b.w = l.w - 2 * kDropPad * S;
    b.h = kDropHeadH * S - kDropPad * S;
    b.textX = b.x + 10 * S + iconSize();
    b.textY = b.y + (b.h - Overlay::lineHeight(S)) * 0.5f;
    b.room = std::max(1.0f, b.w - 20 * S - iconSize());
    return b;
}

void Editor::noteDropUsed(const std::string& value) {
    if (dropUsedKey_.empty()) return;
    std::vector<std::string>& used = dropUsed_[dropUsedKey_];
    std::erase(used, value);
    used.insert(used.begin(), value);
    if (used.size() > kDropUsedMax) used.resize(kDropUsedMax);
}

bool Editor::dropField(const std::string& id, std::string_view shown, const std::string& current,
                       std::vector<DropItem> items, float x, float y, float w, float h, std::string& chosen, bool problem,
                       std::string_view empty, std::string_view usedKey) {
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
        dropEdit_ = TextEdit();
        ui_->focus(-1);
        open = true;
    }
    if (open) { // the list works with what the field has now
        const bool fresh = dropIndex_ < 0;
        dropItems_ = std::move(items);
        dropUsedKey_ = std::string(usedKey);
        // Recently used: copies of those values that are still there, the last chosen first
        if (const auto used = dropUsed_.find(dropUsedKey_); !dropUsedKey_.empty() && used != dropUsed_.end())
            for (const std::string& value : used->second) {
                const auto at = std::ranges::find_if(dropItems_, [&](const DropItem& i) {
                    return !i.action && !i.recent && i.enabled && i.value == value;
                });
                if (at == dropItems_.end()) continue;
                DropItem copy = *at;
                copy.recent = true;
                dropItems_.push_back(std::move(copy));
            }
        dropCurrent_ = current;
        dropEmpty_ = std::string(empty);
        dropRect_[0] = x, dropRect_[1] = y, dropRect_[2] = w, dropRect_[3] = h;
        dropSeen_ = frameNo_;
        if (fresh) { // at first the keys point at the value that applies (else the first value), and it is in view
            const std::vector<size_t> rows = dropVisible();
            const DropLayout l = dropLayout(rows);
            dropIndex_ = l.top < (int)rows.size() ? l.top : 0;
            for (int k = l.top; k < (int)rows.size(); ++k)
                if (dropItems_[rows[(size_t)k]].value == current) dropIndex_ = k;
            dropScroll_ = std::max(0.0f, (float)(dropIndex_ - l.top - kDropRows + 1) * kDropRowH * S);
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

bool Editor::dropRow(const std::string& id, std::string_view label, std::string_view shown, const std::string& current,
                     std::vector<DropItem> items, float x, float y, float w, float h, std::string& chosen, bool problem,
                     std::string_view empty, std::string_view usedKey) {
    const float S = s(), line = std::max(1.0f, std::round(S));
    // The field takes what the label leaves, between half and two thirds of the row (a longer label is shortened)
    const float labelW = Overlay::textWidth(label, S);
    const float fieldW = std::round(std::clamp(w - labelW - 24 * S, w * 0.5f, w * 0.66f));
    const float labelPart = w - fieldW;
    const Input& in = window_->input();
    const bool hot = !dividerBusy() && in.mouseX() >= x && in.mouseX() < x + labelPart && in.mouseY() >= y &&
                     in.mouseY() < y + h;
    // A click on the label opens the list too (the whole row is the target, as with the other rows)
    if (hot && in.wasMouseClicked() && !dropOpen(id)) openDropList(id);
    overlay_->rect(x, y, labelPart, h, th().ui.field);
    if (hot) overlay_->rect(x, y, labelPart, h, th().hover);
    overlay_->outline(x, y, labelPart + line, h, line, th().ui.fieldBorder);
    overlay_->text(x + 12 * S, y + (h - Overlay::lineHeight(S)) * 0.5f, fitText(label, labelPart - 18 * S, S),
                   hot || dropOpen(id) ? th().text : th().textDim, S);
    return dropField(id, shown, current, std::move(items), x + labelPart, y, fieldW, h, chosen, problem, empty, usedKey);
}

// The keys on the first value that fits the search (after typing)
void Editor::dropSearchChanged() {
    dropScroll_ = 0;
    const std::vector<size_t> rows = dropVisible();
    const DropLayout l = dropLayout(rows);
    dropIndex_ = l.top < (int)rows.size() ? l.top : 0;
}

void Editor::chooseDropItem(const DropItem& item) {
    dropChosenId_ = dropId_;
    dropChosen_ = item.value;
    if (!item.action) noteDropUsed(item.value);
    dropId_.clear();
    historyPending_ = true;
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
    if (std::ranges::any_of(dropItems_, [](const DropItem& i) { return !i.action; })) {
        // The search field has the keyboard: a real text field (caret, selection, clipboard, mouse – ui/TextEdit)
        window_->requestTextInput();
        const DropSearchBox box = dropSearchBox(dropLayout(dropVisible()));
        const bool overBox = in.mouseX() >= box.x && in.mouseX() < box.x + box.w && in.mouseY() >= box.y &&
                             in.mouseY() < box.y + box.h;
        const std::string before = dropSearch_;
        dropEdit_.edit(dropSearch_, 80, in, *window_, box.textX, S, overBox && in.wasMouseClicked(), (float)time_);
        if (dropSearch_ != before) dropSearchChanged();
    }
    const std::vector<size_t> shown = dropVisible();
    const int count = (int)shown.size();
    const DropLayout l = dropLayout(shown);
    const float mx = in.mouseX(), my = in.mouseY();
    const bool inside = mx >= l.x && mx < l.x + l.w && my >= l.y && my < l.y + l.h;
    const float maxScroll = std::max(0.0f, (float)(l.valuesShown - kDropRows) * rowH);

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
    // (Home, End and left/right belong to the search field, as in the search box of a web page)
    const bool keyed = in.wasKeyPressed(VK_DOWN) || in.wasKeyPressed(VK_UP) || in.wasKeyPressed(VK_NEXT) ||
                       in.wasKeyPressed(VK_PRIOR);
    if (in.wasKeyPressed(VK_DOWN)) step(1);
    if (in.wasKeyPressed(VK_UP)) step(-1);
    if (in.wasKeyPressed(VK_NEXT)) step(kDropRows - 1);
    if (in.wasKeyPressed(VK_PRIOR)) step(-(kDropRows - 1));
    if (keyed && dropIndex_ >= l.top) {
        const float top = (float)(dropIndex_ - l.top) * rowH;
        dropScroll_ = std::clamp(dropScroll_, top - (float)(kDropRows - 1) * rowH, top);
    }
    if (inside && in.wheel() != 0) dropScroll_ -= in.wheel() * rowH * 3;
    dropScroll_ = std::clamp(dropScroll_, 0.0f, maxScroll);

    // The entry under the mouse: in the part that stands still, or a value in the scrolling part
    int hovered = -1;
    if (inside) {
        for (int k = 0; k < l.top && hovered < 0; ++k) {
            const float ry = l.rowY(k, rowH, kDropHeadingH * S);
            if (my >= ry && my < ry + rowH) hovered = k;
        }
        if (hovered < 0 && my >= l.listTop && my < l.listBottom) hovered = l.top + (int)((my - l.listTop + dropScroll_) / rowH);
        if (hovered >= count || (hovered >= 0 && !dropItems_[shown[(size_t)hovered]].enabled)) hovered = -1;
    }
    if (hovered >= 0 && (mx != dropMouseX_ || my != dropMouseY_ || in.wheel() != 0)) dropIndex_ = hovered;
    dropMouseX_ = mx;
    dropMouseY_ = my;

    const bool clicked = in.wasMouseClicked();
    const bool close = in.wasKeyPressed(VK_ESCAPE) || in.wasKeyPressed(VK_TAB) || in.wasRightClicked() || (clicked && !inside);
    const bool enter = in.wasKeyPressed(VK_RETURN) && dropIndex_ >= 0 && dropIndex_ < count &&
                       dropItems_[shown[(size_t)dropIndex_]].enabled;
    // The play button at the right of a sound: heard without choosing it, the list stays open
    const bool play = clicked && hovered >= 0 && dropItems_[shown[(size_t)hovered]].sound &&
                      mx >= l.x + l.w - iconSize() - 14 * S;
    in.swallowFrame();
    if (close) dropId_.clear();
    else if (play) toggleSound(dropItems_[shown[(size_t)hovered]].value);
    else if ((clicked && hovered >= 0) || enter) chooseDropItem(dropItems_[shown[(size_t)(clicked ? hovered : dropIndex_)]]);
}

// Last thing in the frame: above everything
void Editor::drawDropList() {
    if (dropId_.empty() || window_ != dropWindow_) return;
    const std::vector<size_t> shown = dropVisible();
    const DropLayout l = dropLayout(shown);
    const float S = s(), rowH = kDropRowH * S, line = std::max(1.0f, std::round(S)), x = l.x, w = l.w;
    overlay_->rect(x + 3 * S, l.y + 3 * S, w, l.h, 0x00000050); // a hint of a shadow, like the menus
    overlay_->rect(x, l.y, w, l.h, th().header);
    overlay_->outline(x, l.y, w, l.h, line, th().ui.fieldBorder);
    const float iconX = x + 6 * S + iconSize() * 0.5f, textX = x + 12 * S + iconSize();

    // Search field (it has the keyboard: caret and selection as in every text field)
    if (l.values > 0) {
        const DropSearchBox b = dropSearchBox(l);
        overlay_->rect(b.x, b.y, b.w, b.h, th().ui.field);
        overlay_->outline(b.x, b.y, b.w, b.h, line, th().ui.fieldBorderFocus);
        iconCentered(Icon::Search, b.x + 4 * S + iconSize() * 0.5f, b.y + b.h * 0.5f, th().textDim);
        if (dropSearch_.empty()) overlay_->text(b.textX, b.textY, fitText(tr("Search"), b.room, S), th().textDim, S, false);
        dropEdit_.draw(*overlay_, dropSearch_, b.textX, b.textY, b.room, S, true, (float)time_, th().text,
                       (th().accent & 0xFFFFFF00u) | 0x70);
    }

    auto row = [&](int k, float top) {
        const DropItem& item = dropItems_[shown[(size_t)k]];
        if (k == dropIndex_ && item.enabled) overlay_->rect(x + line, top, w - 2 * line, rowH, th().selection);
        const bool current = !item.action && item.value == dropCurrent_;
        const Icon icon = current ? Icon::Check : item.icon;
        if (icon != Icon::Count)
            iconCentered(icon, iconX, top + rowH * 0.5f, !item.enabled ? th().textDim : current || item.action ? th().accent : th().text);
        const float ty = top + (rowH - Overlay::lineHeight(S)) * 0.5f;
        const float detailW = item.detail.empty() ? 0 : std::min(Overlay::textWidth(item.detail, S * 0.9f), w * 0.45f);
        const float playW = item.sound ? iconSize() + 10 * S : 0;
        const FontStyle style = current ? FontStyle::Bold : FontStyle::Regular;
        const float dot = item.color ? std::round(10 * S) : 0, labelX = textX + (item.color ? dot + 6 * S : 0);
        if (item.color) overlay_->rect(textX, top + (rowH - dot) * 0.5f, dot, dot, (*item.color << 8) | 0xFF);
        overlay_->text(labelX, ty, fitText(item.label.empty() ? item.value : item.label, x + w - labelX - detailW - playW - 14 * S, S, style),
                       item.enabled ? th().text : th().textDim, S, false, style);
        if (detailW > 0)
            overlay_->text(x + w - 8 * S - playW - detailW, ty + S, fitText(item.detail, detailW, S * 0.9f), th().textDim, S * 0.9f, false);
        if (item.sound) { // (lit while the mouse is on it)
            const float mx = window_->input().mouseX(), my = window_->input().mouseY();
            const bool over = mx >= x + w - playW - 4 * S && mx < x + w && my >= top && my < top + rowH;
            const bool playing = soundPlaying(item.value);
            iconCentered(playing ? Icon::Stop : Icon::Play, x + w - 8 * S - iconSize() * 0.5f, top + rowH * 0.5f,
                         playing || over ? th().accent : th().textDim);
        }
    };
    // The part that stands still: actions, then the recently used under their heading
    for (int k = 0; k < l.top; ++k) row(k, l.rowY(k, rowH, kDropHeadingH * S));
    if (l.recent > 0) {
        const float hy = l.topY + (float)l.actions * rowH;
        if (l.actions > 0) overlay_->rect(x + 6 * S, hy, w - 12 * S, line, th().ui.fieldBorder);
        overlay_->text(x + 10 * S, hy + (kDropHeadingH * S - Overlay::lineHeight(S * 0.85f)) * 0.5f + S,
                       fitText(tr("Recently used"), w - 20 * S, S * 0.85f, FontStyle::Bold), th().textDim, S * 0.85f, false,
                       FontStyle::Bold);
    }
    if (l.top > 0 && l.values > 0)
        overlay_->rect(x + 6 * S, l.listTop - (kDropGap * S + line) * 0.5f, w - 12 * S, line, th().ui.fieldBorder);

    // The values, scrolled
    for (int k = l.top; k < (int)shown.size(); ++k) {
        const float top = l.listTop + (float)(k - l.top) * rowH - dropScroll_;
        if (top < l.listTop - 1 || top + rowH > l.listBottom + 1) continue;
        row(k, top);
    }
    if (l.valuesShown == 0 && l.values > 0)
        overlay_->text(textX, l.listTop + (rowH - Overlay::lineHeight(S)) * 0.5f, fitText(tr("Nothing fits"), x + w - textX - 8 * S, S),
                       th().textDim, S, false);
    if (l.valuesShown > kDropRows) { // a thin bar at the right edge shows where the section stands
        const float track = l.listBottom - l.listTop, total = (float)l.valuesShown * rowH;
        overlay_->rect(x + w - 4 * S, l.listTop + track * dropScroll_ / total, 2 * S, track * track / total, th().textDim);
    }
    if (!dropEmpty_.empty())
        wrappedText(*overlay_, x + 12 * S, std::max(l.listBottom, l.listTop) + 4 * S, w - 24 * S, dropEmpty_, th().textDim, S * 0.9f);
}

// Script steps (test runs) for the open list: drop-search TEXT (as typed), drop-pick TEXT (the entry with this label
// or value; else the first containing it), drop-close
bool Editor::runDropScript(const std::vector<std::string>& w) {
    if (w[0] != "drop-open" && w[0] != "drop-search" && w[0] != "drop-pick" && w[0] != "drop-close") return false;
    std::string text;
    for (size_t i = 1; i < w.size(); ++i) text += (i > 1 ? " " : "") + w[i];
    if (w[0] == "drop-open") { // the list of the field with this id (e.g. "parent", "name Scene"), as a click on it
        openDropList(text);
    } else if (dropId_.empty()) {
        logInfo("Editor script: {} - no list is open", w[0]);
    } else if (w[0] == "drop-search") {
        dropSearch_ = text;
        dropEdit_.start(dropSearch_, 1e6f, s(), false); // (the caret at its end, as after typing)
        dropSearchChanged();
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
        if (found < 0) logInfo("Editor script: drop-pick - no entry \"{}\"", text);
        else chooseDropItem(dropItems_[(size_t)found]);
    }
    return true;
}
