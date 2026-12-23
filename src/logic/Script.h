#pragma once

#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#include "logic/LogicGraph.h"
#include "logic/LogicProgram.h"

// Scripts: the rules of a match written in Luau (github.com/luau-lang/luau, a small typed Lua) instead of put together
// as a graph. A part of a project is one or the other, never both: runes/FOLDER/NAME.rune or runes/FOLDER/NAME.luau
// (Project.h Rune::script). Both know the same events, variables and functions, and to everything around them (saving,
// the values of a screen rune, server API, tests) a script is a LogicProgram like any other. The language as its users
// see it: docs/scripts.md.
//
//     var "Kills" { value = 0, saved = true, show = true }
//     on("enemy_defeated", function(enemy, by, template)
//         Kills += 1
//         if Kills == 10 then match.announce("Ten!") end
//     end)
//
// How it fits together:
// - Variables are declared (var) and live in the registers of the LogicVm, never in the script: what is saved, shown or
//   set from outside is that. In the script they are the only globals of its own; every other unknown name is an error
//   already when compiling. Locals of the script last until the match begins anew or is loaded.
// - The functions of the engine come from the catalog of the nodes (LogicNodes.cpp): the node "sound.play" is
//   sound.play(...) with its inputs in the order of the pins and its outputs as results. Nothing is listed here again.
// - Names (texts, templates, phases, items, settings) are strings in the script and the numbers of the compiler
//   outside. Texts have their numbers from the source (LogicProgram::texts): one put together while running has none.
// - compileScript() runs the script once without a game to learn what it declares; LogicVm::load runs it again to get
//   its functions. The top of a script therefore only declares: functions of the engine need an event.
//
// Scripts come with projects of other people: they get no files, no system, no code from strings; an event ends after
// kLogicBudget steps (loop rounds and calls, counted alike on every machine), a script has kScriptMemory at most.
constexpr size_t kScriptMemory = 32u << 20; // bytes
constexpr double kScriptSeconds = 1.0;      // an event that still runs then ends too (few steps that each take very long)

struct ScriptCode {
    std::string              path;     // of the script in the project, names it in messages
    std::string              bytecode; // made here, never read from a file
    std::vector<std::string> names;    // of its variables as the source declares them
    LogicContext             context;
    std::shared_ptr<const TemplateTable> templates; // what they say (template.property ...)
    NodeDomain               side = NodeDomain::Match;
    struct Call { // a rune it runs: the variables that one marks as its inputs and outputs, as they are named here
        std::string              path;
        std::vector<std::string> inputs, outputs;
    };
    std::vector<Call>        calls;
};

// What others can call: export("NAME", "who: player, points -> total", function ...)
struct ScriptFunction {
    std::string name, values; // values: as those of a custom event (LogicGraph.h parseEventValues)
};
// The functions a script offers; false: it has errors (then those before the first one)
bool scriptFunctions(std::string_view source, std::vector<ScriptFunction>& functions);
// The runes a script runs - call("PATH", ...) - with the line of the first call, each once
std::vector<std::pair<std::string, int>> scriptCalls(std::string_view source);

// Compiles a script. runes: the graphs of the runes it calls, put together (Project::graphOf). errors and texts as for
// compileLogic, the errors name their line
LogicProgram compileScript(std::string_view source, std::string_view path, LogicGraph runes, const LogicContext& context,
                           std::vector<LogicError>& errors, std::vector<std::string> texts = {},
                           NodeDomain side = NodeDomain::Match);

// Every event and function a script of this side knows, one per line with its values
std::string scriptReference(NodeDomain side = NodeDomain::Match);

struct lua_State;

// A script while it runs, for LogicVm (and once for compileScript)
class ScriptState {
public:
    // For a program: registers = its variables as they are now, the top of the script may read them
    ScriptState(const LogicProgram& program, std::vector<double>& registers);
    ~ScriptState();
    ScriptState(const ScriptState&) = delete;
    ScriptState& operator=(const ScriptState&) = delete;

    // The rule hears this event (the filters behind the name of the event)
    bool wants(int rule, std::span<const double> args) const;
    // Runs a rule or a function; false: it was aborted, problem = why (packed text)
    bool run(int rule, std::span<const double> args, LogicVm& vm, LogicHost& host, LogicSteps& steps, std::string& problem);
    bool call(std::string_view name, std::span<const double> in, std::span<double> out, LogicVm& vm, LogicHost& host,
              LogicSteps& steps, std::string& problem);

private:
    friend struct ScriptApi;      // the functions the script calls (Script.cpp)
    friend struct ScriptCompiler; // compileScript
    struct Variable {
        LogicVariable       def;
        int                 reg = -1;      // -1: only being declared
        bool                known = false; // its "var" was reached
        std::vector<double> start;         // registers while declaring
        int                 proxy = 0;     // a list: the object that stands for it (reference)
    };
    struct Rule {
        const NodeDef* event = nullptr;
        int            function = 0; // reference
        int            line = 0;
        std::vector<std::pair<int, double>> filters; // place among the details of the event, value it must have
    };
    struct Function {
        ScriptFunction def;
        EventValues    values;
        int            function = 0;
    };
    // What runs at the moment
    struct Running {
        LogicVm*    vm = nullptr;   // nullptr: the top of the script
        LogicHost*  host = nullptr;
        LogicSteps* steps = nullptr;
        double*     registers = nullptr;
    };

    ScriptState(std::shared_ptr<const ScriptCode> code, std::vector<std::string>& texts, bool strict); // declaring
    void open();                     // the names a script knows
    bool load(std::string& problem); // runs the top of the script; false: errorLine_, error_
    // Runs a function (reference): push puts its values on the stack and returns their number, take reads the results
    template <typename Push, typename Take>
    bool protectedCall(int function, int results, const Running& running, Push&& push, Take&& take);
    std::string problemOf(uint8_t event) const; // what is said about an event that failed
    double* cells(Variable& v) { return declaring_ ? v.start.data() : running_.registers + v.reg; }

    std::shared_ptr<const ScriptCode> code_;
    std::vector<std::string>*         newTexts_ = nullptr; // declaring: texts get their numbers here
    std::vector<std::string>          texts_;
    std::unordered_map<std::string, double> textNumbers_;
    std::vector<Variable>             variables_; // as ScriptCode::names
    std::unordered_map<std::string_view, int> variableNumbers_;
    std::vector<Rule>                 rules_;
    std::vector<Function>             functions_;
    lua_State*                        L_ = nullptr;
    size_t                            memory_ = 0;
    bool                              declaring_ = false, strict_ = true, loaded_ = false, importing_ = false;
    Running                           running_;
    int                               printedNow_ = 0, printed_ = 0; // lines of print: in this event, in all
    int                               errorLine_ = 0; // of the last error (0: unknown) and its text without the place
    std::string                       error_, abort_; // abort_: packed text if the whole event ended
};
