#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "logic/Project.h"

// Export of a project as a finished game (docs/export.md): a folder that needs neither the editor nor the engine. In it
// the programs of the engine under the name of the game with its icon, what they read beside themselves, and the files of
// the project a match needs. How such a folder starts: logic/FinishedGame.h. Always for the system the editor runs on.
struct GameExport {
    std::string           project;        // its name; read from its files: save it first
    std::filesystem::path folder;         // the folder of the game, as gameFolder gives it
    bool                  server = false; // the dedicated server too
};
// The folder of a project's game in the folder the user chose: named after the game
std::filesystem::path gameFolder(const std::filesystem::path& in, const Project& project);

// What the thread that exports tells the interface, and the other way round. Texts are packed (core/Text.h trText)
struct ExportProgress {
    std::atomic<float> share = 0; // 0..1
    std::atomic<bool>  cancel = false;
    void        set(std::string packed);
    std::string text();

private:
    std::mutex  mutex_;
    std::string text_;
};
struct ExportResult {
    std::string              problem; // packed; empty = the game is there
    std::vector<std::string> notes;   // packed: it is there, but ...
    std::filesystem::path    folder, program;
    uintmax_t                bytes = 0;
    int                      files = 0;
};
// Writes the game; takes seconds (its own thread). A folder that is not empty is only replaced if it holds a former export
// of the same project, and of that only what this has written then (its list: kExportList) - what others put there stays,
// such as the worlds of a server
ExportResult exportGame(const GameExport& wish, ExportProgress& progress);
inline constexpr const char* kExportList = "files.txt";

// --- The parts, for tests ---
struct ExportFile {
    std::filesystem::path from;
    std::string           to; // below the folder of the game, with "/"
};
// The files of a project a match reads, without what "game without ..." names. dir: its folder; to: in front of the names
std::vector<ExportFile> projectFilesToExport(const Project& project, const std::filesystem::path& dir, std::string_view to);
bool matchesPath(std::string_view pattern, std::string_view path); // "*" = any part of a name; a folder means all in it

// A picture as an icon of the edge length `size`: RGBA rows from the top. A wide one is cut to its middle (cut) or gets
// clear bars; round: with rounded corners (a photo or the picture of a scene looks like an icon then)
struct IconSource {
    int                  width = 0, height = 0;
    std::vector<uint8_t> rgba;
    bool                 cut = false, round = false;
    bool valid() const { return width > 0 && height > 0; }
};
IconSource           iconOf(const Project& project); // its icon, otherwise the picture it is listed with
std::vector<uint8_t> iconPixels(const IconSource& source, int size);
std::vector<uint8_t> encodePng(std::span<const uint8_t> rgba, int width, int height);
#ifdef _WIN32
// Puts icon, name and version into a program (no icon: only the rest). false: problem says why (packed)
bool dressProgram(const std::filesystem::path& program, const IconSource& icon, const Project& project, std::string& problem);
#endif
