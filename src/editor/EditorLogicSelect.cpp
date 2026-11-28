// Several nodes at once on the logic canvas, and copying them – see Editor.h.
//
// logicSelected_ is the node the inspector shows, logicAlso_ the others selected with it: Shift or Ctrl + click adds or
// removes one, a frame dragged on empty canvas selects what it touches, Ctrl+A all. Dragging one of them moves all,
// Del deletes all, Ctrl+D duplicates them with the links among them.
// Copied nodes (Ctrl+C, Ctrl+X) are a small graph of their own – the nodes, the links among them and the variables
// they name – whose text (the format of a .rune file) goes to the clipboard of the system: Ctrl+V pastes them at the
// mouse, also into another rune, another project or another editor window. Nodes that do not belong on the side of
// the rune (a camera node in the rules of a match) stay out; variables the rune does not have yet come along.
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <sstream>

#include "core/Log.h"
#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/EditorLogicDetail.h"
#include "platform/Keys.h"

using namespace logic_ui;

namespace {
constexpr std::string_view kNodeClipMark = "# best3dgame nodes\n"; // first line of copied nodes in the clipboard
constexpr float            kDuplicateShift = 30;                    // units a duplicate lies beside its source

float toGrid(float value) { return std::round(value / kGridStep) * kGridStep; }
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// Selection
// ---------------------------------------------------------------------------------------------------------------------
// (the others only count while the node they were selected with is still the one shown: code that selects a single
// node – a click on an error, a new node – sets logicSelected_ alone and need not know about them)
bool Editor::nodeSelected(uint32_t id) const {
    if (id == 0) return false;
    return id == logicSelected_ || (logicAlsoFor_ == logicSelected_ && std::ranges::find(logicAlso_, id) != logicAlso_.end());
}

std::vector<uint32_t> Editor::selectedNodes() const {
    std::vector<uint32_t> ids;
    const LogicGraph& graph = logicGraph();
    if (logicAlsoFor_ == logicSelected_)
        for (uint32_t id : logicAlso_)
            if (id != logicSelected_ && graph.find(id) && std::ranges::find(ids, id) == ids.end()) ids.push_back(id);
    if (graph.find(logicSelected_)) ids.push_back(logicSelected_);
    return ids;
}

void Editor::selectNodes(const std::vector<uint32_t>& ids) {
    logicAlso_ = ids;
    logicSelected_ = 0;
    if (!logicAlso_.empty()) { // the last one is the one the inspector shows
        logicSelected_ = logicAlso_.back();
        logicAlso_.pop_back();
        variableSelected_ = -1;
    }
    logicAlsoFor_ = logicSelected_;
}

void Editor::toggleNode(uint32_t id) {
    std::vector<uint32_t> ids = selectedNodes();
    if (const auto it = std::ranges::find(ids, id); it != ids.end()) ids.erase(it);
    else ids.push_back(id);
    selectNodes(ids);
}

void Editor::showNode(uint32_t id) {
    std::vector<uint32_t> ids = selectedNodes();
    std::erase(ids, id);
    ids.push_back(id);
    selectNodes(ids);
}

void Editor::deleteSelectedNodes() {
    const std::vector<uint32_t> ids = selectedNodes();
    if (ids.empty()) return;
    for (uint32_t id : ids) logicGraph().remove(id);
    selectNodes({});
    projectChanged();
}

// ---------------------------------------------------------------------------------------------------------------------
// Copies
// ---------------------------------------------------------------------------------------------------------------------
LogicGraph Editor::nodeClipOf(const std::vector<uint32_t>& ids) const {
    const LogicGraph& graph = logicGraph();
    LogicGraph clip;
    for (const LogicNode& node : graph.nodes) { // (in the order of the graph, whatever the order they were clicked in)
        if (std::ranges::find(ids, node.id) == ids.end()) continue;
        if (!node.param.empty() && !clip.variable(node.param))
            if (const LogicVariable* variable = graph.variable(node.param)) clip.variables.push_back(*variable);
        clip.nodes.push_back(node);
    }
    for (const LogicLink& link : graph.links)
        if (clip.find(link.from) && clip.find(link.to)) clip.links.push_back(link);
    return clip;
}

std::vector<uint32_t> Editor::insertNodeClip(const LogicGraph& clip, float x, float y, int& leftOut) {
    LogicGraph& graph = logicGraph();
    const Rune* rune = project_.findRune(runeOpen_);
    const NodeDomain side = rune ? rune->side() : NodeDomain::Match;
    float left = FLT_MAX, top = FLT_MAX;
    for (const LogicNode& node : clip.nodes) left = std::min(left, node.x), top = std::min(top, node.y);
    std::vector<std::pair<uint32_t, uint32_t>> numbers; // number in the clip -> number in the rune
    std::vector<uint32_t> made;
    leftOut = 0;
    for (const LogicNode& node : clip.nodes) {
        const NodeDef* def = findNodeDef(node.type);
        if (!def || !nodeFits(*def, side)) { // (the compiler would refuse it: nodeDomainError)
            ++leftOut;
            continue;
        }
        if (!node.param.empty() && !graph.variable(node.param)) { // its variable comes along
            const LogicVariable* variable = clip.variable(node.param);
            if (!variable) {
                ++leftOut;
                continue;
            }
            graph.variables.push_back(*variable);
        }
        const uint32_t id = graph.add(node.type, toGrid(x + node.x - left), toGrid(y + node.y - top), node.param);
        if (!id) continue;
        if (LogicNode* copy = graph.find(id); copy->values.size() == node.values.size()) copy->values = node.values;
        numbers.push_back({node.id, id});
        made.push_back(id);
    }
    auto numberOf = [&](uint32_t id) {
        for (const auto& [from, to] : numbers)
            if (from == id) return to;
        return 0u;
    };
    for (const LogicLink& link : clip.links)
        if (const uint32_t from = numberOf(link.from), to = numberOf(link.to); from && to)
            graph.connect({.from = from, .to = to, .fromPin = link.fromPin, .toPin = link.toPin, .exec = link.exec});
    return made;
}

void Editor::copyNodes() {
    const std::vector<uint32_t> ids = selectedNodes();
    if (ids.empty()) return;
    nodeClipText_ = std::string(kNodeClipMark);
    nodeClipOf(ids).appendText(nodeClipText_);
    window_->setClipboardText(nodeClipText_);
    say(trn("{} node copied - Ctrl+V pastes it at the mouse, also into another rune",
            "{} nodes copied - Ctrl+V pastes them at the mouse, also into another rune", (long long)ids.size()),
        3);
}

void Editor::cutNodes() {
    if (selectedNodes().empty()) return;
    copyNodes();
    deleteSelectedNodes();
}

void Editor::duplicateNodes() {
    const std::vector<uint32_t> ids = selectedNodes();
    if (ids.empty()) return;
    const LogicGraph clip = nodeClipOf(ids);
    float left = FLT_MAX, top = FLT_MAX;
    for (const LogicNode& node : clip.nodes) left = std::min(left, node.x), top = std::min(top, node.y);
    int leftOut = 0;
    const std::vector<uint32_t> made = insertNodeClip(clip, left + kDuplicateShift, top + kDuplicateShift, leftOut);
    if (made.empty()) return;
    selectNodes(made);
    projectChanged();
}

// The nodes of the clipboard as a graph (empty: it holds none). From the clipboard of the system if nodes were copied
// in another window, otherwise the ones copied here
LogicGraph Editor::nodeClip() const {
    std::string text = window_->clipboardText();
    if (!text.starts_with(kNodeClipMark)) text = nodeClipText_;
    LogicGraph clip;
    if (!text.starts_with(kNodeClipMark)) return clip;
    std::istringstream lines(text);
    std::string        line, error;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::vector<std::string> words = splitLine(line);
        if (words.empty() || words[0].starts_with('#')) continue;
        clip.parseLine(words, error); // (a line this version does not know is left out)
    }
    return clip;
}

