#include "game/HudGraph.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/Text.h"
#include "logic/Project.h"
#include "renderer/overlay/Overlay.h"
#include "rules/Equipment.h"

namespace {
constexpr int kMaxDraws = 200; // texts, bars and boxes per frame (a loop that draws without end stops here)

// A value from the graph as float: never infinity or NaN into the overlay
float number(double value, double low, double high) {
    return std::isfinite(value) ? (float)std::clamp(value, low, high) : 0.0f;
}

// Top left corner of a box of w x h pixels that sits x, y units from the anchor inside the screen. Anchor as on the
// number pad: 7 8 9 top, 4 5 6 middle, 1 2 3 bottom; left, center, right
void place(const HudGraph::Frame& f, double anchor, float x, float y, float w, float h, float& left, float& top) {
    const int a = std::clamp((int)std::lround(std::isfinite(anchor) ? anchor : 7.0), 1, 9);
    const int column = (a - 1) % 3, row = (a - 1) / 3; // column 0 = left; row 0 = bottom
    left = column == 0 ? x * f.scale : column == 1 ? (f.width - w) * 0.5f + x * f.scale : f.width - w - x * f.scale;
    top = row == 2 ? y * f.scale : row == 1 ? (f.height - h) * 0.5f + y * f.scale : f.height - h - y * f.scale;
}

uint32_t withAlpha(uint32_t rgb, float alpha) {
    return rgb << 8 | (uint32_t)std::lround(std::clamp(alpha, 0.0f, 1.0f) * 255.0f);
}

// The text of "Draw text" with its placeholders filled in: "{}" and "{m:ss}" take the numbers in order (the first,
// then the second), "{key NAME}" the key of the action NAME of the own character
std::string filled(std::string_view pattern, const double numbers[2], const HudGraph::Frame& f) {
    std::string out;
    int used = 0;
    for (size_t pos = 0; pos < pattern.size();) {
        const size_t open = pattern.find('{', pos);
        const size_t close = open == std::string_view::npos ? open : pattern.find('}', open);
        if (close == std::string_view::npos) {
            out += pattern.substr(pos);
            break;
        }
        out += pattern.substr(pos, open - pos);
        const std::string_view what = pattern.substr(open + 1, close - open - 1);
        pos = close + 1;
        if (what.empty() || what == "m:ss") {
            const double value = numbers[std::min(used++, 1)];
            const double shown = std::isfinite(value) ? value : 0.0;
            if (what.empty()) {
                out += numberText(std::round(shown * 10.0) / 10.0);
            } else {
                const long long seconds = (long long)std::ceil(std::clamp(shown, 0.0, 359999.0));
                out += std::format("{}:{:02}", seconds / 60, seconds % 60);
            }
        } else if (what.starts_with("key ")) {
            std::string key = "-";
            for (size_t a = 0; a < f.actions.size() && a < f.actionKeys.size(); ++a)
                if (f.actions[a].name == what.substr(4)) key = f.actionKeys[a];
            out += key;
        } else { // not a placeholder: as written
            out += pattern.substr(open, close - open + 1);
        }
    }
    return out;
}
} // namespace

void HudGraph::clear() {
    vm_ = LogicVm();
    values_.clear();
    colors_.clear();
    builtin_ = true;
}

void HudGraph::load(const HudStyle& style) {
    clear();
    builtin_ = style.builtin;
    if (style.graph.nodes.empty()) return;
    std::vector<LogicError> errors;
    LogicContext context;
    for (const ItemDef& item : items().items) context.items.emplace_back(item.name, item.id); // "Own items" names one
    LogicProgram program = compileLogic(style.graph, context, errors, {}, NodeDomain::Hud);
    for (const LogicError& e : errors)
        logInfo("HUD \"{}\": error in its graph (node {}): {}", style.name, e.node, plainText(e.text));
    if (!errors.empty()) return;
    logInfo("HUD \"{}\": graph with {} nodes -> {} words of bytecode{}", style.name, program.nodeCount, program.code.size(),
            style.builtin ? "" : ", without the built-in HUD");
    for (const std::string& text : program.texts) { // colors are typed as "#RRGGBB" or "RRGGBB"
        double value = 0;
        const std::string hex = text.size() == 6 ? "#" + text : text;
        colors_.push_back(hex.size() == 7 && hex[0] == '#' && parseNumberText(hex, value) ? (uint32_t)value & 0xFFFFFFu : 0xFFFFFFu);
    }
    vm_.load(std::move(program));
}

void HudGraph::setValues(const HudMsg& msg) { values_ = msg.values; }

void HudGraph::signal(std::string_view name, float value) {
    if (!active()) return;
    const std::vector<std::string>& texts = vm_.program().texts;
    const auto it = std::find(texts.begin(), texts.end(), name);
    const double args[2] = {it == texts.end() ? -2.0 : (double)(it - texts.begin()), value};
    vm_.run(LogicEvent::CameraSignal, args, *this); // (without a frame: only variables are set)
}

