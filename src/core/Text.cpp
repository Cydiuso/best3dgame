#include "core/Text.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <utility>

#include "core/Log.h"
#include "core/System.h"

namespace {

// Embedded language files (cmake/EmbedText.cmake)
const unsigned char kGerman[] = {
#include "lang-de.txt.inc"
};

constexpr char kValueSeparator = '\x1F'; // packed text: between pattern and values
constexpr char kTranslateMark = '\x1E';  // packed text: this value is itself a text to translate (TrArg)

struct StringHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
};
using Table = std::unordered_map<std::string, std::string, StringHash, std::equal_to<>>;

struct State {
    std::vector<Language> languages;
    std::vector<std::string> sources; // text of the file per language (English: empty)
    std::string           current = "en";
    Table                 table;      // English -> text of the current language
    Table                 fallbacks;  // English -> English without context, for keys the language does not have
    // The tables of the language before: tr() hands out references, and a menu that switches the language in the
    // middle of a frame still holds some of them until the frame is drawn
    Table                 retiredTable, retiredFallbacks;
    bool                  scanned = false;
    // Words of the project that is played: as they came, and the text in the current language by the English one of the
    // engine (empty without such words: tr() asks for them only then). The ones before stay as retiredTable does
    std::vector<ProjectText> projectTexts;
    Table                    projectTable, retiredProjectTable;
    bool                     projectShown = true;
    uint32_t                 projectRevision = 0;
};

State& state() {
    static State s;
    return s;
}

// "…" with the escapes \" \\ \n, from position pos (at the opening quote). False if it does not end.
bool readQuoted(std::string_view line, size_t& pos, std::string& out) {
    if (pos >= line.size() || line[pos] != '"') return false;
    out.clear();
    for (++pos; pos < line.size(); ++pos) {
        const char c = line[pos];
        if (c == '"') {
            ++pos;
            return true;
        }
        if (c == '\\' && pos + 1 < line.size()) {
            const char next = line[++pos];
            out += next == 'n' ? '\n' : next;
        } else {
            out += c;
        }
    }
    return false;
}

void skipSpaces(std::string_view line, size_t& pos) {
    while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
}

// File of a language: lines "English" = "Translation", plus once: language "Name". "#" begins a comment line.
// name: only the name is wanted (table == nullptr) or filled in as well
void parseLanguage(std::string_view code, const std::string& content, std::string* name, Table* table) {
    std::istringstream in(content);
    int                lineNumber = 0;
    for (std::string line; std::getline(in, line);) {
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        size_t pos = 0;
        skipSpaces(line, pos);
        if (pos >= line.size() || line[pos] == '#') continue;
        std::string key, value;
        if (line.compare(pos, 9, "language ") == 0) {
            pos += 9;
            skipSpaces(line, pos);
            if (readQuoted(line, pos, value) && name) *name = value;
            continue;
        }
        if (!table) continue;
        bool ok = readQuoted(line, pos, key);
        skipSpaces(line, pos);
        ok = ok && pos < line.size() && line[pos] == '=';
        ++pos;
        skipSpaces(line, pos);
        ok = ok && readQuoted(line, pos, value);
        if (!ok) {
            logInfo("Language \"{}\": line {} is not of the form \"English\" = \"Translation\"", code, lineNumber);
            continue;
        }
        if (!value.empty()) (*table)[key] = value; // empty = not translated yet (tools/lang.py writes such lines)
    }
}

void addSource(State& s, std::string code, std::string content) {
    std::string name = code;
    parseLanguage(code, content, &name, nullptr);
    for (size_t i = 0; i < s.languages.size(); ++i) {
        if (s.languages[i].code != code) continue;
        s.languages[i].name = name; // a file next to the program replaces the embedded one
        s.sources[i] = std::move(content);
        return;
    }
    s.languages.push_back({code, name});
    s.sources.push_back(std::move(content));
}

