#include "logic/ScreenLayout.h"

#include <algorithm>
#include <cmath>

namespace {
constexpr float kFar = 16384;      // units: no place or size of a rune is further
constexpr int   kMostCells = 100000;
constexpr float kBarWidth = 6, kBarRoom = 12; // units: the scroll bar, and what cells that share the width leave to it
constexpr float kShortestThumb = 24;          // units
constexpr float kJuts = 4;         // units a cell may jut out of a list and still show (the mark around a button)
constexpr float kGlide = 18;       // how fast a list glides to its place (1/s)
constexpr float kSlack = 0.5f;     // pixels: a list longer than its box by a rounding error does not scroll

float value(double v, float low, float high) { return std::isfinite(v) ? (float)std::clamp(v, (double)low, (double)high) : 0.0f; }
int   anchorOf(double v) { return std::clamp((int)std::lround(std::isfinite(v) ? v : 5.0), 1, 9); }
} // namespace

LayoutBox LayoutBox::cut(const LayoutBox& o) const {
    const float l = std::max(x, o.x), t = std::max(y, o.y);
    return {l, t, std::max(0.0f, std::min(x + w, o.x + o.w) - l), std::max(0.0f, std::min(y + h, o.y + o.h) - t)};
}

LayoutBox LayoutArea::place(double anchor, float x, float y, float w, float h) const {
    const int a = std::clamp((int)std::lround(std::isfinite(anchor) ? anchor : 7.0), 1, 9);
    const int column = (a - 1) % 3, row = (a - 1) / 3; // column 0 = left; row 0 = bottom
    return {left + (column == 0 ? x * scale : column == 1 ? (width - w) * 0.5f + x * scale : width - w - x * scale),
            top + (row == 2 ? y * scale : row == 1 ? (height - h) * 0.5f + y * scale : height - h - y * scale), w, h};
}

void ScreenLayout::begin(const LayoutArea& screen, const Pointer& pointer, bool goesOn) {
    screen_ = screen;
    pointer_ = pointer;
    // (a list in a cell that has scrolled out of sight keeps its place as long as the list around it is there)
    const auto shown = [&](uint64_t key) {
        return key != 0 && std::ranges::any_of(scrolls_, [&](const Scroll& s) { return s.key == key && s.seen; });
    };
    std::vector<Scroll> kept;
    if (goesOn)
        for (Scroll& s : scrolls_)
            if (s.seen || shown(s.outer)) kept.push_back(std::move(s));
    scrolls_ = std::move(kept);
    for (Scroll& s : scrolls_) s.seen = false;
    restart();
}

void ScreenLayout::restart() {
    blocks_.clear();
    bar_.reset();
    area_ = screen_;
}

void ScreenLayout::open(LogicFn fn, const double* in, double* out, uint32_t where, Widgets& widgets) {
    if (fn == LogicFn::ScreenArea) openArea(in, out);
    else if (fn == LogicFn::ScreenStrip) openStrip(in, out);
    else openGrid(in, out, where, widgets);
}

// x, y, width, height, anchor, scale, fit, padding (then the look of its ground) -> width, height
void ScreenLayout::openArea(const double* in, double* out) {
    Block block{.around = area_, .inside = area_};
    float grow = std::isfinite(in[5]) && in[5] > 0 ? value(in[5], 0.05f, 20) : 1.0f;
    const float w = value(in[2], 0, kFar) * area_.scale, h = value(in[3], 0, kFar) * area_.scale;
    if (in[6] != 0) { // smaller if there is not enough room
        if (w * grow > area_.width) grow = std::max(area_.width, 1.0f) / w;
        if (h * grow > area_.height) grow = std::max(area_.height, 1.0f) / h;
    }
    frame_ = area_.place(in[4], value(in[0], -kFar, kFar), value(in[1], -kFar, kFar), w > 0 ? w * grow : area_.width,
                         h > 0 ? h * grow : area_.height);
    LayoutArea& a = block.inside;
    a.scale = area_.scale * grow;
    const float padding = value(in[7], 0, kFar) * a.scale;
    a.left = frame_.x + padding, a.top = frame_.y + padding;
    a.width = std::max(0.0f, frame_.w - 2 * padding), a.height = std::max(0.0f, frame_.h - 2 * padding);
    out[0] = a.width / a.scale, out[1] = a.height / a.scale;
    blocks_.push_back(std::move(block));
}

