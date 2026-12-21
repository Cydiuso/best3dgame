// Comments on the logic canvas – see Editor.h and logic/LogicGraph.h (LogicComment).
//
// A comment is a frame with a title around nodes that belong together ("Wave ends", "Reward"); it only helps reading
// a large rune – the compiler does not know it. On the canvas it lies below links and nodes:
//   C                    a comment around the selected nodes (none selected: at the mouse), its title ready to type
//   click on the title   selects it (the inspector shows title, color, delete); a second click soon after renames it
//   drag the title       moves it with every node and comment that lies in it entirely
//   drag the corner      at the bottom right: its size
//   Del                  deletes the comment, its nodes stay; Ctrl+C/X/D take the comment with its nodes
#include <algorithm>
#include <cfloat>
#include <cmath>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "editor/ui/EditorLayout.h"
#include "platform/Keys.h"

using namespace logic_ui;

namespace {
constexpr double kRenameClick = 0.45; // s between two clicks on a title that rename it
constexpr float  kCornerGrab = 14;    // units: square at the bottom right that resizes
constexpr float  kMargin = 30;        // units around the nodes a new comment encloses

std::string commentKey(uint32_t id) { return "comment " + std::to_string(id); }
float       toGrid(float value) { return std::round(value / kGridStep) * kGridStep; }

uint32_t commentColor(const EditorTheme& theme, uint8_t color) {
    return color >= 1 && color <= 8 ? kRowColors[color - 1] : theme.textDim;
}
} // namespace

std::vector<uint32_t> Editor::nodesInComment(const LogicComment& comment) const {
    const LogicGraph& graph = logicGraph();
    std::vector<uint32_t> inside;
    const ConnectedInputs connected(graph);
    for (const LogicNode& node : graph.nodes) {
        if (node.x < comment.x || node.y < comment.y || node.x > comment.x + comment.w || node.y > comment.y + comment.h)
            continue; // (outside it whatever its size: no layout needed)
        const NodeLayout l = layoutOf(graph, node, &connected);
        if (node.x >= comment.x && node.y >= comment.y && node.x + l.w <= comment.x + comment.w &&
            node.y + std::max(l.h, kHeadH) <= comment.y + comment.h)
            inside.push_back(node.id);
    }
    return inside;
}

// The comment whose title (or corner at the bottom right) lies under the mouse; of several the smallest – it lies on top
uint32_t Editor::commentAt(const CanvasFrame& c, float mx, float my, bool& corner) const {
    const float ux = logicX_ + (mx - c.x0) / c.z, uy = logicY_ + (my - c.y0) / c.z; // the mouse in canvas units
    uint32_t found = 0;
    float    area = FLT_MAX;
    for (const LogicComment& comment : logicGraph().comments) {
        if (ux < comment.x || ux > comment.x + comment.w || uy < comment.y || uy > comment.y + comment.h) continue;
        const bool atCorner = ux > comment.x + comment.w - kCornerGrab && uy > comment.y + comment.h - kCornerGrab;
        if (!atCorner && uy > comment.y + kCommentHeadH) continue; // (its body is empty canvas: a frame starts there)
        if (comment.w * comment.h >= area) continue;
        area = comment.w * comment.h;
        found = comment.id;
        corner = atCorner;
    }
    return found;
}

void Editor::grabComment(uint32_t id) {
    commentCarry_.clear();
    commentCarryComments_.clear();
    const LogicGraph& graph = logicGraph();
    const LogicComment* comment = graph.findComment(id);
    if (!comment) return;
    commentCarry_ = nodesInComment(*comment);
    for (const LogicComment& other : graph.comments)
        if (other.id != id && other.x >= comment->x && other.y >= comment->y && other.x + other.w <= comment->x + comment->w &&
            other.y + other.h <= comment->y + comment->h)
            commentCarryComments_.push_back(other.id);
}

void Editor::moveComment(float dx, float dy, bool done) {
    LogicGraph& graph = logicGraph();
    auto move = [&](float& x, float& y) {
        x += dx;
        y += dy;
        if (done) x = toGrid(x), y = toGrid(y);
    };
    if (LogicComment* comment = graph.findComment(commentSelected_)) move(comment->x, comment->y);
    for (uint32_t id : commentCarryComments_)
        if (LogicComment* other = graph.findComment(id)) move(other->x, other->y);
    for (uint32_t id : commentCarry_)
        if (LogicNode* node = graph.find(id)) move(node->x, node->y);
    if (done) projectDirty_ = true;
}

void Editor::resizeComment(float dx, float dy, bool done) {
    LogicComment* comment = logicGraph().findComment(commentSelected_);
    if (!comment) return;
    comment->w = std::max(kCommentMinW, comment->w + dx);
    comment->h = std::max(kCommentMinH, comment->h + dy);
    if (done) {
        comment->w = toGrid(comment->w);
        comment->h = toGrid(comment->h);
        projectDirty_ = true;
    }
}

