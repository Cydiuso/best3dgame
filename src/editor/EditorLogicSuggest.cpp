// Logic workspace: suggestions for a link dropped on empty canvas – see Editor.h.
//
// As in other node editors: drag from a pin, let go where no pin is, and a list offers the nodes that have a pin of
// the same kind. Choosing one inserts it right there, already connected. Typing narrows the list, the arrow keys and
// Enter choose, Esc or a click beside it closes it (the link is then simply not made).
#include <algorithm>
#include <cmath>

#include "core/Text.h"
#include "editor/Editor.h"
#include "editor/ui/EditorLayout.h"
#include "editor/EditorLogicDetail.h"
#include "platform/Keys.h"

using namespace logic_ui;

namespace {
constexpr float kListW = 270, kListRowH = 20, kListHeadH = 26; // units
constexpr int   kListRows = 12;                                // rows visible at once
} // namespace

PinType Editor::logicPinType(const LogicPin& pin) const {
    if (pin.exec) return PinType::Exec;
    const LogicGraph&   graph = logicGraph();
    const LogicNode*    node = graph.find(pin.node);
    std::vector<PinDef> pins;
    if (node) pins = pin.output ? graph.outputs(*node) : graph.inputs(*node);
    return pin.pin < pins.size() ? pins[pin.pin].type : PinType::Exec;
}

void Editor::openNodeSuggestions(const LogicPin& from, float canvasX, float canvasY) {
    if (!logicGraph().find(from.node)) return;
    suggestOpen_ = true;
    suggestFrom_ = from;
    suggestX_ = canvasX;
    suggestY_ = canvasY;
    suggestSearch_.clear();
    suggestScroll_ = 0;
    suggestIndex_ = 0;
    ui_->focus(-1);
}

// Every node of the catalog that has a pin the dragged link can end at: an input of the same type for a link that
// starts at an output, an output for one that starts at an input. Variable nodes once per variable of that type
std::vector<Editor::NodeSuggestion> Editor::nodeSuggestions() const {
    std::vector<NodeSuggestion> list;
    const LogicGraph& graph = logicGraph();
    const PinType     type = logicPinType(suggestFrom_);
    const Rune* shown = project_.findRune(runeOpen_);
    const NodeDomain side = shown ? shown->side() : NodeDomain::Match;
    for (const NodeDef& def : nodeCatalog()) {
        if (!nodeFits(def, side)) continue; // a camera rune has other nodes than the rules of a match
        const bool usesVariable = nodeUsesVariable(def.kind);
        const size_t variants = usesVariable ? graph.variables.size() : 1;
        for (size_t v = 0; v < variants; ++v) {
            LogicNode probe; // what the node would look like (its pins depend on the variable)
            probe.type = def.key;
            if (usesVariable) {
                // Entry nodes only for lists, the other variable nodes (but "Set variable": fills a list) only for single
                // values
                const bool isList = graph.variables[v].size > 1;
                const bool entry = def.kind == NodeKind::GetEntry || def.kind == NodeKind::SetEntry;
                if (entry != isList && !(isList && def.kind == NodeKind::SetVariable)) continue;
                probe.param = graph.variables[v].name;
            }
            int pin = -1;
            if (suggestFrom_.exec) {
                if (suggestFrom_.output ? nodeHasExecIn(def.kind) : !nodeExecOutputs(def.kind).empty()) pin = 0;
            } else if (suggestFrom_.output) {
                if (nodeInputsFixed(def.kind)) continue; // filters of an event are typed in, not connected
                const std::vector<PinDef> in = graph.inputs(probe);
                for (size_t i = 0; i < in.size() && pin < 0; ++i)
                    if (in[i].type == type) pin = (int)i;
            } else {
                const std::vector<PinDef> out = graph.outputs(probe);
                for (size_t i = 0; i < out.size() && pin < 0; ++i)
                    if (out[i].type == type) pin = (int)i;
            }
            if (pin < 0) continue;
            std::string label = tr(def.name);
            if (!probe.param.empty()) label += ": " + probe.param;
            if (!containsIgnoreCase(label, suggestSearch_) && !containsIgnoreCase(tr(def.category), suggestSearch_)) continue;
            list.push_back({&def, probe.param, (uint8_t)pin, std::move(label)});
        }
    }
    return list;
}

// Where the list stands in the window: at the spot the link was dropped, pushed back into the window if needed
void Editor::suggestionRect(size_t count, float& x, float& y, float& w, float& h) const {
    const float S = s(), z = kZooms[logicZoom_] * S;
    w = kListW * S;
    h = (kListHeadH + kListRowH * (float)std::clamp((int)count, 1, kListRows) + 6) * S;
    x = logicView_[0] + (suggestX_ - logicX_) * z;
    y = logicView_[1] + (suggestY_ - logicY_) * z;
    x = std::clamp(x, 2 * S, std::max(2 * S, (float)window_->clientWidth() - w - 2 * S));
    y = std::clamp(y, contentTop(), std::max(contentTop(), contentBottom() - h));
}

