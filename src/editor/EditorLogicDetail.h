#pragma once

// Shared by the files of the logic workspace (EditorLogic.cpp, EditorLogicSuggest.cpp): dimensions and layout of the
// nodes on the canvas, colors of pins and categories, small helpers. Not meant for other parts of the editor.
#include <algorithm>
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

#include "core/Text.h"
#include "editor/ui/EditorTheme.h"
#include "logic/LogicGraph.h"
#include "logic/LogicNodes.h"
#include "renderer/overlay/Overlay.h"
#include "ui/Ui.h"

namespace logic_ui {
// Dimensions of a node in canvas units
inline constexpr float kNodeMinW = 170, kHeadH = 22, kPinH = 18, kPinSize = 9, kGridStep = 10;
// Fixed levels of the scale (one font size per level), about 10 % apart
inline constexpr float kZooms[] = {0.35f, 0.4f, 0.45f, 0.5f, 0.55f, 0.62f, 0.7f, 0.78f, 0.85f, 0.92f, 1.0f, 1.1f, 1.25f};
inline constexpr float kZoomLevelsPerNotch = 2; // levels one notch of the mouse wheel goes
// Limits of the draggable areas (units)
inline constexpr float kMinSideW = 170, kMinCanvas = 260;
// No node is wider or taller than this (units): what starts further left of or above the view than this cannot reach
// into it, so a rune of thousands of nodes only lays out the few near the view
inline constexpr float kNodeReach = 2400;

inline uint32_t pinColor(const EditorTheme& theme, PinType type) {
    switch (type) {
    case PinType::Exec: return theme.execPin;
    case PinType::Number: return 0x9CCB78FF;
    case PinType::Bool: return 0xD9705EFF;
    case PinType::Text: return 0xC89AC0FF;
    case PinType::Player: return 0x6AA6DEFF;
    case PinType::Enemy: return 0xD98A4AFF;
    case PinType::Template: return 0xE8BE6AFF;
    case PinType::Phase: return 0x7FC8BEFF;
    case PinType::Item: return 0xB0A0E0FF;
    case PinType::Setting: return 0x8FB0C8FF;
    case PinType::Place: return 0xE6D27AFF;
    case PinType::Vector: return 0x5FD0D8FF;
    }
    return 0xFFFFFFFF;
}

inline uint32_t categoryColor(std::string_view category) {
    if (category == "Events") return 0x8A3324FF;
    if (category == "Flow") return 0x5C554CFF;
    if (category == "Variables") return 0x3F6B3AFF;
    if (category == "Match") return 0x8A6424FF;
    if (category == "Players") return 0x2F5F8FFF;
    if (category == "Enemies") return 0x7A4A22FF;
    if (category == "Structures") return 0x2F7A78FF;
    if (category == "Places") return 0x6E6A2AFF;
    if (category == "Vectors") return 0x2A6E78FF;
    if (category == "Camera") return 0x6A4A8AFF;
    if (category == "World") return 0x3E6E8AFF;
    if (category == "Objects") return 0x8A6A2AFF;
    if (category == "Behavior") return 0x8A3A3AFF;
    if (category == "Character") return 0x3A7A5AFF;
    if (category == "Screen") return 0x7A5A8AFF;
    if (category == "Menu") return 0x8A5A7AFF;
    return 0x4A5A3AFF; // math, comparison
}

// Fixed value of an unconnected input as text
inline std::string valueText(const PinDef& pin, const PinValue& value, bool filter) {
    if (pin.type == PinType::Bool) return value.number != 0 ? tr("yes") : tr("no");
    if (pin.type == PinType::Number) return numberText(value.number);
    if (pinNeedsLink(pin.type)) return {};
    if (value.text.empty()) return filter ? tr("(any)") : "?";
    if (pin.type == PinType::Text && codepointCount(value.text) > 18) { // shorten long messages
        std::string shortened = value.text;
        while (codepointCount(shortened) > 16) popLastCodepoint(shortened);
        return "\"" + shortened + "...\"";
    }
    return pin.type == PinType::Text ? "\"" + value.text + "\"" : value.text;
}

// Layout of a node: exec input and inputs on the left, exec outputs and outputs on the right
struct NodeLayout {
    const LogicNode*             node = nullptr;
    const NodeDef*               def = nullptr;
    std::vector<PinDef>          in, out;
    std::vector<std::string>     inLabel; // name, for unconnected inputs with the fixed value
    std::vector<std::string>     execOut; // names of the flow outputs (LogicGraph::execOutputs)
    int                          execIn = 0;
    std::string                  title;
    float                        w = kNodeMinW, h = 0;

