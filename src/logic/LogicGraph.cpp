#include "core/Text.h"
#include "logic/LogicFormula.h"
#include "logic/LogicGraph.h"

#include <algorithm>
#include <bitset>
#include <cstdlib>
#include <cmath>
#include <format>
#include <mutex>
#include <set>
#include <unordered_map>
#include <utility>

LogicNode* LogicGraph::find(uint32_t id) {
    for (LogicNode& n : nodes)
        if (n.id == id) return &n;
    return nullptr;
}

const LogicNode* LogicGraph::find(uint32_t id) const { return const_cast<LogicGraph*>(this)->find(id); }

const LogicVariable* LogicGraph::variable(std::string_view name) const {
    for (const LogicVariable& v : variables)
        if (v.name == name) return &v;
    return nullptr;
}

LogicComment* LogicGraph::findComment(uint32_t id) {
    for (LogicComment& c : comments)
        if (c.id == id) return &c;
    return nullptr;
}

const LogicComment* LogicGraph::findComment(uint32_t id) const { return const_cast<LogicGraph*>(this)->findComment(id); }

uint32_t LogicGraph::addComment(float x, float y, float w, float h, std::string_view text) {
    LogicComment comment{.x = x, .y = y, .w = std::max(w, kCommentMinW), .h = std::max(h, kCommentMinH), .text = std::string(text)};
    for (const LogicComment& c : comments) comment.id = std::max(comment.id, c.id);
    ++comment.id;
    comments.push_back(std::move(comment));
    return comments.back().id;
}

const RunePart* LogicGraph::part(std::string_view path) const {
    for (const RunePart& p : parts)
        if (p.path == path) return &p;
    return nullptr;
}

namespace {
// A node whose pins are those of another rune or of a function of a script
bool runsPart(const LogicNode& node) { return node.type == "flow.run_rune" || node.type == "flow.call_script"; }

int pinIndex(const std::vector<PinDef>& pins, std::string_view key); // (below, with the file)
// The pins of "Run a rune": one per variable the rune marks as input (or as output), named like it, with its start
// value as the default - from the parts the project told the graph, otherwise from the variables of that rune in this
// graph itself (LogicVariable::owner). (The names point into the graph: they live as long as it is not changed)
// A list marked as a pin - either way - is an input of text: the name of a list of the caller that is copied into it
// before the rune runs (an input) or out of it afterwards (an output)
std::vector<PinDef> partPins(const LogicGraph& graph, std::string_view path, LogicVariable::Pin which) {
    std::vector<PinDef> pins;
    auto add = [&](const LogicVariable& v) {
        const char* name = v.name.c_str() + (v.name.size() - v.pinName().size());
        if (v.size > 1) pins.push_back({name, name, PinType::Text, 0, ""});
        else pins.push_back({name, name, v.type, v.value, v.text.c_str()});
    };
    auto wanted = [&](const LogicVariable& v, LogicVariable::Pin as) {
        return which == LogicVariable::Pin::Input ? as == LogicVariable::Pin::Input || v.size > 1
                                                  : as == LogicVariable::Pin::Output && v.size <= 1;
    };
    if (const RunePart* part = graph.part(path)) {
        for (const LogicVariable& v : part->inputs)
            if (wanted(v, LogicVariable::Pin::Input)) add(v);
        for (const LogicVariable& v : part->outputs)
            if (wanted(v, LogicVariable::Pin::Output)) add(v);
    } else {
        for (const LogicVariable& v : graph.variables)
            if (v.pin == LogicVariable::Pin::Input && v.owner == path && wanted(v, v.pin)) add(v);
        for (const LogicVariable& v : graph.variables) // (in the same order as from the parts: inputs first)
            if (v.pin == LogicVariable::Pin::Output && v.owner == path && wanted(v, v.pin)) add(v);
    }
    return pins;
}
} // namespace

