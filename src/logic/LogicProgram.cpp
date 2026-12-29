#include "logic/LogicProgram.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <set>
#include <unordered_set>
#include <utility>

#include "core/Log.h"
#include "core/Text.h"
#include "logic/LogicFormula.h"
#include "logic/LogicWatch.h"
#include "logic/Script.h"

const LogicProgram::Variable* LogicProgram::variable(std::string_view name) const {
    for (const Variable& v : variables)
        if (v.name == name) return &v;
    return nullptr;
}

std::pair<const LogicProgram::Variable*, int> LogicProgram::value(std::string_view name) const {
    if (const Variable* whole = variable(name)) return {whole, 0};
    // a part of a place or a vector: NAME.x, NAME.y, NAME.z
    if (const size_t dot = name.rfind('.'); dot != std::string_view::npos && name.size() == dot + 2)
        if (const Variable* v = variable(name.substr(0, dot)); v && pinSlots(v->type) > 1) {
            const char axis = name[dot + 1];
            const int part = v->type == PinType::Place ? (axis == 'x' ? 0 : axis == 'z' ? 1 : -1)
                                                       : (axis >= 'x' && axis <= 'z' ? axis - 'x' : -1);
            return part < 0 ? std::pair<const Variable*, int>{nullptr, -1} : std::pair<const Variable*, int>{v, part};
        }
    const size_t open = name.find('[');
    if (open == std::string_view::npos || !name.ends_with(']')) return {nullptr, -1};
    const Variable* list = variable(name.substr(0, open));
    double index = 0;
    if (!list || !parseNumberText(name.substr(open + 1, name.size() - open - 2), index) || index < 1 || index > list->size)
        return {nullptr, -1};
    return {list, (int)index - 1};
}

std::string entryName(const LogicProgram::Variable& v, int index) {
    if (v.type == PinType::Place) return std::format("{}.{}", v.name, index == 0 ? "x" : "z");
    if (v.type == PinType::Vector) return std::format("{}.{}", v.name, "xyz"[std::clamp(index, 0, 2)]);
    return v.size > 1 ? std::format("{}[{}]", v.name, index + 1) : v.name;
}

// ---------------------------------------------------------------------------------------------------------------------
// Compiler
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t kNoLabel = 0xFFFFFFFFu;
constexpr int      kMaxNativeInputs = 32, kMaxNativeOutputs = 12;
constexpr int      kMaxCallValues = 48; // registers a call of a script passes in each direction (16 values of a signature)

// What a table of a property holds for a template (LogicProgram::tables); v: the value, nullptr = it has no such property
template <typename TextOf> double tableNumber(TableRead read, const TemplateTable::Value* v, TextOf&& textOf) {
    return read == TableRead::Link ? (v ? v->link + 1.0 : 0) : read == TableRead::Number ? (v ? v->number : 0) : textOf();
}

class Compiler {
public:
    Compiler(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors,
             std::vector<std::string> texts, NodeDomain side, const LogicScripts* scripts)
        : g_(graph), ctx_(context), errors_(errors), side_(side), scripts_(scripts) {
        p_.texts = std::move(texts); // texts of programs compiled before: the same numbers in all of them
    }

    LogicProgram run() {
        allocateVariables();
        collectNodes();
        resolveLinks();
        resolveConstants();
        if (!errors_.empty()) return {};
        checkEvents();
        for (size_t i = 0; i < infos_.size(); ++i) foldState((int)i);
        if (!errors_.empty()) return {};
        emitAll();
        if (!errors_.empty() || p_.registers.size() > 0xFFFF) {
            if (errors_.empty()) errors_.push_back({0, trKey("The graph is too large (more than 65535 values)")});
            return {};
        }
        p_.nodeCount = (int)infos_.size();
        p_.templates = g_.templates;
        return std::move(p_);
    }

private:
    enum class Fold { Unknown, Visiting, Constant, Dynamic };
    struct Info {
        const LogicNode*      node = nullptr;
        const NodeDef*        def = nullptr;
        std::vector<PinDef>   in, out;
        std::vector<uint16_t> inReg, outReg; // first register per pin
        std::vector<int>      inFrom;        // source per input (index into infos_), -1 = fixed value
        std::vector<int>      execOut;       // target per exec output, -1 = open
        uint32_t              label = kNoLabel;
        uint16_t              scratch = 0;   // helper registers (loops, filters)
        Fold                  fold = Fold::Unknown;
    };

    void error(const Info& info, std::string text) { errors_.push_back({info.node->id, std::move(text)}); }

    uint16_t newRegister(double value = 0) {
        p_.registers.push_back(value);
        return (uint16_t)(p_.registers.size() - 1);
    }
    uint16_t constant(double value) {
        auto [it, added] = constants_.try_emplace(value, (uint16_t)0);
        if (added) it->second = newRegister(value);
        return it->second;
    }
    double textIndex(const std::string& text) {
        const auto it = std::find(p_.texts.begin(), p_.texts.end(), text);
        if (it != p_.texts.end()) return (double)(it - p_.texts.begin());
        p_.texts.push_back(text);
        return (double)(p_.texts.size() - 1);
    }

    // Register that holds where the exit NAME of a rune leads at the moment (LogicOp::CallAt; 0 = nowhere)
    uint16_t exitRegister(const std::string& path, const std::string& name) {
        auto [it, added] = exits_.try_emplace({path, name}, (uint16_t)0);
        if (added) it->second = newRegister(0);
        return it->second;
    }

    // Variables occupy the first registers (LogicVm recognizes from this that a variable was set)
    void allocateVariables() {
        for (const LogicVariable& v : g_.variables) {
            if (v.name.empty()) errors_.push_back({0, trKey("A variable has no name")});
            if (p_.variable(v.name)) errors_.push_back({0, packText("The variable \"{}\" exists twice", v.name)});
            const int slots = pinSlots(v.type);
            int size = std::clamp(v.size, 1, kMaxListEntries);
            if (size > 1 && slots > 1) {
                errors_.push_back({0, packText("\"{}\": a place or a vector cannot be a list", v.name)});
                size = 1;
            }
            if (slots > 1 && side_ == NodeDomain::Character) // (one number per variable travels with the player)
                errors_.push_back({0, packText("\"{}\": a character rune has no places and vectors (its variables "
                                               "travel with every step of the player, one number each)", v.name)});
            if (size > 1 && side_ == NodeDomain::Character)
                errors_.push_back({0, packText("\"{}\": a character rune has no lists (its variables travel with "
                                               "every step of the player)", v.name)});
            // (a text is the number of its text in the program, as a text pin has it; a player starts as nobody:
            // player numbers count from 0, so 0 would be the first player; enemies count from 1, 0 is none)
            const double start = v.type == PinType::Text     ? textIndex(v.text)
                                 : v.type == PinType::Player ? -1
                                 : pinNeedsLink(v.type)      ? 0
                                                             : v.value;
            // (a text is the number of its text in the program, a player the number of a player now: they mean
            // nothing outside this run, so they are not saved and not shown; nor are places and vectors)
            const bool plain = v.type == PinType::Number || v.type == PinType::Bool;
            p_.variables.push_back({v.name, v.type, newRegister(start), (uint16_t)size, v.saved && plain,
                                    plain ? v.show : LogicVariable::Show::None, v.kept && plain});
            // the further entries of a list follow the first (each with its own start value if it has one: a table),
            // the further parts of a place or a vector too
            if (plain && size > 1 && !v.values.empty()) p_.registers.back() = v.values[0];
            for (int e = 1; e < size * slots; ++e)
                newRegister(slots > 1 ? 0 : plain && (size_t)e < v.values.size() ? v.values[(size_t)e] : start);
        }
    }

