#include "logic/FinishedGame.h"

#include <format>
#include <optional>
#include <sstream>

#include "core/Files.h"
#include "core/Log.h"
#include "core/System.h"
#include "core/Text.h"
#include "logic/LogicGraph.h" // splitLine, quoteText
#include "logic/Project.h"

namespace fs = std::filesystem;

namespace {
std::optional<FinishedGame> current;

std::string utf8Of(const fs::path& path) {
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
}
} // namespace

std::string FinishedGame::text() const {
    std::string text = std::format("# A finished game (docs/export.md of the engine). The program beside this file reads it at its start\n"
                                   "name {}\nproject {}\n", quoteText(name), quoteText(project));
    if (!version.empty()) text += std::format("version {}\n", quoteText(version));
    return text;
}

bool readFinishedGame(const fs::path& dir, FinishedGame& game) {
    game = {};
    const auto bytes = readFileBytes(dir / kFinishedGameFile);
    if (!bytes) return false;
    std::istringstream in(std::string(bytes->begin(), bytes->end()));
    for (std::string line; std::getline(in, line);) {
        if (line.starts_with("\xEF\xBB\xBF")) line.erase(0, 3); // (some editors begin a file with a BOM)
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::vector<std::string> w = splitLine(line);
        if (w.size() < 2 || w[0].starts_with('#')) continue; // (unknown words: a newer version)
        if (w[0] == "name") game.name = w[1];
        else if (w[0] == "project") game.project = w[1];
        else if (w[0] == "version") game.version = w[1];
    }
    return !game.name.empty() && !game.project.empty();
}

const FinishedGame* finishedGame() { return current ? &*current : nullptr; }

bool startFinishedGame(std::string& problem) {
    const fs::path  dir = executableDir();
    const std::string program = utf8Of(executableFile().stem());
    const bool        named = fileExists(dir / kFinishedGameFile);
    if (!named && program.starts_with("best3dgame")) return true;
    setLanguage(systemLanguage()); // (a problem is told before the settings are read)
    const auto fail = [&](std::string text) {
        problem = std::move(text);
        return false;
    };
    const auto missing = [](const char* file) {
        return trf("The file {} is missing beside the program. If you opened the game inside a zip file: unpack the whole folder "
                   "first, then start it from there.", file);
    };
    const auto unreadable = [](const char* file) {
        return trf("The file {} beside the program cannot be read. Unpack or copy the whole folder of the game again.", file);
    };
    setProgramName(program, projectFolderName(program));
    if (!named) return fail(missing(kFinishedGameFile));
    FinishedGame game;
    if (!readFinishedGame(dir, game)) return fail(unreadable(kFinishedGameFile));
    setProgramName(game.name, projectFolderName(game.name));
    if (!fileExists(dir / kFinishedPackFile)) return fail(missing(kFinishedPackFile));
    if (!mountPack(dir / kFinishedPackFile, dir) || !fileExists(dir / kFinishedGameFolder / "project.txt"))
        return fail(unreadable(kFinishedPackFile));
    game.content = mountedContent();
    setOpenProject(game.project, dir / kFinishedGameFolder);
    current = std::move(game);
    return true;
}

std::string otherVersion(std::string_view ofTheGame, std::string_view own) {
    if (ofTheGame.empty() || own.empty()) return trKey("Another version of the game than yours");
    if (ofTheGame == own) return packText("Version {} as well, but with other files", own);
    return packText("Other version: {}, you have {}", ofTheGame, own);
}
