#pragma once

#include <vector>

#include "logic/LogicProgram.h"
#include "rules/PlayStyle.h"
#include "rules/PlayerMovement.h"

// The graphs of the character runes (rules/PlayStyle.h CharacterStyle::graph): how a character moves beyond the fixed
// values of its rune – a dash, a double jump, gliding, a sprint that costs stamina. The graph of a player's character
// runs at the start of every simulation step (simulatePlayer, MoveObstacles::script): event "Every step", and "Action
// pressed" for every action of the character whose key went down in this step. It reads keys, movement and stamina and
// tunes the step ("Speed in this step", "Gravity in this step"), pushes or jumps.
//
// Server and prediction run the same program on the same state, so the client does not have to be corrected: the
// variables of the rune are the player's (PlayerState::memory, the first kCharacterMemory of them) and travel with the
// snapshot; the graph keeps nothing else between two steps. A random number here follows from the number of the
// command, so both sides draw the same one.
//
// Performance: one small program per player and step (a few dozen instructions, microseconds); the client runs it
// again for every open command when a snapshot arrives. One instance belongs to one thread (the server has its own).
class CharacterGraphs : public MoveScript, public LogicHost {
public:
    // Compiles the graphs of all characters of the match (index = PlayerState::character); errors go to report (one
    // line each) and leave that character without a graph
    void load(const PlayStyles& styles, std::vector<std::string>* report = nullptr);
    void clear() { characters_.clear(); }
    void setTemplates(const std::shared_ptr<const TemplateTable>& templates); // LogicVm::setTemplates, of all of them
    bool hasGraph(uint8_t index) const {
        return index < characters_.size() && !characters_[index].vm.program().entries.empty();
    }
    LogicVm::Stats stats() const; // of all graphs together

    void step(PlayerState& state, const PlayerCommand& command, StepTuning& tuning, float dt) override;
    void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) override;

private:
    struct Character {
        LogicVm vm;
        // Per variable of the memory its place in the program, per action the number of its name among the texts of the
        // program (-2 = no node names it)
        std::vector<const LogicProgram::Variable*> memory;
        std::vector<double>                        actionText;
        std::vector<std::string>                   actionNames;
        float                                      staminaFactor = 1; // CharacterStyle::stamina ("Use stamina")
    };
    std::vector<Character> characters_;
    // While a graph runs
    PlayerState*         state_ = nullptr;
    const PlayerCommand* command_ = nullptr;
    StepTuning*          tuning_ = nullptr;
    const Character*     running_ = nullptr;
    uint32_t             draws_ = 0; // random numbers drawn in this step
};