    void collectNodes() {
        infos_.reserve(g_.nodes.size());
        for (const LogicNode& node : g_.nodes) {
            Info info;
            info.node = &node;
            info.def = findNodeDef(node.type);
            if (!info.def) {
                errors_.push_back({node.id, packText("Unknown node kind \"{}\"", node.type)});
                continue;
            }
            if (!nodeFits(*info.def, side_))
                errors_.push_back({node.id, nodeDomainError(side_)});
            info.in = g_.inputs(node);
            info.out = g_.outputs(node);
            info.inFrom.assign(info.in.size(), -1);
            info.inReg.assign(info.in.size(), 0);
            info.execOut.assign(g_.execOutputs(node).size(), -1);
            const NodeKind kind = info.def->kind;
            const bool usesVariable = nodeUsesVariable(kind);
            const bool entryNode = kind == NodeKind::GetEntry || kind == NodeKind::SetEntry;
            const LogicProgram::Variable* var = usesVariable ? p_.variable(node.param) : nullptr;
            if (kind == NodeKind::Formula)
                if (const Formula f = parseFormula(node.param); !f.error.empty()) error(info, f.error);
            if (nodeHasEventValues(kind))
                if (const EventValues v = parseEventValues(node.param); !v.error.empty()) error(info, v.error);
            if (kind == NodeKind::CustomEvent && !node.values.empty()) p_.eventNames.push_back({node.id, node.values[0].text});
            if (kind == NodeKind::RunRune && !g_.canRun(node.param))
                error(info, node.param.empty() ? trKey("No rune chosen") : packText("The rune \"{}\" does not exist", node.param));
            if (kind == NodeKind::CallScript && !g_.canRun(node.param))
                error(info, node.param.empty() ? trKey("No function chosen")
                                               : packText("There is no function \"{}\" of a script", node.param));
            if (usesVariable && !var) {
                error(info, node.param.empty() ? trKey("No variable chosen") : packText("The variable \"{}\" does not exist", node.param));
            } else if (kind == NodeKind::ChangeVariable && var->type != PinType::Number) {
                error(info, packText("\"{}\" is not a number", node.param));
            } else if (entryNode && var->size < 2) {
                error(info, packText("\"{}\" is no list (give it more than one entry)", node.param));
            } else if (!entryNode && kind != NodeKind::SetVariable && var && var->size > 1) {
                error(info, packText("\"{}\" is a list: use the nodes \"Entry of a list\" and \"Set entry of a list\"",
                                     node.param));
            }
            if (kind == NodeKind::GetVariable) { // reads the variable's register directly, without any code
                info.outReg.push_back(var ? var->reg : 0);
            } else {
                for (const PinDef& pin : info.out) { // outputs lie next to each other (result of a function)
                    info.outReg.push_back((uint16_t)p_.registers.size());
                    for (int s = 0; s < pinSlots(pin.type); ++s) newRegister();
                }
            }
            info.scratch = newRegister();
            byId_[node.id] = (int)infos_.size();
            infos_.push_back(std::move(info));
        }
        std::ranges::sort(p_.eventNames);
    }

    void resolveLinks() {
        for (const LogicLink& l : g_.links) {
            const auto from = byId_.find(l.from), to = byId_.find(l.to);
            if (from == byId_.end() || to == byId_.end()) continue; // hangs on an unknown node (already reported)
            Info &a = infos_[(size_t)from->second], &b = infos_[(size_t)to->second];
            if (l.exec) {
                if (l.fromPin < a.execOut.size() && nodeHasExecIn(b.def->kind)) a.execOut[l.fromPin] = to->second;
                continue;
            }
            if (l.fromPin >= a.out.size() || l.toPin >= b.in.size()) continue;
            if (a.out[l.fromPin].type != b.in[l.toPin].type) { // e.g. type of a variable changed afterwards
                error(b, packText("\"{}\": {} does not fit {}", TrArg{b.in[l.toPin].name},
                                  TrArg{pinTypeName(a.out[l.fromPin].type)}, TrArg{pinTypeName(b.in[l.toPin].type)}));
                continue;
            }
            b.inFrom[l.toPin] = from->second;
            b.inReg[l.toPin] = a.outReg[l.fromPin];
        }
    }

    // Fixed values of unconnected inputs: names (phase, template, item, text) become numbers here
    void resolveConstants() {
        for (Info& info : infos_) {
            const bool filter = info.def->kind == NodeKind::Event; // empty = any
            for (size_t i = 0; i < info.in.size(); ++i) {
                if (info.inFrom[i] >= 0) continue;
                const PinDef& pin = info.in[i];
                const PinValue value = i < info.node->values.size() ? info.node->values[i] : PinValue{pin.value, pin.text};
                double number = value.number;
                if (pinNeedsLink(pin.type)) {
                    // An input of a rune that is run or a value of a custom event may stay open: it is empty there
                    // (nobody, no enemy, 0)
                    if (nodeRunsPart(info.def->kind) || nodeHasEventValues(info.def->kind)) {
                        info.inReg[i] = (uint16_t)p_.registers.size();
                        for (int s = 0; s < pinSlots(pin.type); ++s) newRegister(pin.type == PinType::Player ? -1 : 0);
                        continue;
                    }
                    error(info, packText("\"{}\" is not connected", TrArg{pin.name}));
                    continue;
                }
                if (pinIsNamed(pin.type) && value.text.empty() && filter) {
                    number = -1;
                } else if (pin.type == PinType::Text) {
                    number = textIndex(value.text);
                } else if (pin.type == PinType::Phase || pin.type == PinType::Template || pin.type == PinType::Setting) {
                    const auto& names = pin.type == PinType::Phase     ? ctx_.phases
                                        : pin.type == PinType::Setting ? ctx_.settings
                                                                       : ctx_.templates;
                    const auto it = std::find(names.begin(), names.end(), value.text);
                    if (pin.type == PinType::Template && g_.templates && it == names.end()) {
                        // (a graph of the screen, a camera or a character is compiled without the names of the project:
                        // it brings the templates along, in the same order)
                        const auto& all = g_.templates->templates;
                        const auto  own = std::ranges::find(all, value.text, &TemplateTable::Template::name);
                        if (own != all.end()) {
                            info.inReg[i] = constant((double)(own - all.begin()));
                            continue;
                        }
                    }
                    if (it == names.end()) {
                        error(info, value.text.empty()
                                        ? packText("\"{}\": no {} chosen", TrArg{pin.name}, TrArg{pinTypeName(pin.type)})
                                        : packText("The {} \"{}\" does not exist", TrArg{pinTypeName(pin.type)}, value.text));
                        continue;
                    }
                    number = (double)(it - names.begin());
                } else if (pin.type == PinType::Item) {
                    const auto it = std::find_if(ctx_.items.begin(), ctx_.items.end(),
                                                 [&](const auto& item) { return item.first == value.text; });
                    if (it == ctx_.items.end()) {
                        error(info, packText("The item \"{}\" does not exist", value.text));
                        continue;
                    }
                    number = it->second;
                }
                info.inReg[i] = constant(number);
            }
        }
    }