void Editor::pasteNodesAt(float x, float y) {
    const LogicGraph clip = nodeClip();
    if (clip.nodes.empty()) {
        say(tr("Nothing to paste - copy nodes first (Ctrl+C)"), 3);
        return;
    }
    int leftOut = 0;
    const std::vector<uint32_t> made = insertNodeClip(clip, x, y, leftOut);
    if (made.empty()) {
        say(tr("These nodes do not belong in this kind of rune"), 4);
        return;
    }
    selectNodes(made);
    projectChanged();
    if (leftOut > 0)
        say(trf("{} pasted, {} left out - they do not belong in this kind of rune", made.size(), leftOut), 5);
    else say(trn("{} node pasted", "{} nodes pasted", (long long)made.size()), 3);
}

void Editor::pasteNodes() {
    if (runeOpen_.empty()) return;
    // At the mouse if it points at the canvas, otherwise into the visible section
    const Input& in = window_->input();
    const float  z = kZooms[logicZoom_] * s();
    const bool   over = in.mouseX() >= logicView_[0] && in.mouseX() < logicView_[2] && in.mouseY() >= logicView_[1] &&
                        in.mouseY() < logicView_[3];
    const float px = over ? in.mouseX() : logicView_[0] + (logicView_[2] - logicView_[0]) * 0.3f;
    const float py = over ? in.mouseY() : logicView_[1] + (logicView_[3] - logicView_[1]) * 0.3f;
    pasteNodesAt(logicX_ + (px - logicView_[0]) / z, logicY_ + (py - logicView_[1]) / z);
}

// Script steps (--script): select-nodes NO [NO ...] (none: nothing selected), copy-nodes, cut-nodes, duplicate-nodes,
// paste-nodes X Y (top left corner of the pasted nodes on the canvas), delete-nodes (the selected ones)
bool Editor::runNodeSelectScript(const std::vector<std::string>& w) {
    if (w[0] == "select-nodes") {
        std::vector<uint32_t> ids;
        for (size_t i = 1; i < w.size(); ++i)
            if (const uint32_t id = (uint32_t)std::strtoul(w[i].c_str(), nullptr, 10); logicGraph().find(id)) ids.push_back(id);
        selectNodes(ids);
    } else if (w[0] == "copy-nodes") {
        copyNodes();
    } else if (w[0] == "cut-nodes") {
        cutNodes();
    } else if (w[0] == "duplicate-nodes") {
        duplicateNodes();
    } else if (w[0] == "delete-nodes") {
        deleteSelectedNodes();
    } else if (w[0] == "paste-nodes" && w.size() > 2) {
        pasteNodesAt(std::strtof(w[1].c_str(), nullptr), std::strtof(w[2].c_str(), nullptr));
    } else {
        return false;
    }
    return true;
}