void Editor::addComment() {
    if (runeOpen_.empty()) return;
    LogicGraph& graph = logicGraph();
    const float z = kZooms[logicZoom_] * s();
    float x, y, w = 320, h = 200;
    if (const std::vector<uint32_t> ids = selectedNodes(); !ids.empty()) { // around them, the title strip above
        float left = FLT_MAX, top = FLT_MAX, right = -FLT_MAX, bottom = -FLT_MAX;
        const ConnectedInputs connected(graph);
        for (uint32_t id : ids) {
            const LogicNode& node = *graph.find(id);
            const NodeLayout l = layoutOf(graph, node, &connected);
            left = std::min(left, node.x), top = std::min(top, node.y);
            right = std::max(right, node.x + l.w), bottom = std::max(bottom, node.y + std::max(l.h, kHeadH));
        }
        x = left - kMargin, y = top - kMargin - kCommentHeadH;
        w = right - left + 2 * kMargin, h = bottom - top + 2 * kMargin + kCommentHeadH;
    } else { // at the mouse if it points at the canvas, otherwise into the visible section
        const Input& in = window_->input();
        const bool over = in.mouseX() >= logicView_[0] && in.mouseX() < logicView_[2] && in.mouseY() >= logicView_[1] &&
                          in.mouseY() < logicView_[3];
        const float px = over ? in.mouseX() : logicView_[0] + (logicView_[2] - logicView_[0]) * 0.3f;
        const float py = over ? in.mouseY() : logicView_[1] + (logicView_[3] - logicView_[1]) * 0.3f;
        x = logicX_ + (px - logicView_[0]) / z, y = logicY_ + (py - logicView_[1]) / z;
    }
    const uint32_t id = graph.addComment(toGrid(x), toGrid(y), toGrid(w), toGrid(h), tr("Comment"));
    selectNodes({});
    commentSelected_ = id;
    variableSelected_ = -1;
    projectDirty_ = true;
    beginRename(commentKey(id), graph.findComment(id)->text); // its title is typed right away
}

void Editor::deleteComment(uint32_t id) {
    std::erase_if(logicGraph().comments, [&](const LogicComment& c) { return c.id == id; });
    if (commentSelected_ == id) commentSelected_ = 0;
    projectDirty_ = true;
}

// Below links and nodes; large ones first, so a comment inside another lies on top of it
void Editor::drawLogicComments(const CanvasFrame& c) {
    LogicGraph& graph = logicGraph();
    if (graph.comments.empty()) return;
    const float S = s(), text = kZooms[logicZoom_] * S, line = std::max(1.0f, std::round(S));
    std::vector<uint32_t> order;
    for (const LogicComment& comment : graph.comments) order.push_back(comment.id);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        const LogicComment *ca = graph.findComment(a), *cb = graph.findComment(b);
        return ca->w * ca->h > cb->w * cb->h;
    });
    // (the overlay does not clip: every rectangle is cut to the canvas here)
    auto clipped = [&](float x, float y, float w, float h, uint32_t color) {
        const float left = std::max(x, c.x0), top = std::max(y, c.y0), right = std::min(x + w, c.x1), bottom = std::min(y + h, c.y1);
        if (right > left && bottom > top) overlay_->rect(left, top, right - left, bottom - top, color);
    };
    for (uint32_t id : order) {
        LogicComment& comment = *graph.findComment(id);
        const float x = c.x0 + (comment.x - logicX_) * c.z, y = c.y0 + (comment.y - logicY_) * c.z;
        const float w = comment.w * c.z, h = comment.h * c.z, head = kCommentHeadH * c.z;
        if (x > c.x1 || x + w < c.x0 || y > c.y1 || y + h < c.y0) continue;
        const bool     selected = commentSelected_ == id;
        const uint32_t color = commentColor(th(), comment.color) & 0xFFFFFF00u;
        clipped(x, y, w, h, color | 0x1C);
        clipped(x, y, w, head, color | 0x78);
        const float    edge = selected ? std::max(2.0f, 2 * S) : line;
        const uint32_t edgeColor = selected ? th().accent : color | 0xA0;
        clipped(x, y, w, edge, edgeColor);
        clipped(x, y + h - edge, w, edge, edgeColor);
        clipped(x, y, edge, h, edgeColor);
        clipped(x + w - edge, y, edge, h, edgeColor);
        // The corner that resizes: a small mark at the bottom right
        const float grip = 8 * c.z;
        clipped(x + w - grip - edge, y + h - grip - edge, grip, grip, selected ? th().accent : color | 0xA0);
        // Title – or the field to type it
        const bool titleVisible = y >= c.y0 && y + head <= c.y1 && x + 8 * c.z >= c.x0;
        const std::string key = commentKey(id);
        if (renaming(key)) {
            std::string typed;
            const float fx = std::max(x + 3 * c.z, c.x0 + 2 * S), fw = std::min(std::max(w - 6 * c.z, 120 * S), c.x1 - fx - 2 * S);
            if (renameField(key, fx, std::clamp(y + 2 * c.z, c.y0, c.y1 - kRowH * S), fw, std::max(head - 4 * c.z, kRowH * S), typed) &&
                typed != comment.text) {
                comment.text = typed;
                projectDirty_ = true;
            }
        } else if (titleVisible) {
            const float room = std::min(x + w, c.x1) - (x + 8 * c.z) - 8 * c.z;
            if (room > 20 * S)
                overlay_->text(x + 8 * c.z, y + (head - Overlay::lineHeight(text)) * 0.5f, fitText(comment.text, room, text, FontStyle::Bold),
                              th().text, text, true, FontStyle::Bold);
        }
    }
}

