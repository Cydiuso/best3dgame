// The editor: drawing the ground of pixels of a map in 2D - its tools (brush, line, shape, filling, smoothing,
// roughening, selecting, cleaning up), their preview and cursor, their keys, their rows in the inspector and their
// steps of --script. What a tool does to the pixels: world/PixelEdit.h
#include "editor/Editor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <istream>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

namespace {
// The tools in the order of Editor::GroundTool: two rows of four
struct ToolInfo {
    const char* script; // in --script
    const char* name;
    const char* hint;
    Icon        icon;
    char        key;
    bool        sized; // has a size (a ring round the mouse)
};
const ToolInfo kTools[] = {
    {"brush", trKey("Brush"), trKey("Brush (B): drag to paint  ·  Shift: add or erase the other way  ·  [ ] or Ctrl+wheel: size"), Icon::GroundBrush, 'B', true},
    {"line", trKey("Line##ground"), trKey("Line (L): drag from end to end, or click both  ·  Shift: the other way  ·  [ ]: thickness"), Icon::GroundLine, 'L', true},
    {"shape", trKey("Shape##ground"), trKey("Shape (P): click the corners  ·  first corner or Enter: close  ·  Backspace: one back"), Icon::GroundShape, 'P', false},
    {"fill", trKey("Fill"), trKey("Fill (F): a closed hollow is filled, land is repainted  ·  Shift: erase the whole piece"), Icon::GroundFill, 'F', false},
    {"smooth", trKey("Smooth"), trKey("Smooth (S): drag along an edge: steps and spikes go, notches close  ·  [ ]: size"), Icon::GroundSmooth, 'S', true},
    {"rough", trKey("Roughen"), trKey("Roughen (R): drag along an edge to break it like rock  ·  [ ]: size"), Icon::GroundRough, 'R', true},
    {"select", trKey("Select##ground"), trKey("Select (M): frame or click a piece  ·  drag: move (Ctrl: copy)  ·  Shift: add  ·  Del"), Icon::GroundSelect, 'M', false},
    {"clean", trKey("Clean up"), trKey("Clean up (C): the crumbs are marked  ·  Enter: take them away"), Icon::GroundClean, 'C', false},
};
constexpr float kSizes[] = {0.125f, 0.25f, 0.375f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f, 2.5f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f};
constexpr float kMinSize = 0.125f, kMaxSize = 8.0f; // m
constexpr float kClose = 10;                        // screen units around the first corner that close a shape

// What a pixel of a preview is: the colour of its fill and of its border
enum Mark : uint8_t { kNone, kAdd, kErase, kRepaint, kChosen };
constexpr uint32_t kFillColor[] = {0, 0x6CE07080, 0xF0503C88, 0xF0C04878, 0x58B8FF68};
constexpr uint32_t kEdgeColor[] = {0, 0xB8FFB0F0, 0xFF9080F0, 0xFFE090F0, 0xD8F0FFF0};

// Draws the marks of the pixels c0..c1 x r0..r1 of the ground that are in view: runs of one mark as one rectangle,
// their border stronger. Seen from far, one sample stands for several pixels
template <class F>
void drawMarks(Overlay& overlay, const FlatView& view, const PixelGround& g, float left, float top, float right, float bottom,
               int c0, int r0, int c1, int r1, F&& mark) {
    const float size = g.pixelSize();
    const float onScreen = view.screenX(g.left + size) - view.screenX(g.left);
    const int   step = onScreen >= 1.0f ? 1 : (int)std::ceil(1.0f / std::max(onScreen, 0.01f));
    c0 = std::max({c0, g.colOf(view.planeX(left)), 0}), c1 = std::min(c1, g.colOf(view.planeX(right)));
    r0 = std::max({r0, g.rowOf(view.planeY(top)), 0}), r1 = std::min(r1, g.rowOf(view.planeY(bottom)));
    if (c1 < c0 || r1 < r0) return;
    const int columns = (c1 - c0) / step + 1;
    std::vector<uint8_t> above((size_t)columns, kNone), here((size_t)columns), below((size_t)columns);
    auto read = [&](std::vector<uint8_t>& row, int r) {
        for (int i = 0; i < columns; ++i) row[(size_t)i] = r > r1 ? (uint8_t)kNone : mark(c0 + i * step, r);
    };
    auto x = [&](int i) { return std::round(view.screenX(g.left + (float)std::min(c0 + i * step, c1 + 1) * size)); };
    auto y = [&](int r) { return std::round(view.screenY(g.top() - (float)std::min(r, r1 + 1) * size)); };
    const float line = std::max(1.0f, std::round(std::min(onScreen * (float)step, 2.0f)));
    read(here, r0);
    for (int r = r0; r <= r1; r += step) {
        read(below, r + step);
        const float yt = y(r), yb = y(r + step);
        for (int i = 0; i < columns;) {
            const uint8_t m = here[(size_t)i];
            int end = i + 1;
            while (end < columns && here[(size_t)end] == m) ++end;
            if (m != kNone) {
                const float xl = x(i), xr = x(end);
                overlay.rect(xl, yt, xr - xl, yb - yt, kFillColor[m]);
                overlay.rect(xl, yt, line, yb - yt, kEdgeColor[m]);
                overlay.rect(xr - line, yt, line, yb - yt, kEdgeColor[m]);
                for (const auto& [other, at] : {std::pair{&above, yt}, std::pair{&below, yb - line}})
                    for (int k = i; k < end;) { // the parts of the run with no neighbour of the same mark
                        if ((*other)[(size_t)k] == m) {
                            ++k;
                            continue;
                        }
                        int last = k + 1;
                        while (last < end && (*other)[(size_t)last] != m) ++last;
                        overlay.rect(x(k), at, x(last) - x(k), line, kEdgeColor[m]);
                        k = last;
                    }
            }
            i = end;
        }
        above.swap(here);
        here.swap(below);
    }
}
} // namespace

void Editor::chooseGroundTool(GroundTool tool) {
    ground_.tool = tool;
    ground_.points.clear();
    ground_.lineStarted = ground_.down = false;
    ground_.drag = GroundEdit::Drag::None;
    ground_.previewKey.clear();
    tool_ = Tool::Sculpt;
    placing_.clear();
}

