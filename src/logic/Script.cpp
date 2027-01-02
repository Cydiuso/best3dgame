// Scripts (Luau) as the rules of a match: compiling (compileScript), what a script knows and may do (ScriptApi) and
// running it for a LogicVm (ScriptState). See Script.h.
#include "logic/Script.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <format>
#include <map>
#include <unordered_set>

#include "Luau/Ast.h"
#include "Luau/BytecodeBuilder.h"
#include "Luau/Compiler.h"
#include "Luau/Parser.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/LogicWatch.h"
#include "lua.h"
#include "lualib.h"

namespace {
constexpr int    kMaxNested = 16;       // calls between scripts and runes that wait for each other (each needs C++ stack)
constexpr int    kMaxCells = 48;        // registers of all pins of a function in one direction
constexpr size_t kMaxErrors = 20;       // of one script
constexpr int    kPrintsPerEvent = 20, kPrints = 1000; // lines a script may write into the log
constexpr size_t kPrintBytes = 400;     // of one line
constexpr size_t kSearchText = 64u << 10, kSearchPattern = 256; // bytes string.find and the like take at most
constexpr size_t kDeclaredText = 4096, kDeclaredTexts = 20000;   // bytes and number of texts put together at the top
constexpr int    kListTag = 1;          // userdata that stands for a list variable (holds the number of the variable)

// Arithmetic Luau has itself; what is left of the computing nodes becomes functions like those of the game world
bool plainArithmetic(LogicOp op) {
    switch (op) {
    case LogicOp::Distance:
    case LogicOp::Offset:
    case LogicOp::Approach:
    case LogicOp::Animation:
    case LogicOp::Noise: // (in place of Luau's own, which has no seed: the same curve as in a rune)
    case LogicOp::VectorOffset:
    case LogicOp::Direction:
    case LogicOp::Angles: return false;
    default: return true;
    }
}

// The node is a function of scripts of this side
bool isFunction(const NodeDef& def, NodeDomain side) {
    if (def.kind == NodeKind::Table) return nodeFits(def, side);
    if (def.kind == NodeKind::Layout) return nodeFits(def, side);
    return (def.kind == NodeKind::Action || def.kind == NodeKind::Pure) && nodeFits(def, side) &&
           (def.native || !plainArithmetic((LogicOp)def.code)) && std::string_view(def.key) != "math.random";
}

int cellsOf(const std::vector<PinDef>& pins) {
    int cells = 0;
    for (const PinDef& pin : pins) cells += pinSlots(pin.type);
    return cells;
}

// How a kind of value is called in a script
const char* kindWord(PinType type) {
    switch (type) {
    case PinType::Bool: return "true or false";
    case PinType::Text: return "a text";
    case PinType::Player: return "a player (number)";
    case PinType::Enemy: return "an enemy (number)";
    case PinType::Template: return "the name of a template";
    case PinType::Phase: return "the name of a phase";
    case PinType::Item: return "the name of an item";
    case PinType::Setting: return "the name of a setting";
    case PinType::Place:
    case PinType::Vector: return "a vector";
    default: return "a number";
    }
}

// Number of a name of the project, -1 = there is none. script: the one that names it - in a package its templates and
// items have no mark. templates: which of them stands in for one of a package (AssetTemplate::replaces)
double numberOfName(const LogicContext& context, const TemplateTable* templates, PinType type, std::string_view name,
                    std::string_view script = {}) {
    if (type == PinType::Item || type == PinType::Template) {
        if (script.starts_with(kPackageMark) && !name.starts_with(kPackageMark))
            if (const double own = numberOfName(context, templates, type, scriptPath(script, name)); own >= 0) return own;
        if (templates && name.starts_with(kPackageMark))
            if (const auto t = std::ranges::find(templates->templates, name, &TemplateTable::Template::replaces); t != templates->templates.end())
                name = t->name;
    }
    if (type == PinType::Item) {
        for (const auto& [item, number] : context.items)
            if (item == name) return number;
        for (const auto& [item, number] : context.items) // (the name players read, as template_text gives it)
            if (item.starts_with(kPackageMark) && shownName(item) == name) return number;
        return -1;
    }
    const auto& names = type == PinType::Phase ? context.phases : type == PinType::Setting ? context.settings : context.templates;
    auto        it = std::ranges::find(names, name);
    if (it == names.end() && type == PinType::Template)
        it = std::ranges::find_if(names, [&](const std::string& n) { return n.starts_with(kPackageMark) && shownName(n) == name; });
    return it == names.end() ? -1 : (double)(it - names.begin());
}
// Whether any template has a property of this name (nothing known about templates: yes)
bool knownProperty(const TemplateTable* all, std::string_view name) {
    return !all || all->templates.empty() || std::ranges::any_of(all->templates, [&](const auto& t) { return t.find(name) != nullptr; });
}
bool isProjectName(PinType type) { return pinIsNamed(type) && type != PinType::Text; }

// --- What the source says without running it ---
struct SourceReader : Luau::AstVisitor {
    struct Name {
        std::string name;
        int         line;
    };
    struct Member {
        std::string library, name;
        int         line;
    };
    struct Argument { // a fixed text given to a function of the engine
        const NodeDef* def;
        size_t         pin;
        std::string    text;
        int            line;
    };
    std::vector<std::string> texts, variables;
    std::vector<Name>        calls, uses, triggers, globals, assigned;
    std::vector<ScriptFunction> exports;
    std::vector<Member>      members;
    std::vector<Argument>    arguments;
    std::vector<Name>        unknown; // what is wrong with the values given to a function of the engine

    static int lineOf(const Luau::AstNode* node) { return (int)node->location.begin.line + 1; }
    static std::string textOf(const Luau::AstExprConstantString* text) { return {text->value.data, text->value.size}; }

    bool visit(Luau::AstExprConstantString* node) override {
        texts.push_back(textOf(node));
        return true;
    }
    bool visit(Luau::AstExprGlobal* node) override {
        globals.push_back({node->name.value, lineOf(node)});
        return true;
    }
    bool visit(Luau::AstExprIndexName* node) override {
        if (const auto* library = node->expr->as<Luau::AstExprGlobal>())
            members.push_back({library->name.value, node->index.value, lineOf(node)});
        return true;
    }
    bool visit(Luau::AstExprCall* node) override {
        if (const auto* function = node->func->as<Luau::AstExprGlobal>(); function && node->args.size > 0) {
            const auto* text = node->args.data[0]->as<Luau::AstExprConstantString>();
            if (text && function->name == "var") variables.push_back(textOf(text));
            if (text && function->name == "call") calls.push_back({textOf(text), lineOf(node)});
            if (text && function->name == "use") uses.push_back({textOf(text), lineOf(node)});
            if (text && function->name == "trigger") triggers.push_back({textOf(text), lineOf(node)});
            if (text && function->name == "export" && node->args.size > 1) {
                const auto* values = node->args.data[1]->as<Luau::AstExprConstantString>();
                if (values || node->args.size == 2) exports.push_back({textOf(text), values ? textOf(values) : std::string()});
            }
        }
        if (const auto* member = node->func->as<Luau::AstExprIndexName>())
            if (const auto* library = member->expr->as<Luau::AstExprGlobal>())
                if (const NodeDef* def = findNodeDef(std::string(library->name.value) + "." + member->index.value))
                    if (def->kind == NodeKind::Table && node->args.size > 0 && node->args.data[0]->is<Luau::AstExprTable>())
                        unknown.push_back({std::format("{} takes its values in their order", def->key), lineOf(node)});
                    else if (const auto* named = node->args.size == 1 || (node->args.size == 2 && def->kind == NodeKind::Layout) ? node->args.data[0]->as<Luau::AstExprTable>() : nullptr)
                        readNamed(*def, *named);
                    else {
                        const size_t most = def->in.size() + (def->kind == NodeKind::Layout ? 1 : 0), given = node->args.size;
                        // (a call or ... at the end may stand for no value at all)
                        const Luau::AstExpr* last = given ? node->args.data[given - 1] : nullptr;
                        if (given > most && !last->is<Luau::AstExprCall>() && !last->is<Luau::AstExprVarargs>())
                            unknown.push_back({std::format("{} takes {} values at most, not {}", def->key, most, given), lineOf(node)});
                        for (size_t i = 0; i < node->args.size && i < def->in.size(); ++i)
                            if (const auto* text = node->args.data[i]->as<Luau::AstExprConstantString>())
                                arguments.push_back({def, i, textOf(text), lineOf(text)});
                    }
        return true;
    }
    void readNamed(const NodeDef& def, const Luau::AstExprTable& values) { // f({ name = value })
        for (const Luau::AstExprTable::Item& item : values.items) {
            const auto* key = item.key ? item.key->as<Luau::AstExprConstantString>() : nullptr;
            if (!key) continue;
            const auto pin = std::ranges::find(def.in, textOf(key), [](const PinDef& p) { return std::string(p.key); });
            if (pin == def.in.end()) unknown.push_back({std::format("\"{}\" has no value \"{}\"", def.key, textOf(key)), lineOf(key)});
            else if (const auto* text = item.value->as<Luau::AstExprConstantString>())
                arguments.push_back({&def, (size_t)(pin - def.in.begin()), textOf(text), lineOf(text)});
        }
    }
    void assign(Luau::AstExpr* to) {
        if (const auto* global = to->as<Luau::AstExprGlobal>()) assigned.push_back({global->name.value, lineOf(to)});
    }
    bool visit(Luau::AstStatAssign* node) override {
        for (Luau::AstExpr* to : node->vars) assign(to);
        return true;
    }
    bool visit(Luau::AstStatCompoundAssign* node) override {
        assign(node->var);
        return true;
    }
    bool visit(Luau::AstStatFunction* node) override {
        assign(node->name);
        return true;
    }
};

struct ScriptErrors { // the mistakes of one script of a program
    std::vector<LogicError>& all;
    std::string              other; // its path if it is not the one that is compiled: then the mistake names it
    void add(int line, std::string_view text) {
        if (all.size() >= kMaxErrors) return;
        if (other.empty()) all.push_back({0, packText("Line {}: {}", line, std::string(text)), line});
        else all.push_back({.text = packText("Script \"{}\", line {}: {}", other, line, std::string(text)), .script = other, .scriptLine = line});
    }
};

// Reads a source and compiles it if bytecode is wanted
bool parse(std::string_view source, SourceReader& reader, ScriptErrors errors, std::string* bytecode) {
    const size_t before = errors.all.size();
    try {
        Luau::Allocator       allocator;
        Luau::AstNameTable    names(allocator);
        const Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator);
        for (const Luau::ParseError& e : result.errors)
            errors.add((int)e.getLocation().begin.line + 1, e.getMessage());
        if (errors.all.size() > before) return false;
        result.root->visit(&reader);
        if (bytecode) {
            Luau::BytecodeBuilder builder;
            Luau::compileOrThrow(builder, result, names); // (standard options: line numbers and names of functions)
            *bytecode = builder.getBytecode();
        }
    } catch (const Luau::CompileError& e) {
        errors.add((int)e.getLocation().begin.line + 1, e.what());
    } catch (const Luau::ParseErrors& e) {
        for (const Luau::ParseError& one : e.getErrors())
            errors.add((int)one.getLocation().begin.line + 1, one.getMessage());
    }
    return errors.all.size() == before;
}

void* allocate(void* used, void* block, size_t oldSize, size_t newSize) {
    ScriptHeap& heap = *(ScriptHeap*)used;
    size_t& memory = heap.used;
    if (newSize == 0) {
        std::free(block);
        memory -= oldSize;
        return nullptr;
    }
    if (newSize > oldSize && memory + (newSize - oldSize) > kScriptMemory) return nullptr;
    void* now = std::realloc(block, newSize);
    if (now) {
        memory = memory - oldSize + newSize;
        if (newSize > oldSize) heap.grown += newSize - oldSize;
    }
    return now;
}

// Where the time of a script goes, for who writes one (docs/scripts.md "Where the time goes"): with the variable
// B3D_SCRIPT_PROFILE=N in the environment, the time a program spends after its first N frames (events) is told when it
// ends - by function of the script (without what it calls), by function of the engine, and what it allocates
} // namespace

