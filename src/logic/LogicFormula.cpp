// The node "Formula": parser of its line of arithmetic and comparisons, and its pins (see LogicFormula.h)
#include "logic/LogicFormula.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "core/Text.h"

namespace {
constexpr int kMaxTerms = 400; // a formula longer than this is better split into several nodes

// Keys and names of the letter pins: static, so a PinDef may point at them
constexpr const char* kKeys[26] = {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m",
                                   "n", "o", "p", "q", "r", "s", "t", "u", "v", "w", "x", "y", "z"};
constexpr const char* kNames[26] = {"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M",
                                    "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z"};

using Term = Formula::Term;
constexpr PinType N = PinType::Number, B = PinType::Bool;

struct Function {
    std::string_view name;
    LogicOp          op;
    int              count;
    PinType          args[3];
    PinType          result;
};
constexpr Function kFunctions[] = {
    {"min", LogicOp::Min, 2, {N, N}, N},          {"max", LogicOp::Max, 2, {N, N}, N},
    {"abs", LogicOp::Abs, 1, {N}, N},             {"floor", LogicOp::Floor, 1, {N}, N},
    {"ceil", LogicOp::Ceil, 1, {N}, N},           {"round", LogicOp::Round, 1, {N}, N},
    {"sin", LogicOp::Sin, 1, {N}, N},             {"cos", LogicOp::Cos, 1, {N}, N},
    {"clamp", LogicOp::Clamp, 3, {N, N, N}, N},   {"lerp", LogicOp::Lerp, 3, {N, N, N}, N},
    {"pow", LogicOp::Pow, 2, {N, N}, N},          {"if", LogicOp::Select, 3, {B, N, N}, N},
    {"sqrt", LogicOp::Pow, 1, {N}, N}, // (a ^ 0.5, as the math node "A to the power of B")
};

class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    Formula run() {
        skip();
        if (at_ >= text_.size()) {
            fail(packText("The formula is empty"));
            return std::move(f_);
        }
        const int root = orExpr();
        skip();
        if (f_.error.empty() && at_ < text_.size()) mistake();
        if (!f_.error.empty()) return std::move(f_);
        f_.root = root;
        f_.type = f_.terms[(size_t)root].type;
        // Inputs alphabetical: the letters were numbered by their code while reading
        for (int c = 0; c < 26; ++c)
            if (typeOf_[c] != Unused) {
                f_.letters.push_back((char)('a' + c));
                f_.types.push_back(typeOf_[c] == Truth ? B : N);
            }
        for (Term& t : f_.terms)
            if (t.kind == Term::Kind::Input) {
                const int code = t.input;
                t.input = (int)(std::ranges::find(f_.letters, (char)('a' + code)) - f_.letters.begin());
                t.type = typeOf_[code] == Truth ? B : N;
            }
        return std::move(f_);
    }

private:
    enum Use : uint8_t { Unused, Unknown, Number, Truth };
    std::string_view text_;
    size_t           at_ = 0;
    Formula          f_;
    Use              typeOf_[26] = {};

    void fail(std::string error) {
        if (f_.error.empty()) f_.error = std::move(error);
    }
    int mistake() {
        if (f_.error.empty()) {
            const std::string_view rest = text_.substr(std::min(at_, text_.size()));
            f_.error = rest.empty() ? packText("The formula ends too early")
                                    : packText("The formula has a mistake at \"{}\"", std::string(rest.substr(0, 12)));
        }
        return 0;
    }
    void skip() {
        while (at_ < text_.size() && std::isspace((unsigned char)text_[at_])) ++at_;
    }
    // The next word (letters) without taking it
    std::string_view word() const {
        size_t end = at_;
        while (end < text_.size() && std::isalpha((unsigned char)text_[end])) ++end;
        return text_.substr(at_, end - at_);
    }
    bool take(std::string_view token) {
        skip();
        if (text_.substr(at_, token.size()) != token) return false;
        // (a keyword must stand alone: "andy" is no "and")
        if (std::isalpha((unsigned char)token[0]) && at_ + token.size() < text_.size() &&
            std::isalnum((unsigned char)text_[at_ + token.size()]))
            return false;
        at_ += token.size();
        return true;
    }