    // Center of a pin relative to the top left corner (units)
    float pinY(bool output, bool exec, int index) const {
        const int row = output ? (exec ? index : (int)execOut.size() + index) : (exec ? 0 : execIn + index);
        return kHeadH + ((float)row + 0.5f) * kPinH + 3;
    }
    float pinX(bool output) const { return output ? w : 0; }
};

// The data inputs that have a link, to look up many nodes at once (LogicGraph::inputLink searches every link)
class ConnectedInputs {
public:
    explicit ConnectedInputs(const LogicGraph& graph) {
        inputs_.reserve(graph.links.size());
        for (const LogicLink& link : graph.links)
            if (!link.exec) inputs_.insert(key(link.to, link.toPin));
    }
    bool has(uint32_t node, uint8_t pin) const { return inputs_.contains(key(node, pin)); }

private:
    static uint64_t              key(uint32_t node, uint8_t pin) { return (uint64_t)node << 8 | pin; }
    std::unordered_set<uint64_t> inputs_;
};

// connected: the links of the graph looked up once (for many nodes); without it each input searches the links
inline NodeLayout layoutOf(const LogicGraph& graph, const LogicNode& node, const ConnectedInputs* connected = nullptr) {
    NodeLayout l;
    l.node = &node;
    l.def = findNodeDef(node.type);
    if (!l.def) return l;
    l.in = graph.inputs(node);
    l.out = graph.outputs(node);
    l.execIn = nodeHasExecIn(l.def->kind) ? 1 : 0;
    l.execOut = graph.execOutputs(node);
    l.title = tr(l.def->name);
    if (!node.param.empty()) l.title += ": " + node.param;
    if (l.def->kind == NodeKind::Formula && codepointCount(node.param) > 64) { // (the whole text in the inspector)
        std::string shortened = tr(l.def->name) + ": " + node.param;
        while (codepointCount(shortened) > 64 + 2 + codepointCount(tr(l.def->name))) popLastCodepoint(shortened);
        l.title = shortened + "...";
    }
    const bool filter = l.def->kind == NodeKind::Event;
    float rowsWidth = 0;
    for (size_t i = 0; i < l.in.size(); ++i) {
        std::string label = tr(l.in[i].name);
        const bool linked = connected ? connected->has(node.id, (uint8_t)i) : graph.inputLink(node.id, (uint8_t)i) != nullptr;
        if (!linked && i < node.values.size()) {
            const std::string value = valueText(l.in[i], node.values[i], filter);
            if (!value.empty()) label += ": " + value;
        }
        l.inLabel.push_back(std::move(label));
    }
    const int rows = std::max(l.execIn + (int)l.in.size(), (int)l.execOut.size() + (int)l.out.size());
    for (int row = 0; row < rows; ++row) { // width: left and right text of a row next to each other
        const int inIndex = row - l.execIn, outIndex = row - (int)l.execOut.size();
        float left = 0, right = 0;
        if (inIndex >= 0 && inIndex < (int)l.in.size()) left = Overlay::textWidth(l.inLabel[(size_t)inIndex]);
        if (row < (int)l.execOut.size()) right = l.execOut.size() > 1 ? Overlay::textWidth(tr(l.execOut[(size_t)row])) : 0;
        else if (outIndex >= 0 && outIndex < (int)l.out.size()) right = Overlay::textWidth(tr(l.out[(size_t)outIndex].name));
        rowsWidth = std::max(rowsWidth, left + right + 44);
    }
    const float titleWidth = Overlay::textWidth(l.title, 1, FontStyle::Bold) + 20;
    l.w = std::ceil(std::max({kNodeMinW, rowsWidth, titleWidth}) / kGridStep) * kGridStep;
    l.h = kHeadH + (float)std::max(rows, 1) * kPinH + 8;
    return l;
}

// Curve of a link made of small squares (the overlay only knows axis-aligned rectangles)
inline void drawCurve(Overlay& o, float x0, float y0, float x1, float y1, float thickness, uint32_t color, float clipX0,
               float clipY0, float clipX1, float clipY1) {
    const float reach = std::max(30.0f, std::abs(x1 - x0) * 0.5f);
    const float cx0 = x0 + reach, cx1 = x1 - reach;
    const float length = std::abs(x1 - x0) + std::abs(y1 - y0) + reach;
    const int steps = std::clamp((int)(length / std::max(1.5f, thickness * 0.6f)), 8, 6000); // outside: only computed
    for (int i = 0; i <= steps; ++i) {
        const float t = (float)i / (float)steps, u = 1 - t;
        const float x = u * u * u * x0 + 3 * u * u * t * cx0 + 3 * u * t * t * cx1 + t * t * t * x1;
        const float y = u * u * u * y0 + 3 * u * u * t * y0 + 3 * u * t * t * y1 + t * t * t * y1;
        if (x < clipX0 || x > clipX1 || y < clipY0 || y > clipY1) continue;
        o.rect(x - thickness * 0.5f, y - thickness * 0.5f, thickness, thickness, color);
    }
}

inline bool containsIgnoreCase(std::string_view text, std::string_view part) {
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; };
    if (part.empty()) return true;
    for (size_t i = 0; i + part.size() <= text.size(); ++i) {
        size_t k = 0;
        while (k < part.size() && lower(text[i + k]) == lower(part[k])) ++k;
        if (k == part.size()) return true;
    }
    return false;
}

} // namespace logic_ui