std::vector<std::string> runeExits(const LogicGraph& graph, std::string_view path) {
    std::vector<std::string> exits;
    for (const LogicNode& node : graph.nodes) {
        if (node.type != "flow.run_exit" || node.values.empty() || node.values[0].text.empty()) continue;
        if (!path.empty() && node.param != path) continue;
        if (std::ranges::find(exits, node.values[0].text) == exits.end()) exits.push_back(node.values[0].text);
    }
    return exits;
}

bool LogicGraph::canRun(std::string_view path) const {
    if (path.empty()) return false;
    if (part(path)) return true;
    for (const LogicNode& node : nodes)
        if ((node.type == "event.run" || node.type == "flow.run_exit") && node.param == path) return true;
    return std::ranges::any_of(variables, [&](const LogicVariable& v) { return v.owner == path; });
}

void LogicGraph::resolveParts() {
    for (LogicNode& node : nodes) { // fixed values for the pins as they are now (new ones: the start value)
        if (!runsPart(node)) continue;
        const std::vector<PinDef> pins = inputs(node);
        for (size_t i = node.values.size(); i < pins.size(); ++i) node.values.push_back({pins[i].value, pins[i].text});
        node.values.resize(pins.size());
    }
    std::string error;
    for (const std::vector<std::string>& words : std::exchange(pending, {})) parseLine(words, error);
}

void LogicGraph::setParts(std::vector<RunePart> next) {
    // The pins of every node "Run a rune" as they were, by name
    struct Before {
        uint32_t                 id;
        std::vector<std::string> in, out, exec;
        std::vector<PinValue>    values;
    };
    auto keys = [](const std::vector<PinDef>& pins) {
        std::vector<std::string> names;
        for (const PinDef& pin : pins) names.emplace_back(pin.key);
        return names;
    };
    std::vector<Before> before;
    for (const LogicNode& node : nodes)
        if (runsPart(node) && part(node.param))
            before.push_back({node.id, keys(inputs(node)), keys(outputs(node)), execOutputKeys(node), node.values});
    parts = std::move(next);
    for (const Before& was : before) {
        LogicNode* node = find(was.id);
        const std::vector<PinDef> in = inputs(*node), out = outputs(*node);
        const std::vector<std::string> inNow = keys(in), outNow = keys(out), execNow = execOutputKeys(*node);
        if (inNow == was.in && outNow == was.out && execNow == was.exec) continue;
        auto moved = [](const std::vector<std::string>& from, const std::vector<std::string>& to, uint8_t& pin) {
            if (pin >= from.size()) return false;
            const auto it = std::ranges::find(to, from[pin]);
            if (it == to.end()) return false;
            pin = (uint8_t)(it - to.begin());
            return true;
        };
        std::erase_if(links, [&](LogicLink& l) { // (a pin that is gone takes its link with it)
            if (l.from == was.id) return !moved(l.exec ? was.exec : was.out, l.exec ? execNow : outNow, l.fromPin);
            if (l.to == was.id && !l.exec) return !moved(was.in, inNow, l.toPin);
            return false;
        });
        node->values.clear();
        for (size_t i = 0; i < in.size(); ++i) {
            const auto it = std::ranges::find(was.in, inNow[i]);
            const size_t old = (size_t)(it - was.in.begin());
            node->values.push_back(it != was.in.end() && old < was.values.size() ? was.values[old] : PinValue{in[i].value, in[i].text});
        }
    }
    resolveParts();
}

std::vector<std::string> LogicGraph::execOutputs(const LogicNode& node) const {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return {};
    const auto fixed = nodeExecOutputs(def->kind);
    std::vector<std::string> names(fixed.begin(), fixed.end());
    if (def->kind != NodeKind::RunRune) return names;
    const RunePart* p = part(node.param);
    for (const std::string& exit : p ? p->exits : runeExits(*this, node.param)) names.push_back(exit);
    return names;
}