int Editor::groundPaint() const {
    const int count = (int)scene_->ground.materials.size();
    const bool erase = ground_.erase != window_->input().isKeyHeld(VK_SHIFT);
    return erase || count == 0 ? 0 : std::clamp(ground_.material, 1, count);
}

void Editor::groundApply(const pixeledit::Patch& patch) {
    PixelGround& g = scene_->ground;
    const bool kept = ground_.selectionOf == g.changes();
    if (!pixeledit::apply(g, patch)) return;
    if (kept) ground_.selectionOf = g.changes();
    changed_ = true; // (undo: one step - the history waits until the button is up)
}

void Editor::groundStroke(const Vec3& from, const Vec3& to) {
    const PixelGround& g = scene_->ground;
    const float r = ground_.radius;
    switch (ground_.tool) {
    case GroundTool::Smooth: groundApply(pixeledit::smooth(g, from.x, from.y, to.x, to.y, r, ground_.strength)); break;
    case GroundTool::Rough:
        if (ground_.before.width() == g.width() && ground_.before.height() == g.height())
            groundApply(pixeledit::roughen(ground_.before, from.x, from.y, to.x, to.y, r, ground_.rockSize, 7));
        break;
    default: groundApply(pixeledit::stroke(g, from.x, from.y, to.x, to.y, r, groundPaint())); break;
    }
}

void Editor::groundFill(const Vec3& at) {
    const PixelGround& g = scene_->ground;
    pixeledit::Patch patch;
    const int paint = groundPaint(), col = g.colOf(at.x), row = g.rowOf(at.y);
    switch (pixeledit::flood(g, col, row, paint, patch)) {
    case pixeledit::Fill::Done: groundApply(patch); break;
    case pixeledit::Fill::Open:
        if (paint != 0) say(tr("Open to the sky: only a closed hollow can be filled"), 3);
        break;
    case pixeledit::Fill::TooLarge: say(tr("This hollow is too large to fill"), 3); break;
    case pixeledit::Fill::Outside: break;
    }
}

pixeledit::Patch Editor::groundShape(const Vec3* mouse) const {
    std::vector<PixelGround::OutlinePoint> points = ground_.points;
    if (mouse) points.push_back({mouse->x, mouse->y, !ground_.curved});
    for (PixelGround::OutlinePoint& p : points) p.corner = !ground_.curved;
    return pixeledit::shape(scene_->ground, points, groundPaint(), ground_.edge, 11);
}

void Editor::closeGroundShape() {
    if (ground_.points.size() < 3) {
        say(tr("A shape needs three corners"), 3);
        return;
    }
    groundApply(groundShape(nullptr));
    ground_.points.clear();
    ground_.previewKey.clear();
}

void Editor::groundSelect(const Vec3& from, const Vec3& to, bool add) {
    const PixelGround& g = scene_->ground;
    const float screen = std::hypot(to.x - from.x, to.y - from.y) * FlatView::kPixelsPerMeter * flatCamera_.pixels;
    pixeledit::Mask found =
        screen < 4 ? pixeledit::piece(g, g.colOf(to.x), g.rowOf(to.y))
                   : pixeledit::solidIn(g, g.colOf(std::min(from.x, to.x)), g.rowOf(std::max(from.y, to.y)),
                                        g.colOf(std::max(from.x, to.x)), g.rowOf(std::min(from.y, to.y)));
    ground_.selection = add ? pixeledit::united(ground_.selection, found) : std::move(found);
    ground_.selectionOf = g.changes();
    ground_.previewKey.clear();
}

void Editor::groundMove(int dx, int dy, bool copy) {
    const pixeledit::Mask& selection = ground_.selection;
    if (selection.empty() || (dx == 0 && dy == 0)) return;
    const PixelGround& g = scene_->ground;
    const pixeledit::Piece piece = pixeledit::lift(g, selection);
    const int x = selection.x0 + dx, y = selection.y0 + dy;
    const pixeledit::Patch patch = pixeledit::place(g, piece, x, y, copy ? nullptr : &selection);
    ground_.selection = pixeledit::maskOf(piece, x, y);
    ground_.selectionOf = g.changes();
    groundApply(patch);
    ground_.previewKey.clear();
}

void Editor::groundMirror() {
    const pixeledit::Mask& selection = ground_.selection;
    if (selection.empty()) return;
    const PixelGround& g = scene_->ground;
    const pixeledit::Piece piece = pixeledit::mirrored(pixeledit::lift(g, selection));
    const pixeledit::Patch patch = pixeledit::place(g, piece, selection.x0, selection.y0, &selection);
    ground_.selection = pixeledit::maskOf(piece, selection.x0, selection.y0);
    ground_.selectionOf = g.changes();
    groundApply(patch);
}

void Editor::groundDeleteSelection() {
    if (ground_.selection.empty()) return;
    groundApply(pixeledit::place(scene_->ground, {}, 0, 0, &ground_.selection));
    ground_.selection = {};
}

void Editor::groundCopy() {
    if (ground_.selection.empty()) return;
    ground_.clipboard = pixeledit::lift(scene_->ground, ground_.selection);
    say(tr("Copied - Ctrl+V puts it where the mouse is, also in another scene"), 3);
}

void Editor::groundPaste(const Vec3& at) {
    if (ground_.clipboard.empty()) return;
    const PixelGround& g = scene_->ground;
    const int x = g.colOf(at.x) - ground_.clipboard.w / 2, y = g.rowOf(at.y) - ground_.clipboard.h / 2;
    chooseGroundTool(GroundTool::Select);
    const pixeledit::Patch patch = pixeledit::place(g, ground_.clipboard, x, y);
    ground_.selection = pixeledit::maskOf(ground_.clipboard, x, y);
    ground_.selectionOf = g.changes();
    groundApply(patch);
}

void Editor::groundRemoveCrumbs() {
    const PixelGround& g = scene_->ground;
    const float perM2 = (float)(g.pixelsPerMeter() * g.pixelsPerMeter());
    int pieces = 0;
    const pixeledit::Patch patch = pixeledit::crumbs(g, (int)std::lround(ground_.crumbArea * perM2), &pieces);
    groundApply(patch);
    ground_.previewKey.clear();
    say(trn("{} crumb taken away", "{} crumbs taken away", pieces), 3);
}

