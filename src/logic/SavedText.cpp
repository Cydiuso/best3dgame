#include "logic/SavedText.h"

#include <algorithm>
#include <iterator>
#include <list>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "core/Log.h"
#include "logic/LogicGraph.h" // splitLine, quoteText

namespace {
// ---------------------------------------------------------------------------------------------------------------------
// The lines of the formats
// ---------------------------------------------------------------------------------------------------------------------
enum class Format { Project, Templates, Rune, Language, Raw }; // (Raw: a script, a prefab - no lines with a key)

Format formatOf(std::string_view path) {
    if (path == "project.txt") return Format::Project;
    if (path == "templates.txt") return Format::Templates;
    if (path.ends_with(".rune")) return Format::Rune;
    if (path.starts_with("lang/")) return Format::Language;
    return Format::Raw;
}

// What tells a line from the others of its keyword: the words at these places. level: 0 = stands on its own, 1 and 2 =
// belongs to the line of the level above it. opens: lines may belong to it. Keywords that are not here stand once
struct LineRule {
    std::string_view keyword;
    size_t           names[2] = {0, 0};
    int              level = 0;
    bool             opens = false;
};
constexpr LineRule kTemplateLines[] = {{"type", {1}, 0, true},     {"field", {1}, 1, true}, {"option", {1}, 2}, {"share", {}, 2}, {"listed", {}, 2},
                                       {"template", {1}, 0, true}, {"replaces", {}, 1},     {"property", {1}, 1}};
constexpr LineRule kProjectLines[] = {{"phase", {1}}, {"setting", {1}}, {"key", {1}},          {"text", {1}}, {"rune", {1}},
                                      {"use", {1}},   {"asset", {1}},   {"scene-folder", {1}}, {"rule", {1}}, {"template-folder", {1}}};
constexpr LineRule kRuneLines[] = {{"use", {1}},      {"variable", {1}}, {"node", {1}},   {"comment", {1}},
                                   {"value", {1, 2}}, {"flow", {1, 2}},  {"data", {3, 4}}, // (an input has one source)
                                   {"action", {1}},   {"rule", {1}},     {"vital", {1}},  {"no", {1}}};

struct Line {
    std::string              text; // as in the file, without the end of the line
    std::string              end;  // "\n", "\r\n" or nothing (the last one)
    std::vector<std::string> words; // empty: a comment, a blank line or one nobody knows - it only stays where it is
    std::string              keyword, parent, key; // key: unique in the file, begins with that of the line it belongs to
    int                      level = 0;
    bool                     opens = false;
    bool                     removed = false;