// side, size, gap -> width, height
void ScreenLayout::openStrip(const double* in, double* out) {
    Block block{.around = area_, .inside = area_};
    LayoutArea &rest = block.around, &strip = block.inside;
    const int side = anchorOf(in[0]), row = (side - 1) / 3;
    const bool across = side != 4 && side != 6; // at the top or at the bottom: as wide as the area
    float&      room = across ? rest.height : rest.width;
    const float wanted = value(in[1], 0, kFar) * area_.scale;
    const float size = wanted > 0 ? std::min(wanted, room) : room;
    const float used = std::min(size + value(in[2], 0, kFar) * area_.scale, room);
    const bool  far = across ? row == 0 : side == 6; // at the bottom or at the right: the rest stays where it is
    (across ? strip.height : strip.width) = size;
    if (far) (across ? strip.top : strip.left) += room - size;
    else (across ? rest.top : rest.left) += used;
    room -= used;
    frame_ = {strip.left, strip.top, strip.width, strip.height};
    out[0] = strip.width / strip.scale, out[1] = strip.height / strip.scale;
    blocks_.push_back(std::move(block));
}

// A list inside a cell of another one is another list in every cell
uint64_t ScreenLayout::keyOf(uint32_t where) const {
    uint64_t key = where;
    for (const Block& b : blocks_)
        if (b.grid) key = (key ^ (uint64_t)b.cell) * 0x100000001B3ull + where;
    return key;
}

// x, y, width, height, anchor, count, columns, cell width, cell height, gap, gap between rows, alignment, scroll,
// shown cell -> number, width, height of a cell
void ScreenLayout::openGrid(const double* in, double* out, uint32_t where, Widgets& widgets) {
    uint64_t key = keyOf(where);
    if (in[12] != 0) // (run twice in a picture, e.g. in a building block used twice: another list each time)
        while (std::ranges::any_of(scrolls_, [&](const Scroll& list) { return list.seen && list.key == key; }))
            key = key * 0x100000001B3ull + 1;
    const float s = area_.scale;
    Block block{.around = area_, .inside = area_, .grid = true};
    const float w = value(in[2], 0, kFar) * s, h = value(in[3], 0, kFar) * s;
    block.box = frame_ = area_.place(in[4], value(in[0], -kFar, kFar), value(in[1], -kFar, kFar),
                                     w > 0 ? w : area_.width, h > 0 ? h : area_.height);
    const LayoutBox& box = block.box;
    block.count = (int)value(std::round(in[5]), 0, (float)kMostCells);
    const float gapX = value(in[9], 0, kFar) * s, gapY = in[10] >= 0 ? value(in[10], 0, kFar) * s : gapX;
    const float fixedW = value(in[7], 0, kFar) * s, fixedH = value(in[8], 0, kFar) * s;
    const int   asked = (int)value(std::round(in[6]), 0, (float)kMostCells);
    // No number of columns: as many as fit, or all of them in one row if they share the width
    block.columns = asked > 0 ? asked
                    : fixedW > 0 ? std::clamp((int)std::floor((box.w + gapX) / (fixedW + gapX) + 0.001f), 1, std::max(block.count, 1))
                                 : std::max(block.count, 1);
    const int   rows = (block.count + block.columns - 1) / block.columns;
    const bool  scrolls = in[12] != 0;
    auto shared = [](float room, float gap, int parts) { return std::max(0.0f, (room - gap * (float)(parts - 1)) / (float)parts); };
    block.cellW = fixedW > 0 ? fixedW : shared(box.w, gapX, block.columns);
    block.cellH = fixedH > 0 ? fixedH : scrolls ? block.cellW : shared(box.h, gapY, std::max(rows, 1));
    float content = std::max(0.0f, (float)rows * (block.cellH + gapY) - gapY);
    const bool over = scrolls && content > box.h + kSlack;
    if (over && fixedW <= 0) { // (room for the bar; cells as high as they are wide stay so)
        block.cellW = shared(box.w - kBarRoom * s, gapX, block.columns);
        if (fixedH <= 0) block.cellH = block.cellW, content = (float)rows * (block.cellH + gapY) - gapY;
    }
    block.pitchX = block.cellW + gapX, block.pitchY = std::max(block.cellH + gapY, 0.01f);
    const int align = anchorOf(in[11]), row = (align - 1) / 3;
    block.column = (align - 1) % 3;
    block.x = box.x;
    block.y = box.y + (over || row == 2 ? 0 : row == 1 ? (box.h - content) * 0.5f : box.h - content);
    block.last = block.count;
    block.start = widgets.count;
    if (scrolls) scrollGrid(block, key, content, in[13], widgets);
    out[0] = 0, out[1] = block.cellW / s, out[2] = block.cellH / s;
    blocks_.push_back(std::move(block));
}

