#include "game/CameraGraph.h"

#include <algorithm>
#include <cmath>

#include "core/Log.h"
#include "core/Text.h"

namespace {
constexpr double kDegrees = 180.0 / 3.14159265358979323846; // radians -> degrees (the graph counts in degrees)
}

void CameraGraphs::load(const PlayStyles& styles) {
    vms_.assign(styles.cameras.size(), LogicVm());
    for (size_t i = 0; i < styles.cameras.size(); ++i) {
        const CameraStyle& style = styles.cameras[i];
        if (style.graph.nodes.empty()) continue;
        std::vector<LogicError> errors;
        LogicProgram program = compileLogic(style.graph, {}, errors, {}, NodeDomain::Camera);
        for (const LogicError& e : errors)
            logInfo("Camera \"{}\": error in its graph (node {}): {}", style.name, e.node, plainText(e.text));
        if (!errors.empty()) continue; // the view of the rune alone
        logInfo("Camera \"{}\": graph with {} nodes -> {} words of bytecode", style.name, program.nodeCount, program.code.size());
        vms_[i].load(std::move(program));
    }
}

void CameraGraphs::setTemplates(const std::shared_ptr<const TemplateTable>& templates) {
    for (LogicVm& vm : vms_) {
        if (vm.program().entries.empty()) continue;
        std::vector<std::string> texts = vm.program().texts;
        addTemplateTexts(*templates, texts);
        vm.setTemplates(templates, texts);
    }
}

bool CameraGraphs::run(uint8_t index, const Frame& frame, Camera& camera) {
    if (!hasGraph(index)) return false;
    frame_ = &frame;
    result_ = frame.view;
    set_ = false;
    const double args[2] = {frame.seconds, frame.time};
    vms_[index].run(LogicEvent::CameraFrame, args, *this);
    frame_ = nullptr;
    if (set_) camera = result_;
    return set_;
}

void CameraGraphs::signal(uint8_t index, std::string_view name, float number) {
    if (!hasGraph(index)) return;
    // The graph knows a name by its number among the texts of the program; one no node mentions only matches "any"
    const std::vector<std::string>& texts = vms_[index].program().texts;
    const auto it = std::find(texts.begin(), texts.end(), name);
    const double args[2] = {it == texts.end() ? -2.0 : (double)(it - texts.begin()), number};
    Frame none; // a signal only sets variables; values of the figure are those of the next frame
    const Frame* before = frame_;
    if (!frame_) frame_ = &none;
    vms_[index].run(LogicEvent::CameraSignal, args, *this);
    frame_ = before;
}

LogicVm::Stats CameraGraphs::stats() const {
    LogicVm::Stats all;
    for (const LogicVm& vm : vms_) {
        all.events += vm.stats().events;
        all.instructions += vm.stats().instructions;
        all.seconds += vm.stats().seconds;
        all.aborted += vm.stats().aborted;
    }
    return all;
}

void CameraGraphs::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    if (!frame_) return;
    const Frame& f = *frame_;
    auto vector = [&](int at, const Vec3& v) { out[at] = v.x, out[at + 1] = v.y, out[at + 2] = v.z; };
    // A value from the graph as float: never infinity or NaN into the renderer
    auto number = [](double value, double low, double high, double otherwise) {
        return std::isfinite(value) ? (float)std::clamp(value, low, high) : (float)otherwise;
    };
    switch (fn) {
    case LogicFn::Random: out[0] = in[0] + (in[1] - in[0]) * rng_.uniform(); break;
    case LogicFn::CameraOfView:
        vector(0, f.view.position);
        out[3] = f.view.yaw * kDegrees;
        out[4] = f.view.pitch * kDegrees;
        out[5] = f.view.fovYDegrees;
        break;
    case LogicFn::FigurePosition:
        vector(0, f.feet);
        vector(3, f.eyes);
        break;
    case LogicFn::FigureView:
        out[0] = f.yaw * kDegrees;
        out[1] = f.pitch * kDegrees;
        break;
    case LogicFn::FigureMotion:
        vector(0, f.velocity);
        out[3] = f.speed;
        out[4] = f.onGround ? 1 : 0;
        break;
    case LogicFn::OwnActionHeld: {
        out[0] = 0;
        const std::string_view name = in[0] >= 0 && (size_t)in[0] < texts.size() ? std::string_view(texts[(size_t)in[0]]) : "";
        for (size_t a = 0; a < f.actions.size(); ++a)
            if (f.actions[a].name == name) out[0] = (f.actionsHeld >> a) & 1;
        break;
    }
    case LogicFn::OwnPower: out[0] = in[0] >= 1 && in[0] <= 8 ? (f.powers >> ((int)in[0] - 1)) & 1 : 0; break;
    case LogicFn::FigureHealth:
        out[0] = f.health;
        out[1] = std::clamp((double)f.health / (double)std::max(f.maxHealth, 1), 0.0, 1.0);
        break;
    case LogicFn::SetCameraPose: { // position, yaw, pitch, roll, view angle (0 = unchanged)
        constexpr double kFar = 30000.0; // m: well beyond the world
        result_.position = {number(in[0], -kFar, kFar, f.view.position.x), number(in[1], -kFar, kFar, f.view.position.y),
                            number(in[2], -kFar, kFar, f.view.position.z)};
        result_.yaw = number(std::remainder(in[3], 360.0) / kDegrees, -4.0, 4.0, f.view.yaw);
        result_.pitch = number(in[4] / kDegrees, -1.55, 1.55, f.view.pitch); // never straight up or down (view matrix)
        result_.roll = number(std::remainder(in[5], 360.0) / kDegrees, -4.0, 4.0, 0);
        if (in[6] > 0) result_.fovYDegrees = number(in[6], 5.0, 150.0, f.view.fovYDegrees);
        set_ = true;
        break;
    }
    default: break; // a node of the match: the compiler refuses those in a camera graph
    }
}