    static const std::string& eventName(const Info& info) {
        static const std::string none;
        return info.node->values.empty() ? none : info.node->values[0].text;
    }

    // Triggers and "Give back" must know the same values as their event. And an event with values may not trigger
    // itself, not over others either: it has one place for each of them
    // What a script of this program offers under this name
    const ScriptFunction* exported(std::string_view name) const {
        if (!scripts_) return nullptr;
        const auto it = std::ranges::find(*scripts_->functions, name, &ScriptFunction::name);
        return it == scripts_->functions->end() ? nullptr : &*it;
    }
    // Calls it: `script` is empty for one of this program
    void callScript(const Info& info, const std::string& script, const std::string& function, std::vector<uint32_t> in) {
        uint32_t outputs = 0;
        for (const PinDef& pin : info.out) outputs += (uint32_t)pinSlots(pin.type);
        const bool own = scripts_ && std::ranges::find(scripts_->paths, script) != scripts_->paths.end();
        std::vector<uint32_t> ops{(uint32_t)textIndex(own ? std::string() : script), (uint32_t)textIndex(function), outputs};
        ops.insert(ops.end(), in.begin(), in.end());
        emit(LogicOp::CallScript, info.outReg.empty() ? (uint16_t)0 : info.outReg[0], ops);
    }

    void checkEvents() {
        for (size_t i = 0; i < infos_.size(); ++i)
            if (infos_[i].def->kind == NodeKind::CustomEvent) events_[eventName(infos_[i])].push_back((int)i);
        auto same = [](const std::vector<PinDef>& a, const std::vector<PinDef>& b) {
            return std::ranges::equal(a, b, [](const PinDef& x, const PinDef& y) {
                return x.type == y.type && std::string_view(x.key) == y.key;
            });
        };
        bool any = false; // (events without values need none of it)
        for (const Info& info : infos_) {
            if (!nodeHasEventValues(info.def->kind)) continue;
            any = any || !info.node->param.empty();
            const auto found = events_.find(eventName(info));
            if (const ScriptFunction* f = info.def->kind == NodeKind::Trigger && found == events_.end() ? exported(eventName(info)) : nullptr) {
                const EventValues event = parseEventValues(f->values), mine = parseEventValues(info.node->param);
                if (!same(event.in, mine.in) || !same(event.out, mine.out))
                    error(info, packText("\"{}\" has other values in another place", eventName(info)));
                continue;
            }
            if (found == events_.end()) {
                error(info, packText("There is no custom event \"{}\"", eventName(info)));
                continue;
            }
            const EventValues event = parseEventValues(infos_[(size_t)found->second[0]].node->param),
                              mine = parseEventValues(info.node->param);
            if (!same(event.in, mine.in) || !same(event.out, mine.out))
                error(info, packText("\"{}\" has other values in another place", eventName(info)));
        }
        if (!any || !errors_.empty()) return;
        for (const auto& [name, nodes] : events_) { // what a result is before "Give back"
            std::vector<uint16_t>& registers = results_[name];
            for (const PinDef& pin : parseEventValues(infos_[(size_t)nodes[0]].node->param).out) {
                registers.push_back((uint16_t)p_.registers.size());
                for (int s = 0; s < pinSlots(pin.type); ++s) newRegister();
            }
        }
        // Where the flows lead: along the links and from a trigger or a rune that is run into what it starts
        for (const auto& [name, nodes] : events_) {
            const Info& event = infos_[(size_t)nodes[0]];
            if (event.node->param.empty()) continue;
            // (the second half: the same nodes once the way led into a rune that is run - its exits lead back to where
            // it came from, which is followed there already. In the first half they lead to whoever runs the rune)
            const int         count = (int)infos_.size();
            std::vector<int>  open(nodes);
            std::vector<bool> seen(infos_.size() * 2, false);
            while (!open.empty()) {
                const int   at = open.back();
                const bool  inside = at >= count;
                const Info& info = infos_[(size_t)(at % count)];
                open.pop_back();
                auto visit = [&](int next, bool into = false) {
                    if (next < 0) return;
                    if (inside || into) next += count;
                    if (!seen[(size_t)next]) seen[(size_t)next] = true, open.push_back(next);
                };
                for (int next : info.execOut) visit(next);
                if (info.def->kind == NodeKind::Trigger) {
                    if (eventName(info) == name) {
                        error(info, packText("\"{}\" triggers itself: an event with values cannot", name));
                        break;
                    }
                    if (const auto it = events_.find(eventName(info)); it != events_.end())
                        for (int next : it->second) visit(next);
                } else if (info.def->kind == NodeKind::RunRune) {
                    for (size_t i = 0; i < infos_.size(); ++i)
                        if (infos_[i].def->kind == NodeKind::RunEntry && infos_[i].node->param == info.node->param) visit((int)i, true);
                } else if (info.def->kind == NodeKind::RunExit && !inside && !info.node->values.empty()) {
                    const std::vector<std::string> exits = runeExits(g_, info.node->param);
                    const size_t exit = (size_t)(std::ranges::find(exits, info.node->values[0].text) - exits.begin()) + 1;
                    for (const Info& caller : infos_)
                        if (caller.def->kind == NodeKind::RunRune && caller.node->param == info.node->param && exit < caller.execOut.size())
                            visit(caller.execOut[exit]);
                }
            }
        }
    }

    // Pure computation nodes whose inputs are all fixed are computed right away by the compiler. Finds cycles along the
    // way.
    Fold foldState(int index) {
        Info& info = infos_[(size_t)index];
        if (info.def->kind != NodeKind::Pure) return Fold::Dynamic;
        if (info.fold == Fold::Visiting) {
            error(info, trKey("The math nodes form a cycle"));
            return info.fold = Fold::Dynamic;
        }
        if (info.fold != Fold::Unknown) return info.fold;
        info.fold = Fold::Visiting;
        bool constantInputs = !info.def->native;
        for (int from : info.inFrom)
            if (from >= 0 && foldState(from) != Fold::Constant) constantInputs = false;
        if (constantInputs) {
            double in[kMaxNativeInputs] = {}, out[kLogicOpOutputs] = {};
            const std::vector<uint32_t> ops = operands(info);
            for (size_t i = 0; i < ops.size() && i < (size_t)kMaxNativeInputs; ++i) in[i] = p_.registers[ops[i]];
            evalLogicOp((LogicOp)info.def->code, in, out);
            int slot = 0;
            for (size_t o = 0; o < info.out.size(); ++o)
                for (int s = 0; s < pinSlots(info.out[o].type); ++s) p_.registers[info.outReg[o] + (size_t)s] = out[slot++];
        }
        return infos_[(size_t)index].fold = constantInputs ? Fold::Constant : Fold::Dynamic;
    }

    // Registers of all inputs in order (a place occupies two)
    std::vector<uint32_t> operands(const Info& info) const {
        std::vector<uint32_t> ops;
        for (size_t i = 0; i < info.in.size(); ++i)
            for (int s = 0; s < pinSlots(info.in[i].type); ++s) ops.push_back((uint32_t)info.inReg[i] + (uint32_t)s);
        return ops;
    }