void ScreenLayout::scrollGrid(Block& block, uint64_t key, float content, double show, Widgets& widgets) {
    const float s = block.around.scale, height = block.box.h;
    auto found = std::ranges::find(scrolls_, key, &Scroll::key);
    const bool fresh = found == scrolls_.end();
    if (fresh) found = scrolls_.insert(scrolls_.end(), Scroll{.key = key});
    Scroll& list = *found;
    block.scroll = (int)(found - scrolls_.begin());
    block.room = content > height + kSlack ? (content - height) / s : 0.0f;
    list.seen = true;

    // The widget the keys stood on in the last picture: which one of which cell
    const int focus = widgets.focus - widgets.count;
    block.focusBefore = widgets.focus;
    // (inside a cell of another list the numbers are only right in the cell that one has found the keys in)
    const auto outer = std::ranges::find_if(blocks_.rbegin(), blocks_.rend(), [](const Block& b) { return b.scroll >= 0; });
    list.outer = outer == blocks_.rend() ? 0 : scrolls_[(size_t)outer->scroll].key;
    const bool mine = !fresh && (outer == blocks_.rend() || outer->cell == outer->focusCell);
    if (mine && focus >= list.end) block.behind = focus - list.end;
    else if (mine && focus >= 0)
        for (const auto& [cell, first] : list.firsts)
            if (first <= focus) block.focusCell = cell, block.focusWidget = focus - first;
    if (block.focusCell > block.count) block.focusCell = block.count;

    const float pitch = block.pitchY / s, cell = block.cellH / s, seen = height / s;
    auto rowOf = [&](int number) { return (number - 1) / block.columns; };
    // Where the list may stand so that the cell is in sight (one higher than the list: so that it fills it)
    auto inSightAt = [&](int number) {
        const float top = (float)rowOf(number) * pitch, bottom = top + cell - seen;
        return std::pair{std::min(top, bottom), std::max(top, bottom)};
    };
    auto reveal = [&](int number) {
        const auto [low, high] = inSightAt(number);
        list.target = std::clamp(list.target, low, high);
    };
    if (std::isfinite(show) && show != list.show && block.count > 0) { // (still empty: once it has cells)
        list.show = show;
        if (show >= 1) reveal((int)std::min(show, (double)block.count));
    }
    const bool moved = block.focusCell != list.focusCell || block.focusWidget != list.focusWidget;
    if (widgets.byKeys && moved && block.focusCell > 0) reveal(block.focusCell);

    // The bar: the thumb is dragged, a click beside it brings it there
    if (block.room > 0) {
        const float thumb = std::max(kShortestThumb * s, height * height / content), way = std::max(height - thumb, 1.0f);
        const LayoutBox track{block.box.x + block.box.w - kBarWidth * s, block.box.y, kBarWidth * s, height};
        const bool inSight = !block.around.clipped || block.around.clip.holds(pointer_.x, pointer_.y);
        if (!pointer_.down && !pointer_.clicked) list.dragging = false;
        // (a little easier to hit than it looks)
        const LayoutBox hit{track.x - 3 * s, track.y, track.w + 6 * s, track.h};
        if (pointer_.clicked && inSight && hit.holds(pointer_.x, pointer_.y)) {
            const float at = pointer_.y - track.y - way * list.offset / block.room;
            list.dragging = true;
            list.grab = at >= 0 && at < thumb ? at : thumb * 0.5f;
        }
        block.barred = list.dragging || (inSight && hit.holds(pointer_.x, pointer_.y));
        if (list.dragging) list.offset = list.target = (pointer_.y - track.y - list.grab) / way * block.room;
    } else {
        list.dragging = false;
    }
    list.target = std::clamp(list.target, 0.0f, block.room);
    list.offset += (list.target - list.offset) * (fresh ? 1.0f : 1.0f - std::exp(-kGlide * std::clamp(pointer_.seconds, 0.0f, 0.25f)));
    if (std::abs(list.target - list.offset) * s < 0.5f) list.offset = list.target;
    list.offset = std::clamp(list.offset, 0.0f, block.room);

    // The cells that run: those in sight and a row beyond at each end, so the keys find the next one
    if (block.room > 0) {
        const int rows = rowOf(std::max(block.count, 1)) + 1;
        int first = (int)std::floor(list.offset / pitch) - 1, last = (int)std::floor((list.offset + seen) / pitch) + 1;
        const auto [low, high] = inSightAt(std::max(block.focusCell, 1));
        const bool arrives = list.target >= low - 0.5f && list.target <= high + 0.5f;
        if (block.focusCell > 0 && widgets.byKeys && arrives) { // (still on its way there)
            first = std::min(first, rowOf(block.focusCell) - 1), last = std::max(last, rowOf(block.focusCell) + 1);
        } else if (block.focusCell > 0) { // (scrolled away with the wheel: Enter must not press what nobody sees)
            // (the rows wholly in sight; between two rows of a very low list there is none: one of these two)
            const int top = std::min((int)std::ceil(list.offset / pitch - 0.01f), rows - 1);
            const int bottom = std::max((int)std::floor((list.offset + seen - cell) / pitch + 0.01f), 0);
            const int row = std::clamp(rowOf(block.focusCell), std::min(top, bottom), std::max(top, bottom));
            block.focusCell = std::min(row * block.columns + (block.focusCell - 1) % block.columns + 1, block.count);
        }
        first = std::clamp(first, 0, rows - 1), last = std::clamp(last, first, rows - 1);
        block.cell = first * block.columns;
        block.last = std::min((last + 1) * block.columns, block.count);
        block.y -= std::round(list.offset * s); // (whole pixels: text stays sharp)
    }
    list.focusCell = block.focusCell, list.focusWidget = block.focusWidget;
    list.firsts.clear();
}

