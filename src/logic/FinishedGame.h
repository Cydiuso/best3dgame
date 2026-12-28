#pragma once

#include <filesystem>
#include <string>

// A finished game: a folder the editor has exported (editor/GameExport.h, docs/export.md). The programs in it are those of
// the engine, copied under the name of the game; the file game.txt beside them says which project they play:
//
//   name "Cannon Balls"      what the game is called: window, messages, the folder of its saves and settings
//   project "CannonBalls"    the name in its project.txt
//   version "1.0"            only for people
//
// The project itself lies in the folder "game" beside it (none: a built-in example, whose files are in the program), the
// packages of the user it needs in "packages". Such a program knows no other project and has no start page of the engine:
// it begins at the title of its project, and leaving that ends it.
inline constexpr const char* kFinishedGameFile = "game.txt";
inline constexpr const char* kFinishedGameFolder = "game";
inline constexpr const char* kFinishedPackagesFolder = "packages";

struct FinishedGame {
    std::string name, project, version;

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
