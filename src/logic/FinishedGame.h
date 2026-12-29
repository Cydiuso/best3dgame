#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

// A finished game: a folder the editor has exported (editor/GameExport.h, docs/export.md). The programs in it are those of
// the engine, copied under the name of the game; the file game.txt beside them says which project they play:
//
//   name "Cannon Balls"      what the game is called: window, messages, the folder of its saves and settings
//   project "CannonBalls"    the name in its project.txt
//   version "1.0"            for people: games that do not fit each other name it
//
// The project itself lies in the pack beside it (core/Files.h), as the folder "game", with the packages of the user it
// needs as "packages". Such a program knows no other project and has no start page of the engine: it begins at the title
// of its project, and leaving that ends it.
inline constexpr const char* kFinishedGameFile = "game.txt";
inline constexpr const char* kFinishedPackFile = "game.pak";
inline constexpr const char* kFinishedGameFolder = "game";
inline constexpr const char* kFinishedPackagesFolder = "packages";

struct FinishedGame {
    std::string name, project, version;
    uint32_t    content = 0; // the identity of its pack (mountedContent)

    std::string text() const; // the content of game.txt
};
// Reads DIR/game.txt. false: missing or unreadable, or it names no game and project
bool readFinishedGame(const std::filesystem::path& dir, FinishedGame& game);

// Once at the start of the game and of the server, before anything asks for a folder: with a game.txt beside it the
// program becomes that game (its name, its own folders, its project). Without one it is the engine - unless it has
// another name than the engine's programs: then it belongs to a finished game whose files are not there (started right
// out of a zip file). false: it cannot start, problem says why (translated)
bool                startFinishedGame(std::string& problem);
const FinishedGame* finishedGame(); // nullptr: this is the engine

// Do two programs play the same files? content: FinishedGame::content, 0 = unknown (the engine, whose projects are open
// files; a project that sends what the others need) - then what the players have is compared one by one while they join
inline bool sameContent(uint32_t a, uint32_t b) { return a == 0 || b == 0 || a == b; }
// What to tell somebody who cannot join because of that (packed). The versions as people know them, empty = unknown
std::string otherVersion(std::string_view ofTheGame, std::string_view own);