void Editor::resizeGroundBrush(int steps) {
    int at = 0;
    while (at + 1 < (int)std::size(kSizes) && kSizes[at] < ground_.radius - 0.01f) ++at;
    if (steps > 0 && kSizes[at] > ground_.radius + 0.01f) --steps; // (between two steps: the next one up is this one)
    ground_.radius = kSizes[std::clamp(at + steps, 0, (int)std::size(kSizes) - 1)];
}

std::string Editor::groundHint() const {
    if (scene_->ground.empty()) return tr("Add a ground of pixels in the inspector  ·  Esc: back to selecting");
    return tr(kTools[(int)ground_.tool].hint);
}

void Editor::updateGroundKeys() {
    const Input& in = window_->input();
    const bool ctrl = in.isKeyHeld(VK_CONTROL), shift = in.isKeyHeld(VK_SHIFT);
    const bool selecting = ground_.tool == GroundTool::Select;
    if (ground_.selectionOf != scene_->ground.changes()) ground_.selection = {}; // (undone, another scene ...)
    if (in.wasKeyPressed(VK_ESCAPE)) { // the thing begun first, then the selection, then the tool
        if (ground_.drag != GroundEdit::Drag::None || (ground_.down && ground_.tool == GroundTool::Line) || ground_.lineStarted) {
            ground_.drag = GroundEdit::Drag::None;
            ground_.down = ground_.lineStarted = false;
        } else if (!ground_.points.empty()) {
            ground_.points.clear();
        } else if (!ground_.selection.empty()) {
            ground_.selection = {};
        } else {
            tool_ = Tool::Select;
        }
        return;
    }
    Vec3 at;
    if (ctrl) {
        if (in.wasKeyPressed('C')) groundCopy();
        if (in.wasKeyPressed('X')) groundCopy(), groundDeleteSelection();
        if (in.wasKeyPressed('V') && flatPoint(at)) groundPaste(at);
        if (in.wasKeyPressed('D') && !ground_.selection.empty()) // beside it
            groundMove(ground_.selection.x0 + 2 * ground_.selection.w + 4 <= scene_->ground.width() ? ground_.selection.w + 4
                                                                                                   : -ground_.selection.w - 4,
                       0, true);
        if (in.wasKeyPressed('A')) {
            chooseGroundTool(GroundTool::Select);
            ground_.selection = pixeledit::solidIn(scene_->ground, 0, 0, scene_->ground.width() - 1, scene_->ground.height() - 1);
            ground_.selectionOf = scene_->ground.changes();
        }
        return;
    }
    for (int i = 0; i < (int)std::size(kTools); ++i)
        if (in.wasKeyPressed(kTools[i].key)) chooseGroundTool((GroundTool)i);
    if (in.wasKeyPressed('X')) ground_.erase = !ground_.erase;
    // Size: the signs as typed (on every keyboard layout); else their keys (where text comes only into fields)
    int steps = 0;
    for (const char c : in.typedText()) steps += c == ']' || c == '+' ? 1 : c == '[' || c == '-' ? -1 : 0;
    if (in.typedText().empty())
        steps += (in.wasKeyPressed(VK_OEM_6) || in.wasKeyPressed(VK_OEM_PLUS) ? 1 : 0) -
                 (in.wasKeyPressed(VK_OEM_4) || in.wasKeyPressed(VK_OEM_MINUS) ? 1 : 0);
    if (steps != 0) resizeGroundBrush(steps);
    if (in.wasKeyPressed(VK_BACK) && !ground_.points.empty()) ground_.points.pop_back();
    if (in.wasKeyPressed(VK_RETURN)) {
        if (ground_.tool == GroundTool::Shape) closeGroundShape();
        if (ground_.tool == GroundTool::Clean) groundRemoveCrumbs();
    }
    if (selecting) {
        if (in.wasKeyPressed(VK_DELETE)) groundDeleteSelection();
        const int stride = shift ? 8 : 1;
        const int dx = (in.wasKeyPressed(VK_RIGHT) ? stride : 0) - (in.wasKeyPressed(VK_LEFT) ? stride : 0);
        const int dy = (in.wasKeyPressed(VK_DOWN) ? stride : 0) - (in.wasKeyPressed(VK_UP) ? stride : 0);
        if (dx || dy) groundMove(dx, dy, false);
    }
}