    bool isRecord() const { return !words.empty(); }
    bool isBlank() const { return text.find_first_not_of(" \t\r") == std::string::npos; }
    bool isComment() const { return !isRecord() && !isBlank(); }
};
using Lines = std::list<Line>; // (lines are put in and moved while others are remembered)

constexpr char kInside = '\x01', kNamed = '\x02', kAgain = '\x03'; // in keys: between levels, before a name, before a count

void readKey(Format format, Line& line) {
    std::vector<std::string>& w = line.words;
    if (w.empty() || w[0].starts_with('#')) return w.clear();
    if (format == Format::Language) { // "English" = "Translation"
        if (w.size() != 3 || w[1] != "=") return w.clear();
        line.key = w[0];
        return;
    }
    line.keyword = format == Format::Project && w[0] == "hud" ? "screen" : w[0]; // (its older name)
    LineRule rule{line.keyword};
    for (const LineRule& known : format == Format::Templates ? std::span<const LineRule>(kTemplateLines)
                                 : format == Format::Project ? std::span<const LineRule>(kProjectLines)
                                                             : std::span<const LineRule>(kRuneLines))
        if (known.keyword == line.keyword) rule = known;
    if (format == Format::Project && line.keyword == "game") { // game title TEXT, but: game without FILE (any number)
        rule.names[0] = 1;
        if (w.size() > 2 && w[1] == "without") rule.names[1] = 2;
    }
    line.level = rule.level;
    line.opens = rule.opens;
    line.key = line.keyword;
    for (const size_t at : rule.names)
        if (at > 0) line.key += kNamed + (at < w.size() ? w[at] : std::string());
}

template <typename List = std::vector<Line>>
List readLines(Format format, std::string_view text) {
    List lines;
    std::string open[3]; // the key of the last line of every level
    std::unordered_map<std::string, int> count;
    for (size_t pos = 0; pos < text.size();) {
        const size_t found = text.find('\n', pos);
        size_t       stop = std::min(found, text.size());
        const size_t next = found == std::string_view::npos ? text.size() : found + 1;
        if (stop > pos && found != std::string_view::npos && text[stop - 1] == '\r') --stop;
        Line line;
        line.text = text.substr(pos, stop - pos);
        line.end = text.substr(stop, next - stop);
        line.words = splitLine(line.text);
        pos = next;
        readKey(format, line);
        if (line.isRecord()) {
            if (line.level > 0) line.parent = open[line.level - 1];
            if (!line.parent.empty()) line.key = line.parent + kInside + line.key;
            if (const int n = ++count[line.key]; n > 1) line.key += kAgain + std::to_string(n);
            open[line.level] = line.key;
        }
        lines.push_back(std::move(line));
    }
    return lines;
}

bool belongsTo(const std::string& key, const std::string& section) {
    return key.size() > section.size() && key[section.size()] == kInside && key.starts_with(section);
}

// ---------------------------------------------------------------------------------------------------------------------
// The words of a line as they are written
// ---------------------------------------------------------------------------------------------------------------------
struct WrittenWord {
    size_t begin = 0, end = 0; // with its quotes
    bool   quoted = false;
};
std::vector<WrittenWord> writtenWords(std::string_view line) { // (the same rules as splitLine)
    std::vector<WrittenWord> words;
    auto space = [&](size_t i) { return line[i] == ' ' || line[i] == '\t' || line[i] == '\r'; };
    for (size_t i = 0; i < line.size();) {
        if (space(i)) {
            ++i;
            continue;
        }
        WrittenWord word{i, i, line[i] == '"'};
        if (word.quoted) {
            for (++i; i < line.size() && line[i] != '"'; ++i)
                if (line[i] == '\\' && i + 1 < line.size()) ++i;
            i = std::min(i + 1, line.size());
        } else {
            while (i < line.size() && !space(i)) ++i;
        }
        word.end = i;
        words.push_back(word);
    }
    return words;
}

std::string written(const std::string& word, bool quoted) {
    const bool plain = !word.empty() && word.find_first_of(" \t\r\n\"\\") == std::string::npos;
    return quoted || !plain ? quoteText(word) : word;
}

// A new line written like its neighbour: indented as that one, without quotes where that one has none
std::string writtenLike(const Line& neighbour, const Line& line) {
    if (neighbour.keyword != line.keyword) return line.text;
    const std::vector<WrittenWord> like = writtenWords(neighbour.text), own = writtenWords(line.text);
    std::string text = like.empty() ? std::string() : neighbour.text.substr(0, like[0].begin);
    for (size_t i = 0; i < line.words.size() && i < own.size(); ++i)
        text += (i ? " " : "") + written(line.words[i], own[i].quoted && (i >= like.size() || like[i].quoted));
    return text;
}

// The line of the file says `now` instead of `before` (both in the form of the program): only the words that differ change
void rewrite(Line& line, const std::vector<std::string>& before, const Line& now) {
    const std::vector<WrittenWord> there = writtenWords(line.text);
    const size_t had = before.size(), has = now.words.size(), common = std::min(had, has);
    const bool   more = there.size() > had && line.text[there[had].begin] != '#'; // (words the program does not know)
    if (there.size() < had || (more && had != has)) {
        line.text = line.text.substr(0, there.empty() ? 0 : there[0].begin) + now.text;
        return;
    }
    if (has < had) line.text.erase(there[has - 1].end, there[had - 1].end - there[has - 1].end);
    if (has > had) {
        const std::vector<WrittenWord> own = writtenWords(now.text);
        line.text.insert(there[had - 1].end, now.text.substr(own[had - 1].end));
    }
    for (size_t i = common; i-- > 0;) // (from the back: the places in front stay right)
        if (before[i] != now.words[i])
            line.text.replace(there[i].begin, there[i].end - there[i].begin, written(now.words[i], there[i].quoted));
}

// ---------------------------------------------------------------------------------------------------------------------
// Carrying the changes over
// ---------------------------------------------------------------------------------------------------------------------
// A template, a type or a field with options that has another name now: one that is gone and a new one that says the same
// for the most part. The lines of the file and of base get the new keys, so its lines stay and only the name changes
void followRenames(Lines& disk, std::vector<Line>& base, const std::vector<Line>& mine, int level) {
    struct Section {
        const Line*                     head;
        std::unordered_set<std::string> says; // its lines without the name of the section
    };
    auto sectionsOnlyIn = [level](const std::vector<Line>& lines, const std::vector<Line>& others) {
        std::unordered_set<std::string_view> known;
        for (const Line& line : others)
            if (line.opens && line.level == level) known.insert(line.key);
        std::vector<Section> sections;
        bool inside = false;
        for (const Line& line : lines) {
            if (!line.isRecord()) continue;
            if (line.level <= level) {
                inside = line.opens && line.level == level && !known.contains(line.key);
                if (inside) sections.push_back({&line, {}});
            } else if (inside) {
                std::string says = line.key.substr(sections.back().head->key.size());
                for (const std::string& word : line.words) says += kNamed + word;
                sections.back().says.insert(std::move(says));
            }
        }
        return sections;
    };
    std::vector<Section>       gone = sectionsOnlyIn(base, mine);
    const std::vector<Section> fresh = sectionsOnlyIn(mine, base);
    std::vector<std::pair<std::string, std::string>> renamed; // key before, key now
    for (const Section& now : fresh) {
        Section* best = nullptr;
        size_t   bestSame = 0;
        for (Section& old : gone) {
            if (!old.head || old.head->keyword != now.head->keyword || old.head->parent != now.head->parent) continue;
            const size_t same = (size_t)std::ranges::count_if(now.says, [&](const std::string& says) { return old.says.contains(says); });
            if (same * 2 < std::max(old.says.size(), now.says.size()) || (best && same <= bestSame)) continue;
            best = &old, bestSame = same;
        }
        if (!best) continue;
        renamed.emplace_back(best->head->key, now.head->key);
        best->head = nullptr;
    }
    if (renamed.empty()) return;
    auto follow = [&](std::string& key) {
        for (const auto& [before, now] : renamed)
            if (key == before || belongsTo(key, before)) {
                key.replace(0, before.size(), now);
                return;
            }
    };
    for (Line& line : disk) follow(line.key), follow(line.parent);
    for (Line& line : base) follow(line.key), follow(line.parent);
}

class Merge {
public:
    // standards: also write new values of templates that may be nothing but the standard of their field
    Merge(Format format, std::string_view disk, std::string_view base, std::string_view mine, bool standards)
        : standards_(standards), lines_(readLines<Lines>(format, disk)), base_(readLines(format, base)), mine_(readLines(format, mine)) {
        std::erase_if(mine_, [](const Line& line) { return !line.isRecord(); });
        if (!lines_.empty() && !lines_.front().end.empty()) lineEnd_ = lines_.front().end;
        followRenames(lines_, base_, mine_, 0);
        followRenames(lines_, base_, mine_, 1);
        for (auto it = lines_.begin(); it != lines_.end(); ++it)
            if (it->isRecord()) at_.emplace(it->key, it);
        for (size_t i = 0; i < base_.size(); ++i)
            if (base_[i].isRecord()) baseAt_.emplace(base_[i].key, i);
        std::unordered_set<std::string_view> kept;
        for (const Line& line : mine_) kept.insert(line.key);
        for (Line& line : lines_) line.removed = line.isRecord() && baseAt_.contains(line.key) && !kept.contains(line.key);
        if (format == Format::Rune) dropOfNodes();
        findMoved();
        countSpaced();
    }