struct ScriptProfile {
    using Clock = std::chrono::steady_clock;
    struct Part {
        std::string name;
        uint64_t    steps = 0; // loop rounds, calls and returns
        double      seconds = 0;
    };
    std::map<std::pair<const void*, int>, Part> functions; // of the script, by chunk and line of the head
    std::map<int, Part>                         engine;    // by LogicFn
    Clock::time_point                           last{};    // until here the time is counted
    double           seconds = 0;
    size_t           allocated = 0;
    int              skip = 0, events = 0; // events: runs of the handler that ran most often
    std::vector<int> runs;                 // by handler

    // The frames to skip, -1: nothing is asked for. B3D_SCRIPT_TIME=N measures only the runs as a whole (next to no cost)
    static bool detailed() {
        static const bool yes = std::getenv("B3D_SCRIPT_PROFILE") != nullptr;
        return yes;
    }
    static int asked() {
        static const char* const text = std::getenv(detailed() ? "B3D_SCRIPT_PROFILE" : "B3D_SCRIPT_TIME");
        return text ? std::max(std::atoi(text), 0) : -1;
    }
    bool counting() const { return events > skip; }

    // The time since the last look was spent in the function that runs now: Luau stops at the end of a stretch of code
    void look(lua_State* L, bool step) {
        if (!detailed()) return;
        const Clock::time_point now = Clock::now();
        lua_Debug at{};
        // (inside a function of the engine the time until now was that of who called it)
        int level = 0;
        const bool told = counting() && last != Clock::time_point{} && lua_getinfo(L, level, "s", &at);
        if (told && at.what[0] == 'C') level = 1;
        if (told && (level == 0 || lua_getinfo(L, level, "s", &at))) {
            Part& part = functions[{at.source, at.linedefined}];
            if (part.name.empty()) {
                lua_getinfo(L, level, "n", &at);
                part.name = std::format("{}:{} {}", at.short_src, at.linedefined, at.name ? at.name : "");
            }
            part.steps += step;
            part.seconds += std::chrono::duration<double>(now - last).count();
        }
        last = Clock::now(); // (what the look itself costs is nobody's)
    }

    void called(int fn, const char* name, Clock::time_point began) {
        if (!detailed() || !counting()) return;
        last = Clock::now();
        Part& part = engine[fn];
        if (part.name.empty()) part.name = name ? name : "?";
        ++part.steps;
        part.seconds += std::chrono::duration<double>(last - began).count();
    }

    void report(const std::string& script) const {
        const int frames = events - skip;
        if (frames <= 0) return;
        double inScript = 0, inEngine = 0;
        for (const auto& [key, part] : functions) inScript += part.seconds;
        for (const auto& [key, part] : engine) inEngine += part.seconds;
        logInfo("Script profile of \"{}\": {} events, per event {:.3f} ms, {:.3f} ms in the script, {:.3f} ms in the engine, {:.1f} KB allocated",
                script, frames, seconds * 1000 / frames, inScript * 1000 / frames, inEngine * 1000 / frames, allocated / 1024.0 / frames);
        for (const auto* table : {"script", "engine"}) {
            std::vector<const Part*> parts;
            if (std::string_view(table) == "script")
                for (const auto& [key, part] : functions) parts.push_back(&part);
            else
                for (const auto& [key, part] : engine) parts.push_back(&part);
            std::ranges::sort(parts, std::greater{}, &Part::seconds);
            if (parts.size() > 60) parts.resize(60);
            for (const Part* part : parts)
                logInfo("  {} {:8.4f} ms {:9.1f} {}  {}", table, part->seconds * 1000 / frames, (double)part->steps / frames,
                        table[0] == 's' ? "steps" : "calls", part->name);
        }
    }
};

namespace {
// The script and the line that run right now (inside a C function: of its caller), line 0 = none
struct Position {
    std::string path;
    int         line = 0;
};
Position currentPlace(lua_State* L) {
    lua_Debug at{};
    for (int level = 0; lua_getinfo(L, level, "sl", &at); ++level)
        if (at.currentline > 0) return {at.source && *at.source == '=' ? at.source + 1 : "", at.currentline};
    return {};
}
} // namespace

// ---------------------------------------------------------------------------------------------------------------------
// What a script can call
// ---------------------------------------------------------------------------------------------------------------------
// (An error leaves these functions as a C++ exception of Luau: objects on the stack are destroyed as usual)
struct ScriptApi {
    using State = ScriptState;
    static State& of(lua_State* L) { return *(State*)lua_callbacks(L)->userdata; }

    // An aborted event does nothing any more, whatever its script still tries
    static void alive(lua_State* L, const State& s) {
        if (s.running_.steps && s.running_.steps->aborted) luaL_error(L, "aborted");
    }
    static void needsEvent(lua_State* L, const State& s, const char* what) {
        alive(L, s);
        if (!s.running_.host) luaL_error(L, "%s works only while an event runs, not at the top of the script", what);
    }
    static void needsTop(lua_State* L, const State& s, const char* what) {
        if (s.loaded_) luaL_error(L, "%s belongs to the top of the script, not into an event", what);
    }

    // --- Values ---
    static double textNumber(State& s, std::string_view text) { // -1 = it has none
        const auto it = s.textNumbers_.find(text);
        if (it != s.textNumbers_.end()) return it->second;
        if (!s.newTexts_ || text.size() > kDeclaredText || s.newTexts_->size() >= kDeclaredTexts) return -1; // (not in kScriptMemory)
        s.newTexts_->emplace_back(text);
        s.texts_.emplace_back(text);
        return s.textNumbers_[std::string(text)] = (double)(s.newTexts_->size() - 1);
    }

    // A name of the project: what the script that names it means by it (asked only where scripts of packages run)
    static double numberOf(State& s, lua_State* L, PinType type, std::string_view text) {
        const bool packaged = std::ranges::any_of(s.code_->chunks, [](const ScriptCode::Chunk& c) { return c.path.starts_with(kPackageMark); });
        return numberOfName(s.code_->context, s.code_->templates.get(), type, text, packaged ? currentPlace(L).path : std::string());
    }