    int add(Term t) {
        if ((int)f_.terms.size() >= kMaxTerms) {
            fail(packText("The formula is too long: split it into several nodes"));
            return 0;
        }
        f_.terms.push_back(t);
        return (int)f_.terms.size() - 1;
    }
    int number(double value) { return add({.kind = Term::Kind::Number, .value = value}); }

    // An argument must be of this type: a letter takes it on, another term must already have it
    void expect(int term, PinType type) {
        if (!f_.error.empty()) return;
        Term& t = f_.terms[(size_t)term];
        if (t.kind == Term::Kind::Input) {
            Use& use = typeOf_[t.input];
            const Use wanted = type == B ? Truth : Number;
            if (use == Unknown) use = wanted;
            else if (use != wanted) fail(packText("The input {} is used as a number and as a truth", kNames[t.input]));
            return;
        }
        if (t.type != type)
            fail(type == N ? packText("A truth stands where a number belongs") : packText("A number stands where a truth belongs"));
    }
    // An operation; with fixed arguments only it is computed right away (as the compiler folds math nodes)
    int op(LogicOp code, std::initializer_list<int> args, std::initializer_list<PinType> types, PinType result) {
        if (!f_.error.empty()) return 0;
        Term t{.kind = Term::Kind::Op, .op = code, .type = result};
        auto type = types.begin();
        bool fixed = true;
        for (int a : args) {
            expect(a, *type++);
            t.args[t.count++] = a;
            fixed = fixed && f_.terms[(size_t)a].kind == Term::Kind::Number;
        }
        if (fixed) {
            double in[kLogicOpInputs] = {}, out[kLogicOpOutputs] = {};
            for (int i = 0; i < t.count; ++i) in[i] = f_.terms[(size_t)t.args[i]].value;
            evalLogicOp(code, in, out);
            return add({.kind = Term::Kind::Number, .value = out[0], .type = result});
        }
        return add(t);
    }

    int orExpr() {
        int left = andExpr();
        while (f_.error.empty() && (take("or") || take("||"))) left = op(LogicOp::Or, {left, andExpr()}, {B, B}, B);
        return left;
    }
    int andExpr() {
        int left = notExpr();
        while (f_.error.empty() && (take("and") || take("&&"))) left = op(LogicOp::And, {left, notExpr()}, {B, B}, B);
        return left;
    }
    int notExpr() {
        if (take("not") || (peek('!') && !peekAt(1, '=') && take("!"))) return op(LogicOp::Not, {notExpr()}, {B}, B);
        return comparison();
    }
    bool peek(char c) {
        skip();
        return at_ < text_.size() && text_[at_] == c;
    }
    bool peekAt(size_t offset, char c) const { return at_ + offset < text_.size() && text_[at_ + offset] == c; }

