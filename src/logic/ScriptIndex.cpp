// Reading the sources of scripts for the editor - see ScriptIndex.h.
#include "logic/ScriptIndex.h"

#include <algorithm>
#include <array>
#include <unordered_map>

#include "Luau/Ast.h"
#include "Luau/Parser.h"
#include "core/Text.h"
#include "logic/Script.h"

namespace {
constexpr int kMostSteps = 12; // names that stand for names that stand for names ...

bool isWord(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (unsigned char)c >= 0x80; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }
char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; }

std::string_view trimmed(std::string_view text) {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r')) text.remove_suffix(1);
    return text;
}

std::vector<std::string> chainOf(std::string_view dotted) {
    std::vector<std::string> chain;
    for (size_t at = 0; at <= dotted.size();) {
        const size_t end = std::min(dotted.find('.', at), dotted.size());
        chain.emplace_back(dotted.substr(at, end - at));
        at = end + 1;
    }
    return chain;
}
std::string dotted(std::span<const std::string> chain) {
    std::string text;
    for (const std::string& name : chain) text += (text.empty() ? "" : ".") + name;
    return text;
}

// ---------------------------------------------------------------------------------------------------------------------
// One source
// ---------------------------------------------------------------------------------------------------------------------
struct OutlineReader : Luau::AstVisitor {
    std::string_view    source;
    std::vector<size_t> starts{0}; // of the lines
    ScriptOutline       out;
    std::unordered_map<const Luau::AstLocal*, int> locals; // their symbols
    const Luau::AstStatBlock* root = nullptr;

    explicit OutlineReader(std::string_view text) : source(text) {
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n') starts.push_back(i + 1);
    }

    size_t place(const Luau::Position& p) const {
        return p.line < starts.size() ? std::min(starts[p.line] + p.column, source.size()) : source.size();
    }
    std::string_view lineText(size_t line) const {
        if (line >= starts.size()) return {};
        const size_t end = line + 1 < starts.size() ? starts[line + 1] - 1 : source.size();
        return source.substr(starts[line], end - starts[line]);
    }
    std::string_view slice(const Luau::Location& l) const {
        const size_t from = place(l.begin), to = place(l.end);
        return from < to ? source.substr(from, to - from) : std::string_view();
    }

    // The comment right above a line, or the one behind it
    std::string commentAt(size_t line, bool behind) const {
        std::string text;
        size_t      first = line;
        const auto  speaks = [&](std::string_view own) { // (not --!screen and not the headline "-- --- Names ---")
            return own.starts_with("--") && !own.starts_with("--!") && !own.starts_with("---") && !trimmed(own.substr(2)).starts_with("---");
        };
        while (first > 0 && speaks(trimmed(lineText(first - 1))) && line - first < 12) --first;
        for (; first < line; ++first) text += (text.empty() ? "" : " ") + std::string(trimmed(trimmed(lineText(first)).substr(2)));
        if (!text.empty() || !behind) return text;
        const std::string_view own = lineText(line);
        char                   quote = 0;
        for (size_t i = 0; i + 1 < own.size(); ++i) { // ("--" may stand in a text)
            if (quote) quote = own[i] == '\\' ? (++i, quote) : own[i] == quote ? (char)0 : quote;
            else if (own[i] == '"' || own[i] == '\'') quote = own[i];
            else if (own[i] == '-' && own[i + 1] == '-') return std::string(trimmed(own.substr(i + 2)));
        }
        return text;
    }

    static std::string nameChain(const Luau::AstExpr* e) { // "Draw.box", empty = something else
        if (const auto* local = e->as<Luau::AstExprLocal>()) return local->local->name.value;
        if (const auto* global = e->as<Luau::AstExprGlobal>()) return global->name.value;
        if (const auto* index = e->as<Luau::AstExprIndexName>(); index && index->op == '.') {
            const std::string owner = nameChain(index->expr);
            return owner.empty() ? owner : owner + "." + index->index.value;
        }
        return {};
    }
    static const char* called(const Luau::AstExprCall* call) { // on, use, var ...
        const auto* f = call->func->as<Luau::AstExprGlobal>();
        return f ? f->name.value : "";
    }
    static const Luau::AstExprConstantString* firstText(const Luau::AstExprCall* call) {
        return call->args.size > 0 ? call->args.data[0]->as<Luau::AstExprConstantString>() : nullptr;
    }

    int add(ScriptSymbol::Kind kind, std::string name, const Luau::Location& at) {
        ScriptSymbol s{.kind = kind, .name = std::move(name), .at = place(at.begin), .line = (int)at.begin.line};
        out.symbols.push_back(std::move(s));
        return (int)out.symbols.size() - 1;
    }
    int newTable() {
        out.tables.emplace_back();
        return (int)out.tables.size() - 1;
    }
    static std::string parameters(const Luau::AstExprFunction* f) {
        std::string text;
        for (const Luau::AstLocal* p : f->args) text += (text.empty() ? "" : ", ") + std::string(p->name.value);
        if (f->vararg) text += text.empty() ? "..." : ", ...";
        return text;
    }

    // What a name is set to
    void describe(int symbol, const Luau::AstExpr* value, int depth = 0) {
        if (!value) return;
        ScriptSymbol& s = out.symbols[(size_t)symbol];
        if (const auto* f = value->as<Luau::AstExprFunction>()) {
            s.function = s.made = true;
            s.values = parameters(f);
            return;
        }
        if (const auto* table = value->as<Luau::AstExprTable>()) {
            const int fields = s.table = newTable(); // (s may move below)
            if (depth > 4) return;
            for (const Luau::AstExprTable::Item& item : table->items) {
                const auto* key = item.key && item.kind == Luau::AstExprTable::Item::Kind::Record ? item.key->as<Luau::AstExprConstantString>() : nullptr;
                if (!key) continue;
                const int field = add(ScriptSymbol::Kind::Field, std::string(key->value.data, key->value.size), key->location);
                out.symbols[(size_t)field].owner = out.symbols[(size_t)symbol].name;
                out.symbols[(size_t)field].help = commentAt(key->location.begin.line, true);
                out.tables[(size_t)fields].push_back(field);
                describe(field, item.value, depth + 1);
            }
            return;
        }
        if (const auto* call = value->as<Luau::AstExprCall>()) {
            if (const auto* text = firstText(call); text && std::string_view(called(call)) == "use")
                s.module = std::string(text->value.data, text->value.size);
            return;
        }
        if ((s.same = nameChain(value)).empty())
            if (const std::string_view written = slice(value->location); written.size() <= 40 && written.find('\n') == std::string_view::npos)
                s.values = written;
    }