    // A value of the script into registers. Returns what is wrong with it (empty: nothing)
    static std::string read(State& s, lua_State* L, int index, PinType type, double* out) {
        const int is = lua_type(L, index);
        auto wrong = [&] { return std::format("{} is expected, not a {}", kindWord(type), luaL_typename(L, index)); };
        switch (type) {
        case PinType::Bool:
            if (is != LUA_TBOOLEAN) return wrong();
            out[0] = lua_toboolean(L, index);
            return {};
        case PinType::Place:
        case PinType::Vector: {
            if (is != LUA_TVECTOR) return wrong();
            const float* v = lua_tovector(L, index);
            if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2])) return "the vector is not finite (a division by 0?)";
            if (type == PinType::Place) out[0] = v[0], out[1] = v[2];
            else out[0] = v[0], out[1] = v[1], out[2] = v[2];
            return {};
        }
        case PinType::Text:
        case PinType::Template:
        case PinType::Phase:
        case PinType::Item:
        case PinType::Setting: {
            if (is != LUA_TSTRING) return wrong();
            size_t                 size = 0;
            const char*            data = lua_tolstring(L, index, &size);
            const std::string_view text(data, size);
            out[0] = type == PinType::Text ? textNumber(s, text) : numberOf(s, L, type, text);
            if (out[0] >= 0) return {};
            if (type == PinType::Text)
                return std::format("the text \"{}\" was put together while the script runs - only texts written in it work here",
                                   text.substr(0, 60));
            return plainText(packText("The {} \"{}\" does not exist", TrArg{pinTypeName(type)}, std::string(text)));
        }
        default:
            if (is != LUA_TNUMBER) return wrong();
            out[0] = lua_tonumber(L, index);
            return std::isfinite(out[0]) ? std::string() : std::string("the number is not finite (a division by 0?)");
        }
    }

    // Registers as a value of the script
    static void push(State& s, lua_State* L, PinType type, const double* in) {
        const double number = in[0];
        auto name = [&](const std::vector<std::string>& names) {
            if (number >= 0 && number < (double)names.size()) {
                const std::string& text = names[(size_t)number];
                lua_pushlstring(L, text.data(), text.size());
            } else {
                lua_pushnil(L);
            }
        };
        switch (type) {
        case PinType::Bool: lua_pushboolean(L, number != 0); break;
        case PinType::Place: lua_pushvector(L, (float)in[0], 0.0f, (float)in[1]); break;
        case PinType::Vector: lua_pushvector(L, (float)in[0], (float)in[1], (float)in[2]); break;
        case PinType::Text: name(s.texts_); break;
        case PinType::Template: name(s.code_->context.templates); break;
        case PinType::Phase: name(s.code_->context.phases); break;
        case PinType::Setting: name(s.code_->context.settings); break;
        case PinType::Item: {
            const auto& items = s.code_->context.items;
            const auto  it = std::ranges::find(items, (int)number, &std::pair<std::string, int>::second);
            if (it != items.end()) lua_pushlstring(L, it->first.data(), it->first.size());
            else lua_pushnil(L);
            break;
        }
        default: lua_pushnumber(L, number); break;
        }
    }

    // --- Functions of the engine: one per node of the catalog (the node is the upvalue) ---
    static State::Native& nativeOf(lua_State* L) { return *(State::Native*)lua_tolightuserdata(L, lua_upvalueindex(1)); }

    // Something of the game is done or asked; meanwhile the call can be told from others (callPlace)
    static void callHost(lua_State* L, State& s, LogicFn fn, const double* in, double* out) {
        s.calling_ = L;
        // Building a large map takes a slow computer longer than an event may run. It counts as little as for runes
        // (runFlows): only the steps do
        // The first picture of a scene in depth loads its models and builds its rock
        const bool builds = fn == LogicFn::StampGround || fn == LogicFn::FillOutline || fn == LogicFn::SkinOutline || fn == LogicFn::BackOutline ||
                            fn == LogicFn::CarveBack || fn == LogicFn::ClearCrumbs || fn == LogicFn::LoosenGround || fn == LogicFn::StampPicture || fn == LogicFn::ResetGround ||
                            fn == LogicFn::KeepGround || fn == LogicFn::ShowGround || fn == LogicFn::HasGround || fn == LogicFn::RemovePicture ||
                            fn == LogicFn::LoadGround || fn == LogicFn::SceneCount || fn == LogicFn::SceneObject || fn == LogicFn::SceneGround ||
                            fn == LogicFn::ScreenGround || fn == LogicFn::ScreenGroundRelief || fn == LogicFn::ScreenGroundScatter ||
                            fn == LogicFn::ScreenModel || fn == LogicFn::ScreenSceneModel;
        const auto before = builds ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        if (s.profile_) s.profile_->look(L, false);
        const auto began = s.profile_ ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
        s.running_.host->logicCall(fn, in, out, s.running_.vm->program_.texts);
        if (s.profile_) {
            lua_Debug at{};
            lua_getinfo(L, 0, "n", &at);
            s.profile_->called((int)fn, at.name, began);
        }
        LogicSteps* steps = s.running_.steps;
        if (builds && steps && steps->looked != std::chrono::steady_clock::time_point{})
            steps->looked += std::chrono::steady_clock::now() - before;
        s.calling_ = nullptr;
    }

    // The values of a call into registers: in their order, or by name in one table. A call by name is what a screen makes
    // hundreds of times a picture (models, images): what the table holds is read in one go, the rest comes from defaults
    static void readInputs(lua_State* L, State& s, State::Native& native, double* in) {
        const NodeDef& def = *native.def;
        const size_t   inputs = def.in.size();
        auto readPin = [&](size_t i, int index) {
            if (const std::string problem = read(s, L, index, def.in[i].type, in + native.cells[i]); !problem.empty())
                luaL_error(L, "%s, value %d (%s): %s", def.key, (int)i + 1, def.in[i].key, problem.c_str());
        };
        uint64_t given = 0; // bit = input
        if (lua_gettop(L) == 1 && lua_type(L, 1) == LUA_TTABLE) {
            for (lua_pushnil(L); lua_next(L, 1) != 0; lua_pop(L, 1)) {
                const char* key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : nullptr;
                const auto  pin = std::ranges::find(native.keys, key);
                if (!key || pin == native.keys.end()) luaL_error(L, "\"%s\" has no value \"%s\"", def.key, key ? key : "?");
                const size_t i = (size_t)(pin - native.keys.begin());
                readPin(i, lua_gettop(L));
                given |= 1ull << i;
            }
        } else {
            if (lua_gettop(L) > (int)inputs)
                luaL_error(L, "%s takes %d values at most, not %d", def.key, (int)inputs, lua_gettop(L));
            for (size_t i = 0; i < inputs; ++i)
                if (!lua_isnoneornil(L, (int)i + 1)) {
                    readPin(i, (int)i + 1);
                    given |= 1ull << i;
                }
        }
        for (size_t i = 0; i < inputs; ++i)
            if (!(given & (1ull << i))) leftOut(L, s, native, i, in + native.cells[i]);
    }

    // What an input has by itself
    static void leftOut(lua_State* L, State& s, State::Native& native, size_t i, double* out) {
        const PinDef& pin = native.def->in[i];
        const size_t  cell = (size_t)native.cells[i];
        const int     slots = pinSlots(pin.type);
        if (const double known = native.defaults[cell]; !std::isnan(known)) {
            for (int k = 0; k < slots; ++k) out[k] = native.defaults[cell + (size_t)k];
            return;
        }
        out[0] = pin.type == PinType::Text    ? textNumber(s, pin.text)
                 : isProjectName(pin.type) ? numberOf(s, L, pin.type, pin.text)
                                           : pin.value;
        for (int k = 1; k < slots; ++k) out[k] = 0;
        if (pinNeedsLink(pin.type) || (isProjectName(pin.type) && out[0] < 0))
            luaL_error(L, "%s, value %d (%s): %s is missing", native.def->key, (int)i + 1, pin.key, kindWord(pin.type));
        if (!isProjectName(pin.type) && !(pin.type == PinType::Text && out[0] < 0))
            for (int k = 0; k < slots; ++k) native.defaults[cell + (size_t)k] = out[k];
    }

    static int callNode(lua_State* L) {
        State&               s = of(L);
        State::Native&       native = nativeOf(L);
        const NodeDef&       def = *native.def;
        needsEvent(L, s, def.key);
        double in[kMaxCells] = {}, out[kMaxCells] = {};
        readInputs(L, s, native, in);
        if (def.native) callHost(L, s, (LogicFn)def.code, in, out);
        else evalLogicOp((LogicOp)def.code, in, out);
        int cell = 0;
        for (const PinDef& pin : def.out) {
            push(s, L, pin.type, out + cell);
            cell += pinSlots(pin.type);
        }
        return (int)def.out.size();
    }

    // "screen.value" and "screen.entry": what a screen asks for thousands of times a picture. The same as callNode does,
    // without the way through the pins of the node; whatever is unusual goes that way, with its messages
    static int callEntry(lua_State* L) {
        State&               s = of(L);
        State::Native&       native = nativeOf(L);
        const LogicFn        fn = (LogicFn)native.def->code;
        const int            given = lua_gettop(L);
        needsEvent(L, s, native.def->key);
        if (given >= 1 && given <= (int)native.def->in.size() && lua_type(L, 1) == LUA_TSTRING &&
            (given < 2 || lua_type(L, 2) == LUA_TNUMBER)) {
            size_t      size = 0;
            const char* name = lua_tolstring(L, 1, &size);
            const auto  text = s.textNumbers_.find(std::string_view(name, size));
            const double index = given < 2 ? 1.0 : lua_tonumber(L, 2);
            if (text != s.textNumbers_.end() && std::isfinite(index)) {
                const double in[2] = {text->second, index};
                double       out[1] = {};
                callHost(L, s, fn, in, out);
                lua_pushnumber(L, out[0]);
                return 1;
            }
        }
        return callNode(L);
    }

    // An area to draw in (logic/ScreenLayout.h): screen.grid({ count = 3 }, function(number, width, height) ... end) - the
    // function runs inside of it, for a grid once per cell
    static int callLayout(lua_State* L) {
        State&               s = of(L);
        State::Native&       native = nativeOf(L);
        const NodeDef&       def = *native.def;
        needsEvent(L, s, def.key);
        const int last = lua_gettop(L);
        if (last < 1 || !lua_isfunction(L, last)) luaL_error(L, "%s({ ... }, function() ... end): the function is missing", def.key);
        lua_insert(L, 1);
        lua_pushcfunction(L, readLayout, def.key); // (its values alone on a stack of their own)
        lua_insert(L, 2);
        double in[kMaxCells] = {}, out[kMaxCells] = {};
        const std::pair<State::Native*, double*> to{&native, in};
        lua_pushlightuserdata(L, (void*)&to);
        lua_insert(L, 3);
        lua_call(L, last, 0);
        callHost(L, s, (LogicFn)def.code, in, out);
        auto next = [&] {
            double cell[kMaxCells] = {};
            callHost(L, s, LogicFn::ScreenLayoutNext, cell, cell);
            return cell[0];
        };
        const bool grid = (LogicFn)def.code == LogicFn::ScreenGrid;
        try {
            while (const double cell = next()) {
                if (grid) out[0] = cell;
                lua_pushvalue(L, 1);
                for (size_t i = 0; i < def.out.size(); ++i) lua_pushnumber(L, out[i]);
                lua_call(L, (int)def.out.size(), 0);
            }
        } catch (...) { // (an error in it: what follows a pcall stands where it stood before)
            for (int i = 0; i < kLogicBudget && next() != 0; ++i) {}
            throw;
        }
        return 0;
    }
    static int readLayout(lua_State* L) {
        const auto& to = *(const std::pair<State::Native*, double*>*)lua_tolightuserdata(L, 1);
        lua_remove(L, 1);
        readInputs(L, of(L), *to.first, to.second);
        return 0;
    }

    // What templates say (nodes of the kind Table: a rune gets tables from its compiler, a script looks it up). Names of
    // properties and types may be put together while running, and a text of a template is a text of the match
    // (declare() gives all of them a number), so it can go on to any function
    static int callTable(lua_State* L) {
        State&               s = of(L);
        const NodeDef&       def = *(const NodeDef*)lua_tolightuserdata(L, lua_upvalueindex(1));
        const TableRead      what = (TableRead)def.code;
        static const TemplateTable none;
        const TemplateTable& table = s.templates_ ? *s.templates_ : none;
        const auto&          all = table.templates;
        alive(L, s); // (at the top too: which templates there are does not change during a match, only their values)
        if (lua_gettop(L) > (int)def.in.size())
            luaL_error(L, "%s takes %d values at most, not %d", def.key, (int)def.in.size(), lua_gettop(L));
        auto text = [&](int index) -> std::string_view {
            if (lua_isnoneornil(L, index)) return def.in[(size_t)index - 1].text;
            if (lua_type(L, index) != LUA_TSTRING)
                luaL_error(L, "%s, value %d (%s): a text is expected, not a %s", def.key, index, def.in[(size_t)index - 1].key, luaL_typename(L, index));
            size_t      size = 0;
            const char* data = lua_tolstring(L, index, &size);
            return {data, size};
        };
        if (what == TableRead::Nth || what == TableRead::Count) {
            const std::string_view type = text(1);
            const double           wanted = what == TableRead::Nth ? luaL_optnumber(L, 2, def.in[1].value) : 0;
            double                 count = 0;
            for (const TemplateTable::Template& t : all)
                if (t.type == type && ++count == std::floor(wanted)) {
                    lua_pushlstring(L, t.name.data(), t.name.size());
                    return 1;
                }
            if (what == TableRead::Count) lua_pushnumber(L, count);
            else lua_pushnil(L);
            return 1;
        }
        double number = -1;
        if (lua_isnoneornil(L, 1)) luaL_error(L, "%s, value 1 (template): %s is missing", def.key, kindWord(PinType::Template));
        if (const std::string problem = read(s, L, 1, PinType::Template, &number); !problem.empty())
            luaL_error(L, "%s, value 1 (template): %s", def.key, problem.c_str());
        const TemplateTable::Template* t = number >= 0 && number < (double)all.size() ? &all[(size_t)number] : nullptr;
        if (what == TableRead::Place) {
            const auto isSame = [&](const TemplateTable::Template& other) { return other.type == t->type; };
            lua_pushnumber(L, t ? 1.0 + (double)std::count_if(all.begin(), all.begin() + (ptrdiff_t)number, isSame) : 0.0);
            return 1;
        }
        const std::string_view name = text(2);
        if (what == TableRead::Text && name.empty()) {
            const std::string_view own = t ? std::string_view(t->name) : std::string_view();
            const std::string_view shown = shownName(own); // (the name players read)
            lua_pushlstring(L, shown.data(), shown.size());
            return 1;
        }
        const TemplateTable::Value* value = t ? t->find(name) : nullptr;
        if (!value && !knownProperty(&table, name))
            luaL_error(L, "%s", std::format("no template has a property \"{}\"", name.substr(0, 60)).c_str());
        if (what == TableRead::Link) {
            if (const int other = value ? value->link : -1; other >= 0 && other < (int)all.size())
                lua_pushlstring(L, all[(size_t)other].name.data(), all[(size_t)other].name.size());
            else lua_pushnil(L);
            return 1;
        }
        if (what == TableRead::Number) lua_pushnumber(L, value ? value->number : 0);
        else lua_pushlstring(L, value ? value->text.data() : "", value ? value->text.size() : 0);
        return 1;
    }

    static double random(State& s) { // 0 <= x < 1, from the random numbers of the match
        const double in[2] = {0, 1};
        double       out[kLogicOpOutputs] = {};
        s.running_.host->logicCall(LogicFn::Random, in, out, s.running_.vm->program_.texts);
        return std::clamp(out[0], 0.0, 0x1.fffffffffffffp-1);
    }
    // As in Luau: random() 0..1, random(n) a whole number 1..n, random(a, b) a whole number a..b
    static int random(lua_State* L) {
        State& s = of(L);
        needsEvent(L, s, "math.random");
        const int count = lua_gettop(L);
        if (count == 0) return lua_pushnumber(L, random(s)), 1;
        const double low = count > 1 ? std::floor(luaL_checknumber(L, 1)) : 1, high = std::floor(luaL_checknumber(L, count > 1 ? 2 : 1));
        if (!(low <= high)) luaL_error(L, "math.random: the range is empty");
        lua_pushnumber(L, low + std::floor(random(s) * (high - low + 1)));
        return 1;
    }

    // for player in players() do
    static int nextPlayer(lua_State* L) {
        State& s = of(L);
        needsEvent(L, s, "players");
        const double in[1] = {lua_isnumber(L, 2) ? lua_tonumber(L, 2) : -1};
        double       out[kLogicOpOutputs] = {-1};
        s.running_.host->logicCall(LogicFn::NextPlayer, in, out, s.running_.vm->program_.texts);
        if (out[0] < 0 || out[0] <= in[0]) lua_pushnil(L); // (the second: a host that knows no players)
        else lua_pushnumber(L, out[0]);
        return 1;
    }
    static int players(lua_State* L) {
        needsEvent(L, of(L), "players");
        lua_pushcfunction(L, nextPlayer, "players");
        return 1;
    }

    static int print(lua_State* L) {
        State& s = of(L);
        alive(L, s);
        if (s.declaring_ || ++s.printedNow_ > kPrintsPerEvent || ++s.printed_ > kPrints + 1) return 0;
        std::string line;
        for (int i = 1; i <= lua_gettop(L) && line.size() < kPrintBytes; ++i) {
            size_t      size = 0;
            const char* text = luaL_tolstring(L, i, &size);
            line.append(i > 1 ? " " : "").append(text, std::min(size, kPrintBytes));
            lua_pop(L, 1);
        }
        for (char& c : line)
            if ((unsigned char)c < 0x20) c = ' ';
        if (s.printed_ > kPrints) line = "(it printed too much: nothing more until the match begins anew)";
        else if (s.printedNow_ == kPrintsPerEvent) line += " (no more lines in this event)";
        logInfo("Script \"{}\": {}", currentPlace(L).path, line);
        return 0;
    }

    // --- Variables: the globals of a script ---
    static int16_t atom(lua_State* L, const char* text, size_t size) {
        const auto& numbers = of(L).variableNumbers_;
        const auto  it = numbers.find(std::string_view(text, size));
        return it == numbers.end() ? (int16_t)-1 : (int16_t)it->second;
    }
    static State::Variable& variable(lua_State* L, State& s, int index) {
        int         number = -1;
        const char* name = lua_tostringatom(L, index, &number);
        if (number < 0) luaL_error(L, "there is no \"%s\"", name ? name : "?");
        if (!s.variables_[(size_t)number].known) luaL_error(L, "\"%s\" is used before its var", name);
        return s.variables_[(size_t)number];
    }
    static void pushList(State& s, lua_State* L, State::Variable& v) {
        if (v.proxy == 0) {
            *(int*)lua_newuserdatataggedwithmetatable(L, sizeof(int), kListTag) = (int)(&v - s.variables_.data());
            v.proxy = lua_ref(L, -1);
            lua_pop(L, 1);
        }
        lua_getref(L, v.proxy);
    }
    static void readable(lua_State* L, const State& s, const State::Variable& v) {
        if (s.declaring_ && v.ofRune) luaL_error(L, "\"%s\" belongs to a rune: read it in an event, not at the top of the script", v.def.name.c_str());
    }
    static int readGlobal(lua_State* L) {
        State& s = of(L);
        if (s.importing_) return 0; // (while loading: Luau would keep the value for good)
        State::Variable& v = variable(L, s, 2);
        if (v.def.size > 1) return pushList(s, L, v), 1;
        readable(L, s, v);
        push(s, L, v.def.type, s.cells(v));
        return 1;
    }
    static void set(lua_State* L, State& s, State::Variable& v, int index, int entry) {
        alive(L, s);
        if (!s.running_.host) luaL_error(L, "\"%s\" can only be set while an event runs - give its var a start value", v.def.name.c_str());
        double value[3] = {};
        if (const std::string problem = read(s, L, index, v.def.type, value); !problem.empty())
            luaL_error(L, "\"%s\": %s", v.def.name.c_str(), problem.c_str());
        std::copy_n(value, pinSlots(v.def.type), s.cells(v) + entry);
        s.running_.vm->variablesChanged_ = true;
    }
    static int writeGlobal(lua_State* L) {
        State&           s = of(L);
        State::Variable& v = variable(L, s, 2);
        if (v.def.size > 1) luaL_error(L, "\"%s\" is a list: set its entries", v.def.name.c_str());
        set(L, s, v, 3, 0);
        return 0;
    }

    static State::Variable& list(lua_State* L, State& s) {
        return s.variables_[(size_t)*(int*)luaL_checkudatatagged(L, 1, kListTag)];
    }
    // As the nodes do it: entries count from 1, outside there is 0 and nothing is written
    static int entryOf(lua_State* L, const State::Variable& v) {
        if (lua_type(L, 2) != LUA_TNUMBER) luaL_error(L, "\"%s\" is a list: its entries are numbers from 1", v.def.name.c_str());
        const double index = lua_tonumber(L, 2);
        return index >= 1 && index < v.def.size + 1.0 ? (int)index - 1 : -1;
    }
    static int readEntry(lua_State* L) {
        State&           s = of(L);
        State::Variable& v = list(L, s);
        const int        entry = entryOf(L, v);
        const double     none = 0;
        readable(L, s, v);
        push(s, L, v.def.type, entry < 0 ? &none : s.cells(v) + entry);
        return 1;
    }
    static int writeEntry(lua_State* L) {
        State&           s = of(L);
        State::Variable& v = list(L, s);
        if (const int entry = entryOf(L, v); entry >= 0) set(L, s, v, 3, entry);
        return 0;
    }
    static int listLength(lua_State* L) {
        State& s = of(L);
        lua_pushinteger(L, list(L, s).def.size);
        return 1;
    }
    static int nextEntry(lua_State* L) { // list, index before
        State&           s = of(L);
        State::Variable& v = list(L, s);
        const int        index = lua_tointeger(L, 2) + 1;
        readable(L, s, v);
        if (index < 1 || index > v.def.size) return lua_pushnil(L), 1;
        lua_pushinteger(L, index);
        push(s, L, v.def.type, s.cells(v) + index - 1);
        return 2;
    }
    static int iterate(lua_State* L) {
        lua_pushcfunction(L, nextEntry, "list");
        lua_pushvalue(L, 1);
        lua_pushinteger(L, 0);
        return 3;
    }

    // string.find, match, gmatch, gsub, split search inside C, where no step is counted and no clock is read: a long
    // pattern in a long text would hold the server for minutes. (The original is called on the same stack)
    static constexpr const char* kSearches[] = {"find", "match", "gmatch", "gsub", "split"};
    template <int Which>
    static int search(lua_State* L) {
        for (int i = 1; i <= 2; ++i) {
            size_t       size = 0;
            const size_t most = i == 1 ? kSearchText : kSearchPattern;
            if (lua_isstring(L, i) && (lua_tolstring(L, i, &size), size > most))
                luaL_error(L, "string.%s: the %s is too long (%d bytes at most)", kSearches[Which], i == 1 ? "text" : "pattern", (int)most);
        }
        return searches()[Which](L);
    }
    static std::array<lua_CFunction, std::size(kSearches)>& searches() {
        static std::array<lua_CFunction, std::size(kSearches)> originals{};
        return originals;
    }
    template <int... Which>
    static void boundSearches(lua_State* L, std::integer_sequence<int, Which...>) {
        static const bool noted = [&] { // (the same functions in every state; servers may start in several threads)
            lua_getglobal(L, "string");
            ((lua_getfield(L, -1, kSearches[Which]), searches()[Which] = lua_tocfunction(L, -1), lua_pop(L, 1)), ...);
            lua_pop(L, 1);
            return true;
        }();
        (void)noted;
        lua_getglobal(L, "string");
        ((lua_pushcfunction(L, search<Which>, kSearches[Which]), lua_setfield(L, -2, kSearches[Which])), ...);
        lua_pop(L, 1);
    }

    // var "NAME" or var "NAME" { value = 1, saved = true ... }
    static int declare(lua_State* L) {
        State& s = of(L);
        needsTop(L, s, "var");
        int         number = -1;
        const char* name = lua_type(L, 1) == LUA_TSTRING ? lua_tostringatom(L, 1, &number) : nullptr;
        if (number < 0) luaL_error(L, "var needs the name of the variable as a text written here: var \"Name\" { value = 0 }");
        State::Variable& v = s.variables_[(size_t)number];
        if (v.known) luaL_error(L, "the variable \"%s\" exists twice", name);
        v.known = true;
        if (s.declaring_ && !v.ofRune) v.start.assign(1, 0.0);
        lua_pushinteger(L, number);
        lua_pushcclosure(L, options, "var", 1);
        return 1;
    }
    static int options(lua_State* L) {
        State&           s = of(L);
        State::Variable& v = s.variables_[(size_t)lua_tointeger(L, lua_upvalueindex(1))];
        needsTop(L, s, "var");
        if (!s.declaring_) return 0; // (known from compiling)
        const char* name = v.def.name.c_str();
        if (v.ofRune) luaL_error(L, "\"%s\" belongs to a rune, which says what it is: write var \"%s\" without options", name, name);
        luaL_checktype(L, 1, LUA_TTABLE);
        LogicVariable def; // (only taken over once all of it is right: a script may catch the error)
        def.name = v.def.name;
        bool typed = false;
        for (lua_pushnil(L); lua_next(L, 1) != 0; lua_pop(L, 1)) {
            const std::string_view key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
            auto yes = [&] {
                if (!lua_isboolean(L, -1)) luaL_error(L, "\"%s\": %s = true or false", name, std::string(key).c_str());
                return lua_toboolean(L, -1) != 0;
            };
            if (key == "type") {
                typed = true;
                if (!lua_isstring(L, -1) || !variableKindOf(lua_tostring(L, -1), def.type))
                    luaL_error(L, "\"%s\": type = \"number\", \"bool\", \"text\", \"player\", \"enemy\", \"place\" or \"vector\"", name);
            } else if (key == "size") {
                const double size = lua_isnumber(L, -1) ? lua_tonumber(L, -1) : 0;
                if (size < 1 || size > kMaxListEntries || size != std::floor(size))
                    luaL_error(L, "\"%s\": size = a whole number from 1 to %d", name, kMaxListEntries);
                def.size = (int)size;
            } else if (key == "saved") def.saved = yes();
            else if (key == "kept") def.kept = yes();
            else if (key == "show") {
                const bool word = lua_type(L, -1) == LUA_TSTRING && (std::strcmp(lua_tostring(L, -1), "screen") == 0 ||
                                                                     std::strcmp(lua_tostring(L, -1), "players") == 0);
                def.show = word || yes() ? LogicVariable::Show::Screen : LogicVariable::Show::None;
            } else if (key != "value" && key != "values")
                luaL_error(L, "\"%s\": a variable has no \"%s\" (type, value, values, size, saved, kept, show)", name, std::string(key).c_str());
        }
        lua_getfield(L, 1, "value");  // 2
        lua_getfield(L, 1, "values"); // 3
        const bool table = lua_istable(L, 3);
        if (!lua_isnil(L, 3) && !table) luaL_error(L, "\"%s\": values = { ... }", name);
        const int given = table ? lua_objlen(L, 3) : 0;
        if (table && lua_rawgetfield(L, 1, "size") == LUA_TNIL) {
            if (given < 2 || given > kMaxListEntries) luaL_error(L, "\"%s\": a list has 2 to %d entries", name, kMaxListEntries);
            def.size = given;
        }
        lua_settop(L, 3);
        if (!typed) { // by its start value
            if (table && lua_isnil(L, 2)) lua_rawgeti(L, 3, 1);
            else lua_pushvalue(L, 2);
            const int is = lua_type(L, -1);
            def.type = is == LUA_TBOOLEAN ? PinType::Bool : is == LUA_TSTRING ? PinType::Text : is == LUA_TVECTOR ? PinType::Vector : PinType::Number;
            lua_settop(L, 3);
        }
        const int  slots = pinSlots(def.type);
        const bool plain = def.type == PinType::Number || def.type == PinType::Bool;
        if (def.size > 1 && slots > 1) luaL_error(L, "\"%s\": a place or a vector cannot be a list", name);
        if (given > def.size) luaL_error(L, "\"%s\": more values than entries", name);
        if (!plain && (def.saved || def.kept || def.show != LogicVariable::Show::None))
            luaL_error(L, "\"%s\": only numbers and true or false can be saved, kept or shown", name);
        if ((def.type == PinType::Player || def.type == PinType::Enemy) && (!lua_isnil(L, 2) || table))
            luaL_error(L, "\"%s\": a player or an enemy begins as nobody, without a value", name);
        double start[3] = {def.type == PinType::Text ? textNumber(s, "") : def.type == PinType::Player ? -1.0 : 0.0};
        if (!lua_isnil(L, 2))
            if (const std::string problem = read(s, L, 2, def.type, start); !problem.empty())
                luaL_error(L, "\"%s\": %s", name, problem.c_str());
        std::vector<double> all;
        for (int e = 0; e < def.size; ++e) all.insert(all.end(), start, start + slots);
        for (int e = 0; e < given; ++e) {
            lua_rawgeti(L, 3, e + 1);
            if (const std::string problem = read(s, L, -1, def.type, &all[(size_t)e]); !problem.empty())
                luaL_error(L, "\"%s\", value %d: %s", name, e + 1, problem.c_str());
            lua_pop(L, 1);
        }
        v.def = std::move(def);
        v.start = std::move(all);
        return 0;
    }

    // on("EVENT", function(...) end) or on("EVENT", { filter = value }, function(...) end)
    static int on(lua_State* L) {
        State& s = of(L);
        needsTop(L, s, "on");
        const std::string name = luaL_checkstring(L, 1);
        const NodeDef*    def = findNodeDef("event." + name);
        if (!def) def = findNodeDef(name); // ("screen.frame")
        if (!def || def->kind != NodeKind::Event || !nodeFits(*def, s.code_->side)) luaL_error(L, "there is no event \"%s\"", name.c_str());
        const int function = lua_istable(L, 2) ? 3 : 2;
        if (!lua_isfunction(L, function)) luaL_error(L, "on(\"%s\", function(...) end): the function is missing", name.c_str());
        const Position at = currentPlace(L);
        State::Rule    rule{.event = def, .line = at.path == s.code_->chunks[0].path ? at.line : 0};
        if (function == 3)
            for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
                const std::string_view key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
                const auto pin = std::ranges::find_if(def->in, [&](const PinDef& p) { return key == p.key; });
                if (pin == def->in.end()) luaL_error(L, "the event \"%s\" cannot be filtered by \"%s\"", name.c_str(), std::string(key).c_str());
                double value[3] = {};
                if (const std::string problem = read(s, L, -1, pin->type, value); !problem.empty())
                    luaL_error(L, "%s: %s", pin->key, problem.c_str());
                int cell = 0;
                for (const PinDef& out : def->out) {
                    if (key == out.key) rule.filters.emplace_back(cell, value[0]);
                    cell += pinSlots(out.type);
                }
            }
        rule.function = lua_ref(L, function);
        s.rules_.push_back(std::move(rule));
        return 0;
    }

    // export("NAME", "a, who: player -> result", function(a, who) return ... end)
    static int offer(lua_State* L) {
        State& s = of(L);
        needsTop(L, s, "export");
        const std::string name = luaL_checkstring(L, 1);
        const int         function = lua_isstring(L, 2) ? 3 : 2;
        const std::string values = function == 3 ? lua_tostring(L, 2) : "";
        if (!lua_isfunction(L, function)) luaL_error(L, "export(\"%s\", \"a, b -> c\", function(a, b) end): the function is missing", name.c_str());
        if (name.empty() || name.find_first_of("#\"\\\n") != std::string::npos) luaL_error(L, "\"%s\" is no name for a function", name.c_str());
        if (std::ranges::any_of(s.functions_, [&](const State::Function& f) { return f.def.name == name; }))
            luaL_error(L, "the function \"%s\" is exported twice", name.c_str());
        if (std::ranges::none_of(s.code_->exports, [&](const ScriptFunction& f) { return f.name == name && f.values == values; }))
            luaL_error(L, "export needs its name and its values as texts written here");
        State::Function offered{.def = {name, values}, .values = parseEventValues(values)};
        if (!offered.values.error.empty()) luaL_error(L, "%s", plainText(offered.values.error).c_str());
        offered.function = lua_ref(L, function);
        s.functions_.push_back(std::move(offered));
        return 0;
    }

    // Runs flows of the runes of this program and comes back
    static void runFlows(lua_State* L, State& s, std::span<const uint32_t> starts) {
        LogicVm&    vm = *s.running_.vm;
        LogicSteps& steps = *s.running_.steps;
        vm.variablesChanged_ = true;
        bool done = ++steps.nested <= kMaxNested;
        if (!done) s.abort_ = packText("\"{}\" was aborted: scripts and runes call each other without end", TrArg{logicEventName(steps.event)});
        const auto before = std::chrono::steady_clock::now();
        for (const uint32_t pc : starts) {
            if (!done) break;
            done = vm.execute({.event = steps.event, .pc = pc}, *s.running_.host, steps);
            if (!done) s.abort_ = vm.abortText_;
        }
        --steps.nested;
        // (the clock is there for scripts: runes have only their steps, a large map may take them long)
        if (steps.looked != std::chrono::steady_clock::time_point{}) steps.looked += std::chrono::steady_clock::now() - before;
        if (!done) steps.aborted = true;
        alive(L, s);
    }

    // trigger("NAME", values ...) -> what the event gives back: a function a script of the program exports, or a custom
    // event of its runes
    static int trigger(lua_State* L) {
        State& s = of(L);
        needsEvent(L, s, "trigger");
        size_t                 size = 0;
        const char*            data = luaL_checklstring(L, 1, &size);
        const std::string_view name(data, size);
        const int              given = lua_gettop(L) - 1;
        if (const auto f = std::ranges::find_if(s.functions_, [&](const State::Function& one) { return one.def.name == name; });
            f != s.functions_.end()) {
            lua_getref(L, f->function);
            lua_replace(L, 1);
            lua_call(L, given, LUA_MULTRET);
            return lua_gettop(L);
        }
        const auto found = std::ranges::find(s.events_, name, &State::Event::name);
        if (found == s.events_.end()) luaL_error(L, "there is no custom event \"%s\"", data);
        const State::Event&        event = *found;
        LogicVm&                   vm = *s.running_.vm;
        const LogicProgram::Event& code = vm.program_.events[(size_t)(found - s.events_.begin())];
        if (given > (int)event.values.in.size())
            luaL_error(L, "\"%s\" takes %d values at most, not %d", data, (int)event.values.in.size(), given);
        for (size_t i = 0; i < event.values.in.size(); ++i) {
            const PinDef& pin = event.values.in[i];
            double        value[3] = {nothing(s, pin.type)};
            if (!lua_isnoneornil(L, (int)i + 2))
                if (const std::string problem = read(s, L, (int)i + 2, pin.type, value); !problem.empty())
                    luaL_error(L, "\"%s\", value %d (%s): %s", data, (int)i + 1, pin.key, problem.c_str());
            for (const LogicProgram::Event::Flow& flow : code.flows) std::copy_n(value, pinSlots(pin.type), vm.registers_.begin() + flow.in[i]);
        }
        for (size_t i = 0; i < event.values.out.size(); ++i) {
            const PinType type = event.values.out[i].type;
            std::fill_n(vm.registers_.begin() + code.out[i], pinSlots(type), nothing(s, type));
        }
        std::vector<uint32_t> starts;
        for (const LogicProgram::Event::Flow& flow : code.flows) starts.push_back(flow.pc);
        runFlows(L, s, starts);
        luaL_checkstack(L, (int)event.values.out.size() + 4, "trigger");
        for (size_t i = 0; i < event.values.out.size(); ++i) push(s, L, event.values.out[i].type, &vm.registers_[code.out[i]]);
        return (int)event.values.out.size();
    }
    static double nothing(State& s, PinType type) { return type == PinType::Player ? -1 : type == PinType::Text ? textNumber(s, "") : 0; }

    // use "PATH" -> what that script returns at its end (it runs once, when the first one asks for it); a rune: nothing
    static int use(lua_State* L) {
        State& s = of(L);
        needsTop(L, s, "use");
        const std::string path = scriptPath(currentPlace(L).path, luaL_checkstring(L, 1));
        const auto        chunk = std::ranges::find(s.code_->chunks, path, &ScriptCode::Chunk::path);
        if (chunk == s.code_->chunks.end()) {
            if (std::ranges::find(s.code_->runes, path) == s.code_->runes.end()) luaL_error(L, "use needs the path of a rune or a script as a text written here");
            return 0;
        }
        State::Chunk& c = s.chunks_[(size_t)(chunk - s.code_->chunks.begin())];
        if (!c.done) {
            if (c.begun) luaL_error(L, "\"%s\" is used while it begins itself: scripts use each other in a circle", path.c_str());
            c.begun = true;
            lua_getref(L, c.function);
            lua_call(L, 0, 1);
            c.result = lua_ref(L, -1);
            c.done = true;
            return 1;
        }
        lua_getref(L, c.result);
        return 1;
    }

    // call("RUNE PATH", { input = value }) -> its outputs in their order
    static int callRune(lua_State* L) {
        State& s = of(L);
        needsEvent(L, s, "call");
        const std::string     path = scriptPath(currentPlace(L).path, luaL_checkstring(L, 1));
        const auto            call = std::ranges::find(s.code_->calls, path, &ScriptCode::Call::path);
        if (call == s.code_->calls.end()) luaL_error(L, "call needs the path of a rune as a text written here");
        LogicVm&              vm = *s.running_.vm;
        const LogicProgram&   program = vm.program_;
        std::vector<double>&  registers = vm.registers_;
        const bool            given = lua_istable(L, 2);
        if (!given && !lua_isnoneornil(L, 2)) luaL_error(L, "call(\"%s\", { input = value })", path.c_str());
        auto pinOf = [&](std::string_view name) { return name.substr(path.size() + 1); }; // ("PATH:NAME")
        if (given)
            for (lua_pushnil(L); lua_next(L, 2) != 0; lua_pop(L, 1)) {
                const std::string_view key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
                if (std::ranges::none_of(call->inputs, [&](const std::string& name) { return pinOf(name) == key; }))
                    luaL_error(L, "the rune \"%s\" has no input \"%s\"", path.c_str(), std::string(key).c_str());
            }
        for (const std::string& name : call->inputs) {
            const LogicProgram::Variable& v = *program.variable(name);
            const std::string             pin(pinOf(name));
            std::copy_n(program.registers.begin() + v.reg, v.registers(), registers.begin() + v.reg); // (left out: its start)
            if (given) lua_getfield(L, 2, pin.c_str());
            else lua_pushnil(L);
            auto take = [&](int index, int entry) {
                if (const std::string problem = read(s, L, index, v.type, &registers[v.reg + (size_t)entry]); !problem.empty())
                    luaL_error(L, "\"%s\", input \"%s\": %s", path.c_str(), pin.c_str(), problem.c_str());
            };
            if (!lua_isnil(L, -1) && v.size > 1) {
                if (!lua_istable(L, -1)) luaL_error(L, "\"%s\", input \"%s\": a table is expected", path.c_str(), pin.c_str());
                for (int e = 0; e < std::min((int)v.size, lua_objlen(L, -1)); ++e) {
                    lua_rawgeti(L, -1, e + 1);
                    take(-1, e);
                    lua_pop(L, 1);
                }
            } else if (!lua_isnil(L, -1)) {
                take(-1, 0);
            }
            lua_pop(L, 1);
        }
        std::vector<uint32_t> starts;
        for (const LogicProgram::Part& part : program.parts)
            if (part.path == path) starts.push_back(part.pc);
        runFlows(L, s, starts);
        luaL_checkstack(L, (int)call->outputs.size() + 4, "call");
        for (const std::string& name : call->outputs) {
            const LogicProgram::Variable& v = *program.variable(name);
            if (v.size < 2) {
                push(s, L, v.type, &registers[v.reg]);
                continue;
            }
            lua_createtable(L, v.size, 0);
            for (int e = 0; e < v.size; ++e) {
                push(s, L, v.type, &registers[v.reg + (size_t)e]);
                lua_rawseti(L, -2, e + 1);
            }
        }
        return (int)call->outputs.size();
    }

    // --- Limits ---
    // Luau calls this at every loop round, call and return (gc < 0) and while it collects garbage (does not count: when
    // that happens depends on the memory, the steps are the same on every machine)
    static void interrupt(lua_State* L, int gc) {
        State&      s = of(L);
        LogicSteps* steps = s.running_.steps;
        if (gc >= 0 || !steps) return;
        if (s.profile_) s.profile_->look(L, true);
        bool over = --steps->left < 0;
        if (!over && (steps->left & 15) == 0) { // (the clock is only asked in long events)
            const auto now = std::chrono::steady_clock::now();
            const double limit = s.code_->side == NodeDomain::Screen ? kScreenSeconds : kScriptSeconds;
            // Between two looks at most a fifth of the limit counts: the engine may have to load something once (the ground
            // of a new map takes it 0.1 s), that is not the fault of the script. A script that is slow all along ends
            if (steps->looked != std::chrono::steady_clock::time_point{})
                steps->spent += std::min(std::chrono::duration<double>(now - steps->looked).count(), limit / 5);
            else
                steps->computed = threadSeconds();
            steps->looked = now;
            // (on a busy machine the thread may only have waited for its turn: the script itself must have computed that long)
            over = steps->spent > limit && threadSeconds() - steps->computed > limit;
        }
        if (!over && !steps->aborted) return;
        if (!steps->aborted) {
            steps->aborted = true;
            const Position at = currentPlace(L);
            s.abortPath_ = at.path, s.abortLine_ = at.line;
            s.abortWhy_ = steps->left < 0 ? packText("aborted after {} steps (an endless loop?)", kLogicBudget)
                                          : std::string(trKey("aborted, it took too long"));
            s.abort_ = steps->left < 0
                           ? packText("\"{}\" was aborted after {} steps (an endless loop?): script \"{}\", line {}",
                                      TrArg{logicEventName(steps->event)}, kLogicBudget, at.path, at.line)
                           : packText("\"{}\" was aborted, it took too long: script \"{}\", line {}",
                                      TrArg{logicEventName(steps->event)}, at.path, at.line);
            steps->left = std::min(steps->left, 0); // (whatever else it calls ends too)
        }
        lua_rawcheckstack(L, 4);
        luaL_error(L, "aborted");
    }

    // Notes where an error happened, before the calls it happened in are gone
    static int noteError(lua_State* L) {
        State& s = of(L);
        const Position at = currentPlace(L);
        s.errorLine_ = at.line;
        s.errorPath_ = at.path;
        size_t           size = 0;
        const char*      text = lua_type(L, 1) == LUA_TSTRING ? lua_tolstring(L, 1, &size) : nullptr;
        std::string_view message = text ? std::string_view(text, size) : std::string_view("an error without a text");
        for (const ScriptCode::Chunk& chunk : s.code_->chunks) { // "PATH:LINE: "
            if (!message.starts_with(chunk.path + ":")) continue;
            const size_t end = message.find(": ", chunk.path.size() + 1);
            const std::string_view line = message.substr(0, end).substr(chunk.path.size() + 1);
            if (end == std::string_view::npos || !std::ranges::all_of(line, [](char c) { return c >= '0' && c <= '9'; })) continue;
            s.errorLine_ = std::atoi(std::string(line).c_str());
            s.errorPath_ = chunk.path;
            message = message.substr(end + 2);
            break;
        }
        s.error_ = message.substr(0, 300);
        return 1;
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// Running
// ---------------------------------------------------------------------------------------------------------------------
ScriptState::ScriptState(std::shared_ptr<const ScriptCode> code, std::vector<std::string>& texts)
    : code_(std::move(code)), templates_(code_->templates), newTexts_(&texts), texts_(texts), declaring_(true) {
    for (const std::string& name : code_->names) {
        Variable v;
        v.def.name = name;
        variables_.push_back(std::move(v));
    }
    open();
}

ScriptState::ScriptState(const LogicProgram& program, std::vector<double>& registers)
    : code_(program.script), templates_(program.templates), texts_(program.texts) {
    for (const std::string& name : code_->names) {
        Variable v;
        v.def.name = name;
        if (const LogicProgram::Variable* known = program.variable(name)) {
            v.def.type = known->type;
            v.def.size = known->size;
            v.reg = known->reg;
        }
        v.known = variables_.size() >= code_->declared;
        variables_.push_back(std::move(v));
    }
    for (const LogicProgram::Event& e : program.events) events_.push_back({e.name, parseEventValues(e.values)});
    open();
    running_.registers = registers.data();
    if (!load(abort_)) logInfo("Script \"{}\", line {}: {}", errorPath_, errorLine_, error_); // (it went well in compileScript)
    running_ = {};
}

void ScriptState::setTemplates(std::shared_ptr<const TemplateTable> templates, const std::vector<std::string>& texts) {
    templates_ = std::move(templates);
    for (size_t i = texts_.size(); i < texts.size(); ++i) {
        texts_.push_back(texts[i]);
        textNumbers_.try_emplace(texts[i], (double)i);
    }
}

uint32_t ScriptState::callPlace() const {
    uint32_t  place = 2166136261u; // (FNV-1a over the lines of the calls)
    lua_Debug at{};
    for (int level = 0; calling_ && lua_getinfo(calling_, level, "sl", &at); ++level)
        if (at.currentline > 0)
            for (const uint32_t part : {(uint32_t)at.currentline, (uint32_t)std::hash<std::string_view>{}(at.source ? at.source : "")})
                place = (place ^ part) * 16777619u;
    return place;
}

ScriptState::~ScriptState() {
    if (profile_ && code_) profile_->report(code_->chunks.empty() ? std::string("?") : code_->chunks[0].path);
    if (L_) lua_close(L_);
}

void ScriptState::open() {
    for (size_t i = 0; i < texts_.size(); ++i) textNumbers_.try_emplace(texts_[i], (double)i);
    for (size_t i = 0; i < variables_.size(); ++i) variableNumbers_.try_emplace(code_->names[i], (int)i);
    lua_State* L = L_ = lua_newstate(allocate, &heap_);
    if (!L) fatal("Out of memory");
    lua_gc(L, LUA_GCSETGOAL, 140); // (garbage counts for the limit of the memory: collect it earlier than usual)
    if (!declaring_ && ScriptProfile::asked() >= 0) {
        profile_ = std::make_unique<ScriptProfile>();
        profile_->skip = ScriptProfile::asked();
        profile_->runs.resize(1);
    }
    lua_callbacks(L)->userdata = this;
    lua_callbacks(L)->interrupt = ScriptApi::interrupt;
    lua_callbacks(L)->useratom = ScriptApi::atom;
    const std::pair<const char*, lua_CFunction> libraries[] = {
        {"", luaopen_base}, {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string}, {LUA_MATHLIBNAME, luaopen_math},
        {LUA_BITLIBNAME, luaopen_bit32}, {LUA_BUFFERLIBNAME, luaopen_buffer}, {LUA_VECLIBNAME, luaopen_vector}, {LUA_UTF8LIBNAME, luaopen_utf8}};
    for (const auto& [name, library] : libraries) {
        lua_pushcfunction(L, library, nullptr);
        lua_pushstring(L, name);
        lua_call(L, 1, 0);
    }
    for (const char* name : {"_G", "_VERSION", "getfenv", "setfenv", "newproxy", "gcinfo", "collectgarbage", "loadstring", "require"}) {
        lua_pushnil(L);
        lua_setglobal(L, name);
    }
    ScriptApi::boundSearches(L, std::make_integer_sequence<int, (int)std::size(ScriptApi::kSearches)>{});
    auto function = [&](const char* name, lua_CFunction f) {
        lua_pushcfunction(L, f, name);
        lua_setglobal(L, name);
    };
    function("print", ScriptApi::print);
    function("var", ScriptApi::declare);
    function("on", ScriptApi::on);
    function("export", ScriptApi::offer);
    function("call", ScriptApi::callRune);
    function("trigger", ScriptApi::trigger);
    function("use", ScriptApi::use);
    if (code_->side == NodeDomain::Match) function("players", ScriptApi::players);
    lua_getglobal(L, "math");
    lua_pushcfunction(L, ScriptApi::random, "random");
    lua_setfield(L, -2, "random");
    lua_pushnil(L);
    lua_setfield(L, -2, "randomseed");
    lua_pushnil(L);
    lua_setfield(L, -2, "noise"); // (the engine's comes with the nodes)
    lua_pop(L, 1);
    // The functions of the engine: "sound.play" is play in the table sound
    for (const NodeDef& def : nodeCatalog()) {
        if (!isFunction(def, code_->side)) continue;
        const std::string_view key = def.key;
        const size_t           dot = key.find('.');
        const std::string      library(key.substr(0, dot)), name(key.substr(dot + 1));
        if (cellsOf(def.in) > kMaxCells || cellsOf(def.out) > kMaxCells) fatal("Script: the node {} has too many pins", key);
        if (lua_getglobal(L, library.c_str()) != LUA_TTABLE) {
            lua_pop(L, 1);
            lua_newtable(L);
            lua_pushvalue(L, -1);
            lua_setglobal(L, library.c_str());
        }
        if (lua_rawgetfield(L, -1, name.c_str()) == LUA_TNIL) { // (what Luau has itself stays)
            if (def.kind == NodeKind::Table) {
                lua_pushlightuserdata(L, (void*)&def);
            } else {
                Native& native = *natives_.emplace_back(std::make_unique<Native>());
                native.def = &def;
                if (def.in.size() > 64) fatal("Script: the node {} has too many pins", key);
                for (int cell = 0; const PinDef& pin : def.in) {
                    native.cells.push_back(cell);
                    cell += pinSlots(pin.type);
                    native.defaults.insert(native.defaults.end(), (size_t)pinSlots(pin.type), std::nan(""));
                    lua_pushstring(L, pin.key);
                    native.keys.push_back(lua_tostring(L, -1));
                    lua_ref(L, -1); // (kept, so its address stays)
                    lua_pop(L, 1);
                }
                lua_pushlightuserdata(L, &native);
            }
            lua_pushcclosure(L, def.kind == NodeKind::Table    ? ScriptApi::callTable
                                 : def.kind == NodeKind::Layout ? ScriptApi::callLayout
                                 : def.native && ((LogicFn)def.code == LogicFn::ScreenValue || (LogicFn)def.code == LogicFn::ScreenEntry)
                                     ? ScriptApi::callEntry
                                     : ScriptApi::callNode, def.key, 1);
            lua_setfield(L, -3, name.c_str());
        }
        lua_pop(L, 2);
    }
    // What stands for a list variable
    lua_newtable(L);
    const std::pair<const char*, lua_CFunction> listFunctions[] = {{"__index", ScriptApi::readEntry}, {"__newindex", ScriptApi::writeEntry},
                                                                   {"__len", ScriptApi::listLength}, {"__iter", ScriptApi::iterate}};
    for (const auto& [name, f] : listFunctions) {
        lua_pushcfunction(L, f, name);
        lua_setfield(L, -2, name);
    }
    lua_pushstring(L, "list");
    lua_setfield(L, -2, "__type");
    lua_pushstring(L, "locked");
    lua_setfield(L, -2, "__metatable");
    lua_setreadonly(L, -1, true);
    lua_setuserdatametatable(L, kListTag);
    if (!declaring_) // (lists as plain globals: faster than asking for them each time)
        for (Variable& v : variables_)
            if (v.def.size > 1) {
                const bool taken = lua_rawgetfield(L, LUA_GLOBALSINDEX, v.def.name.c_str()) != LUA_TNIL;
                lua_pop(L, 1);
                if (taken) continue; // (a list of a rune named like a function: the function stays)
                ScriptApi::pushList(*this, L, v);
                lua_setglobal(L, v.def.name.c_str());
            }
    // Every other name is a variable
    lua_newtable(L);
    lua_pushcfunction(L, ScriptApi::readGlobal, "variable");
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, ScriptApi::writeGlobal, "variable");
    lua_setfield(L, -2, "__newindex");
    lua_setreadonly(L, -1, true);
    lua_setmetatable(L, LUA_GLOBALSINDEX);
    luaL_sandbox(L);
}