    int comparison() {
        const int left = sum();
        static constexpr std::pair<std::string_view, LogicOp> kCompare[] = {
            {"<=", LogicOp::LessEqual}, {">=", LogicOp::GreaterEqual}, {"==", LogicOp::Equal}, {"!=", LogicOp::NotEqual},
            {"<>", LogicOp::NotEqual},  {"<", LogicOp::Less},          {">", LogicOp::Greater}, {"=", LogicOp::Equal}};
        for (const auto& [token, code] : kCompare)
            if (f_.error.empty() && take(token)) return op(code, {left, sum()}, {N, N}, B);
        return left;
    }
    int sum() {
        int left = product();
        while (f_.error.empty()) {
            if (take("+")) left = op(LogicOp::Add, {left, product()}, {N, N}, N);
            else if (take("-")) left = op(LogicOp::Sub, {left, product()}, {N, N}, N);
            else break;
        }
        return left;
    }
    int product() {
        int left = unary();
        while (f_.error.empty()) {
            if (take("*")) left = op(LogicOp::Mul, {left, unary()}, {N, N}, N);
            else if (take("/")) left = op(LogicOp::Div, {left, unary()}, {N, N}, N);
            else if (take("%")) left = op(LogicOp::Mod, {left, unary()}, {N, N}, N);
            else break;
        }
        return left;
    }
    int unary() {
        if (take("-")) {
            const int value = unary();
            if (!f_.error.empty()) return 0;
            if (f_.terms[(size_t)value].kind == Term::Kind::Number) { // (a negative number stays one number)
                f_.terms[(size_t)value].value = -f_.terms[(size_t)value].value;
                return value;
            }
            return op(LogicOp::Sub, {number(0), value}, {N, N}, N);
        }
        if (take("+")) return unary();
        return power();
    }
    int power() {
        const int base = primary();
        if (f_.error.empty() && take("^")) return op(LogicOp::Pow, {base, unary()}, {N, N}, N);
        return base;
    }
    int primary() {
        skip();
        if (!f_.error.empty() || at_ >= text_.size()) return mistake();
        const char c = text_[at_];
        if (std::isdigit((unsigned char)c) || c == '.') { // 12, 1.5, .5, 2e-3
            size_t end = at_;
            auto digits = [&] {
                while (end < text_.size() && std::isdigit((unsigned char)text_[end])) ++end;
            };
            digits();
            if (end < text_.size() && text_[end] == '.') ++end, digits();
            if (end < text_.size() && (text_[end] == 'e' || text_[end] == 'E')) {
                size_t exponent = end + 1;
                if (exponent < text_.size() && (text_[exponent] == '+' || text_[exponent] == '-')) ++exponent;
                if (exponent < text_.size() && std::isdigit((unsigned char)text_[exponent])) end = exponent, digits();
            }
            // (strtod: not every standard library has from_chars for floating-point numbers; like LogicGraph.cpp)
            const std::string token(text_.substr(at_, end - at_));
            char*             stop = nullptr;
            const double      value = std::strtod(token.c_str(), &stop);
            if (token == "." || stop != token.c_str() + token.size() || !std::isfinite(value)) return mistake();
            at_ = end;
            return number(value);
        }
        if (take("(")) {
            const int inner = orExpr();
            if (!take(")")) return mistake();
            return inner;
        }
        const std::string_view name = word();
        if (name.empty()) return mistake();
        if (name.size() == 1) { // an input (also written in capitals, as its pin is named)
            ++at_;
            const int code = std::tolower((unsigned char)c) - 'a';
            if (typeOf_[code] == Unused) typeOf_[code] = Unknown;
            return add({.kind = Term::Kind::Input, .input = code});
        }
        if (name == "true" || name == "false") {
            at_ += name.size();
            return add({.kind = Term::Kind::Number, .value = name == "true" ? 1.0 : 0.0, .type = B});
        }
        const Function* fn = nullptr;
        for (const Function& f : kFunctions)
            if (f.name == name) fn = &f;
        if (!fn) {
            fail(packText("\"{}\" is no function of a formula", std::string(name)));
            return 0;
        }
        at_ += name.size();
        if (!take("(")) return mistake();
        int args[3] = {};
        for (int i = 0; i < fn->count; ++i) {
            if (i > 0 && !take(",")) {
                fail(packText("{}() takes {} values", std::string(fn->name), fn->count));
                return 0;
            }
            args[i] = orExpr();
            if (!f_.error.empty()) return 0;
        }
        if (!take(")")) {
            fail(packText("{}() takes {} values", std::string(fn->name), fn->count));
            return 0;
        }
        if (fn->name == "sqrt") return op(LogicOp::Pow, {args[0], number(0.5)}, {N, N}, N);
        if (fn->count == 1) return op(fn->op, {args[0]}, {fn->args[0]}, fn->result);
        if (fn->count == 2) return op(fn->op, {args[0], args[1]}, {fn->args[0], fn->args[1]}, fn->result);
        return op(fn->op, {args[0], args[1], args[2]}, {fn->args[0], fn->args[1], fn->args[2]}, fn->result);
    }
};
} // namespace

Formula parseFormula(std::string_view text) { return Parser(text).run(); }

std::vector<PinDef> formulaInputs(std::string_view text) {
    const Formula f = parseFormula(text);
    std::vector<PinDef> pins;
    for (size_t i = 0; i < f.letters.size(); ++i) {
        const int code = f.letters[i] - 'a';
        pins.push_back({kKeys[code], kNames[code], f.types[i]});
    }
    return pins;
}

std::vector<PinDef> formulaOutputs(std::string_view text) {
    return {{"result", trKey("Result"), parseFormula(text).type}};
}
