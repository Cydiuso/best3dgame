#include "logic/LogicProgram.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <map>
#include <set>
#include <utility>

#include "core/Log.h"

const LogicProgram::Variable* LogicProgram::variable(std::string_view name) const {
    for (const Variable& v : variables)
        if (v.name == name) return &v;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------------
// Übersetzer
// ---------------------------------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t kNoLabel = 0xFFFFFFFFu;
constexpr int      kMaxNativeInputs = 16, kMaxNativeOutputs = 4;

class Compiler {
public:
    Compiler(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors)
        : g_(graph), ctx_(context), errors_(errors) {}

    LogicProgram run() {
        allocateVariables();
        collectNodes();
        resolveLinks();
        resolveConstants();
        if (!errors_.empty()) return {};
        for (size_t i = 0; i < infos_.size(); ++i) foldState((int)i);
        if (!errors_.empty()) return {};
        emitAll();
        if (!errors_.empty() || p_.registers.size() > 0xFFFF) {
            if (errors_.empty()) errors_.push_back({0, "Der Graph ist zu groß (mehr als 65535 Werte)"});
            return {};
        }
        p_.nodeCount = (int)infos_.size();
        return std::move(p_);
    }

private:
    enum class Fold { Unknown, Visiting, Constant, Dynamic };
    struct Info {
        const LogicNode*      node = nullptr;
        const NodeDef*        def = nullptr;
        std::vector<PinDef>   in, out;
        std::vector<uint16_t> inReg, outReg; // erstes Register je Anschluss
        std::vector<int>      inFrom;        // Quelle je Eingang (Index in infos_), -1 = fester Wert
        std::vector<int>      execOut;       // Ziel je Ablauf-Ausgang, -1 = offen
        uint32_t              label = kNoLabel;
        uint16_t              scratch = 0;   // Hilfsregister (Schleifen, Filter)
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

    // Variablen belegen die ersten Register (LogicVm erkennt daran, dass eine Variable gesetzt wurde)
    void allocateVariables() {
        for (const LogicVariable& v : g_.variables) {
            if (v.name.empty()) errors_.push_back({0, "Eine Variable hat keinen Namen"});
            if (p_.variable(v.name)) errors_.push_back({0, std::format("Die Variable \"{}\" gibt es doppelt", v.name)});
            p_.variables.push_back({v.name, v.type, newRegister(v.value), v.saved, v.show});
        }
    }

    void collectNodes() {
        infos_.reserve(g_.nodes.size());
        for (const LogicNode& node : g_.nodes) {
            Info info;
            info.node = &node;
            info.def = findNodeDef(node.type);
            if (!info.def) {
                errors_.push_back({node.id, std::format("Unbekannte Knotenart \"{}\"", node.type)});
                continue;
            }
            info.in = g_.inputs(node);
            info.out = g_.outputs(node);
            info.inFrom.assign(info.in.size(), -1);
            info.inReg.assign(info.in.size(), 0);
            info.execOut.assign(nodeExecOutputs(info.def->kind).size(), -1);
            const NodeKind kind = info.def->kind;
            const bool usesVariable = kind == NodeKind::GetVariable || kind == NodeKind::SetVariable ||
                                      kind == NodeKind::ChangeVariable;
            const LogicProgram::Variable* var = usesVariable ? p_.variable(node.param) : nullptr;
            if (usesVariable && !var) {
                error(info, node.param.empty() ? "Keine Variable gewählt" : std::format("Die Variable \"{}\" gibt es nicht", node.param));
            } else if (kind == NodeKind::ChangeVariable && var->type != PinType::Number) {
                error(info, std::format("\"{}\" ist keine Zahl", node.param));
            }
            if (kind == NodeKind::GetVariable) { // liest das Register der Variablen direkt, ganz ohne Code
                info.outReg.push_back(var ? var->reg : 0);
            } else {
                for (const PinDef& pin : info.out) { // Ausgänge liegen nebeneinander (Ergebnis einer Funktion)
                    info.outReg.push_back((uint16_t)p_.registers.size());
                    for (int s = 0; s < pinSlots(pin.type); ++s) newRegister();
                }
            }
            info.scratch = newRegister();
            byId_[node.id] = (int)infos_.size();
            infos_.push_back(std::move(info));
        }
    }

    void resolveLinks() {
        for (const LogicLink& l : g_.links) {
            const auto from = byId_.find(l.from), to = byId_.find(l.to);
            if (from == byId_.end() || to == byId_.end()) continue; // hängt an einem unbekannten Knoten (schon gemeldet)
            Info &a = infos_[(size_t)from->second], &b = infos_[(size_t)to->second];
            if (l.exec) {
                if (l.fromPin < a.execOut.size() && nodeHasExecIn(b.def->kind)) a.execOut[l.fromPin] = to->second;
                continue;
            }
            if (l.fromPin >= a.out.size() || l.toPin >= b.in.size()) continue;
            if (a.out[l.fromPin].type != b.in[l.toPin].type) { // z. B. Art einer Variablen nachträglich geändert
                error(b, std::format("\"{}\": {} passt nicht an {}", b.in[l.toPin].name, pinTypeName(a.out[l.fromPin].type),
                                     pinTypeName(b.in[l.toPin].type)));
                continue;
            }
            b.inFrom[l.toPin] = from->second;
            b.inReg[l.toPin] = a.outReg[l.fromPin];
        }
    }

    // Feste Werte unverbundener Eingänge: Namen (Phase, Vorlage, Gegenstand, Text) werden hier zu Zahlen
    void resolveConstants() {
        for (Info& info : infos_) {
            const bool filter = info.def->kind == NodeKind::Event; // leer = jede(r)
            for (size_t i = 0; i < info.in.size(); ++i) {
                if (info.inFrom[i] >= 0) continue;
                const PinDef& pin = info.in[i];
                const PinValue value = i < info.node->values.size() ? info.node->values[i] : PinValue{pin.value, pin.text};
                double number = value.number;
                if (pinNeedsLink(pin.type)) {
                    error(info, std::format("\"{}\" ist nicht verbunden", pin.name));
                    continue;
                }
                if (pinIsNamed(pin.type) && value.text.empty() && filter) {
                    number = -1;
                } else if (pin.type == PinType::Text) {
                    number = textIndex(value.text);
                } else if (pin.type == PinType::Phase || pin.type == PinType::Template) {
                    const auto& names = pin.type == PinType::Phase ? ctx_.phases : ctx_.templates;
                    const auto it = std::find(names.begin(), names.end(), value.text);
                    if (it == names.end()) {
                        error(info, value.text.empty()
                                        ? std::format("\"{}\": keine {} gewählt", pin.name, pinTypeName(pin.type))
                                        : std::format("Die {} \"{}\" gibt es nicht", pinTypeName(pin.type), value.text));
                        continue;
                    }
                    number = (double)(it - names.begin());
                } else if (pin.type == PinType::Item) {
                    const auto it = std::find_if(ctx_.items.begin(), ctx_.items.end(),
                                                 [&](const auto& item) { return item.first == value.text; });
                    if (it == ctx_.items.end()) {
                        error(info, std::format("Den Gegenstand \"{}\" gibt es nicht", value.text));
                        continue;
                    }
                    number = it->second;
                }
                info.inReg[i] = constant(number);
            }
        }
    }

    // Reine Rechenknoten, deren Eingänge alle feststehen, rechnet der Übersetzer gleich aus. Findet nebenbei Kreise.
    Fold foldState(int index) {
        Info& info = infos_[(size_t)index];
        if (info.def->kind != NodeKind::Pure) return Fold::Dynamic;
        if (info.fold == Fold::Visiting) {
            error(info, "Die Rechenknoten bilden einen Kreis");
            return info.fold = Fold::Dynamic;
        }
        if (info.fold != Fold::Unknown) return info.fold;
        info.fold = Fold::Visiting;
        bool constantInputs = !info.def->native;
        for (int from : info.inFrom)
            if (from >= 0 && foldState(from) != Fold::Constant) constantInputs = false;
        if (constantInputs) {
            double in[kMaxNativeInputs] = {}, out[2] = {};
            const std::vector<uint32_t> ops = operands(info);
            for (size_t i = 0; i < ops.size() && i < (size_t)kMaxNativeInputs; ++i) in[i] = p_.registers[ops[i]];
            evalLogicOp((LogicOp)info.def->code, in, out);
            int slot = 0;
            for (size_t o = 0; o < info.out.size(); ++o)
                for (int s = 0; s < pinSlots(info.out[o].type); ++s) p_.registers[info.outReg[o] + (size_t)s] = out[slot++];
        }
        return infos_[(size_t)index].fold = constantInputs ? Fold::Constant : Fold::Dynamic;
    }

    // Register aller Eingänge in Reihenfolge (ein Ort belegt zwei)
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
    }
    // Anweisung, deren letzter Operand die Adresse eines Knotens ist (wird am Ende eingetragen); -1 = Adresse 0 (Return)
    void emitTo(LogicOp op, std::vector<uint32_t> ops, int target) {
        ops.push_back(0);
        emit(op, 0, ops);
        if (target < 0) return;
        fixups_.push_back({p_.code.size() - 1, target});
        pending_.push_back(target);
    }

    void emitNative(const Info& info, LogicFn fn) {
        std::vector<uint32_t> ops = operands(info);
        int outputs = 0;
        for (const PinDef& pin : info.out) outputs += pinSlots(pin.type);
        if (ops.size() > (size_t)kMaxNativeInputs || outputs > kMaxNativeOutputs) {
            errors_.push_back({info.node->id, "Der Knoten hat zu viele Anschlüsse"});
            return;
        }
        ops.insert(ops.begin(), (uint32_t)fn | (uint32_t)outputs << 16);
        emit(LogicOp::Native, info.outReg.empty() ? (uint16_t)0 : info.outReg[0], ops);
    }

    void emitOperation(const Info& info) {
        if (info.def->native) emitNative(info, (LogicFn)info.def->code);
        else emit((LogicOp)info.def->code, info.outReg.empty() ? (uint16_t)0 : info.outReg[0], operands(info));
    }

    // Rechenknoten, von denen die Eingänge dieses Knotens abhängen, vorher ausrechnen (jeden einmal)
    void emitPureInputs(const Info& info, std::set<int>& done) {
        for (int from : info.inFrom) {
            if (from < 0) continue;
            const Info& source = infos_[(size_t)from];
            if (source.def->kind != NodeKind::Pure || source.fold == Fold::Constant || !done.insert(from).second) continue;
            emitPureInputs(source, done);
            emitOperation(source);
        }
    }
    void emitPureInputs(const Info& info) {
        std::set<int> done;
        emitPureInputs(info, done);
    }

    // Am Ablauf-Ausgang weiter: Ende, Sprung zu schon übersetztem Code oder das Ziel gleich anschließend
    void proceed(int target) {
        if (target < 0) emit(LogicOp::Return, 0, {});
        else if (infos_[(size_t)target].label != kNoLabel) emit(LogicOp::Jump, 0, {infos_[(size_t)target].label});
        else emitExec(target);
    }

    void emitExec(int index) {
        Info& info = infos_[(size_t)index];
        if (info.label != kNoLabel) return;
        info.label = (uint32_t)p_.code.size();
        const std::vector<int> next = info.execOut; // Kopie: infos_ bleibt, aber so ist es unabhängig von info
        switch (info.def->kind) {
        case NodeKind::CustomEvent: proceed(next[0]); break;
        case NodeKind::Action:
            emitPureInputs(info);
            emitOperation(info);
            proceed(next[0]);
            break;
        case NodeKind::SetVariable:
        case NodeKind::ChangeVariable: {
            emitPureInputs(info);
            const LogicProgram::Variable* var = p_.variable(info.node->param);
            if (info.def->kind == NodeKind::SetVariable) emit(LogicOp::Move, var->reg, {info.inReg[0]});
            else emit(LogicOp::Add, var->reg, {var->reg, info.inReg[0]});
            proceed(next[0]);
            break;
        }
        case NodeKind::Branch:
            emitPureInputs(info);
            emitTo(LogicOp::JumpIfNot, {info.inReg[0]}, next[1]);
            proceed(next[0]);
            break;
        case NodeKind::Sequence:
            for (int target : next)
                if (target >= 0) emitTo(LogicOp::Call, {}, target);
            emit(LogicOp::Return, 0, {});
            break;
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
            emitPureInputs(info); // die Anzahl steht vor der Schleife fest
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
        case NodeKind::Trigger: {
            const std::string& name = info.node->values.empty() ? std::string() : info.node->values[0].text;
            bool found = false;
            for (size_t i = 0; i < infos_.size(); ++i) {
                const Info& other = infos_[i];
                if (other.def->kind != NodeKind::CustomEvent || other.node->values.empty() || other.node->values[0].text != name)
                    continue;
                found = true;
                emitTo(LogicOp::Call, {}, (int)i);
            }
            if (!found) error(info, std::format("Es gibt kein eigenes Ereignis \"{}\"", name));
            proceed(next[0]);
            break;
        }
        default: emit(LogicOp::Return, 0, {}); break; // Ereignisse und Rechenknoten haben keinen Ablauf-Eingang
        }
    }

    void emitAll() {
        emit(LogicOp::Return, 0, {}); // Adresse 0: Ende (Ziel offener Verzweigungen)
        for (size_t i = 0; i < infos_.size(); ++i) {
            const Info info = infos_[i]; // Kopie der kleinen Angaben; emitExec ändert nur label anderer Knoten
            if (info.def->kind == NodeKind::CustomEvent && (info.node->values.empty() || info.node->values[0].text.empty()))
                error(info, "Das eigene Ereignis hat keinen Namen");
            if (info.def->kind != NodeKind::Event) continue;
            LogicProgram::Entry entry{.event = (uint8_t)info.def->code, .pc = (uint32_t)p_.code.size()};
            for (const PinDef& pin : info.out) entry.argCount = (uint8_t)(entry.argCount + pinSlots(pin.type));
            entry.argBase = info.outReg.empty() ? (uint16_t)0 : info.outReg[0];
            // Filter: nur weiter, wenn die Angabe des Ereignisses dem festen Wert gleicht (-1 = jede)
            for (size_t f = 0; f < info.in.size(); ++f) {
                if (p_.registers[info.inReg[f]] < 0) continue;
                for (size_t o = 0; o < info.out.size(); ++o) {
                    if (std::string_view(info.out[o].name) != info.in[f].name) continue;
                    emit(LogicOp::Equal, info.scratch, {info.outReg[o], info.inReg[f]});
                    emit(LogicOp::JumpIfNot, 0, {info.scratch, 0});
                }
            }
            proceed(info.execOut[0]);
            p_.entries.push_back(entry);
        }
        while (!pending_.empty()) { // Ziele von Verzweigungen und Aufrufen, die noch nicht übersetzt sind
            const int target = pending_.back();
            pending_.pop_back();
            emitExec(target);
        }
        for (const auto& [at, target] : fixups_) p_.code[at] = infos_[(size_t)target].label;
        std::stable_sort(p_.entries.begin(), p_.entries.end(),
                         [](const LogicProgram::Entry& a, const LogicProgram::Entry& b) { return a.event < b.event; });
    }

    const LogicGraph&       g_;
    const LogicContext&     ctx_;
    std::vector<LogicError>& errors_;
    LogicProgram            p_;
    std::vector<Info>       infos_;
    std::map<uint32_t, int> byId_;
    std::map<double, uint16_t> constants_;
    std::vector<std::pair<size_t, int>> fixups_;
    std::vector<int>        pending_;
};
} // namespace