std::vector<std::string> LogicGraph::execOutputKeys(const LogicNode& node) const {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return {};
    const auto fixed = nodeExecOutputKeys(def->kind);
    std::vector<std::string> keys(fixed.begin(), fixed.end());
    if (def->kind != NodeKind::RunRune) return keys;
    const RunePart* p = part(node.param);
    for (const std::string& exit : p ? p->exits : runeExits(*this, node.param)) keys.push_back(std::string(kExitKey) + exit);
    return keys;
}

std::vector<PinDef> LogicGraph::inputs(const LogicNode& node) const {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return {};
    if (nodeRunsPart(def->kind)) return partPins(*this, node.param, LogicVariable::Pin::Input);
    if (def->kind == NodeKind::Formula) return formulaInputs(node.param);
    if (def->kind == NodeKind::Trigger || def->kind == NodeKind::GiveBack) { // the name, then the values
        EventValues values = parseEventValues(node.param);
        std::vector<PinDef>& more = def->kind == NodeKind::Trigger ? values.in : values.out;
        more.insert(more.begin(), def->in.begin(), def->in.end());
        return std::move(more);
    }
    const LogicVariable* var = variable(node.param);
    const PinType type = var ? var->type : PinType::Number;
    if (def->kind == NodeKind::SetVariable) return {{"value", trKey("Value"), type}};
    if (def->kind == NodeKind::SetEntry) return {def->in[0], {"value", trKey("Value"), type}};
    if (def->kind == NodeKind::ChangeVariable) return {{"by", trKey("By"), PinType::Number, 1}};
    return def->in;
}

std::vector<PinDef> LogicGraph::outputs(const LogicNode& node) const {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return {};
    if (nodeRunsPart(def->kind)) return partPins(*this, node.param, LogicVariable::Pin::Output);
    if (def->kind == NodeKind::Formula) return formulaOutputs(node.param);
    if (def->kind == NodeKind::CustomEvent) return parseEventValues(node.param).in;
    if (def->kind == NodeKind::Trigger) return parseEventValues(node.param).out;
    if (def->kind == NodeKind::GetVariable || def->kind == NodeKind::GetEntry) {
        const LogicVariable* var = variable(node.param);
        return {{"value", trKey("Value"), var ? var->type : PinType::Number}};
    }
    return def->out;
}

const TemplateTable::Value* TemplateTable::Template::find(std::string_view property) const {
    for (const Value& v : values)
        if (v.key == property || v.name == property) return &v;
    return nullptr;
}

uint32_t LogicGraph::add(std::string_view type, float x, float y, std::string_view param) {
    if (!findNodeDef(type)) return 0;
    LogicNode node;
    for (const LogicNode& n : nodes) node.id = std::max(node.id, n.id);
    ++node.id;
    node.type = type;
    node.x = x;
    node.y = y;
    node.param = param;
    for (const PinDef& pin : inputs(node)) node.values.push_back({pin.value, pin.text});
    nodes.push_back(std::move(node));
    return nodes.back().id;
}

uint32_t LogicGraph::merge(const LogicGraph& part) {
    uint32_t offset = 0;
    for (const LogicNode& node : nodes) offset = std::max(offset, node.id);
    for (LogicNode node : part.nodes) {
        node.id += offset;
        nodes.push_back(std::move(node));
    }
    for (LogicLink link : part.links) {
        link.from += offset;
        link.to += offset;
        links.push_back(link);
    }
    for (const LogicVariable& v : part.variables)
        if (!variable(v.name)) variables.push_back(v);
    for (const RunePart& p : part.parts)
        if (!this->part(p.path)) parts.push_back(p);
    return offset;
}

void LogicGraph::remove(uint32_t id) {
    std::erase_if(links, [&](const LogicLink& l) { return l.from == id || l.to == id; });
    std::erase_if(nodes, [&](const LogicNode& n) { return n.id == id; });
}