    std::string text() {
        for (size_t i = 0; i < mine_.size(); ++i) take(i);
        dropRemoved();
        std::string text;
        for (const Line& line : lines_) text += line.text + line.end;
        return text;
    }

private:
    using Place = Lines::iterator;

    // What belongs to a node that is gone goes with it, also a value base does not know because it is the standard
    void dropOfNodes() {
        for (Line& line : lines_) {
            const bool link = line.keyword == "flow" || line.keyword == "data";
            if (line.removed || baseAt_.contains(line.key) || (!link && line.keyword != "value")) continue;
            for (const size_t word : {1, 3})
                if ((word == 1 || link) && word < line.words.size())
                    if (const auto node = at_.find(std::string("node") + kNamed + line.words[word]); node != at_.end() && node->second->removed)
                        line.removed = true;
        }
    }

    // Another order (templates, fields, runes of a match): the fewest lines that have to move so that the others can stay -
    // all but the longest run that is in the same order in base and in mine
    void findMoved() {
        std::vector<std::pair<size_t, const Line*>> there; // place in base, in the order of mine
        for (const Line& line : mine_)
            if (const auto it = baseAt_.find(line.key); it != baseAt_.end() && at_.contains(line.key)) there.emplace_back(it->second, &line);
        std::vector<size_t> tails, before(there.size(), SIZE_MAX); // (patience sorting; numbers in `there`)
        for (size_t i = 0; i < there.size(); ++i) {
            const auto tail = std::ranges::lower_bound(tails, there[i].first, {}, [&](size_t t) { return there[t].first; });
            if (tail != tails.begin()) before[i] = *std::prev(tail);
            if (tail == tails.end()) tails.push_back(i);
            else *tail = i;
        }
        std::vector<bool> stays(there.size(), false);
        for (size_t i = tails.empty() ? SIZE_MAX : tails.back(); i != SIZE_MAX; i = before[i]) stays[i] = true;
        for (size_t i = 0; i < there.size(); ++i)
            if (!stays[i]) moved_.insert(there[i].second->key);
    }