// Once: the built-in languages and the files in the folder lang next to the program
void scan(State& s) {
    if (s.scanned) return;
    s.scanned = true;
    s.languages.push_back({"en", "English"});
    s.sources.push_back({});
    addSource(s, "de", reinterpret_cast<const char*>(kGerman));
    std::error_code                  ec;
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(executableDir() / "lang", ec))
        if (entry.path().extension() == ".txt") files.push_back(entry.path());
    std::sort(files.begin(), files.end());
    for (const auto& file : files) {
        std::ifstream      in(file, std::ios::binary);
        std::ostringstream content;
        content << in.rdbuf();
        addSource(s, file.stem().string(), content.str());
    }
}

// English text without its context ("Open##adjective" -> "Open")
std::string_view withoutContext(std::string_view english) {
    const size_t at = english.find("##");
    return at == std::string_view::npos ? english : english.substr(0, at);
}

// Pattern with "{}" (in order) and "{N}" filled in from values; "{{" and "}}" are braces. Unknown stays as it is.
std::string fill(std::string_view pattern, const std::vector<std::string>& values) {
    std::string out;
    size_t      next = 0;
    for (size_t i = 0; i < pattern.size(); ++i) {
        const char c = pattern[i];
        if ((c == '{' || c == '}') && i + 1 < pattern.size() && pattern[i + 1] == c) {
            out += c;
            ++i;
            continue;
        }
        if (c != '{') {
            out += c;
            continue;
        }
        const size_t end = pattern.find('}', i);
        if (end == std::string_view::npos) {
            out += pattern.substr(i);
            break;
        }
        const std::string_view inside = pattern.substr(i + 1, end - i - 1);
        size_t                 index = next;
        if (!inside.empty() && std::all_of(inside.begin(), inside.end(), [](char d) { return d >= '0' && d <= '9'; }))
            index = (size_t)std::stoul(std::string(inside));
        else ++next;
        if (index < values.size()) out += values[index];
        else out += pattern.substr(i, end - i + 1);
        i = end;
    }
    return out;
}

// Packed text -> pattern and values (translated where marked, if translate)
std::string unpack(std::string_view packed, bool translate) {
    const size_t first = packed.find(kValueSeparator);
    if (first == std::string_view::npos)
        return std::string(translate ? std::string_view(tr(packed)) : withoutContext(packed));
    const std::string_view   pattern = packed.substr(0, first);
    std::vector<std::string> values;
    for (size_t pos = first + 1; pos <= packed.size();) {
        size_t end = packed.find(kValueSeparator, pos);
        if (end == std::string_view::npos) end = packed.size();
        std::string_view value = packed.substr(pos, end - pos);
        if (!value.empty() && value[0] == kTranslateMark) {
            value.remove_prefix(1);
            values.emplace_back(translate ? std::string_view(tr(value)) : withoutContext(value));
        } else {
            values.emplace_back(value);
        }
        pos = end + 1;
    }
    return fill(translate ? std::string_view(tr(pattern)) : withoutContext(pattern), values);
}

// Whether the placeholders of a text ask for short things only: the words of a project may come from a foreign server,
// and a width like in "{:2000000000}" would fill the memory
bool shortPlaceholders(std::string_view text) {
    bool   inside = false;
    size_t digits = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (!inside) {
            if (c != '{') continue;
            if (i + 1 < text.size() && text[i + 1] == '{') ++i; // "{{" is a brace to show
            else inside = true;
            digits = 0;
        } else if (c == '{') {
            return false; // a width out of another value
        } else if (c == '}') {
            inside = false;
        } else {
            digits = c >= '0' && c <= '9' ? digits + 1 : 0;
            if (digits > 2) return false;
        }
    }
    return true;
}

void readProjectTexts(State& s) {
    ++s.projectRevision;
    s.retiredProjectTable = std::exchange(s.projectTable, {});
    for (const ProjectText& t : s.projectTexts) {
        const auto name = std::ranges::find(t.names, s.current, &std::pair<std::string, std::string>::first);
        const std::string& own = name == t.names.end() ? t.text : name->second;
        if (shortPlaceholders(own)) s.projectTable[t.english] = own; // (otherwise the engine's words stay)
    }
}