    // --- Code ---
    void emit(LogicOp op, uint16_t dst, const std::vector<uint32_t>& ops) {
        p_.code.push_back((uint32_t)op | (uint32_t)ops.size() << 8 | (uint32_t)dst << 16);
        p_.code.insert(p_.code.end(), ops.begin(), ops.end());
        // Which node this instruction belongs to (for watching a match: LogicProgram::origin)
        p_.origin.resize(p_.code.size(), 0);
        p_.originAlso.resize(p_.code.size(), 0);
        p_.origin[p_.code.size() - 1 - ops.size()] = current_;
    }
    // Instruction whose last operand is the address of a node (filled in at the end); -1 = address 0 (Return)
    void emitTo(LogicOp op, std::vector<uint32_t> ops, int target, uint16_t dst = 0) {
        ops.push_back(0);
        emit(op, dst, ops);
        if (target < 0) return;
        fixups_.push_back({p_.code.size() - 1, target});
        pending_.push_back(target);
    }

    void emitNative(const Info& info, LogicFn fn) {
        std::vector<uint32_t> ops = operands(info);
        int outputs = 0;
        for (const PinDef& pin : info.out) outputs += pinSlots(pin.type);
        if (ops.size() > (size_t)kMaxNativeInputs || outputs > kMaxNativeOutputs) {
            errors_.push_back({info.node->id, trKey("The node has too many pins")});
            return;
        }
        ops.insert(ops.begin(), (uint32_t)fn | (uint32_t)outputs << 16);
        emit(LogicOp::Native, info.outReg.empty() ? (uint16_t)0 : info.outReg[0], ops);
    }

    // A formula: its steps one after the other into registers of its own, the last into the output of the node
    void emitFormula(const Info& info) {
        const Formula f = parseFormula(info.node->param);
        if (!f.error.empty() || info.outReg.empty()) return; // (reported in collectNodes)
        // (the registers between the steps are the node's own: the same each time it is computed again)
        std::vector<uint16_t>& scratch = formulaRegisters_[info.node->id];
        std::vector<uint16_t>  reg(f.terms.size(), 0);
        size_t                 next = 0;
        for (size_t t = 0; t < f.terms.size(); ++t) {
            const Formula::Term& term = f.terms[t];
            if (term.kind == Formula::Term::Kind::Number) {
                reg[t] = constant(term.value);
            } else if (term.kind == Formula::Term::Kind::Input) {
                reg[t] = (size_t)term.input < info.inReg.size() ? info.inReg[(size_t)term.input] : constant(0);
            } else {
                if ((int)t == f.root) {
                    reg[t] = info.outReg[0];
                } else {
                    if (next == scratch.size()) scratch.push_back(newRegister());
                    reg[t] = scratch[next++];
                }
                std::vector<uint32_t> ops;
                for (int i = 0; i < term.count; ++i) ops.push_back(reg[(size_t)term.args[i]]);
                emit(term.op, reg[t], ops);
            }
        }
        if (f.terms[(size_t)f.root].kind != Formula::Term::Kind::Op) // (only a number or a letter)
            emit(LogicOp::Move, info.outReg[0], {reg[(size_t)f.root]});
    }

    // A table of numbers in the registers: its first one. The same table twice stands there once
    uint16_t tableOf(const std::vector<double>& values) {
        auto [it, added] = tables_.try_emplace(values, (uint16_t)p_.registers.size());
        if (added)
            for (const double value : values) newRegister(value);
        return it->second;
    }
    // ... of a property of the templates: a table of its own even if another has the same numbers right now - its
    // values may change while the program runs (LogicVm::setTemplates)
    uint16_t tableOf(const std::vector<double>& values, TableRead read, const std::string& property, size_t templates) {
        const bool texts = read == TableRead::Text; // (an entry for "no template" stands in front of the first and at the end)
        for (const LogicProgram::TableOfTemplates& t : p_.tables)
            if (t.read == (uint8_t)read && t.property == property) return (uint16_t)(t.first - (texts ? 1 : 0));
        const uint16_t first = (uint16_t)p_.registers.size();
        for (const double value : values) newRegister(value);
        p_.tables.push_back({(uint8_t)read, (uint16_t)(first + (texts ? 1 : 0)), (uint16_t)templates, property});
        return first;
    }

    // What the templates of the project say: a table over all of them, read at the place of the one asked for
    void emitTable(const Info& info) {
        static const TemplateTable none;
        const std::vector<TemplateTable::Template>& all = (g_.templates ? *g_.templates : none).templates;
        const TableRead read = (TableRead)info.def->code;
        const uint16_t  out = info.outReg[0];
        const bool      byType = read == TableRead::Nth || read == TableRead::Count;
        const size_t    named = byType ? 0 : 1; // the pin that names a type or a property
        if (read != TableRead::Place && info.inFrom[named] >= 0) {
            if (read == TableRead::Number && side_ == NodeDomain::Match) { // (rules may compute the name: the server looks)
                emitNative(info, LogicFn::TemplateProperty);
                return;
            }
            error(info, packText("\"{}\" is chosen in the node, it cannot be connected", TrArg{info.in[named].name}));
            return;
        }
        const std::string name = read == TableRead::Place || named >= info.node->values.size() ? std::string() : info.node->values[named].text;
        std::vector<double> values;
        if (byType) {
            for (size_t i = 0; i < all.size(); ++i)
                if (all[i].type == name) values.push_back((double)i + 1); // (0 = none, taken off below)
            if (read == TableRead::Count) {
                emit(LogicOp::Move, out, {constant((double)values.size())});
                return;
            }
        } else if (read == TableRead::Place) {
            for (size_t i = 0; i < all.size(); ++i)
                values.push_back(1.0 + (double)std::count_if(all.begin(), all.begin() + (ptrdiff_t)i,
                                                             [&](const auto& t) { return t.type == all[i].type; }));
        } else {
            bool known = all.empty() || (read == TableRead::Text && name.empty());
            for (const TemplateTable::Template& t : all) {
                const TemplateTable::Value* v = t.find(name);
                known |= v != nullptr;
                values.push_back(tableNumber(read, v, [&] { return textIndex(name.empty() ? std::string(shownName(t.name)) : v ? v->text : std::string()); }));
            }
            if (!known && read != TableRead::Number) error( // (a number: 0, as ever)
                    info, packText("No template has a property \"{}\"", name));
        }
        if (values.empty()) values.push_back(0);
        // The number of a template counts from 0, the entries of a list from 1
        uint16_t place = info.inReg[byType ? 1 : 0];
        if (!byType) {
            emit(LogicOp::Add, info.scratch, {place, constant(1)});
            place = info.scratch;
        }
        if (values.size() > 0xFFD) values.resize(0xFFD);
        if (read == TableRead::Text) { // no template: an empty text, and 0 is the number of some other one
            const double empty = textIndex({});
            values.insert(values.begin(), empty);
            values.push_back(empty);
            emit(LogicOp::Clamp, info.scratch, {place, constant(0), constant((double)values.size() - 1)});
            emit(LogicOp::Add, info.scratch, {info.scratch, constant(1)});
        }
        const bool ofProperty = !byType && read != TableRead::Place;
        emit(LogicOp::Entry, out, {ofProperty ? tableOf(values, read, name, std::min(all.size(), (size_t)0xFFD - 1)) : tableOf(values),
                                   (uint32_t)values.size(), place});
        if (read == TableRead::Nth || read == TableRead::Link) emit(LogicOp::Sub, out, {out, constant(1)});
    }

