#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Texts the player sees, in the chosen language.
//
// In the source every displayed text stands in English and is at the same time its key:
//     ui.button(tr("Save"), ...)                      -> "Speichern" in German
//     trf("{} of {} players", ready, count)           -> pattern translated, then filled in like std::format
// A language is one file (assets/lang/de.txt, format there): "English" = "Translation". What a language does not
// translate stays English. German is embedded in the program; further files lie in the folder lang next to the
// program (lang/fr.txt ...) – a file of the same name replaces the embedded one. tools/lang.py lists what is missing.
//
// Same English text, different meaning: append a context after "##" – tr("Open##adjective"). The context is part of
// the key and is cut off when the text is shown untranslated.
//
// Tables (items, nodes, levels of a setting ...) hold the English text marked with trKey("...") and are translated
// where they are displayed: tr(def.name). The mark does nothing at run time; tools/lang.py finds the keys by it.
//
// Only the client translates (game and editor, main thread). The server never calls tr() – it does not know the
// languages of the players and, when hosted, runs in a second thread next to the game. What it tells the players it
// sends as packed text (packText): English pattern plus values. The client shows it with trText(), the server's own log
// with plainText(). Shared code that reports a problem to the player (rules, WorldStore, Socket) does the same.
//
// Performance: tr() is one lookup in a hash table (~30 ns); the immediate-mode UI calls it a few hundred times per
// frame. Do not call it per vertex or per particle.
//
// The HUD font only knows Latin-1 (0x20–0xFF): languages with other characters need a larger font atlas first.

// Marks a text in a table that is translated only when displayed
constexpr const char* trKey(const char* english) { return english; }

// The text in the chosen language (the English one without its context if there is no translation). The reference
// stays valid until the language has changed twice – do not keep it beyond the frame.
const std::string& tr(std::string_view english);

namespace text_detail {
std::string formatTranslated(std::string_view english, std::format_args args);
std::string packValues(std::string_view english, std::initializer_list<std::string> values);
template <class T>
std::string packValue(const T& value) {
    return std::format("{}", value);
}
} // namespace text_detail

// Like std::format with the translated pattern. A translation may reorder the values: "{1} of {0}". If the pattern of
// a language does not fit the values, the English one applies.
template <class... Args>
std::string trf(std::string_view english, const Args&... args) {
    return text_detail::formatTranslated(english, std::make_format_args(args...));
}

// Text that depends on a count: one for exactly 1, otherwise many; the count is the first value of the pattern
// ("{} player" / "{} players"). Languages with more forms than these two are not covered yet.
template <class... Args>
std::string trn(std::string_view one, std::string_view many, long long count, const Args&... args) {
    return trf(count == 1 ? one : many, count, args...);
}

// A value of a packed text that is itself a text to translate (name of an item, of a pin type ...)
struct TrArg {
    std::string_view english;
};
namespace text_detail {
std::string packValue(const TrArg& value);
}

// Packed text: English pattern with the placeholders "{}" (in order) or "{0}", "{1}" ... and its values, to be
// translated later by someone else. Values are written as std::format("{}", value) would; format them yourself
// beforehand if they need more ("{:.1f}" does not work in the pattern).
template <class... Args>
std::string packText(std::string_view english, const Args&... args) {
    return text_detail::packValues(english, {text_detail::packValue(args)...});
}
// Translate and fill in a packed text. A plain text (no values) is translated as a whole, an unknown one stays as is.
std::string trText(std::string_view packed);
// Fill in without translating: English, for logs and the console of the server
std::string plainText(std::string_view packed);

// Things of a project that come from a package are named "@PACKAGE/NAME" (logic/Project.h Project::packages); players
// read the name alone. Whatever shows the name of a template takes this
inline constexpr char kPackageMark = '@';
constexpr std::string_view shownName(std::string_view name) {
    const size_t slash = name.find('/');
    return name.starts_with(kPackageMark) && slash != std::string_view::npos ? name.substr(slash + 1) : name;
}

// --- Words of a project ---
// A project may say a text of the engine, or of the screen runes of a package it uses, in its own words while it is
// played, in every place the text is shown (project.txt: text "You have fallen" "Out of the race"); "" = say nothing:
// whoever shows it leaves its place out. A text with values keeps their placeholders ("{1} s left"). They come before
// the language; what they are called in other languages the project says itself (its lang/CODE.txt)
struct ProjectText {
    std::string english;                                    // the text as it is, with its context after "##"
    std::string text;                                       // what the project says instead
    std::vector<std::pair<std::string, std::string>> names; // ... in other languages: code, text (packed styles only)
    bool operator==(const ProjectText&) const = default;
};
// Those of the project played from now on (none: {})
void setProjectTexts(std::vector<ProjectText> texts);
// What the project says instead of this text, in the current language (nullptr: nothing of its own). tr() asks this
// itself; for texts that do not go through it (those of a screen rune)
const std::string* projectWords(std::string_view english);
// English text without its context ("Open##adjective" -> "Open"): what a language without a translation shows
std::string_view withoutContext(std::string_view english);
// Counts up when other words apply: whoever keeps translated texts makes them anew
uint32_t projectTextsRevision();
// A match played inside the editor: only the picture of the game speaks the words of the project, not the editor
void showProjectTexts(bool shown);
// Whether the engine has this text (it stands in the embedded language file). Not per frame: a lookup in a table
// that is read once
bool isEngineText(std::string_view english);

// --- Languages ---
struct Language {
    std::string code; // "en", "de", ... = name of the file without ".txt"
    std::string name; // in the language itself: "English", "Deutsch"
};
// English first (built in), then the embedded and the found ones by code
const std::vector<Language>& languages();
// Unknown code: English
void               setLanguage(std::string_view code);
const std::string& currentLanguage(); // code
// Language at program start: the one from the command line (--lang); otherwise in test runs English, so scripts
// (--ui clicks by label) and outputs read the same on every machine; otherwise the saved one; otherwise the system's,
// if there is a file for it. Empty = not given.
void chooseStartLanguage(std::string_view commandLine, std::string_view saved, bool testRun);
// English texts asked for since the last setLanguage that the language does not translate (test runs list them)
std::vector<std::string> untranslatedTexts();
// Test runs: list them in the log ("Language "de": N texts without translation")
void logUntranslatedTexts();