    // The table behind an expression that is written to (Common.x = ..., Board.now.x = ...), -1 = not one of this source
    int tableOf(const Luau::AstExpr* e, int depth = 0) {
        int symbol = -1;
        if (const auto* local = e->as<Luau::AstExprLocal>()) {
            const auto it = locals.find(local->local);
            if (it != locals.end()) symbol = it->second;
        } else if (const auto* index = e->as<Luau::AstExprIndexName>()) {
            const int owner = tableOf(index->expr, depth + 1);
            if (owner >= 0)
                for (const int f : out.tables[(size_t)owner])
                    if (out.symbols[(size_t)f].name == index->index.value) symbol = f;
        }
        for (; symbol >= 0 && depth < kMostSteps; ++depth) {
            const ScriptSymbol& s = out.symbols[(size_t)symbol];
            if (s.table >= 0) return s.table;
            if (!s.module.empty() || s.kind == ScriptSymbol::Kind::Parameter) return -1;
            if (s.same.empty()) return out.symbols[(size_t)symbol].table = newTable();
            // (another name for a local of this source: Board.now = now)
            const auto it = std::ranges::find_if(locals, [&](const auto& l) { return s.same == l.first->name.value; });
            if (it == locals.end() || it->second == symbol) return -1;
            symbol = it->second;
        }
        return -1;
    }

    // Common.member = value, function Common.member(...)
    void assign(const Luau::AstExpr* to, const Luau::AstExpr* value) {
        const auto* index = to->as<Luau::AstExprIndexName>();
        if (!index) return;
        const int fields = tableOf(index->expr);
        if (fields < 0) return;
        const bool function = value && value->is<Luau::AstExprFunction>();
        for (const int f : out.tables[(size_t)fields])
            if (out.symbols[(size_t)f].name == index->index.value) {
                if (out.symbols[(size_t)f].function || !function) return; // (the first one says what it is, a function before all)
                std::erase(out.tables[(size_t)fields], f);
                break;
            }
        const int field = add(ScriptSymbol::Kind::Field, index->index.value, index->indexLocation);
        ScriptSymbol& s = out.symbols[(size_t)field];
        s.owner = nameChain(index->expr);
        s.help = commentAt(to->location.begin.line, !function);
        out.tables[(size_t)fields].push_back(field);
        describe(field, value);
    }

    void local(const Luau::AstLocal* l, ScriptSymbol::Kind kind, size_t from, size_t to, const Luau::AstExpr* value) {
        const int symbol = add(kind, l->name.value, l->location);
        locals[l] = symbol;
        ScriptSymbol& s = out.symbols[(size_t)symbol];
        s.from = from, s.to = to;
        if (kind == ScriptSymbol::Kind::Local) s.help = commentAt(l->location.begin.line, !value || !value->is<Luau::AstExprFunction>());
        describe(symbol, value);
    }

    bool visit(Luau::AstStatBlock* block) override {
        if (!root) root = block;
        const size_t end = block == root ? source.size() + 1 : place(block->location.end) + 1;
        for (Luau::AstStat* stat : block->body) {
            if (const auto* own = stat->as<Luau::AstStatLocal>()) {
                for (size_t i = 0; i < own->vars.size; ++i)
                    local(own->vars.data[i], ScriptSymbol::Kind::Local, place(own->location.end), end, i < own->values.size ? own->values.data[i] : nullptr);
            } else if (const auto* f = stat->as<Luau::AstStatLocalFunction>()) {
                local(f->name, ScriptSymbol::Kind::Local, place(f->name->location.end), end, f->func);
            } else if (const auto* result = stat->as<Luau::AstStatReturn>(); result && block == root && result->list.size > 0) {
                if (const Luau::AstExpr* value = result->list.data[0]; value->is<Luau::AstExprTable>()) {
                    const int whole = add(ScriptSymbol::Kind::Local, "", value->location); // (a table without a name)
                    describe(whole, value);
                    out.result = out.symbols[(size_t)whole].table;
                } else {
                    out.result = tableOf(value);
                }
            }
            stat->visit(this);
        }
        return false;
    }
    bool visit(Luau::AstExprFunction* f) override {
        const size_t from = place(f->body->location.begin), to = place(f->body->location.end) + 1;
        for (const Luau::AstLocal* p : f->args) local(p, ScriptSymbol::Kind::Parameter, from, to, nullptr);
        return true;
    }
    bool visit(Luau::AstStatFor* loop) override {
        local(loop->var, ScriptSymbol::Kind::Parameter, place(loop->body->location.begin), place(loop->body->location.end) + 1, nullptr);
        return true;
    }
    bool visit(Luau::AstStatForIn* loop) override {
        for (const Luau::AstLocal* v : loop->vars)
            local(v, ScriptSymbol::Kind::Parameter, place(loop->body->location.begin), place(loop->body->location.end) + 1, nullptr);
        return true;
    }
    bool visit(Luau::AstStatAssign* node) override {
        for (size_t i = 0; i < node->vars.size; ++i) assign(node->vars.data[i], i < node->values.size ? node->values.data[i] : nullptr);
        return true;
    }
    bool visit(Luau::AstStatFunction* node) override {
        assign(node->name, node->func);
        return true;
    }
    bool visit(Luau::AstExprCall* node) override {
        const auto*            text = firstText(node);
        const std::string_view what = called(node);
        if (!text || (what != "var" && what != "export" && what != "on" && what != "use")) return true;
        std::string name(text->value.data, text->value.size);
        if (what == "use") {
            if (std::ranges::find(out.uses, name) == out.uses.end()) out.uses.push_back(name);
            return true;
        }
        const int     symbol = add(what == "var" ? ScriptSymbol::Kind::Variable : what == "on" ? ScriptSymbol::Kind::Rule : ScriptSymbol::Kind::Export,
                                   std::move(name), text->location);
        ScriptSymbol& s = out.symbols[(size_t)symbol];
        ++s.at; // (behind the quote)
        s.help = commentAt(node->location.begin.line, what == "var");
        if (what == "var") {
            const std::string_view line = lineText(text->location.end.line);
            std::string_view       rest = trimmed(line.substr(std::min((size_t)text->location.end.column, line.size())));
            if (rest.starts_with(")")) rest.remove_prefix(1);
            rest = trimmed(rest.substr(0, rest.find("--")));
            if (rest.starts_with("{") && rest.size() <= 60) s.values = rest;
            return true;
        }
        s.function = s.made = true;
        if (node->args.size > 1)
            if (const auto* values = node->args.data[1]->as<Luau::AstExprConstantString>(); values && what == "export")
                s.values = std::string(values->value.data, values->value.size);
        if (const auto* f = node->args.data[node->args.size - 1]->as<Luau::AstExprFunction>(); f && s.values.empty()) s.values = parameters(f);
        return true;
    }
};