    void emitOperation(const Info& info) {
        if (info.def->kind == NodeKind::Table) {
            emitTable(info);
            return;
        }
        if (info.def->kind == NodeKind::Formula) {
            emitFormula(info);
            return;
        }
        if (info.def->kind == NodeKind::GetEntry) { // (the variable exists: collectNodes reported it otherwise)
            const LogicProgram::Variable* list = p_.variable(info.node->param);
            emit(LogicOp::Entry, info.outReg[0], {list->reg, list->size, info.inReg[0]});
            return;
        }
        if (info.def->native) emitNative(info, (LogicFn)info.def->code);
        else emit((LogicOp)info.def->code, info.outReg.empty() ? (uint16_t)0 : info.outReg[0], operands(info));
    }

    // Compute the computation nodes the inputs of this node depend on beforehand (each once)
    void emitPureInputs(const Info& info, std::set<int>& done) {
        for (int from : info.inFrom) {
            if (from < 0) continue;
            const Info& source = infos_[(size_t)from];
            const bool computed = source.def->kind == NodeKind::Pure || source.def->kind == NodeKind::Table || source.def->kind == NodeKind::Formula ||
                                  source.def->kind == NodeKind::GetEntry;
            if (!computed || source.fold == Fold::Constant || !done.insert(from).second) continue;
            emitPureInputs(source, done);
            const uint32_t user = std::exchange(current_, source.node->id);
            emitOperation(source);
            current_ = user;
        }
    }
    void emitPureInputs(const Info& info) {
        std::set<int> done;
        emitPureInputs(info, done);
    }

    // Continue at the exec output: end, jump to already compiled code or the target right after
    void proceed(int target) {
        if (target < 0) emit(LogicOp::Return, 0, {});
        else if (infos_[(size_t)target].label != kNoLabel) emit(LogicOp::Jump, 0, {infos_[(size_t)target].label});
        else emitExec(target);
    }

    // A value of a pin from one register to another: a place or a vector is several, side by side
    void movePin(uint16_t to, uint16_t from, PinType type) {
        for (int s = 0; s < pinSlots(type); ++s) emit(LogicOp::Move, (uint16_t)(to + s), {(uint32_t)(from + s)});
    }