void HudGraph::draw(const Frame& frame, Overlay& overlay) {
    if (!active()) return;
    frame_ = &frame;
    overlay_ = &overlay;
    drawn_ = 0;
    const double args[2] = {frame.seconds, frame.time};
    vm_.run(LogicEvent::HudFrame, args, *this);
    frame_ = nullptr;
    overlay_ = nullptr;
}

void HudGraph::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    if (fn == LogicFn::Random) {
        out[0] = in[0] + (in[1] - in[0]) * rng_.uniform();
        return;
    }
    if (fn == LogicFn::HudValue) { // also while a signal runs
        out[0] = 0;
        if (in[0] >= 0 && (size_t)in[0] < texts.size())
            for (const HudMsg::Value& v : values_)
                if (v.name == texts[(size_t)in[0]]) out[0] = v.value;
        return;
    }
    if (!frame_) return;
    const Frame& f = *frame_;
    auto color = [&](double index) { return index >= 0 && (size_t)index < colors_.size() ? colors_[(size_t)index] : 0xFFFFFFu; };
    switch (fn) {
    case LogicFn::HudHealth:
        out[0] = f.health;
        out[1] = f.maxHealth;
        out[2] = std::clamp((double)f.health / (double)std::max(f.maxHealth, 1), 0.0, 1.0);
        break;
    case LogicFn::HudStamina: out[0] = f.stamina; break;
    case LogicFn::OwnActionHeld: {
        out[0] = 0;
        const std::string_view name = in[0] >= 0 && (size_t)in[0] < texts.size() ? std::string_view(texts[(size_t)in[0]]) : "";
        for (size_t a = 0; a < f.actions.size(); ++a)
            if (f.actions[a].name == name) out[0] = (f.actionsHeld >> a) & 1;
        break;
    }
    case LogicFn::OwnMotion:
        out[0] = f.speed;
        out[1] = f.forward;
        out[2] = f.onGround ? 1 : 0;
        break;
    case LogicFn::OwnPower: out[0] = in[0] >= 1 && in[0] <= 8 ? (f.powers >> ((int)in[0] - 1)) & 1 : 0; break;
    case LogicFn::HudMatch:
        out[0] = f.secondsLeft;
        out[1] = f.enemies;
        break;
    case LogicFn::HudItemCount: out[0] = f.inventory && findItem((ItemId)in[0]) ? countItem(*f.inventory, (ItemId)in[0]) : 0; break;
    case LogicFn::HudScreen:
        out[0] = f.width / f.scale;
        out[1] = f.height / f.scale;
        break;
    case LogicFn::HudText: { // text, number, x, y, anchor, size, color, second number
        if (in[0] < 0 || (size_t)in[0] >= texts.size() || ++drawn_ > kMaxDraws) break;
        const double numbers[2] = {in[1], in[7]};
        const std::string text = filled(texts[(size_t)in[0]], numbers, f);
        const float size = number(in[5], 0.4, 6.0) * f.scale;
        const float w = Overlay::textWidth(text, size, FontStyle::Bold), h = Overlay::lineHeight(size);
        float left, top;
        place(f, in[4], number(in[2], -4000.0, 4000.0), number(in[3], -4000.0, 4000.0), w, h, left, top);
        overlay_->text(left, top, text, withAlpha(color(in[6]), 1.0f), size, true, FontStyle::Bold);
        break;
    }
    case LogicFn::HudBar: { // share, x, y, width, height, anchor, color
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[3], 1.0, 4000.0) * f.scale, h = number(in[4], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[5], number(in[1], -4000.0, 4000.0), number(in[2], -4000.0, 4000.0), w, h, left, top);
        const float edge = std::max(1.0f, f.scale);
        overlay_->rect(left - edge, top - edge, w + 2 * edge, h + 2 * edge, 0x0A0C10C8);
        overlay_->rect(left, top, w * number(in[0], 0.0, 1.0), h, withAlpha(color(in[6]), 1.0f));
        break;
    }
    case LogicFn::HudBox: { // x, y, width, height, anchor, color, opacity
        if (++drawn_ > kMaxDraws) break;
        const float w = number(in[2], 1.0, 4000.0) * f.scale, h = number(in[3], 1.0, 4000.0) * f.scale;
        float left, top;
        place(f, in[4], number(in[0], -4000.0, 4000.0), number(in[1], -4000.0, 4000.0), w, h, left, top);
        overlay_->rect(left, top, w, h, withAlpha(color(in[5]), number(in[6], 0.0, 1.0)));
        break;
    }
    default: break; // a node of another side: the compiler refuses those in a HUD graph
    }
}