template <typename Push, typename Take>
bool ScriptState::protectedCall(int function, int results, const Running& running, Push&& push, Take&& take) {
    struct Call {
        ScriptState& s;
        int          function, results;
        Push&        push;
        Take&        take;
        bool         done = false;
        static int run(lua_State* L) { // (all of it protected: also what is put on the stack may need memory)
            Call& c = *(Call*)lua_tolightuserdata(L, 1);
            luaL_checkstack(L, kMaxCells + 8, "values");
            lua_pushcfunction(L, ScriptApi::noteError, "error");
            const int handler = lua_gettop(L);
            lua_getref(L, c.function);
            const int count = c.push(L);
            if (lua_pcall(L, count, c.results, handler) != LUA_OK) {
                if (c.s.error_.empty()) c.s.error_ = lua_isstring(L, -1) ? lua_tostring(L, -1) : "unknown error"; // (memory)
                return 0;
            }
            c.done = c.take(L, handler + 1);
            return 0;
        }
    } call{*this, function, results, push, take};
    const Running before = std::exchange(running_, running);
    error_.clear();
    errorPath_.clear();
    errorLine_ = 0;
    const int top = lua_gettop(L_);
    if (lua_cpcall(L_, Call::run, &call) != LUA_OK) {
        call.done = false;
        if (error_.empty()) error_ = lua_isstring(L_, -1) ? lua_tostring(L_, -1) : "unknown error";
    }
    lua_settop(L_, top);
    if (!call.done && errorLine_ == 0) lua_gc(L_, LUA_GCCOLLECT, 0); // (probably no memory left: the next event has some)
    // (a script may have caught the abort with pcall and ended "well")
    if (running.steps && running.steps->aborted) call.done = false;
    running_ = before;
    return call.done;
}