// The text in the language, without what a project says
const std::string& languageText(State& s, std::string_view english) {
    if (const auto it = s.table.find(english); it != s.table.end()) return it->second;
    if (const auto it = s.fallbacks.find(english); it != s.fallbacks.end()) return it->second;
    return s.fallbacks.emplace(std::string(english), std::string(withoutContext(english))).first->second;
}

} // namespace

const std::string* projectWords(std::string_view english) {
    const State& s = state();
    if (s.projectTable.empty() || !s.projectShown) return nullptr;
    const auto it = s.projectTable.find(english);
    return it == s.projectTable.end() ? nullptr : &it->second;
}

const std::string& tr(std::string_view english) {
    static const std::string empty;
    if (english.empty()) return empty;
    if (const std::string* own = projectWords(english)) return *own;
    return languageText(state(), english);
}

void setProjectTexts(std::vector<ProjectText> texts) {
    State& s = state();
    if (texts == s.projectTexts) return;
    s.projectTexts = std::move(texts);
    readProjectTexts(s);
}

uint32_t projectTextsRevision() { return state().projectRevision; }

void showProjectTexts(bool shown) { state().projectShown = shown; }

bool isEngineText(std::string_view english) {
    // (every text of the source stands in the embedded language file: tools/lang.py checks it)
    static const Table known = [] {
        Table table;
        parseLanguage("de", reinterpret_cast<const char*>(kGerman), nullptr, &table);
        return table;
    }();
    return known.contains(english);
}

std::string text_detail::formatTranslated(std::string_view english, std::format_args args) {
    if (const std::string* own = projectWords(english)) {
        try {
            return std::vformat(*own, args);
        } catch (const std::format_error&) { // placeholders the text does not have: the engine's own words
        }
    }
    try {
        return std::vformat(languageText(state(), english), args);
    } catch (const std::format_error&) {
        // The translated pattern does not fit the values (wrong placeholder in the language file)
        return std::vformat(withoutContext(english), args);
    }
}

std::string text_detail::packValues(std::string_view english, std::initializer_list<std::string> values) {
    std::string packed(english);
    for (const std::string& value : values) {
        packed += kValueSeparator;
        packed += value;
    }
    return packed;
}

std::string text_detail::packValue(const TrArg& value) { return kTranslateMark + std::string(value.english); }

std::string trText(std::string_view packed) { return unpack(packed, true); }
std::string plainText(std::string_view packed) { return unpack(packed, false); }

const std::vector<Language>& languages() {
    State& s = state();
    scan(s);
    return s.languages;
}

void setLanguage(std::string_view code) {
    State& s = state();
    scan(s);
    s.retiredTable = std::move(s.table);
    s.retiredFallbacks = std::move(s.fallbacks);
    s.table.clear();
    s.fallbacks.clear();
    s.current = "en";
    for (size_t i = 0; i < s.languages.size(); ++i) {
        if (s.languages[i].code != code) continue;
        s.current = s.languages[i].code;
        parseLanguage(s.current, s.sources[i], nullptr, &s.table);
        break;
    }
    readProjectTexts(s);
}

const std::string& currentLanguage() { return state().current; }

void logUntranslatedTexts() {
    if (currentLanguage() == "en") return;
    const std::vector<std::string> missing = untranslatedTexts();
    logInfo("Language \"{}\": {} texts without translation", currentLanguage(), missing.size());
    for (const std::string& text : missing) logInfo("  \"{}\"", text);
}

void chooseStartLanguage(std::string_view commandLine, std::string_view saved, bool testRun) {
    if (!commandLine.empty()) setLanguage(commandLine);
    else if (testRun) setLanguage("en");
    else if (!saved.empty()) setLanguage(saved);
    else setLanguage(systemLanguage());
}

std::vector<std::string> untranslatedTexts() {
    const State& s = state();
    std::vector<std::string> keys;
    if (s.current == "en") return keys;
    for (const auto& [key, value] : s.fallbacks) keys.push_back(key);
    std::sort(keys.begin(), keys.end());
    return keys;
}