// First thing in the workspace: the open list takes mouse and keys, then hides them from everything below it
void Editor::updateNodeSuggestions() {
    if (!suggestOpen_) return;
    if (!logicGraph().find(suggestFrom_.node)) { // the node is gone (deleted by script, another project)
        suggestOpen_ = false;
        return;
    }
    Input& in = window_->input();
    window_->requestTextInput(); // typing narrows the list
    if (!in.typedText().empty()) {
        suggestSearch_ += in.typedText();
        suggestIndex_ = 0;
        suggestScroll_ = 0;
    }
    if (in.wasKeyPressed(VK_BACK) && !suggestSearch_.empty()) {
        popLastCodepoint(suggestSearch_);
        suggestIndex_ = 0;
    }
    const std::vector<NodeSuggestion> list = nodeSuggestions();
    const float S = s(), rowH = kListRowH * S;
    float x, y, w, h;
    suggestionRect(list.size(), x, y, w, h);
    const int   count = (int)list.size();
    const float listTop = y + kListHeadH * S, mx = in.mouseX(), my = in.mouseY();
    const bool  inside = mx >= x && mx < x + w && my >= y && my < y + h;
    if (in.wasKeyPressed(VK_DOWN)) ++suggestIndex_;
    if (in.wasKeyPressed(VK_UP)) --suggestIndex_;
    suggestIndex_ = std::clamp(suggestIndex_, 0, std::max(0, count - 1));
    const float maxScroll = std::max(0.0f, (float)(count - kListRows) * rowH);
    if (inside && in.wheel() != 0) suggestScroll_ = std::clamp(suggestScroll_ - in.wheel() * rowH * 3, 0.0f, maxScroll);
    // The row under the mouse is the chosen one as soon as the mouse moves or the list scrolls under it
    int hovered = -1;
    if (inside && my >= listTop && count > 0) hovered = (int)((my - listTop + suggestScroll_) / rowH);
    if (hovered >= count) hovered = -1;
    if (hovered >= 0 && (mx != suggestMouseX_ || my != suggestMouseY_ || in.wheel() != 0)) suggestIndex_ = hovered;
    suggestMouseX_ = mx;
    suggestMouseY_ = my;
    // The arrow keys keep the chosen row in view
    if (in.wasKeyPressed(VK_DOWN) || in.wasKeyPressed(VK_UP))
        suggestScroll_ = std::clamp(suggestScroll_, std::max(0.0f, (float)(suggestIndex_ - kListRows + 1) * rowH),
                                    std::min(maxScroll, (float)suggestIndex_ * rowH));
    suggestScroll_ = std::clamp(suggestScroll_, 0.0f, maxScroll);

    const bool clicked = in.wasMouseClicked(), other = in.wasRightClicked() || in.wasKeyPressed(VK_ESCAPE);
    const bool enter = in.wasKeyPressed(VK_RETURN);
    in.swallowFrame();
    if (other || (clicked && !inside)) { // Esc, right click or a click beside the list: no node
        suggestOpen_ = false;
    } else if ((clicked && hovered >= 0) || (enter && count > 0)) {
        suggestOpen_ = false;
        insertSuggestedNode(list[(size_t)(clicked ? hovered : suggestIndex_)]);
    }
}

// The node goes where the link was dropped – so that the pin it is connected at lies under that spot
void Editor::insertSuggestedNode(const NodeSuggestion& choice) {
    LogicGraph&    graph = logicGraph();
    const uint32_t id = graph.add(choice.def->key, suggestX_, suggestY_, choice.param);
    if (!id) return;
    const bool       input = suggestFrom_.output; // the new node is connected at an input
    const NodeLayout layout = layoutOf(graph, *graph.find(id));
    LogicNode*       node = graph.find(id);
    node->x = std::round((suggestX_ - layout.pinX(!input)) / kGridStep) * kGridStep;
    node->y = std::round((suggestY_ - layout.pinY(!input, suggestFrom_.exec, choice.pin)) / kGridStep) * kGridStep;
    const LogicPin created{id, choice.pin, suggestFrom_.exec, !input};
    const LogicPin &from = input ? suggestFrom_ : created, &to = input ? created : suggestFrom_;
    const std::string problem = graph.connect({.from = from.node, .to = to.node, .fromPin = from.pin, .toPin = to.pin, .exec = from.exec});
    if (!problem.empty()) say(trText(problem), 3);
    logicSelected_ = id;
    variableSelected_ = -1;
    projectChanged();
}