bool ScriptState::load(std::string& problem) {
    LogicSteps    steps;
    const Running top{.steps = &steps, .registers = running_.registers};
    // (the source as a function: loading it needs memory as well)
    struct Load {
        ScriptState& s;
        int          use = 0; // reference of the function use
        static int run(lua_State* L) {
            Load& load = *(Load*)lua_tolightuserdata(L, 1);
            load.s.importing_ = true;
            for (const ScriptCode::Chunk& chunk : load.s.code_->chunks) {
                if (luau_load(L, ("=" + chunk.path).c_str(), chunk.bytecode.data(), chunk.bytecode.size(), 0) != 0) lua_error(L);
                load.s.chunks_.push_back({.function = lua_ref(L, -1)});
                lua_pop(L, 1);
            }
            load.s.importing_ = false;
            lua_pushcfunction(L, ScriptApi::use, "use");
            load.use = lua_ref(L, -1);
            return 0;
        }
    } source{*this};
    chunks_.clear();
    bool done = lua_cpcall(L_, Load::run, &source) == LUA_OK;
    importing_ = false;
    if (!done) {
        error_ = lua_isstring(L_, -1) ? lua_tostring(L_, -1) : "unknown error";
        lua_settop(L_, 0);
    } else {
        for (size_t i = 0; done && i < chunks_.size(); ++i)
            if (!chunks_[i].done) // (one that another used ran already)
                done = protectedCall(source.use, 0, top,
                                     [&](lua_State* L) { return lua_pushstring(L, code_->chunks[i].path.c_str()), 1; },
                                     [](lua_State*, int) { return true; });
        if (steps.aborted) error_ = "the top of the script does not end (an endless loop?)";
    }
    loaded_ = true;
    if (errorPath_.empty()) errorPath_ = code_->chunks[0].path;
    if (!done) problem = packText("The script \"{}\" does not run: {}", errorPath_, error_);
    else abort_.clear();
    return done;
}