    // Whether the sections of this file have a blank line between them
    void countSpaced() {
        const Line* above = nullptr; // the last line that is no comment
        bool        first = true;
        for (const Line& line : lines_) {
            if (line.opens && line.level == 0 && !first) spaced_ += above && above->isBlank() ? 1 : -1;
            if (line.isRecord()) first = false;
            if (!line.isComment()) above = &line;
        }
    }

    // One line of what is to be saved, in their order
    void take(size_t number) {
        const Line& now = mine_[number];
        const auto  base = baseAt_.find(now.key);
        const Line* before = base != baseAt_.end() ? &base_[base->second] : nullptr;
        const bool  same = before && before->words == now.words;
        if (before) baseNext_ = base->second + 1;
        Place       line = lines_.end();
        if (const auto it = at_.find(now.key); it != at_.end()) {
            line = it->second;
            if (!same) rewrite(*line, before ? before->words : std::vector<std::string>(line->words), now);
            if (moved_.contains(now.key)) move(line, placeFor(number));
        } else if (!same) {
            line = add(number);
            if (line == lines_.end()) return;
        } else {
            return; // (the file does not write it: a standard. It stays so)
        }
        last_[now.level] = line;
        for (int deeper = now.level + 1; deeper < 3; ++deeper) last_[deeper] = lines_.end();
    }

    // Where a line belongs that is not in the file yet (it goes in front of this place): behind the one that stands before
    // it in the form of the program, or in front of the next one if only that is of its kind
    Place placeFor(size_t number) {
        const Line& now = mine_[number];
        Place after = lines_.end(), next = lines_.end();
        for (int level = now.level; level >= 0 && after == lines_.end(); --level) after = last_[level];
        if (after == lines_.end() || after->keyword != now.keyword)
            for (size_t i = number + 1; i < mine_.size() && mine_[i].level >= now.level && next == lines_.end(); ++i)
                if (mine_[i].level == now.level && !moved_.contains(mine_[i].key))
                    if (const auto it = at_.find(mine_[i].key); it != at_.end()) next = it->second;
        if (next != lines_.end() && (after == lines_.end() || (next->keyword == now.keyword && next->parent == now.parent)))
            return after == lines_.end() || now.opens ? commentsOf(next) : next;
        if (after == lines_.end()) return after;
        for (Place it = std::next(after); it != lines_.end(); ++it) { // (behind all that belongs to that one)
            if (it->isRecord() && it->level <= now.level) break;
            if (it->isRecord()) after = it;
        }
        return std::next(after);
    }

