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
// - Several scripts and runes can be one program (ScriptSet): a rune whose "uses" name a script, a script with
//   use "PATH". All of them share one set of variables; every script is a chunk of the same Luau state. trigger("NAME")
//   and the node "Trigger custom event" reach the custom events of the runes and what the scripts export alike.
//
// - A script whose first line is "--!screen" draws the screen (NodeDomain::Screen) instead of being rules: the clients
//   get its source with the content and compile it themselves (rules/PlayStyle.h ScreenStyle::scripts).
// - A function of the engine takes its values in their order or by name: screen.text({ text = "Hi", x = 10 }).
//
// Scripts come with projects of other people: they get no files, no system, no code from strings; an event ends after
// kLogicBudget steps (loop rounds and calls, counted alike on every machine), a script has kScriptMemory at most.
constexpr size_t kScriptMemory = 32u << 20; // bytes
// (generous: now and then a whole machine stands still for a second, and half a map is worse than a late one)
constexpr double kScriptSeconds = 2.5;      // an event that still computes then ends too (few steps that each take very long)
constexpr double kScreenSeconds = 0.25;     // ... of a screen, which is drawn anew for every picture

// What others can call: export("NAME", "who: player, points -> total", function ...)
struct ScriptFunction {
    std::string name, values; // values: as those of a custom event (LogicGraph.h parseEventValues)
};

struct ScriptCode {
    struct Chunk {
        std::string path;     // of the script in the project, names it in messages
        std::string bytecode; // made here, never read from a file
    };
    std::vector<Chunk>       chunks;   // the scripts of the program in the order they begin
    std::vector<std::string> runes;    // that belong to it (use "PATH" of a rune does nothing more than name it)
    std::vector<std::string> names;    // of the variables: first those the scripts declare, then those of the runes
    size_t                   declared = 0; // how many the scripts declare
    std::vector<ScriptFunction> exports;   // as the sources say it
    LogicContext             context;
    std::shared_ptr<const TemplateTable> templates; // what they say (template.property ...)
    NodeDomain               side = NodeDomain::Match;
    struct Call { // a rune it runs: the variables that one marks as its inputs and outputs, as they are named here
        std::string              path;
        std::vector<std::string> inputs, outputs;
    };
    std::vector<Call>        calls;
};

// What the lines "--!..." at the top of a script say about it
struct ScriptHead {
    bool screen = false;  // "--!screen": it draws the screen
    bool pointer = false; // "--!screen pointer": with a mouse pointer (ScreenStyle::pointer)
    bool fits = false;    // "--!screen fits": it scales itself to the window (ScreenStyle::fitsWindow)
    bool shared = false;  // "--!shared": plain data and helpers, the rules and the screen may both use it
};
ScriptHead scriptHead(std::string_view source);
// Every text written in a source, each once, in their order
std::vector<std::string> scriptTexts(std::string_view source);
// The source without its comments, for a finished game (editor/GameExport.h): every line keeps its number, so a message about
// an error still fits. What stands in "--!" lines stays. A source with errors comes back as it is
std::string withoutComments(std::string_view source);

// The functions a script offers; false: the text cannot be read
bool scriptFunctions(std::string_view source, std::vector<ScriptFunction>& functions);
// The runes a script runs - call("PATH", ...) - and what belongs to it - use "PATH" - with the line of the first one, each once
struct ScriptLinks {
    std::vector<std::pair<std::string, int>> calls, uses;
};
ScriptLinks scriptLinks(std::string_view source);
// A path in a script of a package names a rune of that package unless it says another
std::string scriptPath(std::string_view script, std::string_view path);

// Names another rune in call("PATH" and use "PATH"; true: there was something to change
bool renameInScript(std::string& source, std::string_view before, std::string_view after);

struct ScriptProfile; // where the time goes (Script.cpp)
struct ScriptHeap {   // of a Luau state, bytes
    size_t used = 0, grown = 0; // grown: all that was ever added
};