void Editor::updateGround() {
    const Input& in = window_->input();
    PixelGround& g = scene_->ground;
    if (g.empty()) return;
    if (ground_.selectionOf != g.changes()) ground_.selection = {};
    const bool over = overViewport();
    if (over && in.isKeyHeld(VK_CONTROL) && in.wheel() != 0) resizeGroundBrush(in.wheel() > 0 ? 1 : -1);
    Vec3 at;
    if (!flatPoint(at)) return;
    const GroundTool tool = ground_.tool;
    if (over && in.wasMouseClicked()) {
        ui_->focus(-1);
        switch (tool) {
        case GroundTool::Brush:
        case GroundTool::Smooth:
        case GroundTool::Rough:
            if (tool == GroundTool::Rough) ground_.before = g;
            ground_.down = true;
            ground_.last = at;
            ground_.lastPass = time_;
            groundStroke(at, at);
            break;
        case GroundTool::Line:
            if (ground_.lineStarted) {
                groundApply(pixeledit::stroke(g, ground_.start.x, ground_.start.y, at.x, at.y, ground_.radius, groundPaint()));
                ground_.lineStarted = false;
            } else {
                ground_.start = at;
                ground_.down = true;
            }
            break;
        case GroundTool::Shape: {
            const FlatView view = flatView();
            if (ground_.points.size() >= 3 &&
                std::hypot(view.screenX(ground_.points[0].x) - in.mouseX(), view.screenY(ground_.points[0].y) - in.mouseY()) <
                    kClose * s())
                closeGroundShape();
            else if (ground_.points.size() < PixelGround::kOutlinePoints)
                ground_.points.push_back({at.x, at.y, !ground_.curved});
            break;
        }
        case GroundTool::Fill: groundFill(at); break;
        case GroundTool::Select:
            ground_.down = true;
            ground_.start = at;
            ground_.copy = in.isKeyHeld(VK_CONTROL);
            ground_.drag = !in.isKeyHeld(VK_SHIFT) && ground_.selection.at(g.colOf(at.x), g.rowOf(at.y)) ? GroundEdit::Drag::Move
                                                                                                       : GroundEdit::Drag::Frame;
            break;
        default: break;
        }
        return;
    }
    if (!ground_.down) return;
    if (in.isMouseDown()) { // held: the stroke goes on
        const float moved = std::hypot(at.x - ground_.last.x, at.y - ground_.last.y);
        if (tool == GroundTool::Brush) {
            if (moved > 0) groundStroke(ground_.last, at), ground_.last = at;
        } else if (tool == GroundTool::Smooth || tool == GroundTool::Rough) {
            if (moved >= ground_.radius * 0.35f || time_ - ground_.lastPass >= 0.1) {
                groundStroke(ground_.last, at);
                ground_.last = at;
                ground_.lastPass = time_;
            }
        }
        return;
    }
    ground_.down = false;
    if (tool == GroundTool::Line) {
        const float screen = std::hypot(at.x - ground_.start.x, at.y - ground_.start.y) * FlatView::kPixelsPerMeter * flatCamera_.pixels;
        if (screen < 4) ground_.lineStarted = true; // only a click: the next one ends the line
        else groundApply(pixeledit::stroke(g, ground_.start.x, ground_.start.y, at.x, at.y, ground_.radius, groundPaint()));
    } else if (tool == GroundTool::Select) {
        if (ground_.drag == GroundEdit::Drag::Frame) groundSelect(ground_.start, at, in.isKeyHeld(VK_SHIFT));
        else if (ground_.drag == GroundEdit::Drag::Move)
            groundMove(g.colOf(at.x) - g.colOf(ground_.start.x), g.rowOf(at.y) - g.rowOf(ground_.start.y), ground_.copy);
        ground_.drag = GroundEdit::Drag::None;
    }
    ground_.before = {};
}

