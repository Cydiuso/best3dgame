#include "logic/FinishedGame.h"

#include <format>
#include <optional>
#include <sstream>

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
    std::error_code ec;
    const bool      named = fs::exists(dir / kFinishedGameFile, ec);
    if (!named && program.starts_with("best3dgame")) return true;
    setLanguage(systemLanguage()); // (a problem is told before the settings are read)
    FinishedGame game;
    if (!named) {
        setProgramName(program, projectFolderName(program));
        problem = trf("The file {} is missing beside the program. If you opened the game inside a zip file: unpack the whole folder "
                      "first, then start it from there.", kFinishedGameFile);
        return false;
    }
    if (!readFinishedGame(dir, game)) {
        setProgramName(program, projectFolderName(program));
        problem = trf("The file {} beside the program cannot be read. Unpack or copy the whole folder of the game again.", kFinishedGameFile);
        return false;
    }
    setProgramName(game.name, projectFolderName(game.name));
    // (an example of the engine is in the program: beside it lies only what was changed of it, or nothing)
    const bool example = isBuiltinProject(game.project);
    if (fs::exists(dir / kFinishedGameFolder / (example ? "" : "project.txt"), ec)) {
        setOpenProject(game.project, dir / kFinishedGameFolder);
    } else if (!example) {
        problem = trf("The files of the game are missing: there is no folder \"{}\" beside the program. Unpack or copy the whole folder of "
                      "the game again.", kFinishedGameFolder);
        return false;
    }
    current = std::move(game);
    return true;
}
