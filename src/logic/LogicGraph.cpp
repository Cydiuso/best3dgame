#include "logic/LogicGraph.h"

#include <algorithm>
#include <cstdlib>
#include <cmath>
#include <format>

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

std::vector<PinDef> LogicGraph::inputs(const LogicNode& node) const {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return {};
    const LogicVariable* var = variable(node.param);
    const PinType type = var ? var->type : PinType::Number;
    if (def->kind == NodeKind::SetVariable) return {{"Wert", type}};
    if (def->kind == NodeKind::ChangeVariable) return {{"Um", PinType::Number, 1}};
    return def->in;
}

std::vector<PinDef> LogicGraph::outputs(const LogicNode& node) const {
    const NodeDef* def = findNodeDef(node.type);
    if (!def) return {};
    if (def->kind == NodeKind::GetVariable) {
        const LogicVariable* var = variable(node.param);
        return {{"Wert", var ? var->type : PinType::Number}};
    }
    return def->out;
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

void LogicGraph::remove(uint32_t id) {
    std::erase_if(links, [&](const LogicLink& l) { return l.from == id || l.to == id; });
    std::erase_if(nodes, [&](const LogicNode& n) { return n.id == id; });
}

std::string LogicGraph::connect(const LogicLink& link) {
    const LogicNode *from = find(link.from), *to = find(link.to);
    if (!from || !to) return "Knoten fehlt";
    if (from == to) return "Ein Knoten lässt sich nicht mit sich selbst verbinden";
    const NodeDef *fromDef = findNodeDef(from->type), *toDef = findNodeDef(to->type);
    if (!fromDef || !toDef) return "Unbekannte Knotenart";
    if (link.exec) {
        if (link.fromPin >= nodeExecOutputs(fromDef->kind).size() || !nodeHasExecIn(toDef->kind))
            return "Hier gibt es keinen Ablauf-Anschluss";
        disconnectOutput(link.from, link.fromPin, true); // ein Ablauf-Ausgang führt an genau eine Stelle
    } else {
        const std::vector<PinDef> out = outputs(*from), in = inputs(*to);
        if (link.fromPin >= out.size() || link.toPin >= in.size()) return "Anschluss fehlt";
        if (nodeInputsFixed(toDef->kind)) return "Dieser Wert wird fest im Knoten eingetragen";
        if (out[link.fromPin].type != in[link.toPin].type)
            return std::format("{} passt nicht an {}", pinTypeName(out[link.fromPin].type), pinTypeName(in[link.toPin].type));
        disconnectInput(link.to, link.toPin, false); // ein Eingang hat genau eine Quelle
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

const LogicLink* LogicGraph::inputLink(uint32_t node, uint8_t pin) const {
    for (const LogicLink& l : links)
        if (!l.exec && l.to == node && l.toPin == pin) return &l;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------------------
// Datei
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
            ++i; // schließendes Anführungszeichen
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
    if (text.starts_with('#')) { // Farbe: sechs Hex-Ziffern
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
    std::replace(normalized.begin(), normalized.end(), ',', '.'); // Komma wie Punkt
    // strtod statt from_chars: das gibt es für Kommazahlen nicht in jeder Standardbibliothek (wie ServerChat.cpp)
    char* end = nullptr;
    const double parsed = std::strtod(normalized.c_str(), &end);
    if (normalized.empty() || end != normalized.c_str() + normalized.size() || !std::isfinite(parsed)) return false;
    value = parsed;
    return true;
}

namespace {
const char* showName(LogicVariable::Show show) {
    return show == LogicVariable::Show::Round ? "runde" : show == LogicVariable::Show::Rounds ? "runden" : "";
}

// Index des Anschlusses mit diesem Namen, -1 = keiner
int pinIndex(const std::vector<PinDef>& pins, std::string_view name) {
    for (size_t i = 0; i < pins.size(); ++i)
        if (name == pins[i].name) return (int)i;
    return -1;
}
} // namespace

void LogicGraph::appendText(std::string& out) const {
    for (const LogicVariable& v : variables) {
        out += std::format("variable {} {} {}", quoteText(v.name), v.type == PinType::Bool ? "wahrheit" : "zahl",
                           numberText(v.value));
        if (v.saved) out += " gespeichert";
        if (v.show != LogicVariable::Show::None) out += std::format(" anzeige={}", showName(v.show));
        out += "\n";
    }
    for (const LogicNode& n : nodes) {
        out += std::format("knoten {} {} {} {}", n.id, n.type, numberText(std::round(n.x)), numberText(std::round(n.y)));
        if (!n.param.empty()) out += " " + quoteText(n.param);
        out += "\n";
        const std::vector<PinDef> pins = inputs(n);
        for (size_t i = 0; i < pins.size() && i < n.values.size(); ++i) {
            if (inputLink(n.id, (uint8_t)i)) continue; // verbunden: der feste Wert zählt nicht
            const PinValue& v = n.values[i];
            if (pinIsNamed(pins[i].type)) {
                if (v.text != pins[i].text) out += std::format("wert {} {} {}\n", n.id, quoteText(pins[i].name), quoteText(v.text));
            } else if (v.number != pins[i].value) {
                out += std::format("wert {} {} {}\n", n.id, quoteText(pins[i].name), numberText(v.number));
            }
        }
    }
    for (const LogicLink& l : links) {
        const LogicNode *from = find(l.from), *to = find(l.to);
        const NodeDef* def = from ? findNodeDef(from->type) : nullptr;
        if (!def || !to) continue;
        if (l.exec) {
            const auto outs = nodeExecOutputs(def->kind);
            if (l.fromPin < outs.size()) out += std::format("ablauf {} {} {}\n", l.from, quoteText(outs[l.fromPin]), l.to);
        } else {
            const std::vector<PinDef> outs = outputs(*from), ins = inputs(*to);
            if (l.fromPin < outs.size() && l.toPin < ins.size())
                out += std::format("daten {} {} {} {}\n", l.from, quoteText(outs[l.fromPin].name), l.to, quoteText(ins[l.toPin].name));
        }
    }
}

bool LogicGraph::parseLine(const std::vector<std::string>& w, std::string& error) {
    auto number = [&](size_t i, double& value) { return i < w.size() && parseNumberText(w[i], value); };
    if (w[0] == "variable") {
        LogicVariable v;
        if (w.size() < 4 || !number(3, v.value)) return error = "variable NAME zahl|wahrheit STARTWERT", false;
        v.name = w[1];
        v.type = w[2] == "wahrheit" ? PinType::Bool : PinType::Number;
        for (size_t i = 4; i < w.size(); ++i) {
            if (w[i] == "gespeichert") v.saved = true;
            else if (w[i] == "anzeige=runde") v.show = LogicVariable::Show::Round;
            else if (w[i] == "anzeige=runden") v.show = LogicVariable::Show::Rounds;
        }
        variables.push_back(std::move(v));
        return true;
    }
    double a = 0, b = 0;
    if (w[0] == "knoten") {
        double x = 0, y = 0;
        if (w.size() < 5 || !number(1, a) || !number(3, x) || !number(4, y)) return error = "knoten NR ART X Y", false;
        if (!findNodeDef(w[2])) return error = std::format("unbekannte Knotenart \"{}\"", w[2]), false;
        if (find((uint32_t)a)) return error = std::format("Knoten {} gibt es doppelt", a), false;
        const uint32_t id = add(w[2], (float)x, (float)y, w.size() > 5 ? w[5] : std::string());
        nodes.back().id = (uint32_t)a;
        (void)id;
        return true;
    }
    if (w[0] == "wert") {
        LogicNode* node = w.size() >= 4 && number(1, a) ? find((uint32_t)a) : nullptr;
        if (!node) return error = "wert NR ANSCHLUSS WERT: Knoten fehlt", false;
        const std::vector<PinDef> pins = inputs(*node);
        const int pin = pinIndex(pins, w[2]);
        if (pin < 0) return error = std::format("Knoten {} hat keinen Eingang \"{}\"", a, w[2]), false;
        node->values.resize(pins.size());
        if (pinIsNamed(pins[(size_t)pin].type)) node->values[(size_t)pin].text = w[3];
        else if (!number(3, node->values[(size_t)pin].number)) return error = "wert: keine Zahl", false;
        return true;
    }
    if (w[0] == "ablauf" || w[0] == "daten") {
        const bool exec = w[0] == "ablauf";
        const size_t toAt = 3;
        const LogicNode* from = w.size() >= (exec ? 4u : 5u) && number(1, a) ? find((uint32_t)a) : nullptr;
        const LogicNode* to = from && number(toAt, b) ? find((uint32_t)b) : nullptr;
        if (!from || !to) return error = std::format("{}: Knoten fehlt", w[0]), false;
        LogicLink link{.from = from->id, .to = to->id, .exec = exec};
        if (exec) {
            const auto outs = nodeExecOutputs(findNodeDef(from->type)->kind);
            const auto it = std::find_if(outs.begin(), outs.end(), [&](const char* name) { return w[2] == name; });
            if (it == outs.end()) return error = std::format("Knoten {} hat keinen Ablauf-Ausgang \"{}\"", a, w[2]), false;
            link.fromPin = (uint8_t)(it - outs.begin());
        } else {
            const int out = pinIndex(outputs(*from), w[2]), in = pinIndex(inputs(*to), w[4]);
            if (out < 0) return error = std::format("Knoten {} hat keinen Ausgang \"{}\"", a, w[2]), false;
            if (in < 0) return error = std::format("Knoten {} hat keinen Eingang \"{}\"", b, w[4]), false;
            link.fromPin = (uint8_t)out;
            link.toPin = (uint8_t)in;
        }
        if (std::string problem = connect(link); !problem.empty())
            return error = std::format("{} {} -> {}: {}", w[0], a, b, problem), false;
        return true;
    }
    return error = std::format("unbekannte Zeile \"{}\"", w[0]), false;
}
