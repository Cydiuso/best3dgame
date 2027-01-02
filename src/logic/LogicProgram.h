#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <memory>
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

// (about a millisecond at the very most: enough for a rule that walks over dozens of figures several times)
constexpr int kLogicBudget = 150000;
// Flows that wait for another one at the same time (custom events, loops, "Sequence", "Run a rune")
constexpr int kLogicDepth = 128;

// What the compiler needs to know about the project to turn names into numbers
struct LogicContext {
    std::vector<std::string> phases;    // phases of the game mode (index = value)
    std::vector<std::string> templates; // templates of the project (index = value)
    std::vector<std::pair<std::string, int>> items; // items: name and number (rules/Equipment.h)
    std::vector<std::string> settings;  // settings of the worlds of the project (index = value)
};

struct LogicError {
    uint32_t    node = 0; // 0 = does not concern a single node
    std::string text;     // packed text (core/Text.h): show with trText(), log with plainText()
    int         line = 0; // of a script (logic/Script.h; from 1, the text names it too), 0 = none
    // ... if the mistake is in another script than the one compiled (then line = 0): which one and where
    std::string script;
    int         scriptLine = 0;
};

struct ScriptCode;  // a compiled script (logic/Script.h)
struct ScriptFunction;
class ScriptState;  // ... while it runs
class LogicVm;

struct LogicProgram {
    struct Entry { // entry of a rule
        uint8_t  event = 0;    // LogicEvent
        uint8_t  argCount = 0; // registers of the event's details
        uint16_t argBase = 0;
        uint32_t pc = 0;
        // For watching (logic/LogicWatch.h): the event node, and where its rule continues once the filters of the event
        // have let it pass – only then the event counts as run
        uint32_t node = 0, bodyPc = 0; // (a script: node = the line of its "on")
        uint16_t script = 0; // rule of a script: 1 + its number (then there is no code), 0 = bytecode
    };
    struct Part { // a rune the script of this program can run ("call"): where its flows "This rune is run" begin
        std::string path;
        uint32_t    pc = 0;
    };
    struct Event { // a custom event of the runes, for trigger() of a script
        struct Flow {
            uint32_t              pc = 0;
            std::vector<uint16_t> in; // first register of each value
        };
        std::string           name, values; // (values: LogicGraph.h parseEventValues)
        std::vector<Flow>     flows;        // one per node "Custom event" of this name
        std::vector<uint16_t> out;          // first register of each result
    };
    struct Variable {
        std::string         name;
        PinType             type = PinType::Number;
        uint16_t            reg = 0;   // the first entry
        uint16_t            size = 1;  // entries (more than 1: a list in the registers reg .. reg + size - 1)
        // Registers it takes: one per entry; a place 2 (x, z) and a vector 3 (x, y, z), those are never lists
        int registers() const { return size * pinSlots(type); }
        bool                saved = false;
        LogicVariable::Show show = LogicVariable::Show::None;
        bool                kept = false;
    };
    std::vector<uint32_t>    code;
    std::vector<double>      registers; // start values
    std::vector<Entry>       entries;   // sorted by event
    std::vector<Variable>    variables;
    std::vector<std::string> texts;     // texts of the nodes (index = value of a text pin)
    // What the templates of the project say (LogicGraph::templates): the scripts look into it, the nodes of a graph have
    // tables of numbers in the registers - one per property they ask for, an entry per template (LogicVm::setTemplates)
    std::shared_ptr<const TemplateTable> templates;
    struct TableOfTemplates {
        uint8_t     read = 0;  // TableRead: Number, Text or Link
        uint16_t    first = 0; // register of the first template
        uint16_t    count = 0; // templates
        std::string property;
    };
    std::vector<TableOfTemplates> tables;
    int                      nodeCount = 0;
    // For watching a match from the editor (logic/LogicWatch.h), as long as the code: the node whose instruction begins
    // at this word (0 = none), and a second node that counts as run with it (the custom event a "Trigger" calls)
    std::vector<uint32_t>    origin, originAlso;
    // A script instead of a graph (logic/Script.h): its variables stand in the registers like those of a graph; the code
    // is that of the runes it calls
    std::shared_ptr<const ScriptCode> script;
    std::vector<Event>       events;
    std::vector<Part>        parts;
    // Names of the custom events by their node, sorted (to say where a rule was aborted)
    std::vector<std::pair<uint32_t, std::string>> eventNames;

