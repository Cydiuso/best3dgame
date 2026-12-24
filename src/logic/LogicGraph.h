#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "logic/LogicNodes.h"

// Graph of the visual logic as the editor edits it and the project file stores it: nodes (kind from the catalog,
// position on the canvas, fixed values of the unconnected inputs), links and variables.
// The game does not run this graph but the program compiled from it (LogicProgram.h).
// Fixed value of an input: number/truth in number, everything named (text, template, phase, item) in text
struct PinValue {
    double      number = 0;
    std::string text;
};

struct LogicNode {
    uint32_t              id = 0;   // fixed, > 0
    std::string           type;     // NodeDef::key
    float                 x = 0, y = 0; // position on the canvas (UI units)
    std::string           param;    // variable nodes: name of the variable
    std::vector<PinValue> values;   // per input (index as in LogicGraph::inputs)
};

// Link from an output to an input. exec: control flow (fromPin = index into LogicGraph::execOutputs, toPin = 0), otherwise data
// (indices into outputs() or inputs())
struct LogicLink {
    uint32_t from = 0, to = 0;
    uint8_t  fromPin = 0, toPin = 0;
    bool     exec = false;
};

// What a custom event takes and gives back, from the text of its node (LogicNode::param): "x, y, who: player -> hits".
// Names with a kind behind a colon (the words of a variable in the file, without one: number). The nodes that trigger
// it or give back carry the same text, so every graph knows its pins (Project::refreshParts keeps them alike)
struct EventValues {
    std::vector<PinDef> in, out; // (keys and names are kept for the whole run: safe to keep)
    std::string         error;   // empty: fine; otherwise packed text (shown with trText)
};
EventValues parseEventValues(std::string_view text);
// The word of a kind of variable in a file ("number", "bool", "text" ...); false: there is no such kind
bool variableKindOf(std::string_view word, PinType& type);

constexpr int kMaxListEntries = 1024; // entries of a list variable (a board of 32 x 32, the names of 64 figures)

// Variable of the game mode (visible to all rules)
struct LogicVariable {
    // Hud = the value goes to the clients, where the graph of a screen rune reads it by its name (node "Value of the
    // match"). (Older rune files say "show=round" / "show=rounds" for a HUD the engine once drew itself: read as Hud)
    enum class Show : uint8_t { None, Screen };
    std::string name;
    PinType     type = PinType::Number; // number, truth or text
    double      value = 0;              // start value (of every entry of a list)
    std::string text;                   // start value of a text (a text, a color "#RRGGBB", the name of an image)
    // A pin of the rune when another runs it as a building block (node "Run a rune"): the caller sets an input
    // before the rune runs and reads an output afterwards. file: "in" / "out"
    enum class Pin : uint8_t { None, Input, Output };
    Pin         pin = Pin::None;
    // Only in the graph a rune runs with (Project::graphOf: its own graph and those of the runes it uses and runs):
    // the rune a pin belongs to. There the variable is named "RUNE:NAME", so two runes may both have an input "x"
    // (file: of "RUNE"). pinName() = the name of the pin
    std::string owner;
    std::string_view pinName() const {
        return owner.empty() ? std::string_view(name) : std::string_view(name).substr(std::min(name.size(), owner.size() + 1));
    }
    // Entries: 1 = one value; more = a list (nodes "Entry of a list", "Set entry of a list"; e.g. the fields of a board).
    // Elsewhere (saving, HUD, server API) its entries are named NAME[1], NAME[2], ... (logic/LogicProgram.h entryName)
    int         size = 1;
    // A list may start with a value of its own in each entry (a table: names, sizes, a board to begin with): these
    // for the first entries, value for the rest. file: values=1,2,3
    std::vector<double> values;
    bool        saved = false;          // saved with the match
    bool        kept = false;           // kept for the next worlds of the project: a new match begins with the values the
                                        // last one had (WorldStore::loadKept) - e.g. the looks players gave their team
    Show        show = Show::None;
};

// Comment on the canvas: a frame with a title around nodes that belong together. Only for the reader of the graph –
// the compiler does not know it and a match never gets it (the styles packed for the clients leave them out)
struct LogicComment {
    uint32_t    id = 0;     // fixed, > 0 (numbers of their own, apart from those of the nodes)
    float       x = 0, y = 0, w = 300, h = 200; // on the canvas (UI units); the title strip lies inside at the top
    std::string text;
    uint8_t     color = 0;  // 0 = neutral, 1..8 = the colors of the rows in the list of the objects (editor)
};
inline constexpr float kCommentHeadH = 26, kCommentMinW = 120, kCommentMinH = 60; // units