// ---------------------------------------------------------------------------------------------------------------------
// The words around a place
// ---------------------------------------------------------------------------------------------------------------------
struct Token {
    enum class Kind : uint8_t { Name, Number, Text, Sign, Comment } kind;
    size_t from, to;
    bool   closed = true;
};

size_t longText(std::string_view s, size_t at) { // "[[", "[=[" ... at this place: where it ends, 0 = there is none
    if (at >= s.size() || s[at] != '[') return 0;
    size_t i = at + 1;
    while (i < s.size() && s[i] == '=') ++i;
    if (i >= s.size() || s[i] != '[') return 0;
    const std::string close = "]" + std::string(i - at - 1, '=') + "]";
    const size_t      end = s.find(close, i + 1);
    return end == std::string_view::npos ? std::string_view::npos : end + close.size();
}

// The tokens of a source up to a place. A text or comment the place stands in is the last one and not closed
std::vector<Token> tokensUpTo(std::string_view s, size_t caret) {
    std::vector<Token> tokens;
    for (size_t at = 0; at < caret;) {
        const char c = s[at];
        if (c == ' ' || c == '\n' || c == '\t' || c == '\r') {
            ++at;
            continue;
        }
        const size_t from = at;
        Token::Kind  kind = Token::Kind::Sign;
        bool         closed = true;
        if (s.substr(at, 2) == "--") {
            kind = Token::Kind::Comment;
            if (const size_t end = longText(s, at + 2)) at = std::min(end, s.size()), closed = end != std::string_view::npos && end <= caret;
            else at = std::min(s.find('\n', at), s.size()), closed = at < caret;
        } else if (const size_t end = longText(s, at)) {
            kind = Token::Kind::Text;
            at = std::min(end, s.size()), closed = end != std::string_view::npos && end <= caret;
        } else if (c == '"' || c == '\'' || c == '`') {
            kind = Token::Kind::Text;
            for (++at; at < s.size() && s[at] != c && (s[at] != '\n' || c == '`'); ++at)
                if (s[at] == '\\') ++at;
            const bool ends = at < s.size() && s[at] == c;
            at = std::min(at + (ends ? 1 : 0), s.size());
            closed = at < caret || (ends && at == caret);
        } else if (isDigit(c)) {
            kind = Token::Kind::Number;
            while (at < s.size() && (isWord(s[at]) || (s[at] == '.' && s.substr(at, 2) != ".."))) ++at;
        } else if (isWord(c)) {
            kind = Token::Kind::Name;
            while (at < s.size() && isWord(s[at])) ++at;
        } else {
            ++at;
        }
        tokens.push_back({kind, from, std::min(at, std::max(caret, from + 1)), closed});
    }
    return tokens;
}

bool before(std::string_view word, std::string_view what) { // a typed word leads to this one: how well (0 best, -1 not)
    return what.size() >= word.size() && std::ranges::equal(what.substr(0, word.size()), word);
}
int fits(std::string_view word, std::string_view name) {
    if (before(word, name)) return 0;
    if (name.size() < word.size()) return -1;
    const auto same = [](char a, char b) { return lower(a) == lower(b); };
    if (std::ranges::equal(name.substr(0, word.size()), word, same)) return 1;
    return word.size() >= 2 && !std::ranges::search(name, word, same).empty() ? 2 : -1;
}
} // namespace

ScriptOutline readScript(std::string_view source) {
    OutlineReader reader(source);
    try {
        Luau::Allocator         allocator;
        Luau::AstNameTable      names(allocator);
        const Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator);
        if (result.root) result.root->visit(&reader);
    } catch (const std::exception&) { // (nested too deeply: then without its names)
    }
    return std::move(reader.out);
}

bool scriptReadable(std::string_view source) {
    try {
        Luau::Allocator    allocator;
        Luau::AstNameTable names(allocator);
        return Luau::Parser::parse(source.data(), source.size(), names, allocator).errors.empty();
    } catch (const std::exception&) {
        return false;
    }
}