    void emitExec(int index) {
        Info& info = infos_[(size_t)index];
        if (info.label != kNoLabel) return;
        info.label = (uint32_t)p_.code.size();
        current_ = info.node->id;
        const std::vector<int> next = info.execOut; // copy: infos_ stays, but this way it is independent of info
        switch (info.def->kind) {
        case NodeKind::CustomEvent:
        case NodeKind::RunEntry: proceed(next[0]); break;
        case NodeKind::RunExit: // what the caller connected at this exit (nothing: address 0, which returns at once)
            emit(LogicOp::CallAt, 0, {exitRegister(info.node->param, info.node->values.empty() ? std::string() : info.node->values[0].text)});
            proceed(next[0]);
            break;
        case NodeKind::RunRune: { // inputs into the variables of the rune, its flows, its outputs into the pins
            emitPureInputs(info);
            const std::string& path = info.node->param;
            // (in the graph a rune runs with the pins of a rune are its variables "RUNE:NAME")
            auto pinVariable = [&](const PinDef& pin) { return p_.variable(path + ":" + pin.key); };
            // A list pin names a list of the caller: copied in before the rune runs (an input), back afterwards (an
            // output), as many entries as both have
            auto listOf = [&](size_t i) -> const LogicProgram::Variable* {
                const std::string name = i < info.node->values.size() ? info.node->values[i].text : std::string();
                const LogicProgram::Variable* list = p_.variable(name);
                if (!list || list->size < 2) {
                    error(info, packText("\"{}\": write the name of a list of this rune", TrArg{info.in[i].name}));
                    return nullptr;
                }
                return list;
            };
            for (size_t i = 0; i < info.in.size(); ++i) {
                const LogicProgram::Variable* var = pinVariable(info.in[i]);
                if (!var) continue;
                if (var->size < 2) movePin(var->reg, info.inReg[i], info.in[i].type);
                else if (const LogicProgram::Variable* list = listOf(i);
                         list && g_.variable(var->name)->pin == LogicVariable::Pin::Input)
                    for (int e = 0; e < std::min(var->size, list->size); ++e)
                        emit(LogicOp::Move, (uint16_t)(var->reg + e), {(uint32_t)(list->reg + e)});
            }
            // The lists it gives back: into the caller's lists named at the pins (at its end and at every exit)
            auto outputList = [&](size_t i) -> std::pair<const LogicProgram::Variable*, const LogicProgram::Variable*> {
                const LogicProgram::Variable* var = pinVariable(info.in[i]);
                if (!var || var->size < 2 || g_.variable(var->name)->pin != LogicVariable::Pin::Output) return {};
                const LogicProgram::Variable* list = i < info.node->values.size() ? p_.variable(info.node->values[i].text) : nullptr;
                return list && list->size > 1 ? std::pair{var, list} : std::pair<const LogicProgram::Variable*, const LogicProgram::Variable*>{};
            };
            bool givesLists = false;
            for (size_t i = 0; i < info.in.size(); ++i) givesLists = givesLists || outputList(i).first;
            auto copyBack = [&]() {
                for (size_t i = 0; i < info.out.size(); ++i)
                    if (const LogicProgram::Variable* var = pinVariable(info.out[i])) movePin(info.outReg[i], var->reg, info.out[i].type);
                for (size_t i = 0; i < info.in.size(); ++i)
                    if (const auto [var, list] = outputList(i); var)
                        for (int e = 0; e < std::min(var->size, list->size); ++e)
                            emit(LogicOp::Move, (uint16_t)(list->reg + e), {(uint32_t)(var->reg + e)});
            };
            // Its exits lead to what is connected here while it runs. What they led to before is kept and put back:
            // the flow at an exit may run the same rune again (a button whose click draws another button)
            const std::vector<std::string> exits = runeExits(g_, path);
            std::vector<uint16_t> kept;
            for (size_t e = 0; e < exits.size(); ++e) {
                const uint16_t reg = exitRegister(path, exits[e]);
                kept.push_back(newRegister());
                emit(LogicOp::Move, kept.back(), {reg});
                const int target = e + 1 < next.size() ? next[e + 1] : -1;
                if (target < 0) emit(LogicOp::Move, reg, {constant(0)});
                else if (info.out.empty() && !givesLists) emitTo(LogicOp::Address, {}, target, reg);
                else { // the exit gives its flow the outputs and lists as they are then (the row that was clicked): a
                       // few instructions out of the way copy them into the pins, then jump on to what is connected
                    emit(LogicOp::Jump, 0, {0});
                    const size_t over = p_.code.size() - 1; // (operand of that jump: filled in below)
                    const uint32_t copy = (uint32_t)p_.code.size();
                    copyBack();
                    emitTo(LogicOp::Jump, {}, target);
                    p_.code[over] = (uint32_t)p_.code.size();
                    emit(LogicOp::Address, reg, {copy});
                }
            }
            for (size_t i = 0; i < infos_.size(); ++i) {
                const Info& other = infos_[i];
                if (other.def->kind != NodeKind::RunEntry || other.node->param != path) continue;
                emitTo(LogicOp::Call, {}, (int)i);
                p_.originAlso[p_.code.size() - 2] = other.node->id; // (the call: header and its target)
            }
            for (size_t e = 0; e < exits.size(); ++e) emit(LogicOp::Move, exitRegister(path, exits[e]), {kept[e]});
            copyBack();
            proceed(next[0]);
            break;
        }
        case NodeKind::CallScript: {
            emitPureInputs(info);
            const std::string& path = info.node->param; // "SCRIPT#FUNCTION"
            const size_t mark = std::min(path.rfind(kScriptFunctionMark), path.size());
            callScript(info, path.substr(0, mark), path.substr(std::min(mark + 1, path.size())), operands(info));
            proceed(next[0]);
            break;
        }
        case NodeKind::Action:
            emitPureInputs(info);
            emitOperation(info);
            proceed(next[0]);
            break;
        case NodeKind::SetVariable:
        case NodeKind::ChangeVariable: {
            emitPureInputs(info);
            const LogicProgram::Variable* var = p_.variable(info.node->param);
            if (info.def->kind == NodeKind::SetVariable) // (a list: every entry; a place or a vector: every part)
                for (int e = 0; e < var->registers(); ++e)
                    emit(LogicOp::Move, (uint16_t)(var->reg + e), {(uint32_t)(info.inReg[0] + (var->size > 1 ? 0 : e))});
            else emit(LogicOp::Add, var->reg, {var->reg, info.inReg[0]});
            proceed(next[0]);
            break;
        }
        case NodeKind::SetEntry: {
            emitPureInputs(info);
            const LogicProgram::Variable* list = p_.variable(info.node->param);
            emit(LogicOp::SetEntry, 0, {list->reg, list->size, info.inReg[0], info.inReg[1]});
            proceed(next[0]);
            break;
        }
        case NodeKind::Branch:
            emitPureInputs(info);
            emitTo(LogicOp::JumpIfNot, {info.inReg[0]}, next[1]);
            proceed(next[0]);
            break;
        case NodeKind::Sequence: {
            // (the last flow is continued with, not called: a long row of sequences does not nest)
            int last = (int)next.size() - 1;
            while (last >= 0 && next[(size_t)last] < 0) --last;
            for (int i = 0; i < last; ++i)
                if (next[(size_t)i] >= 0) emitTo(LogicOp::Call, {}, next[(size_t)i]);
            proceed(last >= 0 ? next[(size_t)last] : -1);
            break;
        }
        case NodeKind::ForEachPlayer: {
            const uint16_t player = info.outReg[0];
            emit(LogicOp::Move, player, {constant(-1)});
            const uint32_t loop = (uint32_t)p_.code.size();
            emit(LogicOp::Native, player, {(uint32_t)LogicFn::NextPlayer | 1u << 16, player});
            emit(LogicOp::JumpIfNegative, 0, {player, 0});
            const size_t done = p_.code.size() - 1;
            if (next[0] >= 0) emitTo(LogicOp::Call, {}, next[0]);
            emit(LogicOp::Jump, 0, {loop});
            p_.code[done] = (uint32_t)p_.code.size();
            proceed(next[1]);
            break;
        }
        case NodeKind::Repeat: {
            emitPureInputs(info); // the count is fixed before the loop
            const uint16_t number = info.outReg[0];
            emit(LogicOp::Move, number, {constant(0)});
            const uint32_t loop = (uint32_t)p_.code.size();
            emit(LogicOp::Add, number, {number, constant(1)});
            emit(LogicOp::LessEqual, info.scratch, {number, info.inReg[0]});
            emit(LogicOp::JumpIfNot, 0, {info.scratch, 0});
            const size_t done = p_.code.size() - 1;
            if (next[0] >= 0) emitTo(LogicOp::Call, {}, next[0]);
            emit(LogicOp::Jump, 0, {loop});
            p_.code[done] = (uint32_t)p_.code.size();
            proceed(next[1]);
            break;
        }
        case NodeKind::Layout: { // open it, then its flow once per cell (logic/ScreenLayout.h)
            emitPureInputs(info);
            emitNative(info, (LogicFn)info.def->code);
            const bool numbered = !info.out.empty() && std::string_view(info.out[0].key) == "number";
            const uint16_t cell = numbered ? info.outReg[0] : info.scratch;
            const uint32_t loop = (uint32_t)p_.code.size();
            emit(LogicOp::Native, cell, {(uint32_t)LogicFn::ScreenLayoutNext | 1u << 16});
            emit(LogicOp::JumpIfNot, 0, {cell, 0});
            const size_t done = p_.code.size() - 1;
            if (next[0] >= 0) emitTo(LogicOp::Call, {}, next[0]);
            emit(LogicOp::Jump, 0, {loop});
            p_.code[done] = (uint32_t)p_.code.size();
            proceed(next[1]);
            break;
        }
        case NodeKind::Trigger: { // the values into the outputs of the event, its flows, what it gives back
            emitPureInputs(info);
            if (!events_.contains(eventName(info))) { // (checkEvents: a script has it. The first pin is the name)
                std::vector<uint32_t> in;
                for (size_t v = 1; v < info.in.size(); ++v)
                    for (int slot = 0; slot < pinSlots(info.in[v].type); ++slot) in.push_back(info.inReg[v] + (uint32_t)slot);
                callScript(info, scripts_->paths[0], eventName(info), std::move(in));
                proceed(next[0]);
                break;
            }
            const std::vector<int>& started = events_[eventName(info)]; // (there is one: checkEvents)
            for (int event : started)
                for (size_t v = 1; v < info.in.size(); ++v)
                    movePin(infos_[(size_t)event].outReg[v - 1], info.inReg[v], info.in[v].type);
            for (size_t v = 0; v < info.out.size(); ++v)
                for (int slot = 0; slot < pinSlots(info.out[v].type); ++slot)
                    emit(LogicOp::Move, (uint16_t)(results_[eventName(info)][v] + slot),
                         {constant(info.out[v].type == PinType::Player ? -1 : 0)});
            for (int event : started) {
                emitTo(LogicOp::Call, {}, event);
                p_.originAlso[p_.code.size() - 2] = infos_[(size_t)event].node->id; // (the call: header and its target)
            }
            for (size_t v = 0; v < info.out.size(); ++v) movePin(info.outReg[v], results_[eventName(info)][v], info.out[v].type);
            proceed(next[0]);
            break;
        }
        case NodeKind::GiveBack:
            emitPureInputs(info);
            for (size_t v = 1; v < info.in.size(); ++v) movePin(results_[eventName(info)][v - 1], info.inReg[v], info.in[v].type);
            proceed(next[0]);
            break;
        default: emit(LogicOp::Return, 0, {}); break; // events and computation nodes have no exec input
        }
    }