LogicProgram compileLogic(const LogicGraph& graph, const LogicContext& context, std::vector<LogicError>& errors) {
    errors.clear();
    return Compiler(graph, context, errors).run();
}

// ---------------------------------------------------------------------------------------------------------------------
// Ausführung
// ---------------------------------------------------------------------------------------------------------------------
void LogicVm::load(LogicProgram program) {
    program_ = std::move(program);
    registers_ = program_.registers;
    endVariable_ = (uint16_t)program_.variables.size(); // Variablen belegen die ersten Register
    variablesChanged_ = true;
}

void LogicVm::resetVariables() {
    registers_ = program_.registers;
    variablesChanged_ = true;
}

void LogicVm::run(LogicEvent event, std::span<const double> args, LogicHost& host) {
    const auto first = std::lower_bound(program_.entries.begin(), program_.entries.end(), (uint8_t)event,
                                        [](const LogicProgram::Entry& e, uint8_t ev) { return e.event < ev; });
    if (first == program_.entries.end() || first->event != (uint8_t)event) return; // keine Regel dazu: kostet nichts
    const auto start = std::chrono::steady_clock::now();
    for (auto entry = first; entry != program_.entries.end() && entry->event == (uint8_t)event; ++entry) {
        for (size_t i = 0; i < entry->argCount; ++i) registers_[entry->argBase + i] = i < args.size() ? args[i] : -1;
        if (!execute(entry->pc, host)) {
            if (stats_.aborted++ < 5)
                logInfo("Logik: eine Regel wurde nach {} Anweisungen abgebrochen (Endlosschleife?)", kLogicBudget);
        }
    }
    ++stats_.events;
    stats_.seconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

bool LogicVm::execute(uint32_t pc, LogicHost& host) {
    const uint32_t* code = program_.code.data();
    double*         r = registers_.data();
    uint32_t        stack[32];
    int             sp = 0, budget = kLogicBudget;
    for (;;) {
        if (--budget < 0) {
            stats_.instructions += kLogicBudget;
            return false;
        }
        const uint32_t  head = code[pc];
        const LogicOp   op = (LogicOp)(head & 0xFF);
        const uint32_t  count = (head >> 8) & 0xFF, dst = head >> 16;
        const uint32_t* a = code + pc + 1;
        pc += 1 + count;
        switch (op) {
        case LogicOp::Return:
            if (sp == 0) {
                stats_.instructions += (uint64_t)(kLogicBudget - budget);
                return true;
            }
            pc = stack[--sp];
            break;
        case LogicOp::Jump: pc = a[0]; break;
        case LogicOp::JumpIfNot:
            if (r[a[0]] == 0) pc = a[1];
            break;
        case LogicOp::JumpIfNegative:
            if (r[a[0]] < 0) pc = a[1];
            break;
        case LogicOp::Call:
            if (sp == (int)std::size(stack)) return false; // zu tief verschachtelt
            stack[sp++] = pc;
            pc = a[0];
            break;
        case LogicOp::Native: {
            double in[kMaxNativeInputs], out[kMaxNativeOutputs] = {};
            for (uint32_t i = 1; i < count; ++i) in[i - 1] = r[a[i]];
            host.logicCall((LogicFn)(a[0] & 0xFFFF), in, out, program_.texts);
            for (uint32_t i = 0; i < a[0] >> 16; ++i) r[dst + i] = out[i];
            break;
        }
        default: { // Rechenschritt
            double in[4] = {}, out[2] = {};
            for (uint32_t i = 0; i < count && i < 4; ++i) in[i] = r[a[i]];
            evalLogicOp(op, in, out);
            r[dst] = out[0];
            if (op == LogicOp::Offset || op == LogicOp::MakePlace) r[dst + 1] = out[1];
            if (dst < endVariable_) variablesChanged_ = true;
            break;
        }
        }
    }
}