ScriptPlace scriptPlace(std::string_view source, size_t caret) {
    ScriptPlace place;
    caret = std::min(caret, source.size());
    place.from = caret;
    std::vector<Token> tokens = tokensUpTo(source, caret);
    const auto text = [&](const Token& t) { return source.substr(t.from, t.to - t.from); };
    if (!tokens.empty()) {
        const Token last = tokens.back();
        if (!last.closed) {
            if (last.kind == Token::Kind::Comment) {
                place.in = ScriptPlace::In::Comment;
                return place;
            }
            place.in = ScriptPlace::In::Text;
            place.from = std::min(last.from + 1, caret);
            place.word = source.substr(place.from, caret - place.from);
            tokens.pop_back();
        } else if (last.to == caret && last.kind == Token::Kind::Number) {
            place.in = ScriptPlace::In::Number;
            place.from = last.from;
        } else if (last.to == caret && last.kind == Token::Kind::Name) {
            place.from = last.from;
            place.word = text(last);
            tokens.pop_back();
        }
    }
    std::erase_if(tokens, [](const Token& t) { return t.kind == Token::Kind::Comment; });
    const int count = (int)tokens.size();
    const auto sign = [&](int i, char c) { return i >= 0 && tokens[(size_t)i].kind == Token::Kind::Sign && source[tokens[(size_t)i].from] == c; };
    const auto name = [&](int i) { return i >= 0 && tokens[(size_t)i].kind == Token::Kind::Name ? text(tokens[(size_t)i]) : std::string_view(); };
    // The names in front, joined by "." (or ":"), that end at token i; returns the token before them
    const auto chainBefore = [&](int i, std::vector<std::string>& chain) {
        while (!name(i).empty()) {
            chain.insert(chain.begin(), std::string(name(i)));
            if (!(sign(i - 1, '.') || sign(i - 1, ':')) || sign(i - 2, '.')) return i - 1;
            i -= 2;
        }
        chain.clear(); // (of something that is no name: f().x)
        return i;
    };
    if (place.in == ScriptPlace::In::Code) {
        if ((sign(count - 1, '.') || sign(count - 1, ':')) && !sign(count - 2, '.')) {
            chainBefore(count - 2, place.chain);
            if (place.chain.empty()) place.names = true; // (nothing is known about it)
        } else { // local a, b| and for a, b| and function f|
            int i = count - 1;
            while (sign(i, ',') && !name(i - 1).empty()) i -= 2;
            place.names = name(i) == "local" || name(i) == "for" || name(i) == "function";
        }
    }

    // use "PATH", var "NAME": a call without brackets
    if (place.in == ScriptPlace::In::Text && !name(count - 1).empty()) {
        place.call = {.callee = std::string(name(count - 1)), .at = tokens.back().from};
        return place;
    }

    // The call around it: back over everything closed, to a "(" with a name before it
    int  depth = 0, blocks = 0, commas = 0;
    bool table = false, only = false;
    std::string key;
    for (int i = count - 1; i >= 0 && i > count - 4000; --i) {
        const Token& t = tokens[(size_t)i];
        if (t.kind == Token::Kind::Name) {
            const std::string_view word = text(t);
            const bool expression = i > 0 && tokens[(size_t)i - 1].kind == Token::Kind::Sign && !sign(i - 1, ')') && !sign(i - 1, ']') && !sign(i - 1, '}');
            if (word == "end" || word == "until") ++blocks;
            else if (word == "function" || word == "do" || word == "repeat" || (word == "if" && !expression && name(i - 1) != "return")) {
                if (blocks > 0) --blocks;
                else if (word != "if") return place; // (the body of a function that is a value: no longer the call)
            } else if (depth == 0 && blocks == 0 && (word == "local" || word == "while" || word == "for")) {
                return place;
            }
            continue;
        }
        if (t.kind != Token::Kind::Sign || blocks > 0) continue;
        const char c = source[t.from];
        if (c == ')' || c == '}' || c == ']') ++depth;
        else if (depth > 0) depth -= c == '(' || c == '{' || c == '[';
        else if (c == ',') ++commas;
        else if (c == '{' || c == '[') { // a table that may be a value
            if (c == '{' && !table) {
                for (int k = count - 1, inner = 0; k > i; --k) { // the name whose value is written
                    if (sign(k, ')') || sign(k, '}') || sign(k, ']')) ++inner;
                    else if (sign(k, '(') || sign(k, '{') || sign(k, '[')) --inner;
                    else if (inner == 0 && sign(k, ',')) break;
                    else if (inner == 0 && sign(k, '=') && !name(k - 1).empty()) {
                        key = name(k - 1);
                        break;
                    }
                }
                only = sign(i - 1, '(');
            } else {
                only = false;
                key.clear();
            }
            table = true;
            commas = 0;
        } else if (c == '(') {
            std::vector<std::string> chain;
            const int in = chainBefore(i - 1, chain);
            if (name(in) == "function") return place; // (the parameters of one)
            if (chain.empty() || chain.back() == "function" || chain.back() == "and" || chain.back() == "or" || chain.back() == "not" ||
                chain.back() == "if" || chain.back() == "return") {
                commas = 0, table = false; // (brackets for the order of arithmetic)
                continue;
            }
            place.call = {.callee = dotted(chain), .at = tokens[(size_t)in + 1].from, .value = commas, .byName = table && only, .inTable = table, .key = key};
            if (i + 1 < count && tokens[(size_t)i + 1].kind == Token::Kind::Text)
                place.call.first = source.substr(tokens[(size_t)i + 1].from + 1, tokens[(size_t)i + 1].to - tokens[(size_t)i + 1].from - 2);
            return place;
        }
    }
    return place;
}

// ---------------------------------------------------------------------------------------------------------------------
// What the engine and Luau offer
// ---------------------------------------------------------------------------------------------------------------------
const std::vector<ScriptWord>& scriptWords(bool screen) {
    const auto read = [](NodeDomain side) {
        std::vector<ScriptWord> words;
        const std::string       text = scriptReference(side);
        for (size_t at = 0; at < text.size();) {
            const size_t end = std::min(text.find('\n', at), text.size());
            ScriptWord   word{.line = text.substr(at, end - at)};
            at = end + 1;
            word.event = word.line.starts_with("on \"");
            word.key = word.event ? word.line.substr(4, word.line.find('"', 4) - 4) : word.line.substr(0, word.line.find('('));
            word.def = word.event ? findNodeDef("event." + word.key) : nullptr;
            if (!word.def) word.def = findNodeDef(word.key);
            if (word.def) words.push_back(std::move(word));
        }
        return words;
    };
    static const std::vector<ScriptWord> rules = read(NodeDomain::Match), drawing = read(NodeDomain::Screen);
    return screen ? drawing : rules;
}

const ScriptWord* scriptWord(std::string_view key, bool event, bool screen) {
    static const auto numbers = [] { // (asked for every word of every line drawn)
        std::array<std::unordered_map<std::string_view, const ScriptWord*>, 4> all;
        for (const bool side : {false, true})
            for (const ScriptWord& word : scriptWords(side)) all[word.event + 2 * side].try_emplace(word.key, &word);
        return all;
    }();
    const auto& known = numbers[event + 2 * screen];
    const auto  it = known.find(key);
    return it == known.end() ? nullptr : it->second;
}