    // The first of the comment lines right above a line (those at the top of the file are about the file)
    Place commentsOf(Place line) {
        Place first = line;
        while (first != lines_.begin() && std::prev(first)->isComment()) --first;
        return first == lines_.begin() ? line : first;
    }

    void move(Place line, Place to) {
        const Place end = std::next(line);
        Place first = commentsOf(line);
        if (line->opens && line->level == 0 && spaced_ > 0 && first != lines_.begin() && std::prev(first)->isBlank()) --first;
        for (Place it = first; it != end; ++it)
            if (it == to) return; // (it is there already)
        endLine(to);
        if (line->end.empty()) line->end = lineEnd_;
        lines_.splice(to, lines_, first, end);
    }

    // The line in front of this place ends (the last one of a file may not)
    void endLine(Place place) {
        if (place != lines_.begin() && std::prev(place)->end.empty()) std::prev(place)->end = lineEnd_;
    }

    // Nowhere (the end): it is left out for now
    Place add(size_t number) {
        const Line& now = mine_[number];
        const Place place = placeFor(number);
        const bool  section = now.opens && now.level == 0;
        // One that stood here and is gone: it has another name now, or makes room for the new one (its comment stays above)
        while (baseNext_ < base_.size() && !base_[baseNext_].isRecord()) ++baseNext_;
        if (!section && baseNext_ < base_.size())
            if (const auto it = at_.find(base_[baseNext_].key);
                it != at_.end() && it->second->removed && it->second->keyword == now.keyword && it->second->parent == now.parent) {
                const Place line = it->second;
                rewrite(*line, base_[baseNext_++].words, now);
                line->removed = false;
                line->key = now.key;
                return at_.insert_or_assign(now.key, line).first->second;
            }
        if (!standards_ && now.keyword == "property") return lines_.end();
        Line line = now;
        line.end = lineEnd_;
        for (int level = now.level; level >= 0; --level) // written like the one before it
            if (last_[level] != lines_.end()) {
                line.text = writtenLike(*last_[level], now);
                break;
            }
        endLine(place);
        const bool behind = place == lines_.end() || last_[0] != lines_.end();
        if (section && spaced_ > 0 && behind && !lines_.empty()) lines_.insert(place, blank());
        const Place added = lines_.insert(place, std::move(line));
        if (section && spaced_ > 0 && !behind) lines_.insert(place, blank());
        return at_.insert_or_assign(now.key, added).first->second;
    }
    Line blank() const {
        Line line;
        line.end = lineEnd_;
        return line;
    }

    void dropRemoved() {
        for (Place head = lines_.begin(); head != lines_.end(); ++head) {
            if (!head->removed || !head->opens) continue;
            Place last = head; // of a section all goes, also the comments between its lines
            for (Place it = std::next(head); it != lines_.end() && (!it->isRecord() || it->level > head->level); ++it)
                if (it->isRecord() && belongsTo(it->key, head->key)) last = it;
            for (Place it = head; it != last;)
                if (++it; !it->isRecord() || belongsTo(it->key, head->key)) it->removed = true;
        }
        for (Place it = lines_.begin(); it != lines_.end();) {
            if (!it->removed) {
                ++it;
                continue;
            }
            it = lines_.erase(it);
            if (it != lines_.begin() && it != lines_.end() && it->isBlank() && std::prev(it)->isBlank()) it = lines_.erase(it);
        }
    }