std::string ScriptState::problemOf(uint8_t event) const {
    if (!abort_.empty()) return abort_;
    const std::string& path = errorPath_.empty() ? code_->chunks[0].path : errorPath_;
    if (errorLine_ == 0) return packText("\"{}\" was aborted in the script \"{}\": {}", TrArg{logicEventName(event)}, path, error_);
    return packText("\"{}\" was aborted in the script \"{}\", line {}: {}", TrArg{logicEventName(event)}, path, errorLine_, error_);
}

void ScriptState::tellEditor(LogicSteps& steps) const {
    if (steps.told || !LogicWatch::active()) return;
    steps.told = true; // (what called it ends too, that is no error of its own)
    const bool aborted = !abort_.empty() && !abortWhy_.empty();
    LogicWatch::problem({.path = aborted ? abortPath_ : errorPath_.empty() ? code_->chunks[0].path : errorPath_,
                         .line = aborted ? abortLine_ : errorLine_,
                         .text = aborted ? abortWhy_ : !abort_.empty() ? abort_ : error_,
                         .event = logicEventName(steps.event)});
}

bool ScriptState::wants(int rule, std::span<const double> args) const {
    if ((size_t)rule >= rules_.size()) return true; // (run says what is wrong)
    return std::ranges::all_of(rules_[(size_t)rule].filters, [&](const auto& filter) {
        return (size_t)filter.first < args.size() && args[(size_t)filter.first] == filter.second;
    });
}