std::span<const ScriptBasic> scriptBasics() {
    static const ScriptBasic kBasics[] = {
        {"on", "\"EVENT\", function(...) end", trKey("A rule: what happens when an event comes. With a table in the middle only for certain ones")},
        {"var", "\"NAME\"", trKey("A variable of the rules: saved, shown and reachable from outside as its options say")},
        {"use", "\"PATH\"", trKey("Another script or rune belongs to this one; of a script comes what it returns at its end")},
        {"call", "\"PATH\", { input = value }", trKey("Runs a rune and returns its outputs")},
        {"trigger", "\"NAME\", values", trKey("Runs a custom event of the runes or the export of a script and returns what it gives back")},
        {"export", "\"NAME\", \"who: player -> total\", function(...) end", trKey("A function that runes and other scripts can call")},
        {"players", "", trKey("Walks over all players: for who in players() do")},
        {"print", "...", trKey("Writes a line into the log of the server")},
        {"assert", "value, message", ""}, {"error", "message", ""}, {"ipairs", "list", ""}, {"next", "table, key", ""},
        {"pairs", "table", ""}, {"pcall", "function, ...", ""}, {"rawequal", "a, b", ""}, {"rawget", "table, key", ""},
        {"rawlen", "table", ""}, {"rawset", "table, key, value", ""}, {"select", "index, ...", ""}, {"setmetatable", "table, metatable", ""},
        {"getmetatable", "table", ""}, {"tonumber", "text, base", ""}, {"tostring", "value", ""}, {"type", "value", ""},
        {"typeof", "value", ""}, {"unpack", "list, from, to", ""}, {"xpcall", "function, handler, ...", ""},
        {"math.abs", "x", ""}, {"math.acos", "x", ""}, {"math.asin", "x", ""}, {"math.atan", "x", ""}, {"math.atan2", "y, x", ""},
        {"math.ceil", "x", ""}, {"math.clamp", "x, min, max", ""}, {"math.cos", "x", ""}, {"math.cosh", "x", ""}, {"math.deg", "x", ""},
        {"math.exp", "x", ""}, {"math.floor", "x", ""}, {"math.fmod", "x, y", ""}, {"math.frexp", "x", ""}, {"math.huge", nullptr, ""},
        {"math.ldexp", "x, exponent", ""}, {"math.lerp", "a, b, t", ""}, {"math.log", "x, base", ""}, {"math.log10", "x", ""},
        {"math.map", "x, in_min, in_max, out_min, out_max", ""}, {"math.max", "x, ...", ""}, {"math.min", "x, ...", ""},
        {"math.modf", "x", ""}, {"math.pi", nullptr, ""}, {"math.pow", "x, y", ""}, {"math.rad", "x", ""}, {"math.random", "min, max", ""},
        {"math.round", "x", ""}, {"math.sign", "x", ""}, {"math.sin", "x", ""}, {"math.sinh", "x", ""}, {"math.sqrt", "x", ""},
        {"math.tan", "x", ""}, {"math.tanh", "x", ""},
        {"string.byte", "text, from, to", ""}, {"string.char", "...", ""}, {"string.find", "text, pattern, from, plain", ""},
        {"string.format", "pattern, ...", ""}, {"string.gmatch", "text, pattern", ""}, {"string.gsub", "text, pattern, with, most", ""},
        {"string.len", "text", ""}, {"string.lower", "text", ""}, {"string.match", "text, pattern, from", ""}, {"string.rep", "text, times, between", ""},
        {"string.reverse", "text", ""}, {"string.split", "text, separator", ""}, {"string.sub", "text, from, to", ""}, {"string.upper", "text", ""},
        {"table.clear", "table", ""}, {"table.clone", "table", ""}, {"table.concat", "list, between, from, to", ""}, {"table.create", "count, value", ""},
        {"table.find", "list, value, from", ""}, {"table.freeze", "table", ""}, {"table.insert", "list, value", ""}, {"table.isfrozen", "table", ""},
        {"table.maxn", "table", ""}, {"table.move", "from_list, from, to, place, to_list", ""}, {"table.pack", "...", ""},
        {"table.remove", "list, place", ""}, {"table.sort", "list, less", ""}, {"table.unpack", "list, from, to", ""},
        {"vector.create", "x, y, z", ""}, {"vector.magnitude", "v", ""}, {"vector.normalize", "v", ""}, {"vector.cross", "a, b", ""},
        {"vector.dot", "a, b", ""}, {"vector.angle", "a, b, axis", ""}, {"vector.floor", "v", ""}, {"vector.ceil", "v", ""},
        {"vector.abs", "v", ""}, {"vector.sign", "v", ""}, {"vector.clamp", "v, min, max", ""}, {"vector.max", "v, ...", ""},
        {"vector.min", "v, ...", ""}, {"vector.lerp", "a, b, t", ""}, {"vector.zero", nullptr, ""}, {"vector.one", nullptr, ""},
        {"bit32.band", "...", ""}, {"bit32.bor", "...", ""}, {"bit32.bxor", "...", ""}, {"bit32.bnot", "x", ""}, {"bit32.lshift", "x, bits", ""},
        {"bit32.rshift", "x, bits", ""}, {"bit32.arshift", "x, bits", ""}, {"bit32.btest", "...", ""}, {"bit32.extract", "x, from, bits", ""},
        {"bit32.replace", "x, value, from, bits", ""}, {"bit32.countlz", "x", ""}, {"bit32.countrz", "x", ""}, {"bit32.lrotate", "x, bits", ""},
        {"bit32.rrotate", "x, bits", ""}, {"bit32.byteswap", "x", ""},
        {"utf8.char", "...", ""}, {"utf8.codepoint", "text, from, to", ""}, {"utf8.codes", "text", ""}, {"utf8.len", "text, from, to", ""},
        {"utf8.offset", "text, n, from", ""}, {"utf8.charpattern", nullptr, ""},
        {"buffer.create", "bytes", ""}, {"buffer.fromstring", "text", ""}, {"buffer.tostring", "buffer", ""}, {"buffer.len", "buffer", ""},
        {"buffer.copy", "to, place, from, start, count", ""}, {"buffer.fill", "buffer, place, value, count", ""},
        {"buffer.readi8", "buffer, place", ""}, {"buffer.readu8", "buffer, place", ""}, {"buffer.readi16", "buffer, place", ""},
        {"buffer.readu16", "buffer, place", ""}, {"buffer.readi32", "buffer, place", ""}, {"buffer.readu32", "buffer, place", ""},
        {"buffer.readf32", "buffer, place", ""}, {"buffer.readf64", "buffer, place", ""}, {"buffer.readstring", "buffer, place, count", ""},
        {"buffer.writei8", "buffer, place, value", ""}, {"buffer.writeu8", "buffer, place, value", ""}, {"buffer.writei16", "buffer, place, value", ""},
        {"buffer.writeu16", "buffer, place, value", ""}, {"buffer.writei32", "buffer, place, value", ""}, {"buffer.writeu32", "buffer, place, value", ""},
        {"buffer.writef32", "buffer, place, value", ""}, {"buffer.writef64", "buffer, place, value", ""}, {"buffer.writestring", "buffer, place, text, count", ""},
    };
    return kBasics;
}

// ---------------------------------------------------------------------------------------------------------------------
// All sources
// ---------------------------------------------------------------------------------------------------------------------
void ScriptIndex::update(std::span<const Source> all) {
    std::erase_if(entries_, [&](const auto& e) { return std::ranges::find(all, e.first, &Source::path) == all.end(); });
    for (const Source& source : all) {
        update(source.path, source.text);
        entries_.find(source.path)->second.screen = source.screen;
    }
}

void ScriptIndex::update(std::string_view path, std::string_view text) {
    auto it = entries_.find(path);
    if (it == entries_.end()) it = entries_.emplace(std::string(path), Entry{}).first;
    else if (it->second.text == text) return;
    it->second.text = text;
    it->second.outline = readScript(text);
}

const ScriptOutline* ScriptIndex::outline(std::string_view path) const {
    const auto it = entries_.find(path);
    return it == entries_.end() ? nullptr : &it->second.outline;
}
const std::string* ScriptIndex::text(std::string_view path) const {
    const auto it = entries_.find(path);
    return it == entries_.end() ? nullptr : &it->second.text;
}
bool ScriptIndex::screen(std::string_view path) const {
    const auto it = entries_.find(path);
    return it != entries_.end() && it->second.screen;
}

// One program is what uses each other, in any direction
std::vector<const std::string*> ScriptIndex::together(std::string_view path) const {
    std::vector<const std::string*> all;
    const auto                      first = entries_.find(path);
    if (first == entries_.end()) return all;
    all.push_back(&first->first);
    const auto uses = [&](const std::string& a, const std::string& b) {
        const std::vector<std::string>& used = entries_.find(a)->second.outline.uses;
        return std::ranges::any_of(used, [&](const std::string& u) { return scriptPath(a, u) == b; });
    };
    for (size_t i = 0; i < all.size(); ++i)
        for (const auto& [other, entry] : entries_)
            if (std::ranges::find(all, &other) == all.end() && entry.screen == first->second.screen && (uses(*all[i], other) || uses(other, *all[i])))
                all.push_back(&other);
    return all;
}