// The selected comment in the inspector of the logic workspace
void Editor::drawCommentInspector(float x, float& y, float w) {
    LogicGraph& graph = logicGraph();
    LogicComment* comment = graph.findComment(commentSelected_);
    if (!comment) return;
    const float S = s(), rowH = kRowH * S, gap = 6 * S;
    const Input& in = window_->input();
    overlay_->text(x, y, tr("Comment"), th().accent, S, true, FontStyle::Bold);
    y += 22 * S;
    const std::string before = comment->text;
    ui_->textField(tr("Title"), comment->text, 60, x, y, w, rowH, 60 * S);
    if (comment->text != before) projectDirty_ = true;
    y += rowH + gap;
    // Color: neutral and the colors of the rows in the list of the objects
    overlay_->text(x, y + (rowH - Overlay::lineHeight(S)) * 0.5f, tr("Color"), th().textDim, S);
    const float box = 16 * S, step = box + 4 * S, boxesX = x + 60 * S;
    for (int i = 0; i <= 8; ++i) {
        const float bx = boxesX + (float)i * step, by = y + (rowH - box) * 0.5f;
        if (bx + box > x + w) break;
        overlay_->rect(bx, by, box, box, commentColor(th(), (uint8_t)i));
        if (comment->color == i) overlay_->outline(bx - 2 * S, by - 2 * S, box + 4 * S, box + 4 * S, std::max(1.0f, 2 * S), th().text);
        if (!dividerBusy() && in.wasMouseClicked() && in.mouseX() >= bx && in.mouseX() < bx + box && in.mouseY() >= by &&
            in.mouseY() < by + box && comment->color != i) {
            comment->color = (uint8_t)i;
            projectDirty_ = true;
        }
    }
    y += rowH + gap;
    overlay_->text(x, y, fitText(trn("{} node in it", "{} nodes in it", (long long)nodesInComment(*comment).size()), w, S),
                  th().textDim, S);
    y += 22 * S;
    y += wrappedText(*overlay_, x, y, w,
                     tr("Drag its title to move it with the nodes in it, the corner at the bottom right to resize it; "
                        "click the title twice to rename it. The match does not know comments."),
                     th().textDim, S * 0.9f) + gap;
    if (ui_->button(tr("Duplicate with its nodes (Ctrl+D)"), x, y, w, rowH)) {
        duplicateNodes();
        return; // (the comments have moved in memory)
    }
    y += rowH + gap;
    if (ui_->button(tr("Delete the comment (Del)"), x, y, w, rowH)) deleteComment(commentSelected_);
    y += rowH + gap;
}

// Script steps (--script): comment X Y W H [TEXT] (a new one, selected), comment-around [TEXT] (around the selected
// nodes), select-comment NO, comment-color NO 0..8, delete-comment NO
bool Editor::runCommentScript(const std::vector<std::string>& w) {
    LogicGraph& graph = logicGraph();
    auto words = [&](size_t from) {
        std::string text;
        for (size_t i = from; i < w.size(); ++i) text += (i > from ? " " : "") + w[i];
        return text;
    };
    auto number = [&](size_t i) { return i < w.size() ? std::strtof(w[i].c_str(), nullptr) : 0.0f; };
    if (w[0] == "comment" && w.size() >= 5) {
        selectNodes({});
        commentSelected_ = graph.addComment(number(1), number(2), number(3), number(4), w.size() > 5 ? words(5) : tr("Comment"));
        projectDirty_ = true;
    } else if (w[0] == "comment-around") {
        addComment();
        renameKey_.clear(); // (a script does not type the title)
        if (LogicComment* comment = graph.findComment(commentSelected_); comment && w.size() > 1) comment->text = words(1);
    } else if (w[0] == "select-comment" && w.size() > 1) {
        selectNodes({});
        commentSelected_ = graph.findComment((uint32_t)number(1)) ? (uint32_t)number(1) : 0;
    } else if (w[0] == "comment-color" && w.size() > 2) {
        if (LogicComment* comment = graph.findComment((uint32_t)number(1))) {
            comment->color = (uint8_t)std::clamp((int)number(2), 0, 8);
            projectDirty_ = true;
        }
    } else if (w[0] == "delete-comment" && w.size() > 1) {
        deleteComment((uint32_t)number(1));
    } else {
        return false;
    }
    return true;
}