void Editor::drawGround(const FlatView& view) {
    const Input& in = window_->input();
    const PixelGround& g = scene_->ground;
    const float S = s(), x0 = viewLeft(), y0 = viewTop(), x1 = viewRight(), y1 = viewBottom();
    if (ground_.selectionOf != g.changes()) ground_.selection = {};
    Vec3 at{};
    const bool mouse = overViewport() && flatPoint(at);
    const GroundTool tool = ground_.tool;
    const ToolInfo& info = kTools[(int)tool];
    const int paint = groundPaint(), col = mouse ? g.colOf(at.x) : -1, row = mouse ? g.rowOf(at.y) : -1;
    const float perM2 = (float)(g.pixelsPerMeter() * g.pixelsPerMeter());

    // What the tool would do here: made anew only when something it comes from is another
    std::string key = std::format("{} {} {} {:.3f} {} {} {} {} {} {} {:.2f} {:.2f} {} {:.2f}", (int)tool, paint, g.changes(),
                                  ground_.radius, ground_.points.size(), ground_.lineStarted, ground_.down, mouse,
                                  ground_.start.x, ground_.strength, ground_.rockSize, ground_.edge, ground_.curved,
                                  ground_.crumbArea);
    const bool filled = tool == GroundTool::Fill && mouse && ground_.previewKey.starts_with(key + "|") &&
                        ground_.preview.at(col, row) != pixeledit::kKeep; // (the same piece or hollow)
    if (tool != GroundTool::Clean) key += std::format("| {} {}", col, row);
    if (!filled && key != ground_.previewKey) {
        ground_.previewKey = key;
        ground_.preview = {};
        ground_.filled = pixeledit::Fill::Done;
        if (tool == GroundTool::Clean) {
            ground_.preview = pixeledit::crumbs(g, (int)std::lround(ground_.crumbArea * perM2), &ground_.crumbs);
        } else if (mouse) {
            const float r = ground_.radius;
            switch (tool) {
            case GroundTool::Brush:
                if (!ground_.down) ground_.preview = pixeledit::stroke(g, at.x, at.y, at.x, at.y, r, paint);
                break;
            case GroundTool::Line: {
                const Vec3 from = ground_.down || ground_.lineStarted ? ground_.start : at;
                ground_.preview = pixeledit::stroke(g, from.x, from.y, at.x, at.y, r, paint);
                break;
            }
            case GroundTool::Smooth:
                if (!ground_.down) ground_.preview = pixeledit::smooth(g, at.x, at.y, at.x, at.y, r, ground_.strength);
                break;
            case GroundTool::Rough:
                if (!ground_.down) ground_.preview = pixeledit::roughen(g, at.x, at.y, at.x, at.y, r, ground_.rockSize, 7);
                break;
            case GroundTool::Shape:
                if (ground_.points.size() >= 2) ground_.preview = groundShape(&at);
                break;
            case GroundTool::Fill:
                if (ground_.refusedOf == g.changes() && ground_.refused.at(col, row)) {
                    ground_.filled = ground_.refusal;
                    break;
                }
                ground_.filled = pixeledit::flood(g, col, row, paint, ground_.preview, pixeledit::kFillLimit, &ground_.refused);
                ground_.refusal = ground_.filled, ground_.refusedOf = g.changes();
                break;
            default: break;
            }
        }
    }

    Overlay& o = *overlay_;
    const pixeledit::Patch& p = ground_.preview;
    const uint8_t* cells = g.mapPixels().data();
    if (!p.empty())
        drawMarks(o, view, g, x0, y0, x1, y1, p.x0, p.y0, p.x0 + p.w - 1, p.y0 + p.h - 1, [&](int c, int r) -> uint8_t {
            const uint8_t v = p.at(c, r);
            if (v == pixeledit::kKeep) return kNone;
            const uint8_t was = cells[(size_t)r * (size_t)g.width() + (size_t)c];
            return v == was ? kNone : !was ? kAdd : !v ? kErase : kRepaint;
        });
    if (tool == GroundTool::Select) {
        const pixeledit::Mask& sel = ground_.selection;
        const bool moving = ground_.drag == GroundEdit::Drag::Move && mouse;
        const int dx = moving ? col - g.colOf(ground_.start.x) : 0, dy = moving ? row - g.rowOf(ground_.start.y) : 0;
        if (!sel.empty()) {
            if (moving && !ground_.copy) // where it was: taken away
                drawMarks(o, view, g, x0, y0, x1, y1, sel.x0, sel.y0, sel.x0 + sel.w - 1, sel.y0 + sel.h - 1,
                          [&](int c, int r) -> uint8_t { return sel.at(c, r) && !sel.at(c - dx, r - dy) ? kErase : kNone; });
            drawMarks(o, view, g, x0, y0, x1, y1, sel.x0 + dx, sel.y0 + dy, sel.x0 + dx + sel.w - 1, sel.y0 + dy + sel.h - 1,
                      [&](int c, int r) -> uint8_t { return sel.at(c - dx, r - dy) ? kChosen : kNone; });
        }
        if (ground_.drag == GroundEdit::Drag::Frame && mouse) {
            const float ax = view.screenX(ground_.start.x), ay = view.screenY(ground_.start.y);
            o.outline(std::min(ax, in.mouseX()), std::min(ay, in.mouseY()), std::abs(in.mouseX() - ax),
                      std::abs(in.mouseY() - ay), std::max(1.0f, std::round(S)), 0xD8F0FFFF);
        }
    }
    if (tool == GroundTool::Shape && !ground_.points.empty()) { // its corners and the line through them
        std::vector<std::pair<float, float>> corners;
        for (const PixelGround::OutlinePoint& pt : ground_.points) corners.emplace_back(view.screenX(pt.x), view.screenY(pt.y));
        auto dotted = [&](std::pair<float, float> a, std::pair<float, float> b) {
            const float length = std::hypot(b.first - a.first, b.second - a.second);
            const int dots = std::min((int)(length / (4 * S)), 600);
            for (int i = 0; i <= dots; ++i) {
                const float t = dots ? (float)i / (float)dots : 0.0f;
                o.rect(a.first + (b.first - a.first) * t - S, a.second + (b.second - a.second) * t - S, 2 * S, 2 * S, 0xFFFFFFE0);
            }
        };
        for (size_t i = 0; i + 1 < corners.size(); ++i) dotted(corners[i], corners[i + 1]);
        if (mouse) dotted(corners.back(), {in.mouseX(), in.mouseY()});
        for (size_t i = 0; i < corners.size(); ++i) {
            const float half = (i == 0 && corners.size() >= 3 ? 6.0f : 3.5f) * S; // (the first: a click there closes)
            o.rect(corners[i].first - half - 1, corners[i].second - half - 1, 2 * half + 2, 2 * half + 2, 0x000000C0);
            o.rect(corners[i].first - half, corners[i].second - half, 2 * half, 2 * half, i == 0 ? 0xFFD870FF : 0xFFFFFFFF);
        }
    }

    // The cursor: the ring of its size, the icon of the tool and what a click does
    if (!mouse) return;
    const uint32_t color = tool == GroundTool::Smooth ? 0x90C8FFF0 : tool == GroundTool::Rough ? 0xFFC060F0
                           : tool == GroundTool::Select || tool == GroundTool::Clean ? 0xE8F4FFF0
                           : paint == 0 ? 0xFF8070F0 : 0xFFFFFFF0;
    float reach = 0;
    if (info.sized) {
        const float r = ground_.radius * FlatView::kPixelsPerMeter * flatCamera_.pixels;
        reach = std::min(r * 0.72f, 90 * S);
        const int dots = std::clamp((int)(r * 0.9f), 16, 160);
        const float d = std::max(2.0f, std::round(1.5f * S));
        for (int i = 0; i < dots; ++i) {
            const float a = (float)i * 2.0f * kPi / (float)dots;
            const float px = in.mouseX() + r * std::cos(a), py = in.mouseY() + r * std::sin(a);
            if (px < x0 || px > x1 || py < y0 || py > y1) continue;
            o.rect(px - d * 0.5f - 1, py - d * 0.5f - 1, d + 2, d + 2, 0x00000090);
            o.rect(px - d * 0.5f, py - d * 0.5f, d, d, color);
        }
        o.rect(in.mouseX() - S, in.mouseY() - S, 2 * S, 2 * S, color);
    }
    std::string note;
    if (info.sized) note = std::format("{:g} m", ground_.radius);
    if (tool == GroundTool::Clean) note = trn("{} crumb", "{} crumbs", ground_.crumbs);
    if (tool == GroundTool::Fill && ground_.filled == pixeledit::Fill::Open && paint != 0) note = tr("open - no hollow");
    if (tool == GroundTool::Fill && ground_.filled == pixeledit::Fill::TooLarge) note = tr("too large");
    if (paint == 0 && (tool == GroundTool::Brush || tool == GroundTool::Line || tool == GroundTool::Shape || tool == GroundTool::Fill))
        note = note.empty() ? tr("Erase") : trf("Erase  {}", note);
    if (tool == GroundTool::Select && ground_.drag == GroundEdit::Drag::Move) note = ground_.copy ? tr("Copy##ground") : tr("Move");
    const float textW = note.empty() ? 0 : Overlay::textWidth(note, S * 0.9f) + 4 * S;
    const float boxW = iconSize() + textW + 8 * S, boxH = iconSize() + 6 * S;
    const float bx = std::min(in.mouseX() + reach + 10 * S, x1 - boxW - 2), by = std::min(in.mouseY() + reach + 8 * S, y1 - boxH - 2);
    o.rect(bx, by, boxW, boxH, 0x101418D0);
    icon(info.icon, bx + 4 * S, by + 3 * S, color);
    if (!note.empty()) o.text(bx + iconSize() + 8 * S, by + (boxH - Overlay::lineHeight(S * 0.9f)) * 0.5f, note, 0xFFFFFFFF, S * 0.9f);
}

