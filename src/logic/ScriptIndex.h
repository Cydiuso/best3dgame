#pragma once

#include <functional>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "logic/LogicNodes.h"

// What the sources of a project's scripts (logic/Script.h) say to someone who writes them: which names there are and
// where they were made, what fits at the caret, which call the caret stands in. Only read, never run or compiled, so
// it also works in the middle of a line that is still being typed. The tab of a script uses it (editor/EditorScript.cpp).
//
// - readScript() reads one source with the parser of Luau, which goes on behind mistakes: every local with the part of
//   the source it is known in, functions, the fields of tables, variables (var), exports and rules (on).
// - ScriptIndex keeps that for all scripts and reads only those anew whose text changed. It follows names across files:
//   Common.member is the function of the table that the script behind `local Common = use "Battle/Common"` returns, and
//   a local that is only another name (local entry = screen.entry) stands for what it names.
//
// Places are bytes into the text, lines and columns count from 0.

struct ScriptSymbol {
    enum class Kind : uint8_t { Local, Parameter, Field, Variable, Export, Rule };
    Kind        kind = Kind::Local;
    std::string name;             // "member"; of a rule its event
    std::string owner;            // a field: what stands before it in the source ("Common")
    bool        function = false;
    std::string values;           // of a function its parameters ("team, k"), otherwise what it is set to ("40"), if short
    std::string help;             // the comment above it or behind it on its line
    std::string same;             // only another name for this: "Draw.box", "screen.entry"
    std::string module;           // use "PATH"
    size_t      at = 0;           // where its name stands
    int         line = 0;
    size_t      from = 0, to = 0; // locals and parameters: known in this part of the source
    int         table = -1;       // its fields (ScriptOutline::tables)
    bool        made = false;     // a function written here, not one of a call (they make the list of the functions)
};

struct ScriptOutline {
    std::vector<ScriptSymbol>     symbols; // in the order of the source
    std::vector<std::vector<int>> tables;  // numbers of symbols
    int                           result = -1; // the table the script returns at its end
    std::vector<std::string>      uses;        // use "PATH"
};
ScriptOutline readScript(std::string_view source);
bool          scriptReadable(std::string_view source); // no mistake for the parser: every block has its end

// Where a text stands in another one (bytes, none over another): words = not inside another name
struct TextSearch {
    std::string what;
    bool        words = false, matchCase = false;
    bool        operator==(const TextSearch&) const = default;
};
std::vector<size_t> placesOf(std::string_view text, const TextSearch& search);

// What the engine offers to scripts: an event or a function, with the line that names its values (scriptReference)
struct ScriptWord {
    std::string    key, line; // "enemy.nearest" or the name of an event
    const NodeDef* def = nullptr;
    bool           event = false;
};
const std::vector<ScriptWord>& scriptWords(bool screen);
const ScriptWord*              scriptWord(std::string_view key, bool event, bool screen);

// The words and functions of scripts that come neither from a node nor from the project: "on", "math.floor" ...
struct ScriptBasic {
    const char* key;
    const char* values; // of a function: what stands in its brackets; nullptr: no function
    const char* help;   // English (translated when shown), "" for those everyone knows from Lua
};
std::span<const ScriptBasic> scriptBasics();

// The call a place of the source stands in: f(a, |
struct ScriptCall {
    std::string callee;           // "sound.play", empty = none
    size_t      at = 0;           // where the callee begins
    int         value = 0;        // which value, from 0
    bool        byName = false;   // inside the table that is the only value so far: f({ name = |
    bool        inTable = false;  // inside a table that is a value (byName too)
    std::string key;              // ... the name whose value is written, empty = a name is expected
    std::string first;            // the first value, if it is a fixed text
};
// What the place itself is part of
struct ScriptPlace {
    enum class In : uint8_t { Code, Text, Comment, Number } in = In::Code;
    size_t                   from = 0; // where the word before the caret begins; in a text its first character
    std::vector<std::string> chain;    // "Draw", "box" for Draw.bo|: all of it but the word itself
    std::string              word;     // before the caret
    bool                     names = false; // behind "local", "function", "for": a new name is made up here
    ScriptCall               call;
};
ScriptPlace scriptPlace(std::string_view source, size_t caret);

// Something that fits at the caret
struct ScriptChoice {
    enum class Kind : uint8_t { Local, Field, Function, Variable, Library, Engine, Event, Word, Value, Text };
    Kind           kind = Kind::Local;
    std::string    label;         // the name, what is typed is compared with
    std::string    insert;        // replaces the word before the caret
    int            back = 0;      // the caret ends so many bytes before the end of it
    std::string    values, help;  // shown beside and below it; help: of the engine in English (translated: node or basic)
    const NodeDef* node = nullptr;
    int            rank = 0;      // smaller = further up
};

// What a script can name beside what stands in the scripts themselves
struct ScriptSurroundings {
    std::vector<std::string> variables;                       // of the runes of these rules
    std::vector<std::pair<std::string, std::string>> events;  // custom events of the runes: name and values
    std::vector<std::string> paths;                           // of all runes and scripts, for use and call
    // The names a value of a function of the engine can have (def, number of the value, the first value); def == nullptr:
    // files that any text may name
    std::function<std::vector<std::string>(const NodeDef* def, size_t pin, const std::string& first)> names;
};

class ScriptIndex {
public:
    struct Source {
        std::string_view path, text;
        bool             screen = false;
    };
    void update(std::span<const Source> all);                  // the scripts there are; unchanged ones cost a comparison
    void update(std::string_view path, std::string_view text); // the one being written

    struct Found {
        std::string         path; // of the script, empty = none
        const ScriptSymbol* symbol = nullptr;
        std::string         engine; // a function of the engine or of Luau instead: "sound.play"
        bool                file = false; // the script `path` itself (use "PATH")
        explicit operator bool() const { return !path.empty() || !engine.empty(); }
    };
    // What a chain of names means at a place of a script. follow: through locals that are only another name
    Found find(std::string_view path, std::span<const std::string> chain, size_t at, bool follow = true) const;
    Found findAt(std::string_view path, size_t at) const; // of the name (or the text of use, call, trigger) at a place

    // What fits before the caret, best first. wanted: asked for (Ctrl+Space): also without a letter typed
    std::vector<ScriptChoice> choices(std::string_view path, const ScriptPlace& place, size_t caret, bool wanted,
                                      const ScriptSurroundings& around) const;

    const ScriptOutline* outline(std::string_view path) const;
    const std::string*   text(std::string_view path) const;
    bool                 screen(std::string_view path) const;

    // Where a text stands in all scripts, one hit per line
    struct Hit {
        std::string path;
        int         line = 0, column = 0; // bytes, of the first place in the line
        int         places = 1;           // how many there are in it
        std::string text;                 // the line without its indent
    };
    std::vector<Hit> search(const TextSearch& search, size_t most) const;

private:
    struct Entry {
        std::string   text;
        bool          screen = false;
        ScriptOutline outline;
    };
    struct Step { // where a chain of names has led
        const std::string* path = nullptr;
        const Entry*       entry = nullptr;
        const ScriptSymbol* symbol = nullptr;
        int                table = -1;
        std::string        engine;
        bool               file = false;
    };
    Step                      step(const std::string& path, const Entry& entry, std::span<const std::string> chain, size_t at, bool follow, int depth) const;
    Step                      settle(Step from, int depth) const;
    std::vector<const std::string*> together(std::string_view path) const; // the scripts of the same rules, this one first
    std::map<std::string, Entry, std::less<>> entries_;
};