    const Variable* variable(std::string_view name) const;
    // A variable or an entry of a list by the name saving, the HUD and the server API use for it (entryName): the
    // variable and the entry (0 = the first; -1 = none of that name)
    std::pair<const Variable*, int> value(std::string_view name) const;
};

// Name of one value of a variable outside the rules (saving, HUD, server API, watching): the name of a single value,
// NAME[INDEX] for an entry of a list (index from 0 here, written from 1 as the nodes count)
std::string entryName(const LogicProgram::Variable& v, int index);

// Compiles the graph. On errors (errors not empty) the program is empty – then no rule runs.
// texts: the texts of programs compiled before (they keep their numbers, new ones are appended) – several programs
// running side by side (game mode and the rune of the map) so name a timer or a volume with the same number
// side: the graph of a rule rune (Match) or of a camera rune (Camera) – nodes of the other side are errors
// scripts: the scripts this graph makes one program with (only compileScript). The flows "This rune is run" and the
// custom events get an entry of their own for them (LogicProgram::parts, events); "Trigger custom event" reaches what they export
struct LogicScripts {
    const std::vector<ScriptFunction>* functions = nullptr;
    std::vector<std::string>           paths;
};
LogicProgram compileLogic(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors,
                          std::vector<std::string> texts = {}, NodeDomain side = NodeDomain::Match,
                          const LogicScripts* scripts = nullptr);

// Before LogicVm::setTemplates: the texts of the templates that have no number yet get one behind the others
void addTemplateTexts(const TemplateTable& templates, std::vector<std::string>& texts);

const char* logicEventName(uint8_t event); // displayed name of an event (LogicEvent)

// The game world as the logic sees it: executes the nodes that do or query something in the game
class LogicHost {
public:
    virtual ~LogicHost() = default;
    // in: inputs of the node (place = two values, vector = three), out: its outputs. texts: LogicProgram::texts
    virtual void logicCall(LogicFn fn, const double* in, double* out, std::span<const std::string> texts) = 0;
    // The next of the flows of an event begins (LogicVm::run): what one left open does not reach into the next
    virtual void logicFlowBegins() {}
    // A rune calls a function of the script of this path (node "Call a function of a script"): the program that runs
    // it in this match, nullptr = none does. endScript() follows after the call if there was one
    virtual LogicVm* beginScript(std::string_view) { return nullptr; }
    virtual void endScript() {}
};

// What one event has used up, together with everything it calls (runes from scripts, scripts from runes)
struct LogicSteps {
    int     left = kLogicBudget;
    int     nested = 0;      // calls between runes and scripts that wait for each other
    uint8_t event = 0;       // the event it began with (LogicEvent)
    bool    aborted = false; // the whole event ends: a script cannot catch that (pcall)
    bool    told = false;    // the editor knows where it ended (LogicWatch::problem)
    // Only in long events (logic/Script.cpp): when a script last looked at the clock, and the seconds counted until then
    std::chrono::steady_clock::time_point looked{};
    double                                spent = 0;
    double                                computed = 0; // threadSeconds at the first look
};

class LogicVm {
public:
    // The running script of a program. A copy begins anew: its local values stay behind, the variables do not
    struct ScriptHolder {
        std::unique_ptr<ScriptState> state;
        ScriptHolder();
        ScriptHolder(const ScriptHolder&);
        ScriptHolder(ScriptHolder&&) noexcept;
        ScriptHolder& operator=(ScriptHolder other) noexcept;
        ~ScriptHolder();
    };
    struct Stats {
        uint64_t events = 0, instructions = 0;
        double   seconds = 0;
        int      aborted = 0; // events that ended at the budget or were nested too deeply
    };

    void load(LogicProgram program);
    void resetVariables(); // all registers to the start values
    // Values of templates changed while the program runs (same templates, same order): whoever reads one from now on
    // gets the new one, what was computed or remembered before stays. texts: those of the program with new ones behind
    // them (programs of one match share their numbers: all get the same list) - see addTemplateTexts
    void setTemplates(std::shared_ptr<const TemplateTable> templates, const std::vector<std::string>& texts);
    // Executes all rules for this event
    void run(LogicEvent event, std::span<const double> args, LogicHost& host);