    bool              standards_;
    Lines             lines_; // the file, becomes the result
    std::vector<Line> base_, mine_;
    std::string       lineEnd_ = "\n";
    int               spaced_ = 0;
    std::unordered_map<std::string, Place>  at_;     // lines of the file by their keys
    std::unordered_map<std::string, size_t> baseAt_; // number in base_
    std::unordered_set<std::string>         moved_;
    size_t                                  baseNext_ = 0; // number in base_ behind the last line taken
    Place last_[3] = {lines_.end(), lines_.end(), lines_.end()}; // the last line taken of every level
};

std::string withoutReturns(std::string text) {
    std::erase(text, '\r');
    return text;
}

bool saysTheSame(Format format, const std::string& a, const std::string& b) {
    if (a == b) return true;
    if (format == Format::Raw) return withoutReturns(a) == withoutReturns(b);
    std::vector<Line> x = readLines(format, a), y = readLines(format, b);
    for (std::vector<Line>* lines : {&x, &y}) std::erase_if(*lines, [](const Line& line) { return !line.isRecord(); });
    return std::ranges::equal(x, y, {}, &Line::words, &Line::words);
}

std::string merged(Format format, const std::string& disk, const std::string& base, const std::string& mine, bool standards) {
    if (format != Format::Raw) return Merge(format, disk, base, mine, standards).text();
    const size_t first = disk.find('\n'); // a script: its own text, with the line ends of the file
    if (first == std::string::npos || first == 0 || disk[first - 1] != '\r') return mine;
    std::string text;
    for (const char c : withoutReturns(mine)) text += c == '\n' ? "\r\n" : std::string(1, c);
    return text;
}

const std::string& textOf(const TextFiles& files, const std::string& path) {
    static const std::string none;
    const auto it = files.find(path);
    return it != files.end() ? it->second : none;
}
} // namespace

TextFiles keepWritten(const TextFiles& onDisk, const TextFiles& mine,
                      const std::function<std::optional<TextFiles>(const TextFiles&)>& reread) {
    TextFiles result = mine;
    bool      any = false;
    for (auto& [path, text] : result)
        if (const auto it = onDisk.find(path); it != onDisk.end()) text = it->second, any = true;
    if (!any) return mine;

    // Again and again: what one line says may depend on another, e.g. the standard of a field and the templates that do not
    // write it. So the first round leaves values out that are new, and the next one adds those that really are missing: a new
    // template or field does not fill the file with standards
    constexpr int kRounds = 4;
    for (int round = 0;; ++round) {
        std::optional<TextFiles> base = reread(result);
        if (!base) { // one of them cannot be read (somebody was at it meanwhile): that one is written anew, the others stay
            for (const auto& [path, text] : mine) {
                if (result[path] == text) continue;
                const std::string there = std::exchange(result[path], text);
                if ((base = reread(result))) {
                    logInfo("Saving: {} cannot be read, it is written anew", path);
                    break;
                }
                result[path] = there;
            }
            if (!base) {
                logInfo("Saving: the files that are there cannot be read, they are written anew");
                return mine;
            }
        }
        std::vector<std::string> differ;
        for (const auto& [path, text] : mine)
            if (!saysTheSame(formatOf(path), textOf(*base, path), text)) differ.push_back(path);
        if (differ.empty()) return result;
        if (round < kRounds) {
            for (const std::string& path : differ)
                result[path] = merged(formatOf(path), result[path], textOf(*base, path), mine.at(path), round > 0);
            continue;
        }
        // Not to be had line by line. (Unless even the form of the program reads as something else, e.g. a number with more
        // decimals than a file has: then what comes out of that is what is meant)
        const std::optional<TextFiles> meant = reread(mine);
        if (meant) std::erase_if(differ, [&](const std::string& path) { return saysTheSame(formatOf(path), textOf(*base, path), textOf(*meant, path)); });
        if (differ.empty()) return result;
        // What differs in one file may come from another: an older project.txt adds templates of its own ("features building",
        // or without that line). So project.txt first, the others still line by line
        const std::string main = "project.txt";
        if (const auto it = onDisk.find(main); it != onDisk.end() && mine.contains(main) && it->second != mine.at(main)) {
            logInfo("Saving: {} is written anew (its lines could not be kept)", main);
            TextFiles from = onDisk;
            from[main] = mine.at(main);
            return keepWritten(from, mine, reread);
        }
        for (const std::string& path : differ) {
            logInfo("Saving: {} is written anew (its lines could not be kept)", path);
            result[path] = mine.at(path);
        }
        if (!meant || !(base = reread(result))) return mine;
        for (const auto& [path, text] : *meant)
            if (!saysTheSame(formatOf(path), textOf(*base, path), text)) return mine;
        return result;
    }
}