// Through names that only stand for another one, down to a table, a function or a value
ScriptIndex::Step ScriptIndex::settle(Step from, int depth) const {
    for (; from.symbol && depth < kMostSteps; ++depth) {
        if (from.symbol->table >= 0) {
            from.table = from.symbol->table;
            return from;
        }
        if (!from.symbol->module.empty()) {
            const auto it = entries_.find(scriptPath(*from.path, from.symbol->module));
            if (it == entries_.end()) return from;
            return {.path = &it->first, .entry = &it->second, .table = it->second.outline.result, .file = true};
        }
        if (from.symbol->same.empty()) return from;
        const std::vector<std::string> chain = chainOf(from.symbol->same);
        Step next = step(*from.path, *from.entry, chain, from.symbol->at, false, depth + 1);
        if (!next.symbol && next.engine.empty() && !next.file) return from; // (it names nothing that is known)
        from = std::move(next);
    }
    return from;
}

ScriptIndex::Step ScriptIndex::step(const std::string& path, const Entry& entry, std::span<const std::string> chain, size_t at, bool follow,
                                    int depth) const {
    if (chain.empty() || depth > kMostSteps) return {};
    Step here{.path = &path, .entry = &entry};
    for (const ScriptSymbol& s : entry.outline.symbols) // (the innermost is the last that is known here)
        if ((s.kind == ScriptSymbol::Kind::Local || s.kind == ScriptSymbol::Kind::Parameter) && s.name == chain[0] &&
            ((s.from <= at && at < s.to) || (s.at <= at && at <= s.at + s.name.size())))
            here.symbol = &s;
    if (!here.symbol) {
        for (const std::string* other : together(path)) {
            const auto& [name, script] = *entries_.find(*other);
            const auto it = std::ranges::find_if(script.outline.symbols, [&](const ScriptSymbol& s) { return s.kind == ScriptSymbol::Kind::Variable && s.name == chain[0]; });
            if (it == script.outline.symbols.end()) continue;
            here = {.path = &name, .entry = &script, .symbol = &*it};
            break;
        }
    }
    if (!here.symbol) {
        const std::string key = dotted(chain);
        if (scriptWord(key, false, entry.screen) || std::ranges::any_of(scriptBasics(), [&](const ScriptBasic& b) { return key == b.key; }) ||
            (chain.size() == 1 && (std::ranges::any_of(scriptWords(entry.screen), [&](const ScriptWord& w) { return !w.event && w.key.starts_with(key + "."); }) ||
                                   std::ranges::any_of(scriptBasics(), [&](const ScriptBasic& b) { return std::string_view(b.key).starts_with(key + "."); }))))
            return {.path = &path, .entry = &entry, .engine = key};
        return {};
    }
    for (size_t i = 1; i < chain.size(); ++i) {
        here = settle(std::move(here), depth);
        if (!here.engine.empty()) { // (local M = math ... M.floor)
            here.engine += "." + chain[i];
            continue;
        }
        if (here.table < 0 || !here.entry) return {};
        const ScriptSymbol* field = nullptr;
        for (const int f : here.entry->outline.tables[(size_t)here.table])
            if (here.entry->outline.symbols[(size_t)f].name == chain[i]) field = &here.entry->outline.symbols[(size_t)f];
        if (!field) return {};
        here = {.path = here.path, .entry = here.entry, .symbol = field};
    }
    return follow ? settle(std::move(here), depth) : here;
}

ScriptIndex::Found ScriptIndex::find(std::string_view path, std::span<const std::string> chain, size_t at, bool follow) const {
    const auto it = entries_.find(path);
    if (it == entries_.end()) return {};
    const Step found = step(it->first, it->second, chain, at, follow, 0);
    if (!found.engine.empty()) return {.engine = found.engine};
    if (!found.path || (!found.symbol && !found.file)) return {};
    return {.path = *found.path, .symbol = found.symbol, .file = found.file && !found.symbol};
}

ScriptIndex::Found ScriptIndex::findAt(std::string_view path, size_t at) const {
    const auto it = entries_.find(path);
    if (it == entries_.end()) return {};
    const std::string& text = it->second.text;
    at = std::min(at, text.size());
    size_t end = at;
    ScriptPlace place = scriptPlace(text, at);
    if (place.in == ScriptPlace::In::Text) { // use "PATH", call("PATH", trigger("NAME"
        end = std::min(text.find_first_of("\"'`\n", at), text.size());
        const std::string named = text.substr(place.from, end - place.from);
        if (place.call.value != 0 || place.call.inTable) return {};
        if (place.call.callee == "use" || place.call.callee == "call") return {.path = scriptPath(it->first, named), .file = true};
        const bool trigger = place.call.callee == "trigger" || place.call.callee == "export", variable = place.call.callee == "var";
        for (const std::string* other : together(path))
            for (const ScriptSymbol& s : entries_.find(*other)->second.outline.symbols)
                if (((trigger && s.kind == ScriptSymbol::Kind::Export) || (variable && s.kind == ScriptSymbol::Kind::Variable)) && s.name == named)
                    return {.path = *other, .symbol = &s};
        return {};
    }
    if (place.in != ScriptPlace::In::Code) return {};
    while (end < text.size() && isWord(text[end])) ++end;
    if (end == place.from) return {};
    std::vector<std::string> chain = place.chain;
    chain.push_back(text.substr(place.from, end - place.from));
    if (place.chain.empty() && place.from > 0 && text[place.from - 1] == '.') return {};
    // The name of a parameter or a field where it is made: it is the definition itself
    for (const ScriptSymbol& s : it->second.outline.symbols)
        if (s.at == place.from && s.name == chain.back() && s.same.empty() && s.module.empty()) return {.path = it->first, .symbol = &s};
    return find(path, chain, place.from);
}

