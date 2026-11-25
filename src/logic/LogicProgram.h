#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logic/LogicGraph.h"

// Compiled logic: when loading, the graph becomes a flat program that runs in the game without nodes, names and memory
// allocations (model: the Blueprint compiler of the Unreal Engine – graph -> statements -> bytecode – with registers
// instead of a stack like Lua 5).
//
// Structure: all values live in a fixed array of registers (double): variables, the outputs of every node and the fixed
// values of unconnected inputs (constants). The code is a sequence of 32-bit words, per instruction a header (step |
// number of operands << 8 | target register << 16) and the operands (registers or jump targets). Every rule starts at
// an event node (entry per event, filters as the first instructions) and ends with Return. Pure computation nodes
// without changing inputs are already computed by the compiler.
//
// Runtime cost: an event looks up its entries (short sorted list) and executes a few dozen instructions – microseconds,
// and only when something happens (LogicVm::stats() counts along, the server reports the total when shutting down). An
// event may run at most kLogicBudget instructions (protection against endless loops).

constexpr int kLogicBudget = 20000;

// What the compiler needs to know about the project to turn names into numbers
struct LogicContext {
    std::vector<std::string> phases;    // phases of the game mode (index = value)
    std::vector<std::string> templates; // templates of the project (index = value)
    std::vector<std::pair<std::string, int>> items; // items: name and number (rules/Equipment.h)
};

struct LogicError {
    uint32_t    node = 0; // 0 = does not concern a single node
    std::string text;     // packed text (core/Text.h): show with trText(), log with plainText()
};

struct LogicProgram {
    struct Entry { // entry of a rule
        uint8_t  event = 0;    // LogicEvent
        uint8_t  argCount = 0; // registers of the event's details
        uint16_t argBase = 0;
        uint32_t pc = 0;
    };
    struct Variable {
        std::string         name;
        PinType             type = PinType::Number;
        uint16_t            reg = 0;
        bool                saved = false;
        LogicVariable::Show show = LogicVariable::Show::None;
    };
    std::vector<uint32_t>    code;
    std::vector<double>      registers; // start values
    std::vector<Entry>       entries;   // sorted by event
    std::vector<Variable>    variables;
    std::vector<std::string> texts;     // texts of the nodes (index = value of a text pin)
    int                      nodeCount = 0;

    const Variable* variable(std::string_view name) const;
};

// Compiles the graph. On errors (errors not empty) the program is empty – then no rule runs.
// texts: the texts of programs compiled before (they keep their numbers, new ones are appended) – several programs
// running side by side (game mode and the rune of the map) so name a timer or a volume with the same number
// side: the graph of a rule rune (Match) or of a camera rune (Camera) – nodes of the other side are errors
LogicProgram compileLogic(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors,
                          std::vector<std::string> texts = {}, NodeDomain side = NodeDomain::Match);

// The game world as the logic sees it: executes the nodes that do or query something in the game
class LogicHost {
public:
    virtual ~LogicHost() = default;
    // in: inputs of the node (place = two values, vector = three), out: its outputs. texts: LogicProgram::texts
    virtual void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) = 0;
};

class LogicVm {
public:
    struct Stats {
        uint64_t events = 0, instructions = 0;
        double   seconds = 0;
        int      aborted = 0; // events that ended at the budget
    };

    void load(LogicProgram program);
    void resetVariables(); // all registers to the start values
    // Executes all rules for this event
    void run(LogicEvent event, std::span<const double> args, LogicHost& host);

    const LogicProgram& program() const { return program_; }
    double value(const LogicProgram::Variable& v) const { return registers_[v.reg]; }
    void   setValue(const LogicProgram::Variable& v, double value) { registers_[v.reg] = value; }
    // A variable was set since the last call (for display and saving)
    bool takeVariablesChanged() { return std::exchange(variablesChanged_, false); }
    const Stats& stats() const { return stats_; }

private:
    bool execute(uint32_t pc, LogicHost& host);

    LogicProgram        program_;
    std::vector<double> registers_;
    uint16_t            firstVariable_ = 0, endVariable_ = 0;
    bool                variablesChanged_ = false;
    Stats               stats_;
};