    void emitAll() {
        emit(LogicOp::Return, 0, {}); // address 0: end (target of open branches)
        for (size_t i = 0; i < infos_.size(); ++i) {
            const Info info = infos_[i]; // copy of the small details; emitExec only changes label of other nodes
            if (info.def->kind == NodeKind::CustomEvent && (info.node->values.empty() || info.node->values[0].text.empty()))
                error(info, trKey("The custom event has no name"));
            if (info.def->kind == NodeKind::RunExit && (info.node->values.empty() || info.node->values[0].text.empty()))
                error(info, trKey("The exit has no name"));
            if (info.def->kind != NodeKind::Event) continue;
            LogicProgram::Entry entry{.event = (uint8_t)info.def->code, .pc = (uint32_t)p_.code.size(), .node = info.node->id};
            current_ = 0; // (the filters belong to no node: the event counts as run once they are passed, bodyPc)
            for (const PinDef& pin : info.out) entry.argCount = (uint8_t)(entry.argCount + pinSlots(pin.type));
            entry.argBase = info.outReg.empty() ? (uint16_t)0 : info.outReg[0];
            // Filter: only continue if the detail of the event equals the fixed value (-1 = any)
            for (size_t f = 0; f < info.in.size(); ++f) {
                if (p_.registers[info.inReg[f]] < 0) continue;
                for (size_t o = 0; o < info.out.size(); ++o) {
                    if (std::string_view(info.out[o].key) != info.in[f].key) continue;
                    emit(LogicOp::Equal, info.scratch, {info.outReg[o], info.inReg[f]});
                    emit(LogicOp::JumpIfNot, 0, {info.scratch, 0});
                }
            }
            entry.bodyPc = (uint32_t)p_.code.size();
            proceed(info.execOut[0]);
            p_.entries.push_back(entry);
        }
        std::vector<int> parts; // (runes and custom events a script starts: no node needs to lead to them)
        for (size_t i = 0; scripts_ && i < infos_.size(); ++i)
            if (infos_[i].def->kind == NodeKind::CustomEvent) pending_.push_back((int)i);
            else if (infos_[i].def->kind == NodeKind::RunEntry) parts.push_back((int)i), pending_.push_back((int)i);
        while (!pending_.empty()) { // targets of branches and calls that are not compiled yet
            const int target = pending_.back();
            pending_.pop_back();
            emitExec(target);
        }
        for (const auto& [at, target] : fixups_) p_.code[at] = infos_[(size_t)target].label;
        for (const int part : parts) p_.parts.push_back({infos_[(size_t)part].node->param, infos_[(size_t)part].label});
        if (scripts_)
            for (const auto& [name, nodes] : events_) {
                LogicProgram::Event event{.name = name, .values = infos_[(size_t)nodes[0]].node->param, .out = results_[name]};
                for (const int node : nodes) event.flows.push_back({infos_[(size_t)node].label, infos_[(size_t)node].outReg});
                p_.events.push_back(std::move(event));
            }
        std::stable_sort(p_.entries.begin(), p_.entries.end(),
                         [](const LogicProgram::Entry& a, const LogicProgram::Entry& b) { return a.event < b.event; });
    }

    const LogicGraph&       g_;
    const LogicContext&     ctx_;
    std::map<std::vector<double>, uint16_t> tables_; // (tableOf)
    std::vector<LogicError>& errors_;
    NodeDomain              side_;
    const LogicScripts*     scripts_; // see compileLogic
    LogicProgram            p_;
    std::vector<Info>       infos_;
    std::map<uint32_t, int> byId_;
    std::map<double, uint16_t> constants_;
    std::map<uint32_t, std::vector<uint16_t>> formulaRegisters_; // registers between the steps of a formula, by node
    std::map<std::pair<std::string, std::string>, uint16_t> exits_;
    std::map<std::string, std::vector<int>>      events_;  // the nodes "Custom event" by name (index into infos_)
    std::map<std::string, std::vector<uint16_t>> results_; // what they give back: first register per value
    std::vector<std::pair<size_t, int>> fixups_;
    std::vector<int>        pending_;
    uint32_t                current_ = 0; // node whose instructions are being emitted (LogicProgram::origin)
};
} // namespace

LogicProgram compileLogic(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors,
                          std::vector<std::string> texts, NodeDomain side, const LogicScripts* scripts) {
    errors.clear();
    return Compiler(graph, context, errors, std::move(texts), side, scripts).run();
}

const char* logicEventName(uint8_t event) {
    for (const NodeDef& def : nodeCatalog())
        if (def.kind == NodeKind::Event && def.code == event) return def.name;
    return "?";
}

// ---------------------------------------------------------------------------------------------------------------------
// Execution
// ---------------------------------------------------------------------------------------------------------------------
void LogicVm::load(LogicProgram program) {
    program_ = std::move(program);
    registers_ = program_.registers;
    endVariable_ = 0; // variables occupy the first registers (a list several)
    for (const LogicProgram::Variable& v : program_.variables) endVariable_ = (uint16_t)(v.reg + v.registers());
    variablesChanged_ = true;
    startScript();
}

void LogicVm::resetVariables() {
    registers_ = program_.registers;
    variablesChanged_ = true;
    startScript(); // (a new match: what the script kept in locals is gone too)
}

void addTemplateTexts(const TemplateTable& templates, std::vector<std::string>& texts) {
    std::unordered_set<std::string_view> known(texts.begin(), texts.end());
    std::vector<std::string>             fresh; // (views into texts: it grows afterwards)
    for (const TemplateTable::Template& t : templates.templates)
        for (const TemplateTable::Value& v : t.values)
            if (!v.text.empty() && known.insert(v.text).second) fresh.push_back(v.text);
    texts.insert(texts.end(), fresh.begin(), fresh.end());
}

void LogicVm::setTemplates(std::shared_ptr<const TemplateTable> templates, const std::vector<std::string>& texts) {
    if (texts.size() > program_.texts.size()) program_.texts = texts;
    const std::vector<TemplateTable::Template>& all = templates->templates;
    for (const LogicProgram::TableOfTemplates& table : program_.tables)
        for (size_t i = 0; i < table.count && i < all.size() && !(table.read == (uint8_t)TableRead::Text && table.property.empty()); ++i) {
            const TemplateTable::Value* v = all[i].find(table.property);
            const double value = tableNumber((TableRead)table.read, v, [&] {
                return (double)(std::ranges::find(program_.texts, v ? v->text : std::string()) - program_.texts.begin());
            });
            // (the start values too: a match that begins anew has them)
            registers_[table.first + i] = program_.registers[table.first + i] = value;
        }
    if (script_.state) script_.state->setTemplates(templates, texts);
    program_.templates = std::move(templates);
}

// The script begins anew: its locals have their first values, its rules are registered
void LogicVm::startScript() {
    script_ = {};
    if (program_.script) script_.state = std::make_unique<ScriptState>(program_, registers_);
}

uint32_t LogicVm::callPlace() const {
    return script_.state && script_.state->inFunction() ? script_.state->callPlace() : callPlace_;
}

bool LogicVm::callFunction(std::string_view name, std::span<const double> in, std::span<double> out, LogicHost& host,
                           LogicSteps& steps, std::string& problem) {
    if (program_.script && !script_.state) startScript(); // (a copy of a program that ran)
    if (!script_.state) return problem = packText("There is no function \"{}\" of a script", std::string(name)), false;
    return script_.state->call(name, in, out, *this, host, steps, problem);
}