// What becomes one program
struct ScriptSet {
    struct Source {
        std::string path, text;
    };
    std::vector<Source>      scripts;
    std::vector<std::string> runes; // the paths of those in the graph
    std::string              main;  // the rune or script compiled: mistakes elsewhere name their script
};
// Compiles them. runes: the graphs of the runes, put together (Project::graphOf). errors and texts as for compileLogic;
// the errors name their line (LogicError::line only in the script `main`)
LogicProgram compileScript(const ScriptSet& set, LogicGraph runes, const LogicContext& context,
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

    // While a function of the engine runs: which call of the source it is, with the calls it stands in - the same in
    // every run (LogicVm::callPlace)
    uint32_t callPlace() const;
    bool     inFunction() const { return calling_ != nullptr; }
    // LogicVm::setTemplates
    void     setTemplates(std::shared_ptr<const TemplateTable> templates, const std::vector<std::string>& texts);

private:
    friend struct ScriptApi;      // the functions the script calls (Script.cpp)
    friend struct ScriptCompiler; // compileScript
    struct Variable {
        LogicVariable       def;
        int                 reg = -1;      // -1: only being declared
        bool                known = false; // its "var" was reached (that of a rune: always)
        bool                ofRune = false; // while declaring: what a rune says about it counts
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
    struct Event { // a custom event of the runes of the program (LogicProgram::events, same index)
        std::string name;
        EventValues values;
    };
    struct Chunk {
        int  function = 0, result = 0; // references
        bool begun = false, done = false;
    };
    // What runs at the moment
    struct Running {
        LogicVm*    vm = nullptr;   // nullptr: the top of the script
        LogicHost*  host = nullptr;
        LogicSteps* steps = nullptr;
        double*     registers = nullptr;
    };

    ScriptState(std::shared_ptr<const ScriptCode> code, std::vector<std::string>& texts); // declaring
    void open();                     // the names a script knows
    bool load(std::string& problem); // runs the top of every script; false: errorPath_, errorLine_, error_
    // Runs a function (reference): push puts its values on the stack and returns their number, take reads the results
    template <typename Push, typename Take>
    bool protectedCall(int function, int results, const Running& running, Push&& push, Take&& take);
    std::string problemOf(uint8_t event) const; // what is said about an event that failed
    void tellEditor(LogicSteps& steps) const;   // ... and where, to an editor that watches (logic/LogicWatch.h)
    double* cells(Variable& v) { return declaring_ ? v.start.data() : running_.registers + v.reg; }

    std::shared_ptr<const ScriptCode> code_;
    std::shared_ptr<const TemplateTable> templates_; // as they are now (LogicProgram::templates)
    std::vector<std::string>*         newTexts_ = nullptr; // declaring: texts get their numbers here
    std::vector<std::string>          texts_;
    struct TextHash { // (finds a text of the script without making a string of it first)
        using is_transparent = void;
        size_t operator()(std::string_view text) const { return std::hash<std::string_view>{}(text); }
    };
    std::unordered_map<std::string, double, TextHash, std::equal_to<>> textNumbers_;
    struct Native { // a function of the engine
        const NodeDef*           def = nullptr;
        std::vector<const char*> keys; // of its inputs as Luau keeps them (the same address for the same text)
        std::vector<int>         cells;    // the first register of each input
        // The registers of inputs that are left out, as far as they are the same in every call: NaN = asked each time
        // (a text the first time it is left out, a name of the project by who calls)
        std::vector<double>      defaults;
    };
    std::vector<std::unique_ptr<Native>> natives_;
    std::vector<Variable>             variables_; // as ScriptCode::names
    std::unordered_map<std::string_view, int> variableNumbers_;
    std::vector<Rule>                 rules_;
    std::vector<Function>             functions_;
    std::vector<Event>                events_;
    std::vector<Chunk>                chunks_; // as ScriptCode::chunks
    lua_State*                        L_ = nullptr;
    lua_State*                        calling_ = nullptr; // inside LogicHost::logicCall of a function of the script
    ScriptHeap                        heap_;
    std::unique_ptr<ScriptProfile>    profile_; // only with B3D_SCRIPT_PROFILE
    bool                              declaring_ = false, loaded_ = false, importing_ = false;
    Running                           running_;
    int                               printedNow_ = 0, printed_ = 0; // lines of print: in this event, in all
    int                               errorLine_ = 0; // of the last error (0: unknown), its script and its text without the place
    std::string                       errorPath_, error_, abort_; // abort_: packed text if the whole event ended
    std::string                       abortWhy_, abortPath_;      // ... shortly why, and its place
    int                               abortLine_ = 0;
};