std::vector<ScriptChoice> ScriptIndex::choices(std::string_view path, const ScriptPlace& place, size_t caret, bool wanted,
                                               const ScriptSurroundings& around) const {
    using Kind = ScriptChoice::Kind;
    std::vector<ScriptChoice> list;
    const auto                it = entries_.find(path);
    if (it == entries_.end() || place.in == ScriptPlace::In::Comment || place.in == ScriptPlace::In::Number || (place.names && !wanted)) return list;
    const auto& [own, entry] = *it;
    const std::string& text = entry.text;
    const bool open = caret < text.size() && text[caret] == '('; // (the brackets are there already)
    const auto offer = [&](ScriptChoice choice) {
        const int fit = fits(place.word, choice.label);
        if (fit < 0) return;
        if (choice.insert.empty()) choice.insert = choice.label;
        choice.rank += choice.insert == place.word ? -200 : fit * 100; // (first what stands there already)
        list.push_back(std::move(choice));
    };
    const auto finish = [&]() -> std::vector<ScriptChoice>& {
        std::ranges::stable_sort(list, [](const ScriptChoice& a, const ScriptChoice& b) {
            return a.rank != b.rank ? a.rank < b.rank : std::ranges::lexicographical_compare(a.label, b.label, {}, lower, lower);
        });
        const auto again = std::ranges::unique(list, {}, [](const ScriptChoice& c) { return std::pair(c.label, c.values); });
        list.erase(again.begin(), again.end());
        return list;
    };
    // name(|) with the caret inside where it takes something
    const auto brackets = [&](ScriptChoice& c, bool takes) {
        if (open) return;
        c.insert = c.label + "()";
        c.back = takes ? 1 : 0;
    };
    const auto offerSymbol = [&](const std::string& in, const ScriptSymbol& s, int rank) {
        if (s.name.empty()) return;
        const std::string chain[] = {s.name};
        ScriptChoice      c{.kind = s.kind == ScriptSymbol::Kind::Field ? Kind::Field : s.kind == ScriptSymbol::Kind::Variable ? Kind::Variable : Kind::Local,
                            .label = s.name, .values = s.values, .help = s.help, .rank = rank};
        bool              function = s.function;
        if (!s.same.empty() || !s.module.empty()) { // what it stands for says more
            const auto e = entries_.find(in);
            const Step target = settle({.path = &e->first, .entry = &e->second, .symbol = &s}, 0);
            if (target.symbol && target.symbol != &s) {
                function = target.symbol->function;
                c.values = target.symbol->values;
                if (c.help.empty()) c.help = target.symbol->help;
            } else if (!target.engine.empty()) {
                if (const ScriptWord* word = scriptWord(target.engine, false, entry.screen)) {
                    c.node = word->def;
                    c.values = word->line.substr(std::min(word->line.find('(') + 1, word->line.size()));
                    c.values = c.values.substr(0, c.values.find(')'));
                    function = true;
                } else if (const auto b = std::ranges::find_if(scriptBasics(), [&](const ScriptBasic& one) { return target.engine == one.key; }); b != scriptBasics().end()) {
                    function = b->values != nullptr;
                    c.values = b->values ? b->values : "";
                }
            }
        }
        if (function) c.kind = Kind::Function, brackets(c, !c.values.empty());
        offer(std::move(c));
    };
    const auto wordChoice = [&](const ScriptWord& word, std::string label, int rank) {
        ScriptChoice c{.kind = Kind::Engine, .label = std::move(label), .node = word.def, .rank = rank};
        const size_t first = word.line.find('(');
        c.values = word.line.substr(first + 1, word.line.rfind(')') - first - 1);
        brackets(c, !word.def->in.empty());
        if (!open && word.def->in.size() > 5) c.insert = c.label + "({  })", c.back = 3; // (many values: by their names)
        return c;
    };

    // --- Inside a text: what the value it is can name ---
    if (place.in == ScriptPlace::In::Text) {
        const ScriptCall& call = place.call;
        const auto        names = [&](const std::vector<std::string>& all, Kind kind = Kind::Text) {
            for (const std::string& name : all)
                if (!name.empty()) offer({.kind = kind, .label = name});
        };
        if (call.callee == "on" && !call.inTable) {
            if (call.value != 0) return list;
            for (const ScriptWord& word : scriptWords(entry.screen)) {
                if (!word.event) continue;
                ScriptChoice c{.kind = Kind::Event, .label = word.key, .node = word.def};
                for (const PinDef& pin : word.def->out) c.values += (c.values.empty() ? "" : ", ") + std::string(pin.key);
                // The whole rule, where nothing but the end of the text stands behind it
                const std::string_view rest = std::string_view(text).substr(caret, text.find('\n', caret) - caret);
                if (trimmed(rest).empty() || trimmed(rest) == "\"" || trimmed(rest) == "\")") {
                    c.insert = c.label + text[place.from - 1] + ", function(" + c.values + ")\n    \nend)";
                    c.back = 5;
                }
                offer(std::move(c));
            }
            return finish();
        }
        if (call.callee == "use" || call.callee == "call") {
            if (call.value == 0 && !call.inTable) names(around.paths);
            return finish();
        }
        if (call.callee == "trigger" && call.value == 0) {
            for (const auto& [name, values] : around.events) offer({.kind = Kind::Event, .label = name, .values = values});
            for (const std::string* other : together(own))
                for (const ScriptSymbol& s : entries_.find(*other)->second.outline.symbols)
                    if (s.kind == ScriptSymbol::Kind::Export) offer({.kind = Kind::Function, .label = s.name, .values = s.values, .help = s.help});
            return finish();
        }
        if (call.callee == "var") {
            names(around.variables, Kind::Variable);
            return finish();
        }
        const NodeDef* def = nullptr;
        size_t         pin = (size_t)call.value;
        if (call.callee == "on") { // the filters of an event
            if (const ScriptWord* event = scriptWord(call.first, true, entry.screen)) def = event->def;
        } else if (!call.callee.empty()) {
            const std::vector<std::string> chain = chainOf(call.callee);
            const Step                     target = step(own, entry, chain, call.at, true, 0);
            if (const ScriptWord* word = scriptWord(target.engine, false, entry.screen)) def = word->def;
        }
        if (def && (call.byName || call.callee == "on")) {
            const auto named = std::ranges::find_if(def->in, [&](const PinDef& p) { return call.key == p.key; });
            pin = (size_t)(named - def->in.begin());
        } else if (call.inTable) {
            def = nullptr;
        }
        if (def && pin < def->in.size() && around.names) names(around.names(def, pin, call.first));
        else if (around.names && place.word.size() >= 2) names(around.names(nullptr, 0, {}));
        return finish();
    }

    // --- Behind a point: the fields of what stands before it ---
    if (!place.chain.empty()) {
        Step owner = step(own, entry, place.chain, place.from, true, 0);
        if (!owner.engine.empty()) {
            const std::string library = owner.engine + ".";
            for (const ScriptWord& word : scriptWords(entry.screen))
                if (!word.event && word.key.starts_with(library)) offer(wordChoice(word, word.key.substr(library.size()), 0));
            for (const ScriptBasic& b : scriptBasics())
                if (std::string_view(b.key).starts_with(library)) {
                    ScriptChoice c{.kind = b.values ? Kind::Engine : Kind::Value, .label = b.key + library.size(), .values = b.values ? b.values : "", .help = b.help};
                    if (b.values) brackets(c, *b.values != 0);
                    offer(std::move(c));
                }
        } else if (owner.entry && owner.table >= 0) {
            for (const int f : owner.entry->outline.tables[(size_t)owner.table]) offerSymbol(*owner.path, owner.entry->outline.symbols[(size_t)f], 0);
        }
        return finish();
    }
    const bool named = place.call.byName || (place.call.inTable && place.call.callee == "on"); // (the filters of an event)
    if (!wanted && place.word.empty() && !(named && place.call.key.empty())) return list;

    // --- f({ |: the names of the values ---
    const auto valuesByName = [&](const NodeDef& def, const std::vector<PinDef>& pins) {
        for (const PinDef& pin : pins)
            offer({.kind = Kind::Value, .label = pin.key, .insert = std::string(pin.key) + " = ", .values = plainText(pinTypeName(pin.type)), .node = &def, .rank = -50});
    };
    if (place.call.inTable && place.call.key.empty()) {
        if (place.call.callee == "on") {
            if (const ScriptWord* event = scriptWord(place.call.first, true, entry.screen)) valuesByName(*event->def, event->def->in);
        } else if (place.call.byName) {
            const Step target = step(own, entry, chainOf(place.call.callee), place.call.at, true, 0);
            if (const ScriptWord* word = scriptWord(target.engine, false, entry.screen)) valuesByName(*word->def, word->def->in);
        }
        if (place.word.empty()) return finish();
    }

    // --- A name: locals, variables, libraries, words, and functions of the engine by their last part ---
    std::unordered_map<std::string_view, const ScriptSymbol*> known; // (the innermost hides the others)
    for (const ScriptSymbol& s : entry.outline.symbols)
        if ((s.kind == ScriptSymbol::Kind::Local || s.kind == ScriptSymbol::Kind::Parameter) && s.from <= place.from && place.from < s.to) known[s.name] = &s;
    for (const auto& [name, symbol] : known) offerSymbol(own, *symbol, 0);
    for (const std::string* other : together(own))
        for (const ScriptSymbol& s : entries_.find(*other)->second.outline.symbols)
            if (s.kind == ScriptSymbol::Kind::Variable && !known.contains(s.name)) offerSymbol(*other, s, 10);
    for (const std::string& name : around.variables)
        if (!known.contains(name)) offer({.kind = Kind::Variable, .label = name, .rank = 11});
    static constexpr std::string_view kWords[] = {"and", "break", "continue", "do", "else", "elseif", "end", "false", "for", "function", "if", "in",
                                                  "local", "nil", "not", "or", "repeat", "return", "then", "true", "until", "while"};
    for (const std::string_view word : kWords)
        offer({.kind = Kind::Word, .label = std::string(word), .rank = 20});
    std::vector<std::string> libraries;
    const auto               library = [&](std::string_view key) {
        const std::string name(key.substr(0, key.find('.')));
        if (key.find('.') != std::string_view::npos && std::ranges::find(libraries, name) == libraries.end()) libraries.push_back(name);
    };
    for (const ScriptWord& word : scriptWords(entry.screen))
        if (!word.event) library(word.key);
    for (const ScriptBasic& b : scriptBasics()) library(b.key);
    for (const std::string& name : libraries)
        if (!known.contains(name)) offer({.kind = Kind::Library, .label = name, .insert = name, .rank = 21});
    for (const ScriptBasic& b : scriptBasics()) {
        const std::string_view key = b.key;
        if (key.find('.') != std::string_view::npos || known.contains(key) || (key == "players" && entry.screen)) continue;
        ScriptChoice c{.kind = Kind::Engine, .label = b.key, .values = b.values, .help = b.help, .rank = 22};
        brackets(c, *b.values != 0);
        const bool text = key == "on" || key == "var" || key == "use" || key == "call" || key == "trigger" || key == "export";
        if (text && !open) c.insert = key == "var" || key == "use" ? c.label + " \"\"" : c.label + "(\"\")", c.back = key == "var" || key == "use" ? 1 : 2;
        offer(std::move(c));
    }
    if (place.word.size() >= 3)
        for (const ScriptWord& word : scriptWords(entry.screen)) {
            if (word.event) continue;
            const std::string_view last = std::string_view(word.key).substr(word.key.find('.') + 1);
            if (fits(place.word, last) != 0 && fits(place.word, last) != 1) continue;
            ScriptChoice c = wordChoice(word, word.key, 60);
            list.push_back(std::move(c));
        }
    return finish();
}