    // Calls a function the script of this program offers: its values in and out as registers, in the order of its
    // signature. false: the event that asked for it ends, problem = why (packed text)
    bool callFunction(std::string_view name, std::span<const double> in, std::span<double> out, LogicHost& host,
                      LogicSteps& steps, std::string& problem);

    const LogicProgram& program() const { return program_; }
    // A value of a variable: entry 0 .. size - 1 of a list (of a place or a vector: its parts x, (y,) z)
    double value(const LogicProgram::Variable& v, int entry = 0) const { return registers_[v.reg + (size_t)entry]; }
    void   setValue(const LogicProgram::Variable& v, double value, int entry = 0) { registers_[v.reg + (size_t)entry] = value; }
    // Every value of every variable by its name outside the rules (entryName): fn(variable, entry, name, value)
    template <typename Fn> void forEachValue(Fn&& fn) const {
        for (const LogicProgram::Variable& v : program_.variables)
            for (int e = 0; e < v.registers(); ++e) fn(v, e, entryName(v, e), value(v, e));
    }
    // The values of the variables a match saves (with those it keeps for new worlds, if asked) in the order of forEachValue,
    // and back: a moment of the match (node "Keep this moment"). What the script holds in locals stays as it is
    std::vector<double> storedValues(bool withKept) const {
        std::vector<double> values;
        for (const LogicProgram::Variable& v : program_.variables)
            if (v.saved || (withKept && v.kept))
                values.insert(values.end(), registers_.begin() + v.reg, registers_.begin() + v.reg + v.registers());
        return values;
    }
    void setStoredValues(std::span<const double> values, bool withKept) {
        size_t at = 0;
        for (const LogicProgram::Variable& v : program_.variables) {
            if (!v.saved && !(withKept && v.kept)) continue;
            if (at + (size_t)v.registers() > values.size()) return; // (of another version of the rules)
            std::copy_n(values.begin() + (std::ptrdiff_t)at, v.registers(), registers_.begin() + v.reg);
            at += (size_t)v.registers();
        }
        variablesChanged_ = true;
    }
    // A variable was set since the last call (for display and saving)
    bool takeVariablesChanged() { return std::exchange(variablesChanged_, false); }
    const Stats& stats() const { return stats_; }
    // Why and where the last aborted event ended (packed text, core/Text.h; empty: none so far)
    const std::string& abortText() const { return abortText_; }
    // Inside LogicHost::logicCall: where in the program the call stands - the same for every run of the same node, to
    // recognize it (a button of the last picture)
    uint32_t callPlace() const;
    // Watching (logic/LogicWatch.h): while on, run() notes the nodes whose instructions ran, each once – ranNodes()
    // names those of the last run(). Off (always but for "play in the editor") it costs one branch per instruction
    void setWatched(bool on) { watched_ = on; }
    bool watched() const { return watched_; }
    std::span<const uint32_t> ranNodes() const { return ran_; }
    // While watched and inside run(): the node whose instruction runs, behind the nodes that called into it (custom
    // events, "Run a rune"), the outermost first - for a host that wants to know who asked (the editor's screen page)
    std::span<const uint32_t> nodeChain() const { return chain_; }

private:
    friend class ScriptState; // (logic/Script.cpp, and what a script can call)
    friend struct ScriptApi;
    bool execute(const LogicProgram::Entry& entry, LogicHost& host, LogicSteps& steps);
    void startScript();
    void noteAbort(const LogicProgram::Entry& entry, bool tooDeep, std::span<const uint32_t> returns);
    void noteRan(uint32_t node) {
        if (node != 0 && std::find(ran_.begin(), ran_.end(), node) == ran_.end()) ran_.push_back(node);
    }

    LogicProgram        program_;
    std::vector<double> registers_;
    uint16_t            firstVariable_ = 0, endVariable_ = 0;
    bool                variablesChanged_ = false;
    Stats               stats_;
    std::string         abortText_;
    uint32_t            callPlace_ = 0;
    ScriptHolder        script_;
    bool                watched_ = false;
    std::vector<uint32_t> ran_; // nodes of the last run() (only while watched)
    std::vector<uint32_t> chain_; // see nodeChain()
};