std::string LogicGraph::connect(const LogicLink& link) {
    const LogicNode *from = find(link.from), *to = find(link.to);
    if (!from || !to) return trKey("Node missing");
    if (from == to) return trKey("A node cannot be connected to itself");
    const NodeDef *fromDef = findNodeDef(from->type), *toDef = findNodeDef(to->type);
    if (!fromDef || !toDef) return trKey("Unknown node kind");
    if (link.exec) {
        if (link.fromPin >= execOutputs(*from).size() || !nodeHasExecIn(toDef->kind))
            return trKey("There is no flow pin here");
        disconnectOutput(link.from, link.fromPin, true); // an exec output leads to exactly one place
    } else {
        const std::vector<PinDef> out = outputs(*from), in = inputs(*to);
        if (link.fromPin >= out.size() || link.toPin >= in.size()) return trKey("Pin missing");
        if (nodeInputFixed(toDef->kind, link.toPin)) return trKey("This value is entered into the node as a fixed value");
        if (out[link.fromPin].type != in[link.toPin].type)
            return packText("{} does not fit {}", TrArg{pinTypeName(out[link.fromPin].type)},
                            TrArg{pinTypeName(in[link.toPin].type)});
        disconnectInput(link.to, link.toPin, false); // an input has exactly one source
    }
    links.push_back(link);
    return {};
}

void LogicGraph::disconnectInput(uint32_t node, uint8_t pin, bool exec) {
    std::erase_if(links, [&](const LogicLink& l) { return l.to == node && l.toPin == pin && l.exec == exec; });
}

void LogicGraph::disconnectOutput(uint32_t node, uint8_t pin, bool exec) {
    std::erase_if(links, [&](const LogicLink& l) { return l.from == node && l.fromPin == pin && l.exec == exec; });
}

void LogicGraph::setPinText(LogicNode& node, std::string text) {
    const std::vector<PinDef> inBefore = inputs(node), outBefore = outputs(node);
    node.param = std::move(text);
    const std::vector<PinDef> inNow = inputs(node), outNow = outputs(node);
    std::vector<PinValue> values(inNow.size());
    for (size_t i = 0; i < inNow.size(); ++i) values[i] = {inNow[i].value, inNow[i].text};
    for (size_t i = 0; i < inBefore.size() && i < node.values.size(); ++i)
        if (const int at = pinIndex(inNow, inBefore[i].key); at >= 0 && inNow[(size_t)at].type == inBefore[i].type)
            values[(size_t)at] = node.values[i];
    node.values = std::move(values);
    auto moved = [](const std::vector<PinDef>& from, const std::vector<PinDef>& to, uint8_t& pin) {
        const int at = pin < from.size() ? pinIndex(to, from[pin].key) : -1;
        if (at < 0 || to[(size_t)at].type != from[pin].type) return false;
        pin = (uint8_t)at;
        return true;
    };
    std::erase_if(links, [&](LogicLink& l) {
        if (l.exec) return false;
        return (l.to == node.id && !moved(inBefore, inNow, l.toPin)) ||
               (l.from == node.id && !moved(outBefore, outNow, l.fromPin));
    });
}