bool ScriptState::run(int rule, std::span<const double> args, LogicVm& vm, LogicHost& host, LogicSteps& steps, std::string& problem) {
    if ((size_t)rule >= rules_.size()) { // the top of the script failed when it ran for the match
        problem = abort_.empty() ? packText("The script \"{}\" does not run: {}", code_->chunks[0].path, std::string("its rules changed")) : abort_;
        return false;
    }
    printedNow_ = 0;
    abort_.clear();
    abortWhy_.clear();
    struct Timed { // (what the profile says about a run as a whole)
        ScriptState& s;
        ScriptProfile::Clock::time_point began = ScriptProfile::Clock::now();
        size_t grown = s.heap_.grown;
        ~Timed() {
            if (!s.profile_) return;
            if (s.profile_->counting()) {
                s.profile_->seconds += std::chrono::duration<double>(ScriptProfile::Clock::now() - began).count();
                s.profile_->allocated += s.heap_.grown - grown;
            }
        }
    };
    if (profile_) {
        if ((size_t)rule >= profile_->runs.size()) profile_->runs.resize((size_t)rule + 1);
        profile_->events = std::max(profile_->events, ++profile_->runs[(size_t)rule]);
        profile_->last = ScriptProfile::Clock::now();
    }
    const Timed timed{*this};
    const Rule& r = rules_[(size_t)rule];
    const bool  done = protectedCall(r.function, 0, {&vm, &host, &steps, vm.registers_.data()},
                                     [&](lua_State* L) {
                                        size_t cell = 0;
                                        for (const PinDef& pin : r.event->out) {
                                            double value[3] = {-1, -1, -1};
                                            for (int i = 0; i < pinSlots(pin.type); ++i, ++cell)
                                                if (cell < args.size()) value[i] = args[cell];
                                            ScriptApi::push(*this, L, pin.type, value);
                                        }
                                        return (int)r.event->out.size();
                                    },
                                     [](lua_State*, int) { return true; });
    if (!done) {
        problem = problemOf(steps.event);
        tellEditor(steps);
    }
    return done;
}

bool ScriptState::call(std::string_view name, std::span<const double> in, std::span<double> out, LogicVm& vm, LogicHost& host,
                       LogicSteps& steps, std::string& problem) {
    const auto f = std::ranges::find_if(functions_, [&](const Function& one) { return one.def.name == name; });
    if (f == functions_.end()) {
        problem = !abort_.empty() ? abort_ : packText("There is no function \"{}\" of a script", std::string(name));
        return false;
    }
    if (cellsOf(f->values.in) != (int)in.size() || cellsOf(f->values.out) != (int)out.size()) {
        problem = packText("\"{}\" has other values in another place", std::string(name));
        return false;
    }
    if (steps.nested >= kMaxNested) {
        problem = packText("\"{}\" was aborted: scripts and runes call each other without end", TrArg{logicEventName(steps.event)});
        steps.aborted = true;
        return false;
    }
    ++steps.nested;
    abort_.clear();
    abortWhy_.clear();
    const bool done = protectedCall(f->function, (int)f->values.out.size(), {&vm, &host, &steps, vm.registers_.data()},
                                    [&](lua_State* L) {
                                        const double* value = in.data();
                                        for (const PinDef& pin : f->values.in) {
                                            ScriptApi::push(*this, L, pin.type, value);
                                            value += pinSlots(pin.type);
                                        }
                                        return (int)f->values.in.size();
                                    },
                                    [&](lua_State* L, int result) {
                                        double* value = out.data();
                                        for (const PinDef& pin : f->values.out) {
                                            std::string wrong;
                                            if (lua_isnil(L, result)) value[0] = pin.type == PinType::Player ? -1 : pin.type == PinType::Text ? ScriptApi::textNumber(*this, "") : 0;
                                            else wrong = ScriptApi::read(*this, L, result, pin.type, value);
                                            if (!wrong.empty()) {
                                                error_ = std::format("the result \"{}\" of \"{}\": {}", pin.key, f->def.name, wrong);
                                                return false;
                                            }
                                            value += pinSlots(pin.type);
                                            ++result;
                                        }
                                        return true;
                                    });
    --steps.nested;
    if (!done) {
        problem = problemOf(steps.event);
        tellEditor(steps);
        steps.aborted = true; // (the rune that called ends, and a script that called that rune too)
    }
    return done;
}

LogicVm::ScriptHolder::ScriptHolder() = default;
LogicVm::ScriptHolder::ScriptHolder(const ScriptHolder&) {}
LogicVm::ScriptHolder::ScriptHolder(ScriptHolder&&) noexcept = default;
LogicVm::ScriptHolder& LogicVm::ScriptHolder::operator=(ScriptHolder other) noexcept {
    state = std::move(other.state);
    return *this;
}
LogicVm::ScriptHolder::~ScriptHolder() = default;

// ---------------------------------------------------------------------------------------------------------------------
// Compiling
// ---------------------------------------------------------------------------------------------------------------------
struct ScriptCompiler {
    const ScriptSet&          set;
    const LogicGraph&         graph;
    std::vector<LogicError>&  errors;
    std::vector<std::string>& texts;
    std::shared_ptr<ScriptCode>  code = std::make_shared<ScriptCode>();
    std::vector<SourceReader>    readers; // as ScriptSet::scripts
    std::unique_ptr<ScriptState> state;

    ScriptErrors errorsOf(std::string_view path) { return {errors, path == set.main ? std::string() : std::string(path)}; }
    ScriptErrors errorsOf(size_t script) { return errorsOf(set.scripts[script].path); }

    // Every text of the sources gets its number now, and those pins and templates have by themselves
    void internTexts() {
        std::unordered_set<std::string> there(texts.begin(), texts.end());
        auto intern = [&](std::string_view text) {
            if (there.emplace(text).second) texts.emplace_back(text);
        };
        intern("");
        for (const NodeDef& def : nodeCatalog())
            if (isFunction(def, code->side))
                for (const PinDef& pin : def.in)
                    if (pin.type == PinType::Text) intern(pin.text);
        bool asksTemplates = false;
        for (const SourceReader& reader : readers) {
            for (const std::string& text : reader.texts) intern(text);
            asksTemplates = asksTemplates || std::ranges::any_of(reader.globals, [](const auto& g) { return g.name == "template"; });
        }
        if (!code->templates || !asksTemplates) return;
        for (const TemplateTable::Template& t : code->templates->templates) {
            intern(t.name);
            intern(shownName(t.name));
            for (const TemplateTable::Value& v : t.values)
                if (!v.text.empty()) intern(v.text);
        }
    }

    bool isVariable(const std::string& name) const { return state->variableNumbers_.contains(name) && !known(name); }
    bool known(const std::string& name) const { // of the engine or of Luau
        const int type = lua_rawgetfield(state->L_, LUA_GLOBALSINDEX, name.c_str());
        lua_pop(state->L_, 1);
        return type != LUA_TNIL;
    }
    static bool isIdentifier(const std::string& name) {
        const bool letters = !name.empty() && std::ranges::all_of(name, [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        });
        return letters && !(name[0] >= '0' && name[0] <= '9') && !Luau::Lexer::isReserved(name);
    }

    // The names a script uses are there
    void checkNames(const SourceReader& reader, std::string_view script, ScriptErrors out) const {
        lua_State* L = state->L_;
        for (const std::string& name : reader.variables) {
            if (!isIdentifier(name)) out.add(1, std::format("\"{}\" is no name for a variable of a script (letters, digits and _)", name));
            else if (known(name)) out.add(1, std::format("the variable \"{}\" has the name of a function", name));
        }
        for (const SourceReader::Name& to : reader.assigned)
            if (!isVariable(to.name))
                out.add(to.line, known(to.name) ? std::format("\"{}\" belongs to the engine and cannot be set", to.name)
                                                : std::format("there is no variable \"{0}\": declare it with var \"{0}\", or write local {0}", to.name));
        for (const SourceReader::Name& name : reader.globals)
            if (!isVariable(name.name) && !known(name.name) &&
                std::ranges::none_of(reader.assigned, [&](const auto& a) { return a.name == name.name && a.line == name.line; }))
                out.add(name.line, std::format("there is no \"{0}\": declare it with var \"{0}\", or as a local before it is used", name.name));
        for (const SourceReader::Member& member : reader.members) {
            if (isVariable(member.library) || !known(member.library)) continue;
            const bool missing = lua_rawgetfield(L, LUA_GLOBALSINDEX, member.library.c_str()) == LUA_TTABLE &&
                                 lua_rawgetfield(L, -1, member.name.c_str()) == LUA_TNIL;
            lua_settop(L, 0);
            if (missing) out.add(member.line, std::format("there is no \"{}.{}\"", member.library, member.name));
        }
        for (const SourceReader::Name& name : reader.unknown) out.add(name.line, name.name);
        for (const SourceReader::Argument& a : reader.arguments) {
            const PinDef& pin = a.def->in[a.pin];
            if (isProjectName(pin.type) && isFunction(*a.def, code->side) &&
                numberOfName(code->context, code->templates.get(), pin.type, a.text, script) < 0)
                out.add(a.line, plainText(packText("The {} \"{}\" does not exist", TrArg{pinTypeName(pin.type)}, a.text)));
            if (a.def->kind == NodeKind::Table && !a.text.empty() && std::string_view(pin.key) == "property" &&
                !knownProperty(code->templates.get(), a.text))
                out.add(a.line, std::format("no template has a property \"{}\"", a.text));
        }
        for (const SourceReader::Name& event : reader.triggers)
            if (!runeEvent(event.name) && std::ranges::find(code->exports, event.name, &ScriptFunction::name) == code->exports.end())
                out.add(event.line, std::format("there is no custom event \"{}\"", event.name));
    }
    bool runeEvent(std::string_view name) const {
        return std::ranges::any_of(graph.nodes, [&](const LogicNode& n) {
            return n.type == "event.custom" && !n.values.empty() && n.values[0].text == name;
        });
    }

