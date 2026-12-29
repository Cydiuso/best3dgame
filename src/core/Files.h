#pragma once

// Reading files: from the disk or, in a finished game, out of its pack.
//
// A pack is one file that holds a folder: the editor writes it when it exports a game (editor/GameExport.h), so a game is a
// dozen files instead of hundreds that somebody changes or loses one of. Once mounted, everything below the folder it stands
// for comes out of it, for whoever asks with the functions here; what lies there on the disk does not count any more. Every
// other path means the disk. Code that reads files of a project asks here and never std::filesystem.
//
//   "B3DPACK1", place and length of the table, its checksum (packHash), the contents one after the other, the table:
//   number of files, then of each its name ("game/images/Icon.png"), place, length and checksum. All little-endian
//
// The checksum of the table is the identity of the content: two packs with the same files have the same one.

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// A whole file in one read (a stream read character by character takes a second for 100 MB), or only its first `most`
// bytes. Nothing: it cannot be read, or is damaged in the pack
std::optional<std::vector<uint8_t>> readFileBytes(const std::filesystem::path& path, size_t most = SIZE_MAX);
std::optional<std::string>          readFileText(const std::filesystem::path& path, size_t most = SIZE_MAX);
bool fileExists(const std::filesystem::path& path);   // a file, no folder
bool folderExists(const std::filesystem::path& path); // (a pack knows only folders with something in them)

struct FolderEntry {
    std::filesystem::path path;
    bool                  folder = false;
};
// What is in a folder, sorted by path; deep: also in the folders below. Empty if there is no such folder
std::vector<FolderEntry> listFolder(const std::filesystem::path& dir, bool deep = false);

// Lets the pack stand in for the folder `at`. Once at the start of the program, before any other thread reads. False: it is
// missing or damaged (cut off while it was copied)
bool     mountPack(const std::filesystem::path& file, const std::filesystem::path& at);
void     unmountPack();   // (for tests)
uint32_t mountedContent(); // the identity of what is mounted; never 0, except without a pack

// Writes a pack. The same files in the same order give the same bytes
class PackWriter {
public:
    explicit PackWriter(const std::filesystem::path& file);
    void add(std::string name, std::span<const uint8_t> bytes);
    bool finish(); // false: something could not be written

private:
    struct Entry {
        std::string name;
        uint64_t    place = 0, size = 0, hash = 0;
    };
    std::ofstream      out_;
    std::vector<Entry> entries_;
    uint64_t           place_ = 0;
};