void LogicVm::run(LogicEvent event, std::span<const double> args, LogicHost& host) {
    const auto first = std::lower_bound(program_.entries.begin(), program_.entries.end(), (uint8_t)event,
                                        [](const LogicProgram::Entry& e, uint8_t ev) { return e.event < ev; });
    if (watched_) ran_.clear();
    if (first == program_.entries.end() || first->event != (uint8_t)event) return; // no rule for it: costs nothing
    const auto start = std::chrono::steady_clock::now();
    if (program_.script && !script_.state) startScript(); // (a copy of a program that ran)
    for (auto entry = first; entry != program_.entries.end() && entry->event == (uint8_t)event; ++entry) {
        if (entry->script != 0 && !script_.state->wants(entry->script - 1, args)) continue; // (its filters)
        for (size_t i = 0; i < entry->argCount; ++i) registers_[entry->argBase + i] = i < args.size() ? args[i] : -1;
        if (watched_) chain_.assign(1, entry->script != 0 ? 0 : entry->node); // (a line is no node)
        host.logicFlowBegins();
        LogicSteps steps{.event = entry->event};
        if (watched_ && entry->script != 0) noteRan(entry->node);
        const bool ended = entry->script != 0 ? script_.state->run(entry->script - 1, args, *this, host, steps, abortText_)
                                              : execute(*entry, host, steps);
        stats_.instructions += (uint64_t)(kLogicBudget - std::max(steps.left, 0));
        if (!ended) {
            if (stats_.aborted++ < 5) logInfo("Logic: {}", plainText(abortText_));
            if (!steps.told && LogicWatch::active()) LogicWatch::problem({.text = abortText_, .event = logicEventName(entry->event)});
        }
    }
    ++stats_.events;
    stats_.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

// Names the event and the custom events it was in, the innermost last - what one can look for in the editor
void LogicVm::noteAbort(const LogicProgram::Entry& entry, bool tooDeep, std::span<const uint32_t> returns) {
    constexpr size_t kMostNames = 6;
    std::vector<std::string_view> names;
    for (const uint32_t pc : returns) { // (a call is two words: its header, which names the event, and its target)
        const uint32_t node = pc >= 2 ? program_.originAlso[pc - 2] : 0;
        const auto     it = std::ranges::lower_bound(program_.eventNames, node, {}, &std::pair<uint32_t, std::string>::first);
        if (it != program_.eventNames.end() && it->first == node && node != 0) names.push_back(it->second);
    }
    std::string path;
    for (size_t i = names.size() > kMostNames ? names.size() - kMostNames : 0; i < names.size(); ++i)
        path += std::format("{}\"{}\"", path.empty() ? "" : " > ", names[i]);
    if (names.size() > kMostNames) path = "... > " + path;
    if (path.empty()) path = "-";
    const char* event = logicEventName(entry.event);
    abortText_ = tooDeep ? packText("\"{}\" was aborted: more than {} flows wait for each other (an event that triggers "
                                    "itself?). Custom events: {}", TrArg{event}, kLogicDepth, path)
                         : packText("\"{}\" was aborted after {} steps (an endless loop?). Custom events: {}",
                                    TrArg{event}, kLogicBudget, path);
}

bool LogicVm::execute(const LogicProgram::Entry& entry, LogicHost& host, LogicSteps& steps) {
    uint32_t        pc = entry.pc;
    const uint32_t* code = program_.code.data();
    double*         r = registers_.data();
    uint32_t        stack[kLogicDepth];
    int             sp = 0, budget = steps.left;
    for (;;) {
        if (--budget < 0) {
            steps.left = -1;
            noteAbort(entry, false, {stack, (size_t)sp});
            return false;
        }
        if (watched_) { // (play in the editor: which nodes ran)
            if (pc == entry.bodyPc) noteRan(entry.node);
            noteRan(program_.origin[pc]);
            noteRan(program_.originAlso[pc]);
            if (chain_.empty()) chain_.push_back(0);
            if (program_.origin[pc] != 0) chain_.back() = program_.origin[pc];
        }
        const uint32_t  head = code[pc];
        const LogicOp   op = (LogicOp)(head & 0xFF);
        const uint32_t  count = (head >> 8) & 0xFF, dst = head >> 16;
        const uint32_t* a = code + pc + 1;
        pc += 1 + count;
        switch (op) {
        case LogicOp::Return:
            if (sp == 0) {
                steps.left = budget;
                return true;
            }
            pc = stack[--sp];
            if (watched_ && chain_.size() > 1) chain_.pop_back();
            break;
        case LogicOp::Jump: pc = a[0]; break;
        case LogicOp::JumpIfNot:
            if (r[a[0]] == 0) pc = a[1];
            break;
        case LogicOp::JumpIfNegative:
            if (r[a[0]] < 0) pc = a[1];
            break;
        case LogicOp::Call:
        case LogicOp::CallAt: // (the target stands in a register: an exit of a rune)
            if (sp == kLogicDepth) {
                steps.left = budget;
                noteAbort(entry, true, {stack, (size_t)sp});
                return false;
            }
            stack[sp++] = pc;
            pc = op == LogicOp::Call ? a[0] : (uint32_t)r[a[0]];
            if (pc >= program_.code.size()) pc = 0; // (never the case: only Address writes such a register)
            if (watched_) chain_.push_back(0);
            break;
        case LogicOp::Address: r[dst] = a[0]; break;
        case LogicOp::Entry: { // first, count, index (from 1)
            const double index = r[a[2]];
            r[dst] = index >= 1 && index < a[1] + 1.0 ? r[a[0] + (uint32_t)index - 1] : 0.0;
            break;
        }
        case LogicOp::SetEntry: { // first, count, index (from 1), value
            const double index = r[a[2]];
            if (index >= 1 && index < a[1] + 1.0) {
                r[a[0] + (uint32_t)index - 1] = r[a[3]];
                variablesChanged_ = true;
            }
            break;
        }
        case LogicOp::Native: {
            double in[kMaxNativeInputs], out[kMaxNativeOutputs] = {};
            callPlace_ = pc;
            for (uint32_t i = 1; i < count; ++i) in[i - 1] = r[a[i]];
            host.logicCall((LogicFn)(a[0] & 0xFFFF), in, out, program_.texts);
            for (uint32_t i = 0; i < a[0] >> 16; ++i) r[dst + i] = out[i];
            break;
        }
        case LogicOp::CallScript: { // text of the script, text of its function, output values, inputs
            double in[kMaxCallValues], out[kMaxCallValues] = {};
            for (uint32_t i = 3; i < count; ++i) in[i - 3] = r[a[i]];
            const std::string &path = program_.texts[a[0]], &name = program_.texts[a[1]];
            steps.left = budget;
            LogicVm* script = path.empty() ? this : host.beginScript(path); // (empty: a script of this program)
            const bool done = script && script->callFunction(name, {in, count - 3}, {out, a[2]}, host, steps, abortText_);
            if (script && script != this) host.endScript();
            else if (!script) abortText_ = packText("The script \"{}\" does not run in this match", path);
            budget = steps.left;
            if (!done) return false;
            for (uint32_t i = 0; i < a[2]; ++i) r[dst + i] = out[i];
            break;
        }
        default: { // computation step
            double in[kLogicOpInputs] = {}, out[kLogicOpOutputs] = {};
            for (uint32_t i = 0; i < count && i < (uint32_t)kLogicOpInputs; ++i) in[i] = r[a[i]];
            evalLogicOp(op, in, out);
            r[dst] = out[0];
            for (int i = 1, n = logicOpOutputs(op); i < n; ++i) r[dst + i] = out[i]; // place, vector
            if (dst < endVariable_) variablesChanged_ = true;
            break;
        }
        }
    }
}