// Last thing in the workspace: above canvas and areas
void Editor::drawNodeSuggestions() {
    if (!suggestOpen_) return;
    const std::vector<NodeSuggestion> list = nodeSuggestions();
    const float S = s(), rowH = kListRowH * S, line = std::max(1.0f, std::round(S));
    float x, y, w, h;
    suggestionRect(list.size(), x, y, w, h);
    overlay_->rect(x + 3 * S, y + 3 * S, w, h, 0x00000050); // a hint of a shadow, like the menu
    overlay_->rect(x, y, w, h, th().header);
    overlay_->outline(x, y, w, h, line, th().ui.fieldBorder);

    // Head: what is searched for – the kind of the dragged pin as a colored mark in front
    const PinType type = logicPinType(suggestFrom_);
    overlay_->rect(x + 8 * S, y + 9 * S, 8 * S, 8 * S, pinColor(th(), type));
    const float textY = y + (kListHeadH * S - Overlay::lineHeight(S)) * 0.5f;
    if (suggestSearch_.empty())
        overlay_->text(x + 22 * S, textY, fitText(tr("Fitting nodes - type to search"), w - 30 * S, S), th().textDim, S, false);
    else
        overlay_->text(x + 22 * S, textY, fitText(suggestSearch_ + "_", w - 30 * S, S), th().text, S, false);
    overlay_->rect(x + line, y + kListHeadH * S - line, w - 2 * line, line, th().ui.fieldBorder);

    const float listTop = y + kListHeadH * S, listBottom = y + h - 4 * S;
    if (list.empty()) {
        overlay_->text(x + 10 * S, listTop + 3 * S, fitText(tr("No node fits"), w - 20 * S, S), th().textDim, S, false);
        return;
    }
    for (size_t i = 0; i < list.size(); ++i) {
        const float ry = listTop + (float)i * rowH - suggestScroll_;
        if (ry < listTop - 1 || ry + rowH > listBottom + 1) continue;
        if ((int)i == suggestIndex_) overlay_->rect(x + line, ry, w - 2 * line, rowH, th().selection);
        overlay_->rect(x + 8 * S, ry + 4 * S, 4 * S, rowH - 8 * S, categoryColor(list[i].def->category));
        overlay_->text(x + 18 * S, ry + (rowH - Overlay::lineHeight(S)) * 0.5f, fitText(list[i].label, w - 28 * S, S),
                      th().text, S, false);
    }
    // More below or above than fits: a thin bar at the right edge shows where the section stands
    if ((int)list.size() > kListRows) {
        const float track = listBottom - listTop, total = (float)list.size() * rowH;
        overlay_->rect(x + w - 4 * S, listTop + track * suggestScroll_ / total, 2 * S, track * track / total, th().textDim);
    }
}

// Script steps (test runs): "suggest NODE PIN X Y" drops a link from this pin of the node at the canvas spot (PIN: key of
// an output or input, "out"/"true"/... for an exec output, "in" for the exec input); "suggest-pick TEXT" chooses the
// first row that contains TEXT (or whose node has this key, e.g. player.defeat)
bool Editor::runSuggestScript(const std::vector<std::string>& w) {
    LogicGraph& graph = logicGraph();
    if (w[0] == "suggest" && w.size() >= 5) {
        const uint32_t   id = (uint32_t)std::atoi(w[1].c_str());
        const LogicNode* node = graph.find(id);
        const NodeDef*   def = node ? findNodeDef(node->type) : nullptr;
        if (!def) return true;
        LogicPin pin{id, 0, false, true};
        bool     found = false;
        const std::span<const char* const> execKeys = nodeExecOutputKeys(def->kind);
        for (size_t i = 0; i < execKeys.size() && !found; ++i)
            if (w[2] == execKeys[i]) pin = {id, (uint8_t)i, true, true}, found = true;
        if (!found && w[2] == "in" && nodeHasExecIn(def->kind)) pin = {id, 0, true, false}, found = true;
        const std::vector<PinDef> out = graph.outputs(*node), in = graph.inputs(*node);
        for (size_t i = 0; i < out.size() && !found; ++i)
            if (w[2] == out[i].key) pin = {id, (uint8_t)i, false, true}, found = true;
        for (size_t i = 0; i < in.size() && !found; ++i)
            if (w[2] == in[i].key) pin = {id, (uint8_t)i, false, false}, found = true;
        if (found) openNodeSuggestions(pin, (float)std::atof(w[3].c_str()), (float)std::atof(w[4].c_str()));
        return true;
    }
    if (w[0] == "suggest-pick" && w.size() >= 2 && suggestOpen_) {
        suggestSearch_.clear();
        for (const NodeSuggestion& s : nodeSuggestions())
            if (containsIgnoreCase(s.label, w[1]) || w[1] == s.def->key) { // as displayed, or the key of the node
                suggestOpen_ = false;
                insertSuggestedNode(s);
                break;
            }
        return true;
    }
    return false;
}
