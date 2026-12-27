#include "rules/CharacterGraph.h"

#include <algorithm>
#include <cmath>
#include <format>

#include "core/Text.h"

namespace {
constexpr double kDegrees = 180.0 / 3.14159265358979323846; // radians -> degrees (the graph counts in degrees)

// A value from the graph as float: never infinity or NaN into the simulation
float number(double value, double low, double high) {
    return std::isfinite(value) ? (float)std::clamp(value, low, high) : 0.0f;
}
} // namespace

void CharacterGraphs::load(const PlayStyles& styles, std::vector<std::string>* report) {
    characters_.assign(styles.characters.size(), Character());
    for (size_t i = 0; i < styles.characters.size(); ++i) {
        const CharacterStyle& style = styles.characters[i];
        characters_[i].staminaFactor = style.stamina;
        if (style.graph.nodes.empty()) continue;
        std::vector<LogicError> errors;
        LogicProgram program = compileLogic(style.graph, {}, errors, {}, NodeDomain::Character);
        if (errors.empty() && program.variables.size() > (size_t)kCharacterMemory) // (the compiler refuses places)
            errors.push_back({0, packText("A character rune can have at most {} variables", kCharacterMemory)});
        for (const LogicError& e : errors)
            if (report)
                report->push_back(std::format("Character \"{}\": error in its graph (node {}): {}", style.name, e.node,
                                              plainText(e.text)));
        if (!errors.empty()) continue; // the values of the rune alone
        if (report)
            report->push_back(std::format("Character \"{}\": graph with {} nodes -> {} words of bytecode", style.name,
                                          program.nodeCount, program.code.size()));
        Character& c = characters_[i];
        for (const CharacterAction& action : style.actions) {
            const auto it = std::find(program.texts.begin(), program.texts.end(), action.name);
            c.actionText.push_back(it == program.texts.end() ? -2.0 : (double)(it - program.texts.begin()));
            c.actionNames.push_back(action.name);
        }
        c.vm.load(std::move(program));
        for (const LogicProgram::Variable& v : c.vm.program().variables) c.memory.push_back(&v);
    }
}

void CharacterGraphs::setTemplates(const std::shared_ptr<const TemplateTable>& templates) {
    for (Character& c : characters_) {
        if (c.vm.program().entries.empty()) continue;
        std::vector<std::string> texts = c.vm.program().texts;
        addTemplateTexts(*templates, texts);
        c.vm.setTemplates(templates, texts);
    }
}

LogicVm::Stats CharacterGraphs::stats() const {
    LogicVm::Stats all;
    for (const Character& c : characters_) {
        all.events += c.vm.stats().events;
        all.instructions += c.vm.stats().instructions;
        all.seconds += c.vm.stats().seconds;
        all.aborted += c.vm.stats().aborted;
    }
    return all;
}

void CharacterGraphs::step(PlayerState& state, const PlayerCommand& command, StepTuning& tuning, float dt) {
    if (!hasGraph(state.character) || running_) return;
    Character& c = characters_[state.character];
    // The variables of the rune are this player's: in before the step, out after it
    for (size_t i = 0; i < c.memory.size(); ++i) c.vm.setValue(*c.memory[i], state.memory[i]);
    state_ = &state;
    command_ = &command;
    tuning_ = &tuning;
    running_ = &c;
    draws_ = 0;
    const ActionBits pressed = command.actions & ~state.actionsHeld;
    for (size_t a = 0; a < c.actionText.size() && pressed != 0; ++a) {
        if (!(pressed & (1u << a))) continue;
        const double args[1] = {c.actionText[a]};
        c.vm.run(LogicEvent::CharacterAction, args, *this);
    }
    const double args[1] = {dt};
    c.vm.run(LogicEvent::CharacterStep, args, *this);
    running_ = nullptr;
    state_ = nullptr;
    for (size_t i = 0; i < c.memory.size(); ++i) state.memory[i] = number(c.vm.value(*c.memory[i]), -1e9, 1e9);
}

void CharacterGraphs::logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) {
    if (!state_) return;
    PlayerState& s = *state_;
    const uint8_t buttons = command_->buttons;
    auto axis = [&](uint8_t positive, uint8_t negative) {
        return ((buttons & positive) ? 1.0 : 0.0) - ((buttons & negative) ? 1.0 : 0.0);
    };
    switch (fn) {
    case LogicFn::Random: { // the same number on the server and in the prediction: from the number of the command
        uint32_t h = command_->sequence * 0x9E3779B9u + (++draws_) * 0x85EBCA6Bu;
        h ^= h >> 15, h *= 0x2C1B3C6Du, h ^= h >> 12, h *= 0x297A2D39u, h ^= h >> 15;
        out[0] = in[0] + (in[1] - in[0]) * ((double)(h >> 8) / 16777216.0);
        break;
    }
    case LogicFn::CharInput:
        out[0] = axis(kButtonForward, kButtonBack);
        out[1] = axis(kButtonRight, kButtonLeft);
        out[2] = (buttons & kButtonJump) ? 1 : 0;
        out[3] = (buttons & kButtonSprint) ? 1 : 0;
        break;
    case LogicFn::CharActionHeld: {
        out[0] = 0;
        const std::string_view name = in[0] >= 0 && (size_t)in[0] < texts.size() ? std::string_view(texts[(size_t)in[0]]) : "";
        for (size_t a = 0; a < running_->actionNames.size(); ++a)
            if (running_->actionNames[a] == name) out[0] = (command_->actions >> a) & 1;
        break;
    }
    case LogicFn::CharMotion:
        out[0] = s.velForward;
        out[1] = s.velRight;
        out[2] = s.velY;
        out[3] = s.horizontalSpeed();
        out[4] = s.onGround ? 1 : 0;
        out[5] = s.onGround ? 0.0 : (double)s.airTicks * kTickDt;
        break;
    case LogicFn::CharView:
        out[0] = s.yaw * kDegrees;
        out[1] = s.pitch * kDegrees;
        break;
    case LogicFn::CharStamina: out[0] = s.stamina * 0.1; break;
    case LogicFn::CharSetSpeed: tuning_->speed = number(in[0], 0.0, 10.0); break;
    case LogicFn::CharSetJump: tuning_->jump = number(in[0], 0.0, 10.0); break;
    case LogicFn::CharSetGravity: tuning_->gravity = number(in[0], 0.0, 10.0); break;
    case LogicFn::CharJump: tuning_->jumpNow = number(in[0], 0.0, 10.0); break;
    case LogicFn::CharPush:
        s.velForward = number(s.velForward + in[0], -60.0, 60.0);
        s.velRight = number(s.velRight + in[1], -60.0, 60.0);
        if (in[2] != 0) {
            s.velY = number(s.velY + in[2], -60.0, 60.0);
            if (s.velY > 0) s.onGround = false;
        }
        break;
    case LogicFn::CharUseStamina: {
        const int cost = (int)std::lround(number(in[0], 0.0, 100.0) * 10.0f * std::max(running_->staminaFactor, 0.0f));
        out[0] = s.stamina >= cost ? 1 : 0;
        if (out[0] != 0) s.stamina = (uint16_t)(s.stamina - cost);
        break;
    }
    default: break; // a node of another side: the compiler refuses those here
    }
}