    // What belongs to a script: the runes it runs, the runes and scripts it uses
    void readLinks(size_t script) {
        const std::string& path = set.scripts[script].path;
        for (const SourceReader::Name& name : readers[script].calls) {
            ScriptCode::Call call{.path = scriptPath(path, name.name)};
            if (std::ranges::find(code->calls, call.path, &ScriptCode::Call::path) != code->calls.end()) continue;
            for (const LogicVariable& v : graph.variables)
                if (v.owner == call.path && v.pin != LogicVariable::Pin::None)
                    (v.pin == LogicVariable::Pin::Input ? call.inputs : call.outputs).push_back(v.name);
            if (!graph.canRun(call.path)) errorsOf(script).add(name.line, plainText(packText("The rune \"{}\" does not exist", call.path)));
            code->calls.push_back(std::move(call));
        }
        for (const SourceReader::Name& name : readers[script].uses) {
            const std::string used = scriptPath(path, name.name);
            if (used != set.main && std::ranges::find(set.runes, used) == set.runes.end() &&
                std::ranges::find(set.scripts, used, &ScriptSet::Source::path) == set.scripts.end())
                errorsOf(script).add(name.line, plainText(packText("The rune \"{}\" does not exist", used)));
        }
        for (const ScriptFunction& f : readers[script].exports) {
            if (runeEvent(f.name)) errorsOf(script).add(1, std::format("a rune has a custom event \"{}\" too", f.name));
            code->exports.push_back(f);
        }
    }

    // Reads the sources and runs their tops without a game: what do they declare? false: there are errors
    bool declare() {
        for (const ScriptSet::Source& script : set.scripts) {
            code->chunks.push_back({.path = script.path});
            parse(script.text, readers.emplace_back(), errorsOf(script.path), &code->chunks.back().bytecode);
        }
        if (!errors.empty()) return false;
        for (size_t i = 0; i < readers.size(); ++i) readLinks(i);
        internTexts();
        auto add = [&](const std::string& name) {
            if (std::ranges::find(code->names, name) == code->names.end()) code->names.push_back(name);
        };
        for (const SourceReader& reader : readers)
            for (const std::string& name : reader.variables) add(name);
        code->declared = code->names.size();
        for (const LogicVariable& v : graph.variables) // (a name a script cannot write stays among the runes)
            if (v.pin == LogicVariable::Pin::None && isIdentifier(v.name)) add(v.name);

        state.reset(new ScriptState(code, texts));
        for (size_t i = 0; i < state->variables_.size(); ++i)
            if (const LogicVariable* of = graph.variable(code->names[i])) {
                ScriptState::Variable& v = state->variables_[i];
                v.def = *of;
                v.ofRune = true;
                v.known = i >= code->declared;
            }
        for (size_t i = 0; i < readers.size(); ++i) checkNames(readers[i], set.scripts[i].path, errorsOf(i));
        std::ranges::stable_sort(errors, {}, &LogicError::line);
        if (!errors.empty()) return false;
        if (std::string problem; !state->load(problem)) {
            errorsOf(state->errorPath_).add(std::max(state->errorLine_, 1), state->error_);
            return false;
        }
        for (size_t i = 0; i < readers.size(); ++i) {
            for (const SourceReader::Name& to : readers[i].assigned)
                if (const LogicVariable& v = state->variables_[(size_t)state->variableNumbers_.at(to.name)].def; v.size > 1)
                    errorsOf(i).add(to.line, std::format("\"{}\" is a list: set its entries", v.name));
            for (const ScriptFunction& f : readers[i].exports)
                if (std::ranges::none_of(state->functions_, [&](const auto& one) { return one.def.name == f.name; }))
                    errorsOf(i).add(1, std::format("the export of \"{}\" is never reached", f.name));
        }
        return errors.empty();
    }

    LogicProgram compile(const LogicContext& context, NodeDomain side) {
        errors.clear();
        code->context = context;
        code->templates = graph.templates;
        code->side = side;
        code->runes = set.runes;
        if (!declare()) return {};
        // Their variables in front of those of the runes; one both name is one variable, as among runes
        LogicGraph whole = graph;
        whole.variables.clear();
        for (const ScriptState::Variable& v : state->variables_) {
            if (!v.known) {
                errorsOf(0).add(1, std::format("the var of \"{}\" is never reached", v.def.name));
                continue;
            }
            if (!v.ofRune) whole.variables.push_back(v.def);
        }
        for (const LogicVariable& v : graph.variables)
            if (std::ranges::find(whole.variables, v.name, &LogicVariable::name) == whole.variables.end()) whole.variables.push_back(v);
        if (!errors.empty()) return {};
        LogicScripts scripts{.functions = &code->exports};
        for (const ScriptSet::Source& script : set.scripts) scripts.paths.push_back(script.path);
        LogicProgram program = compileLogic(whole, context, errors, std::move(texts), side, &scripts);
        if (!errors.empty()) return {};
        for (const ScriptState::Variable& v : state->variables_)
            if (!v.ofRune) std::ranges::copy(v.start, program.registers.begin() + program.variable(v.def.name)->reg);
        const bool mainIsScript = set.scripts[0].path == set.main;
        for (size_t i = 0; i < state->rules_.size(); ++i) {
            const ScriptState::Rule& rule = state->rules_[i]; // (a line is only told where the editor shows this script)
            program.entries.push_back({.event = (uint8_t)rule.event->code, .node = mainIsScript ? (uint32_t)rule.line : 0, .script = (uint16_t)(i + 1)});
        }
        std::ranges::stable_sort(program.entries, {}, &LogicProgram::Entry::event);
        for (const ScriptSet::Source& script : set.scripts) program.nodeCount += (int)std::ranges::count(script.text, '\n') + 1; // (its lines)
        program.script = std::move(code);
        return program;
    }
};

LogicProgram compileScript(const ScriptSet& set, LogicGraph runes, const LogicContext& context, std::vector<LogicError>& errors,
                           std::vector<std::string> texts, NodeDomain side) {
    return ScriptCompiler{set, runes, errors, texts}.compile(context, side);
}

// (without running it: a script that is one of several knows its variables only together with them)
bool scriptFunctions(std::string_view source, std::vector<ScriptFunction>& functions) {
    SourceReader            reader;
    std::vector<LogicError> errors;
    if (!parse(source, reader, {errors}, nullptr)) return false;
    functions.clear();
    for (ScriptFunction& f : reader.exports)
        if (parseEventValues(f.values).error.empty()) functions.push_back(std::move(f));
    return true;
}

ScriptLinks scriptLinks(std::string_view source) {
    SourceReader            reader;
    std::vector<LogicError> errors;
    parse(source, reader, {errors}, nullptr);
    auto once = [](const std::vector<SourceReader::Name>& names) {
        std::vector<std::pair<std::string, int>> paths;
        for (const SourceReader::Name& name : names)
            if (std::ranges::find(paths, name.name, &std::pair<std::string, int>::first) == paths.end()) paths.emplace_back(name.name, name.line);
        return paths;
    };
    return {once(reader.calls), once(reader.uses)};
}

ScriptHead scriptHead(std::string_view source) {
    ScriptHead head;
    while (source.starts_with("--!")) {
        const size_t           end = std::min(source.find('\n'), source.size());
        const std::vector<std::string> words = splitLine(source.substr(3, end - 3));
        if (!words.empty() && words[0] == "screen") {
            head.screen = true;
            head.pointer = std::ranges::find(words, "pointer") != words.end();
            head.fits = std::ranges::find(words, "fits") != words.end();
        } else if (!words.empty() && words[0] == "shared") {
            head.shared = true;
        }
        source.remove_prefix(std::min(end + 1, source.size()));
    }
    return head;
}

std::string withoutComments(std::string_view source) {
    Luau::Allocator    allocator;
    Luau::AstNameTable names(allocator);
    Luau::ParseOptions options;
    options.captureComments = true;
    const Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator, options);
    if (!result.errors.empty()) return std::string(source);
    std::vector<size_t> lines{0}; // where each line begins
    for (size_t i = 0; i < source.size(); ++i)
        if (source[i] == '\n') lines.push_back(i + 1);
    const auto placeOf = [&](const Luau::Position& p) {
        return p.line < lines.size() ? std::min(lines[p.line] + p.column, source.size()) : source.size();
    };
    std::string out;
    size_t      from = 0;
    for (const Luau::Comment& comment : result.commentLocations) {
        const size_t begin = placeOf(comment.location.begin), end = std::max(placeOf(comment.location.end), begin);
        if (begin < from || source.substr(begin, 3) == "--!") continue;
        out += source.substr(from, begin - from);
        const auto   breaks = std::ranges::count(source.substr(begin, end - begin), '\n');
        const size_t next = std::min(source.find_first_not_of(" \t\r", end), source.size());
        if (breaks > 0 || next == source.size() || source[next] == '\n') // (nothing behind it: no blanks at the end of the line)
            while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
        else if (next == end && !out.empty() && !std::isspace((unsigned char)out.back())) out += ' '; // (it stood between two words)
        out.append((size_t)breaks, '\n');
        from = end;
    }
    out += source.substr(from);
    return out;
}

std::vector<std::string> scriptTexts(std::string_view source) {
    SourceReader            reader;
    std::vector<LogicError> errors;
    parse(source, reader, {errors}, nullptr);
    std::unordered_set<std::string_view> known;
    std::vector<std::string>             texts;
    for (const std::string& text : reader.texts)
        if (!text.empty() && known.insert(text).second) texts.push_back(text);
    return texts;
}

bool renameInScript(std::string& source, std::string_view before, std::string_view after) {
    bool changed = false;
    for (const char* start : {"call(", "use(", "use "})
        for (const char quote : {'"', '\''}) {
            const std::string from = std::format("{}{}{}{}", start, quote, before, quote), to = std::format("{}{}{}{}", start, quote, after, quote);
            for (size_t at = 0; (at = source.find(from, at)) != std::string::npos; at += to.size()) {
                source.replace(at, from.size(), to);
                changed = true;
            }
        }
    return changed;
}

std::string scriptPath(std::string_view script, std::string_view path) {
    const size_t slash = script.find('/');
    if (!script.starts_with('@') || slash == std::string_view::npos || path.starts_with('@')) return std::string(path);
    return std::string(script.substr(0, slash + 1)) + std::string(path);
}

std::string scriptReference(NodeDomain side) {
    auto values = [](const std::vector<PinDef>& pins, bool defaults) {
        std::string text;
        for (const PinDef& pin : pins) {
            text += std::format("{}{}: {}", text.empty() ? "" : ", ", pin.key, plainText(pinTypeName(pin.type)));
            if (defaults && pinIsNamed(pin.type) && *pin.text) text += std::format(" = {}", quoteText(pin.text));
            else if (defaults && !pinIsNamed(pin.type) && !pinNeedsLink(pin.type)) text += " = " + numberText(pin.value);
        }
        return text;
    };
    std::string text;
    for (const NodeDef& def : nodeCatalog())
        if (def.kind == NodeKind::Event && nodeFits(def, side))
            text += std::format("on \"{}\" ({}){}\n", std::string_view(def.key).substr(std::string_view(def.key).starts_with("event.") ? 6 : 0), values(def.out, false),
                                def.in.empty() ? "" : " filters: " + values(def.in, false));
    for (const NodeDef& def : nodeCatalog())
        if (isFunction(def, side))
            text += std::format("{}({}{}){}\n", def.key, values(def.in, true), def.kind == NodeKind::Layout ? ", function" : "", def.out.empty() ? "" : " -> " + values(def.out, false));
    return text;
}