// What a rune looks like to a rune that runs it (node "Run a rune"): its path, the variables it marks as pins
// (inputs first) and its exits (the names of its nodes "Run an exit": flow pins of the caller). The project fills
// this in for every graph (Project::refreshParts) - it is not part of the file
// A function of a script is such a part too (node "Call a function of a script"): its path is "SCRIPT#FUNCTION"
inline constexpr char kScriptFunctionMark = '#';
struct RunePart {
    std::string                path;
    std::vector<LogicVariable> inputs, outputs;
    std::vector<std::string>   exits;
    std::string                values; // a function of a script: as its source says them (parseEventValues)
};
// The exits of a graph: the names of its nodes "Run an exit" in the order they stand in it, each once. path: only
// those of this rune (the graph a rune runs with holds several), empty = all
std::vector<std::string> runeExits(const struct LogicGraph& graph, std::string_view path = {});
inline constexpr std::string_view kExitKey = "exit:"; // a flow pin of an exit in the file: "exit:NAME"
// What the templates of the project say (logic/Project.h AssetTemplate), for the nodes that read them on every side - the
// rules, a character, a camera, the screen: the compiler lays the values asked for into the program as a table, so
// reading one costs an instruction and needs nobody. The project gives it to every graph it puts together
// (Project::graphOf), the client to those the server sent. Not part of the file
struct TemplateTable {
    struct Value {
        std::string key, name;     // of the property: as in the file, as displayed (either works in a node)
        double      number = 0;
        std::string text;
        bool        image = false; // the text names an image of the project
        int         link = -1;     // the text names a template: its place in the table
    };
    struct Template {
        std::string        name, type; // (type = its base type or the type of the project)
        std::string        replaces;   // the template of a package it stands in for (logic/Project.h AssetTemplate)
        std::vector<Value> values;
        const Value*       find(std::string_view property) const;
    };
    std::vector<Template> templates; // in the order of the project: the number of a template is its place here
};

struct LogicGraph {
    std::shared_ptr<const TemplateTable> templates;
    std::vector<LogicNode>     nodes;
    std::vector<LogicLink>     links;
    std::vector<LogicVariable> variables;
    std::vector<LogicComment>  comments;
    std::vector<RunePart>      parts; // the runes this one can run (see RunePart)
    const RunePart*            part(std::string_view path) const;
    // "Run a rune" finds that rune: among the parts (a graph being edited) or in this graph itself (the graph a rune
    // runs with has the variables and the flows "This rune is run" of all its runes)
    bool                       canRun(std::string_view path) const;
    // Lines of the file that name pins of a rune not known yet (runes are read one by one: "value" and "data" at a
    // node "Run a rune"). resolveParts() takes them over once the project has told the graph its parts
    std::vector<std::vector<std::string>> pending;
    void                       resolveParts();
    // The parts as they are now. Links and fixed values at the nodes "Run a rune" follow their pins by name (they
    // are kept by number: a rune that got a pin in front of the others must not shift them)
    void                       setParts(std::vector<RunePart> next);

    LogicNode*           find(uint32_t id);
    const LogicNode*     find(uint32_t id) const;
    const LogicVariable* variable(std::string_view name) const;
    LogicComment*        findComment(uint32_t id);
    const LogicComment*  findComment(uint32_t id) const;
    uint32_t             addComment(float x, float y, float w, float h, std::string_view text); // returns its number

    // Data pins of a node (variable nodes: by the type of their variable)
    std::vector<PinDef> inputs(const LogicNode& node) const;
    std::vector<PinDef> outputs(const LogicNode& node) const;
    // Flow outputs of a node: those of its kind (nodeExecOutputs), at "Run a rune" then the exits of its rune.
    // Names as displayed (an exit: as its rune names it) and the same for the file
    std::vector<std::string> execOutputs(const LogicNode& node) const;
    std::vector<std::string> execOutputKeys(const LogicNode& node) const;

    // New node with the default values of its kind; returns its number (0: unknown kind)
    uint32_t add(std::string_view type, float x, float y, std::string_view param = {});
    void     remove(uint32_t id); // with all links
    // Connect. Returns empty or the reason why it does not work. A data input and an exec output have at most one link
    // – an old one is replaced.
    std::string connect(const LogicLink& link);
    void        disconnectInput(uint32_t node, uint8_t pin, bool exec);  // everything that arrives there
    void        disconnectOutput(uint32_t node, uint8_t pin, bool exec); // everything that leaves there
    const LogicLink* inputLink(uint32_t node, uint8_t pin) const;        // data link at this input
    // New text of a node whose pins follow from it ("Formula", the values of a custom event): links and fixed values
    // stay at the pin of the same name and kind (a pin that is gone loses them)
    void setPinText(LogicNode& node, std::string text);

    // Takes the nodes, links and variables of another graph in (a rune that uses another: Project::graphOf). Its nodes
    // get numbers behind those of this graph; a variable both name is one variable (the first one says its start
    // value), so the two graphs share it. Comments stay behind
    uint32_t merge(const LogicGraph& part); // returns what was added to the node numbers of the part
    // Text of the project file: lines "variable ...", "node ...", "value ...", "flow ...", "data ...", "comment ..."
    // (comments: only for the file of a rune and the clipboard, not for what a match is sent)
    void appendText(std::string& out, bool comments = true) const;
    // Take over one line (already split into words, see splitLine); false + error on an error
    bool parseLine(const std::vector<std::string>& words, std::string& error);
};

// Split a line into words: separated by spaces, "in quotes" stay together (\" and \\ inside)
std::vector<std::string> splitLine(std::string_view line);
// Word for the file: in quotes
std::string quoteText(std::string_view text);
// Number short and exact (without superfluous decimals)
std::string numberText(double value);
std::string colorText(double value); // color 0xRRGGBB as "#RRGGBB" (parseNumberText reads that too)
bool        parseNumberText(std::string_view text, double& value);