std::vector<size_t> placesOf(std::string_view text, const TextSearch& search) {
    std::vector<size_t> places;
    const std::string&  what = search.what;
    if (what.empty()) return places;
    // The second byte of a letter such as "Ü" in UTF-8 (after 0xC3) differs from the one of "ü" by the same 32
    const auto small = [](const char& c, const char* begin) {
        const auto byte = (unsigned char)c;
        const bool accented = byte >= 0x80 && byte <= 0x9E && byte != 0x97 && &c != begin && (unsigned char)(&c)[-1] == 0xC3;
        return accented ? (char)(byte + 32) : lower(c);
    };
    const auto same = [&](const char& a, const char& b) {
        return search.matchCase ? a == b : small(a, text.data()) == small(b, what.data());
    };
    // (only at the ends that are part of a name themselves: "(" has no name beside it)
    const bool first = search.words && isWord(what.front()), last = search.words && isWord(what.back());
    for (auto from = text.begin();;) {
        const auto found = std::search(from, text.end(), what.begin(), what.end(), same);
        if (found == text.end()) return places;
        const size_t at = (size_t)(found - text.begin()), after = at + what.size();
        const bool   inside = (first && at > 0 && isWord(text[at - 1])) || (last && after < text.size() && isWord(text[after]));
        if (!inside) places.push_back(at);
        from = found + (inside ? 1 : (std::ptrdiff_t)what.size());
    }
}

std::vector<ScriptIndex::Hit> ScriptIndex::search(const TextSearch& search, size_t most) const {
    std::vector<Hit> hits;
    for (const auto& [path, entry] : entries_) {
        const std::string_view all = entry.text;
        size_t                 begin = 0;
        int                    line = 0;
        for (const size_t at : placesOf(all, search)) {
            for (size_t end; (end = all.find('\n', begin)) < at; begin = end + 1) ++line;
            if (!hits.empty() && hits.back().path == path && hits.back().line == line) {
                ++hits.back().places;
                continue;
            }
            if (hits.size() >= most) return hits;
            const std::string_view own = all.substr(begin, std::min(all.find('\n', begin), all.size()) - begin);
            hits.push_back({path, line, (int)(at - begin), 1, std::string(trimmed(own))});
        }
    }
    return hits;
}