void Editor::addFlatGround() {
    PixelGround& g = scene_->ground;
    const std::vector<std::string>& images = projectImages();
    g.materials = {{images.empty() ? std::string() : images.front(), {}}};
    const float left = std::floor(flatCamera_.x - 32.0f);
    g.reframe(left, 0.0f, 64 * g.pixelsPerMeter(), 16 * g.pixelsPerMeter());
    for (int r = 12 * g.pixelsPerMeter(); r < g.height(); ++r) // its bottom 4 m solid, to paint on
        for (int c = 0; c < g.width(); ++c) g.setMaterial(c, r, 1);
    ground_.material = 1;
    markChanged(false);
}

void Editor::flatGroundRows(float x, float& y, float w) {
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    PixelGround& g = scene_->ground;
    const Input& in = window_->input();
    overlay_->text(x, y, tr("Ground of pixels"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    if (g.empty()) {
        y += wrappedText(*overlay_, x, y, w,
                         tr("Terrain of materials instead of blocks: figures walk up and down its slopes, blows and the "
                            "rules dig holes into it. The map has none yet."),
                         th().textDim, S * 0.9f) + gap;
        if (ui_->button(tr("Add ground"), x, y, w, rowH)) addFlatGround();
        y += rowH + gap;
        return;
    }
    // The tools: their icon over a short name
    constexpr int kColumns = 4;
    const float cell = std::floor((w - (kColumns - 1) * 2 * S) / kColumns), cellH = iconSize() + 22 * S;
    for (int i = 0; i < (int)std::size(kTools); ++i) {
        const ToolInfo& t = kTools[i];
        const float cx = x + (float)(i % kColumns) * (cell + 2 * S), cy = y + (float)(i / kColumns) * (cellH + 2 * S);
        const bool chosen = ground_.tool == (GroundTool)i;
        if (ui_->button("", cx, cy, cell, cellH)) chooseGroundTool((GroundTool)i);
        if (chosen) overlay_->rect(cx, cy + cellH - std::max(2.0f, 2 * S), cell, std::max(2.0f, 2 * S), th().accent);
        const uint32_t color = chosen ? th().accent : th().text;
        iconCentered(t.icon, cx + cell * 0.5f, cy + 4 * S + iconSize() * 0.5f, color);
        const std::string& name = tr(t.name);
        const float scale = S * std::min(0.85f, 0.85f * (cell - 4 * S) / std::max(1.0f, Overlay::textWidth(name, S * 0.85f)));
        overlay_->text(cx + (cell - Overlay::textWidth(name, scale)) * 0.5f, cy + cellH - 3 * S - Overlay::lineHeight(scale), name, color, scale);
        if (in.mouseX() >= cx && in.mouseX() < cx + cell && in.mouseY() >= cy && in.mouseY() < cy + cellH) panelHint_ = tr(t.hint);
    }
    y += 2 * (cellH + 2 * S) + gap;

    const GroundTool tool = ground_.tool;
    auto toggleRow = [&](const std::string& a, const std::string& b, bool second) -> int { // two buttons, one chosen
        const float half = std::floor((w - 2 * S) * 0.5f);
        int picked = -1;
        if (ui_->button(a, x, y, half, rowH)) picked = 0;
        if (ui_->button(b, x + half + 2 * S, y, half, rowH)) picked = 1;
        overlay_->rect(x + (second ? half + 2 * S : 0), y + rowH - std::max(2.0f, 2 * S), half, std::max(2.0f, 2 * S), th().accent);
        y += rowH + gap;
        return picked;
    };
    auto note = [&](const std::string& text) { y += wrappedText(*overlay_, x, y, w, text, th().textDim, S * 0.9f) + gap; };
    const bool paints = tool == GroundTool::Brush || tool == GroundTool::Line || tool == GroundTool::Shape || tool == GroundTool::Fill;
    if (paints) {
        const bool erasing = ground_.erase != (in.isKeyHeld(VK_SHIFT) && overViewport()); // (shows the Shift key too)
        if (const int picked = toggleRow(tr("Add##ground"), tr("Erase"), erasing); picked >= 0) ground_.erase = picked == 1;
        const int count = (int)g.materials.size();
        if (count > 0) {
            ground_.material = std::clamp(ground_.material, 1, count);
            const std::string& fill = g.materials[(size_t)ground_.material - 1].fill;
            const std::string name = fill.empty() ? trf("Material {}", ground_.material) : trf("{}: {}", ground_.material, fill);
            if (const int step = ui_->choice(tr("Material##ground"), name, x, y, w, rowH, ground_.material - 1, count); step != 0)
                ground_.material = std::clamp(ground_.material + step, 1, count);
            y += rowH + gap;
        }
    }
    if (kTools[(int)tool].sized) {
        ui_->slider(tool == GroundTool::Line ? tr("Thickness") : tr("Size##brush"), ground_.radius, kMinSize, kMaxSize,
                    std::format("{:g} m", ground_.radius), x, y, w, 40 * S, 0.125f);
        y += 40 * S + gap;
    }
    switch (tool) {
    case GroundTool::Shape: {
        if (const int picked = toggleRow(tr("Corners"), tr("Curved"), ground_.curved); picked >= 0) ground_.curved = picked == 1;
        ui_->slider(tr("Rough edge"), ground_.edge, 0.0f, 1.0f, ground_.edge > 0 ? std::format("{:g} m", ground_.edge) : tr("off"),
                    x, y, w, 40 * S, 0.125f);
        y += 40 * S + gap;
        if (!ground_.points.empty()) {
            const float half = std::floor((w - 2 * S) * 0.5f);
            if (ui_->button(tr("Close the shape"), x, y, half, rowH)) closeGroundShape();
            if (ui_->button(tr("Cancel"), x + half + 2 * S, y, half, rowH)) ground_.points.clear();
            y += rowH + gap;
        }
        break;
    }
    case GroundTool::Smooth: {
        static const char* kStrengths[] = {trKey("light##smoothing"), trKey("medium##smoothing"), trKey("strong##smoothing")};
        if (const int step = ui_->choice(tr("Strength"), tr(kStrengths[ground_.strength]), x, y, w, rowH, ground_.strength, 3); step != 0)
            ground_.strength = std::clamp(ground_.strength + step, 0, 2);
        y += rowH + gap;
        break;
    }
    case GroundTool::Rough:
        ui_->slider(tr("Jagged"), ground_.rockSize, 0.125f, 2.0f, std::format("{:g} m", ground_.rockSize), x, y, w, 40 * S, 0.125f);
        y += 40 * S + gap;
        break;
    case GroundTool::Select: {
        if (ground_.selection.empty()) {
            note(tr("Frame a part or click a piece. Ctrl+A: all of it."));
            break;
        }
        const float half = std::floor((w - 2 * S) * 0.5f);
        if (ui_->button(tr("Mirror"), x, y, half, rowH)) groundMirror();
        if (ui_->button(tr("Duplicate"), x + half + 2 * S, y, half, rowH))
            groundMove(ground_.selection.x0 + 2 * ground_.selection.w + 4 <= g.width() ? ground_.selection.w + 4
                                                                                        : -ground_.selection.w - 4,
                       0, true);
        y += rowH + 2 * S;
        if (ui_->button(tr("Delete##ground"), x, y, half, rowH)) groundDeleteSelection();
        if (ui_->button(tr("Deselect"), x + half + 2 * S, y, half, rowH)) ground_.selection = {};
        y += rowH + gap;
        break;
    }
    case GroundTool::Clean: {
        ui_->slider(tr("Smaller than"), ground_.crumbArea, 0.25f, 20.0f, std::format("{:g} m\xC2\xB2", ground_.crumbArea), x, y, w,
                    40 * S, 0.25f);
        y += 40 * S + gap;
        const std::string label = ground_.crumbs ? trn("Take away {} crumb", "Take away {} crumbs", ground_.crumbs) : tr("No crumbs");
        if (ui_->button(label, x, y, w, rowH) && ground_.crumbs) groundRemoveCrumbs();
        y += rowH + gap;
        break;
    }
    default: break;
    }
    if (sceneIsPlan()) note(tr("Only its shape goes into the match: the rules put it into the map of the project."));
    y += gap;

    // Where it lies and how large it is (m; growing keeps what is painted, shrinking cuts it off)
    overlay_->text(x, y, tr("Size of the ground"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    float left = g.left, bottom = g.bottom;
    float width = (float)g.width() * g.pixelSize(), height = (float)g.height() * g.pixelSize();
    bool  moved = false;
    moved |= ui_->slider(tr("Left edge"), left, -512.0f, 512.0f, std::format("{:.0f} m", left), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    moved |= ui_->slider(tr("Bottom edge"), bottom, -64.0f, 64.0f, std::format("{:.0f} m", bottom), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    const float maxW = (float)PixelGround::kMaxWidth * g.pixelSize(), maxH = (float)PixelGround::kMaxHeight * g.pixelSize();
    moved |= ui_->slider(tr("Width"), width, 4.0f, maxW, std::format("{:.0f} m", width), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    moved |= ui_->slider(tr("Height"), height, 2.0f, maxH, std::format("{:.0f} m", height), x, y, w, 40 * S, 1.0f);
    y += 40 * S + gap;
    if (moved) {
        g.reframe(left, bottom, (int)std::lround(width * g.pixelsPerMeter()), (int)std::lround(height * g.pixelsPerMeter()));
        changed_ = true;
    }
    // Its materials: the picture that fills each (repeated) and the one that grows where air is above it
    const std::vector<std::string>& images = projectImages();
    for (size_t i = 0; i < g.materials.size(); ++i) {
        PixelGround::Material& m = g.materials[i];
        overlay_->text(x, y, trf("Material {}", i + 1), th().text, S, true, FontStyle::Bold);
        y += 20 * S;
        bool changed = pickName(tr("Picture"), m.fill, images, tr("(a plain colour)").c_str(), x, y, w,
                                std::format("ground fill {}", i), "images " + project_.name);
        changed |= pickName(tr("Grows on top"), m.top, images, tr("(nothing)").c_str(), x, y, w,
                            std::format("ground top {}", i), "images " + project_.name);
        if (ui_->checkbox(tr("Cannot be dug"), m.hard, x, y, w, rowH, m.hard ? tr("hard") : tr("diggable"))) {
            m.hard = !m.hard;
            changed = true;
        }
        y += rowH + gap;
        if (!m.hard) { // (2: the first blow only cracks it - stone)
            if (const int step = ui_->choice(tr("Blows to dig"), std::to_string(m.hits), x, y, w, rowH, m.hits - 1,
                                             PixelGround::kMaxHits);
                step != 0) {
                m.hits = std::clamp(m.hits + step, 1, PixelGround::kMaxHits);
                changed = true;
            }
            y += rowH + gap;
        }
        if (changed) {
            g.materialsChanged();
            markChanged(false);
        }
    }
    if (images.empty())
        note(tr("Pictures are the images in the folder \"images\" of the project (PNG, or a pixel picture "
                ".pix as text; 8 pixels are 1 m, at most 1024 pixels a side)."));
    if ((int)g.materials.size() < PixelGround::kMaxMaterials && ui_->button(tr("+ Material"), x, y, w, rowH)) {
        g.materials.push_back({images.empty() ? std::string() : images.front(), {}});
        ground_.material = (int)g.materials.size();
        g.materialsChanged();
        markChanged(false);
    }
    y += rowH + gap;
    if (ui_->button(tr("Remove the ground"), x, y, w, rowH)) {
        g.materials.clear();
        g.resize(0, 0);
        markChanged(false);
    }
    y += rowH + gap;
}

// ---------------------------------------------------------------------------------------------------------------------
// --script (positions in m of the plane, sizes in m): ground-tool [NAME], ground-add, ground-size LEFT BOTTOM WIDTH
// HEIGHT, ground-material N FILL|- [TOP|-], ground-hard N 0|1, ground-hits N K, ground-paint X Y RADIUS MATERIAL (one
// dab), ground-mode add|erase, ground-pick N, ground-option size|strength|jagged|edge|curved|crumbs VALUE,
// ground-stroke X Y [X Y ...] (the chosen tool along this way), ground-line X0 Y0 X1 Y1, ground-point X Y,
// ground-close, ground-fill X Y, ground-select X0 Y0 X1 Y1 [add] (the same point twice: the piece there), ground-move DX
// DY, ground-copy DX DY, ground-mirror, ground-delete, ground-clipboard copy|paste [X Y], ground-clean [apply], ground-load
// ---------------------------------------------------------------------------------------------------------------------
bool Editor::groundScript(const std::string& cmd, std::istream& in) {
    PixelGround& g = scene_->ground;
    const auto started = std::chrono::steady_clock::now();
    const uint64_t before = g.changes();
    if (cmd == "ground-tool") { // the tool "Paint ground" (its rows in the inspector), with NAME one of its tools
        std::string name;
        in >> name;
        for (int i = 0; i < (int)std::size(kTools); ++i)
            if (name == kTools[i].script) ground_.tool = (GroundTool)i;
        chooseGroundTool(ground_.tool);
    } else if (cmd == "ground-add") { // like the button "Add ground"
        addFlatGround();
    } else if (cmd == "ground-size") {
        float l = 0, b = 0, w = 0, h = 0;
        in >> l >> b >> w >> h;
        g.reframe(l, b, (int)std::lround(w * g.pixelsPerMeter()), (int)std::lround(h * g.pixelsPerMeter()));
        markChanged(false);
    } else if (cmd == "ground-material") { // picture(s) of material N (one more: a new one)
        size_t n = 0;
        std::string fill, top;
        in >> n >> fill >> top;
        if (n == g.materials.size() + 1 && (int)n <= PixelGround::kMaxMaterials) g.materials.push_back({});
        if (n >= 1 && n <= g.materials.size()) {
            g.materials[n - 1].fill = fill == "-" ? std::string() : fill;
            g.materials[n - 1].top = top == "-" ? std::string() : top;
            g.materialsChanged();
            markChanged(false);
        }
    } else if (cmd == "ground-hard" || cmd == "ground-hits") {
        size_t n = 0;
        int value = 1;
        in >> n >> value;
        if (n >= 1 && n <= g.materials.size()) {
            if (cmd == "ground-hard") g.materials[n - 1].hard = value != 0;
            else g.materials[n - 1].hits = std::clamp(value, 1, PixelGround::kMaxHits);
            markChanged(false);
        }
    } else if (cmd == "ground-paint") {
        float x = 0, y = 0, r = 1;
        int m = 1;
        in >> x >> y >> r >> m;
        groundApply(pixeledit::stroke(g, x, y, x, y, r, m));
    } else if (cmd == "ground-mode") {
        std::string mode;
        in >> mode;
        ground_.erase = mode == "erase";
    } else if (cmd == "ground-pick") {
        in >> ground_.material;
    } else if (cmd == "ground-option") {
        std::string name;
        float value = 0;
        in >> name >> value;
        if (name == "size") ground_.radius = std::clamp(value, kMinSize, kMaxSize);
        else if (name == "strength") ground_.strength = std::clamp((int)value, 0, 2);
        else if (name == "jagged") ground_.rockSize = std::clamp(value, 0.125f, 2.0f);
        else if (name == "edge") ground_.edge = std::clamp(value, 0.0f, 1.0f);
        else if (name == "curved") ground_.curved = value != 0;
        else if (name == "crumbs") ground_.crumbArea = std::clamp(value, 0.25f, 20.0f);
    } else if (cmd == "ground-stroke") {
        Vec3 from{}, to{};
        if (!(in >> from.x >> from.y)) return true;
        if (ground_.tool == GroundTool::Rough) ground_.before = g;
        groundStroke(from, from);
        while (in >> to.x >> to.y) groundStroke(from, to), from = to;
        ground_.before = {};
    } else if (cmd == "ground-line") {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        in >> x0 >> y0 >> x1 >> y1;
        groundApply(pixeledit::stroke(g, x0, y0, x1, y1, ground_.radius, groundPaint()));
    } else if (cmd == "ground-point") {
        Vec3 at{};
        in >> at.x >> at.y;
        ground_.points.push_back({at.x, at.y, !ground_.curved});
    } else if (cmd == "ground-close") {
        closeGroundShape();
    } else if (cmd == "ground-fill") {
        Vec3 at{};
        in >> at.x >> at.y;
        groundFill(at);
    } else if (cmd == "ground-select") {
        Vec3 a{}, b{};
        std::string add;
        in >> a.x >> a.y >> b.x >> b.y >> add;
        chooseGroundTool(GroundTool::Select);
        groundSelect(a, b, add == "add");
        logInfo("Editor: {} pixels selected", ground_.selection.count());
    } else if (cmd == "ground-move" || cmd == "ground-copy") {
        float dx = 0, dy = 0; // m, up is positive
        in >> dx >> dy;
        groundMove((int)std::lround(dx * (float)g.pixelsPerMeter()), -(int)std::lround(dy * (float)g.pixelsPerMeter()),
                   cmd == "ground-copy");
    } else if (cmd == "ground-mirror") {
        groundMirror();
    } else if (cmd == "ground-delete") {
        groundDeleteSelection();
    } else if (cmd == "ground-clipboard") {
        std::string what;
        Vec3 at{};
        in >> what >> at.x >> at.y;
        if (what == "copy") groundCopy();
        else groundPaste(at);
    } else if (cmd == "ground-clean") {
        std::string apply;
        in >> apply;
        chooseGroundTool(GroundTool::Clean);
        int pieces = 0;
        pixeledit::crumbs(g, (int)std::lround(ground_.crumbArea * (float)(g.pixelsPerMeter() * g.pixelsPerMeter())), &pieces);
        ground_.crumbs = pieces;
        logInfo("Editor: {} crumbs", pieces);
        if (apply == "apply") groundRemoveCrumbs();
    } else {
        return false;
    }
    logInfo("Editor: {} {} in {:.1f} ms{}", cmd, g.changes() != before ? "changed the ground" : "done", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count(),
            undo_.empty() ? std::string() : std::format(" (undo steps {}, the last {} bytes of pixels)", undo_.size(), undo_.back().ground.bytes()));
    return true;
}