const LogicLink* LogicGraph::inputLink(uint32_t node, uint8_t pin) const {
    for (const LogicLink& l : links)
        if (!l.exec && l.to == node && l.toPin == pin) return &l;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------------
// File
// ---------------------------------------------------------------------------------------------------------------------
std::vector<std::string> splitLine(std::string_view line) {
    std::vector<std::string> words;
    size_t i = 0;
    while (i < line.size()) {
        if (line[i] == ' ' || line[i] == '\t' || line[i] == '\r') {
            ++i;
            continue;
        }
        std::string word;
        if (line[i] == '"') {
            for (++i; i < line.size() && line[i] != '"'; ++i) {
                if (line[i] == '\\' && i + 1 < line.size()) ++i;
                word += line[i];
            }
            ++i; // closing quote
        } else {
            for (; i < line.size() && line[i] != ' ' && line[i] != '\t' && line[i] != '\r'; ++i) word += line[i];
        }
        words.push_back(std::move(word));
    }
    return words;
}

std::string quoteText(std::string_view text) {
    std::string out = "\"";
    for (char c : text) {
        if (c == '"' || c == '\\') out += '\\';
        if (c != '\n' && c != '\r') out += c;
    }
    return out + "\"";
}

std::string numberText(double value) {
    if (value == std::floor(value) && std::abs(value) < 1e9) return std::format("{}", (long long)value);
    std::string text = std::format("{:.4f}", value);
    while (text.back() == '0') text.pop_back();
    if (text.back() == '.') text.pop_back();
    return text;
}

std::string colorText(double value) {
    return std::format("#{:06X}", (uint32_t)std::clamp(value, 0.0, 16777215.0));
}

bool parseNumberText(std::string_view text, double& value) {
    if (text.starts_with('#')) { // color: six hex digits
        if (text.size() != 7) return false;
        uint32_t rgb = 0;
        for (char c : text.substr(1)) {
            const int digit = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (digit < 0) return false;
            rgb = rgb * 16 + (uint32_t)digit;
        }
        value = rgb;
        return true;
    }
    std::string normalized(text);
    std::replace(normalized.begin(), normalized.end(), ',', '.'); // comma like a dot
    // strtod instead of from_chars: not every standard library has it for floating-point numbers (like ServerChat.cpp)
    char* end = nullptr;
    const double parsed = std::strtod(normalized.c_str(), &end);
    if (normalized.empty() || end != normalized.c_str() + normalized.size() || !std::isfinite(parsed)) return false;
    value = parsed;
    return true;
}

namespace {
const char* showName(LogicVariable::Show show) {
    return show == LogicVariable::Show::Screen ? "screen" : "";
}

// Index of the pin with this key, -1 = none
int pinIndex(const std::vector<PinDef>& pins, std::string_view key) {
    for (size_t i = 0; i < pins.size(); ++i)
        if (key == pins[i].key) return (int)i;
    return -1;
}
// The kinds a variable may have and their words in a rune file (a player, a place and a vector start empty: 0)
constexpr std::pair<PinType, std::string_view> kVariableKinds[] = {
    {PinType::Number, "number"}, {PinType::Bool, "bool"},   {PinType::Text, "text"},
    {PinType::Player, "player"}, {PinType::Enemy, "enemy"},   {PinType::Place, "place"},
    {PinType::Vector, "vector"}};

std::string_view variableKindWord(PinType type) {
    for (const auto& [kind, word] : kVariableKinds)
        if (kind == type) return word;
    return "number";
}

// A text that stays for the whole run (server and game both read graphs, each in its own thread)
const char* keptText(std::string_view text) {
    static std::mutex                         mutex;
    static std::set<std::string, std::less<>> texts;
    const std::lock_guard lock(mutex);
    const auto it = texts.find(text);
    return (it != texts.end() ? it : texts.emplace(text).first)->c_str();
}
} // namespace

bool variableKindOf(std::string_view word, PinType& type) {
    const auto it = std::ranges::find(kVariableKinds, word, &std::pair<PinType, std::string_view>::second);
    if (it == std::end(kVariableKinds)) return false;
    type = it->first;
    return true;
}

EventValues parseEventValues(std::string_view text) {
    constexpr size_t kMostValues = 16, kMostLetters = 32;
    EventValues values;
    auto trimmed = [](std::string_view part) {
        while (!part.empty() && part.front() == ' ') part.remove_prefix(1);
        while (!part.empty() && part.back() == ' ') part.remove_suffix(1);
        return part;
    };
    auto take = [&](std::string_view list, std::vector<PinDef>& pins) {
        if (trimmed(list).empty()) return;
        for (bool more = true; more && values.error.empty();) {
            const size_t comma = list.find(',');
            more = comma != std::string_view::npos;
            std::string_view name = list.substr(0, comma), kind = "number";
            if (more) list.remove_prefix(comma + 1);
            if (const size_t colon = name.find(':'); colon != std::string_view::npos)
                kind = trimmed(name.substr(colon + 1)), name = name.substr(0, colon);
            name = trimmed(name);
            const auto type = std::ranges::find(kVariableKinds, kind, &std::pair<PinType, std::string_view>::second);
            // ("name" is the pin with the name of the event)
            if (name.empty() || name.size() > kMostLetters || name == "name" || name.find_first_of("\"\\>") != std::string_view::npos)
                values.error = packText("\"{}\" is no name for a value", std::string(name));
            else if (type == std::end(kVariableKinds))
                values.error = packText("There is no kind \"{}\" (number, bool, text, player, enemy, place, vector)", std::string(kind));
            else if (pinIndex(pins, name) >= 0)
                values.error = packText("The value \"{}\" exists twice", std::string(name));
            else if (pins.size() == kMostValues)
                values.error = packText("At most {} values", (int)kMostValues);
            else
                pins.push_back({keptText(name), keptText(name), type->first});
        }
    };
    const size_t arrow = text.find("->");
    take(text.substr(0, arrow), values.in);
    if (arrow != std::string_view::npos) take(text.substr(arrow + 2), values.out);
    if (!values.error.empty()) values.in.clear(), values.out.clear();
    return values;
}

void LogicGraph::appendText(std::string& out, bool withComments) const {
    // History writes the whole graph after editor input. Index this snapshot once instead of
    // scanning every link for each pin and every node for both ends of each link.
    struct NodeInfo {
        const LogicNode* node;
        std::bitset<256> connected; // LogicLink::toPin is a byte
    };
    std::unordered_map<uint32_t, NodeInfo> index;
    index.reserve(nodes.size());
    for (const LogicNode& n : nodes) index.try_emplace(n.id, NodeInfo{&n, {}});
    for (const LogicLink& l : links) {
        if (l.exec) continue;
        if (auto it = index.find(l.to); it != index.end()) it->second.connected.set(l.toPin);
    }

    for (const LogicVariable& v : variables) {
        out += std::format("variable {} {} {}", quoteText(v.name), variableKindWord(v.type),
                           v.type == PinType::Text ? quoteText(v.text) : numberText(pinNeedsLink(v.type) ? 0 : v.value));
        if (v.pin != LogicVariable::Pin::None) out += v.pin == LogicVariable::Pin::Input ? " in" : " out";
        if (!v.owner.empty()) out += " of " + quoteText(v.owner);
        if (v.size > 1) out += std::format(" list={}", v.size);
        if (v.size > 1 && !v.values.empty()) {
            out += " values=";
            for (size_t i = 0; i < v.values.size() && i < (size_t)v.size; ++i) out += (i ? "," : "") + numberText(v.values[i]);
        }
        if (v.saved) out += " saved";
        if (v.kept) out += " kept";
        if (v.show != LogicVariable::Show::None) out += std::format(" show={}", showName(v.show));
        out += "\n";
    }
    for (const LogicNode& n : nodes) {
        out += std::format("node {} {} {} {}", n.id, n.type, numberText(std::round(n.x)), numberText(std::round(n.y)));
        if (!n.param.empty()) out += " " + quoteText(n.param);
        out += "\n";
        const std::vector<PinDef> pins = inputs(n);
        const auto& connected = index.at(n.id).connected;
        for (size_t i = 0; i < pins.size() && i < n.values.size(); ++i) {
            if (connected.test((uint8_t)i)) continue; // connected: the fixed value does not count
            const PinValue& v = n.values[i];
            if (pinIsNamed(pins[i].type)) {
                if (v.text != pins[i].text) out += std::format("value {} {} {}\n", n.id, quoteText(pins[i].key), quoteText(v.text));
            } else if (v.number != pins[i].value) {
                out += std::format("value {} {} {}\n", n.id, quoteText(pins[i].key), numberText(v.number));
            }
        }
    }
    for (const LogicLink& l : links) {
        const auto source = index.find(l.from), target = index.find(l.to);
        if (source == index.end() || target == index.end()) continue;
        const LogicNode *from = source->second.node, *to = target->second.node;
        if (!findNodeDef(from->type)) continue;
        if (l.exec) {
            const std::vector<std::string> outs = execOutputKeys(*from);
            if (l.fromPin < outs.size()) out += std::format("flow {} {} {}\n", l.from, quoteText(outs[l.fromPin]), l.to);
        } else {
            const std::vector<PinDef> outs = outputs(*from), ins = inputs(*to);
            if (l.fromPin < outs.size() && l.toPin < ins.size())
                out += std::format("data {} {} {} {}\n", l.from, quoteText(outs[l.fromPin].key), l.to,
                                  quoteText(ins[l.toPin].key));
        }
    }
    // Lines that wait for the pins of a rune or a function that is not there now (a script with an error): kept
    for (const std::vector<std::string>& words : pending) {
        for (size_t i = 0; i < words.size(); ++i) out += i == 0 ? words[i] : " " + quoteText(words[i]);
        out += "\n";
    }
    if (withComments)
        for (const LogicComment& c : comments)
            out += std::format("comment {} {} {} {} {} {} {}\n", c.id, numberText(std::round(c.x)), numberText(std::round(c.y)),
                               numberText(std::round(c.w)), numberText(std::round(c.h)), (int)c.color, quoteText(c.text));
}

bool LogicGraph::parseLine(const std::vector<std::string>& w, std::string& error) {
    auto number = [&](size_t i, double& value) { return i < w.size() && parseNumberText(w[i], value); };
    if (w[0] == "variable") {
        LogicVariable v;
        if (w.size() < 4 || (w[2] != "text" && !number(3, v.value)))
            return error = "variable NAME number|bool|text|player|place|vector START_VALUE", false;
        v.name = w[1];
        for (const auto& [kind, word] : kVariableKinds)
            if (w[2] == word) v.type = kind;
        if (pinNeedsLink(v.type)) v.value = 0;
        if (v.type == PinType::Text) v.text = w[3];
        for (size_t i = 4; i < w.size(); ++i) {
            double entries = 0;
            if (w[i] == "saved") v.saved = true;
            else if (w[i] == "kept") v.kept = true;
            else if (w[i] == "in") v.pin = LogicVariable::Pin::Input;
            else if (w[i] == "out") v.pin = LogicVariable::Pin::Output;
            else if (w[i] == "of" && i + 1 < w.size()) v.owner = w[++i];
            else if (w[i].starts_with("list=") && parseNumberText(std::string_view(w[i]).substr(5), entries))
                v.size = (int)std::clamp(entries, 1.0, (double)kMaxListEntries);
            else if (w[i].starts_with("values=")) {
                std::string_view rest = std::string_view(w[i]).substr(7);
                while (!rest.empty() && v.values.size() < (size_t)kMaxListEntries) {
                    const size_t comma = std::min(rest.find(','), rest.size());
                    double value = 0;
                    if (!parseNumberText(rest.substr(0, comma), value)) return error = "values=NUMBER,NUMBER,...", false;
                    v.values.push_back(value);
                    rest.remove_prefix(std::min(comma + 1, rest.size()));
                }
            }
            else if (w[i] == "show=screen" || w[i] == "show=hud" || w[i] == "show=round" || w[i] == "show=rounds") v.show = LogicVariable::Show::Screen;
        }
        variables.push_back(std::move(v));
        return true;
    }
    double a = 0, b = 0;
    if (w[0] == "comment") { // comment NO X Y W H COLOR "TEXT"
        double x = 0, y = 0, width = 0, height = 0, color = 0;
        if (w.size() < 7 || !number(1, a) || !number(2, x) || !number(3, y) || !number(4, width) || !number(5, height) ||
            !number(6, color))
            return error = "comment NO X Y W H COLOR TEXT", false;
        if (findComment((uint32_t)a)) return error = std::format("comment {} exists twice", a), false;
        addComment((float)x, (float)y, (float)width, (float)height, w.size() > 7 ? w[7] : std::string());
        comments.back().id = (uint32_t)a;
        comments.back().color = (uint8_t)std::clamp(color, 0.0, 8.0);
        return true;
    }
    if (w[0] == "node") {
        double x = 0, y = 0;
        if (w.size() < 5 || !number(1, a) || !number(3, x) || !number(4, y)) return error = "node NO KIND X Y", false;
        if (!findNodeDef(w[2])) return error = std::format("unknown node kind \"{}\"", w[2]), false;
        if (find((uint32_t)a)) return error = std::format("node {} exists twice", a), false;
        const char* oldSetting = oldSettingNode(w[2]); // (see there: it is the node "Setting of the world" now)
        const uint32_t id = add(oldSetting ? "match.setting" : currentNodeKey(w[2]), (float)x, (float)y, w.size() > 5 ? w[5] : std::string());
        nodes.back().id = (uint32_t)a;
        if (oldSetting) nodes.back().values[0].text = oldSetting;
        if (w[2] == "enemy.place_village") nodes.back().values[1].number = 1; // (its huts are the input "Camp" now)
        (void)id;
        return true;
    }
    if (w[0] == "value") {
        LogicNode* node = w.size() >= 4 && number(1, a) ? find((uint32_t)a) : nullptr;
        if (!node) return error = "value NO PIN VALUE: node missing", false;
        if (runsPart(*node) && !canRun(node->param)) return pending.push_back(w), true; // (see pending)
        const std::vector<PinDef> pins = inputs(*node);
        const int pin = pinIndex(pins, w[2]);
        if (pin < 0) return error = std::format("node {} has no input \"{}\"", a, w[2]), false;
        node->values.resize(pins.size());
        if (pinIsNamed(pins[(size_t)pin].type)) node->values[(size_t)pin].text = w[3];
        else if (!number(3, node->values[(size_t)pin].number)) return error = "value: not a number", false;
        return true;
    }
    if (w[0] == "flow" || w[0] == "data") {
        const bool exec = w[0] == "flow";
        const size_t toAt = 3;
        const LogicNode* from = w.size() >= (exec ? 4u : 5u) && number(1, a) ? find((uint32_t)a) : nullptr;
        const LogicNode* to = from && number(toAt, b) ? find((uint32_t)b) : nullptr;
        if (!from || !to) return error = std::format("{}: node missing", w[0]), false;
        if (!exec && ((runsPart(*from) && !canRun(from->param)) || (runsPart(*to) && !canRun(to->param))))
            return pending.push_back(w), true; // (see pending)
        if (exec && from->type == "flow.run_rune" && w[2].starts_with(kExitKey) && !canRun(from->param))
            return pending.push_back(w), true;
        LogicLink link{.from = from->id, .to = to->id, .exec = exec};
        if (exec) {
            const std::vector<std::string> outs = execOutputKeys(*from);
            const auto it = std::ranges::find(outs, w[2]);
            if (it == outs.end()) return error = std::format("node {} has no flow output \"{}\"", a, w[2]), false;
            link.fromPin = (uint8_t)(it - outs.begin());
        } else {
            int out = pinIndex(outputs(*from), w[2]);
            const int in = pinIndex(inputs(*to), w[4]);
            // (the older nodes of the settings called their output "rounds", "factor", "seconds")
            if (out < 0 && from->type == "match.setting") out = 0;
            if (out < 0 && from->type == "screen.aim" && w[2] == "tree") out = pinIndex(outputs(*from), "plant");
            if (out < 0) return error = std::format("node {} has no output \"{}\"", a, w[2]), false;
            if (in < 0) return error = std::format("node {} has no input \"{}\"", b, w[4]), false;
            link.fromPin = (uint8_t)out;
            link.toPin = (uint8_t)in;
        }
        if (std::string problem = connect(link); !problem.empty())
            return error = std::format("{} {} -> {}: {}", w[0], a, b, plainText(problem)), false; // (a packed text)
        return true;
    }
    return error = std::format("unknown line \"{}\"", w[0]), false;
}