// Puts area_ to the place of the cell the block is at
void ScreenLayout::cellArea(const Block& block) {
    const int   index = block.cell - 1, column = index % block.columns, row = index / block.columns;
    // (a row with fewer cells is aligned by itself)
    const int   inRow = std::min(block.columns, block.count - row * block.columns);
    const float free = block.box.w - ((float)inRow * block.pitchX - (block.pitchX - block.cellW));
    area_ = block.around;
    area_.left = block.x + (block.column == 0 ? 0 : block.column == 1 ? free * 0.5f : free) + (float)column * block.pitchX;
    area_.top = block.y + (float)row * block.pitchY;
    area_.width = block.cellW, area_.height = block.cellH;
    area_.barred = area_.barred || block.barred;
    if (block.scroll >= 0 && block.room > 0) {
        const float juts = kJuts * area_.scale;
        const LayoutBox seen{block.box.x - juts, block.box.y - juts, block.box.w + 2 * juts, block.box.h + 2 * juts};
        area_.clip = area_.clipped ? area_.clip.cut(seen) : seen;
        area_.clipped = true;
    }
}

int ScreenLayout::next(Widgets& widgets) {
    if (blocks_.empty()) return 0;
    Block& block = blocks_.back();
    if (block.cell >= block.last) {
        const LayoutArea around = block.around;
        if (block.scroll >= 0) endGrid(block, widgets);
        blocks_.pop_back();
        area_ = around;
        return 0;
    }
    ++block.cell;
    if (!block.grid) {
        area_ = block.inside;
        return 1;
    }
    cellArea(block);
    if (block.scroll >= 0) {
        scrolls_[(size_t)block.scroll].firsts.emplace_back(block.cell, widgets.count - block.start);
        if (block.cell == block.focusCell && widgets.focus == block.focusBefore) // (a click just now has chosen another)
            block.focusBefore = widgets.focus = widgets.count + block.focusWidget;
    }
    return block.cell;
}

void ScreenLayout::endGrid(Block& block, Widgets& widgets) {
    Scroll& list = scrolls_[(size_t)block.scroll];
    list.end = widgets.count - block.start;
    if (block.behind >= 0 && widgets.focus == block.focusBefore) widgets.focus = widgets.count + block.behind;
    if (block.room <= 0) return;
    const float s = block.around.scale, height = block.box.h, content = block.room * s + height;
    const bool  inSight = !block.around.clipped || block.around.clip.holds(pointer_.x, pointer_.y);
    if (pointer_.wheel != 0 && inSight && block.box.holds(pointer_.x, pointer_.y)) {
        // A row per notch - several low ones, only a part of a very high one
        const float pitch = block.pitchY / s, step = std::min(pitch * std::max(1.0f, std::ceil(40.0f / pitch)), 120.0f);
        list.target = std::clamp(list.target - pointer_.wheel * step, 0.0f, block.room);
        pointer_.wheel = 0; // (a list around this one stays)
    }
    const float thumb = std::max(kShortestThumb * s, height * height / content), way = std::max(height - thumb, 1.0f);
    const LayoutBox track{block.box.x + block.box.w - kBarWidth * s, block.box.y, kBarWidth * s, height};
    bar_ = Bar{track, {track.x, track.y + way * list.offset / block.room, track.w, thumb},
               list.dragging || (inSight && track.holds(pointer_.x, pointer_.y))};
}
