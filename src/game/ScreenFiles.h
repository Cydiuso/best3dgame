#pragma once
// What the screen rune of a project has on the computer of the player beside its images: a memory for numbers that
// outlives every match (nodes "Remember", "Remembered"), and small films (node "Draw film"). Only the client uses both:
// nothing of them is known to the server or changes the game.
#include "server/WorldStore.h"

#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Numbers a screen rune remembers, by name and entry (from 1), one file per project (WorldStore::loadRemembered). They
// are written in the background shortly after a change, and when the game ends. Another game of this computer may
// write the same file: only what changed here is put into it, and what the other one wrote is taken over then.
class ScreenMemory {
public:
    static constexpr int kMaxNames = 512, kMaxEntries = 16384;

    ~ScreenMemory() { flush(); }
    double read(const std::string& project, std::string_view name, int entry);
    void   write(const std::string& project, std::string_view name, int entry, double value); // 0 = forget it
    void   update(double now); // once per picture, seconds of any clock
    void   flush();            // writes what is left and waits for it

private:
    using Values = std::map<std::string, std::vector<double>, std::less<>>; // entry 1 at place 0
    void open(const std::string& project); // ... its file is read when it is first asked for
    void save();
    void takeWritten();

    std::string                                 project_;
    Values                                      values_;
    std::map<std::pair<std::string, int>, double> changed_; // not in the file yet
    struct Written {
        WorldStore::KeptValues      values; // all that is in the file then
        decltype(changed_)          failed; // what could not be saved: it is tried again
    };
    std::future<Written> writing_;
    double                                      nextSave_ = 0;
};

// The film a screen rune shows: a file of JPEG pictures one after the other (*.mjpg, folder "films" of the project), read
// when it is first shown, each picture unpacked when its time comes. One at a time.
class ScreenFilm {
public:
    static constexpr int    kMaxWidth = 960, kMaxHeight = 540;
    static constexpr size_t kMaxBytes = 16u << 20;

    struct Picture {
        int  width = 0, height = 0; // 0: there is no such film
        bool fresh = false;         // another one than the last time: pixels() have changed
    };
    // The picture at a time (seconds, again and again), rate pictures a second
    Picture at(const std::filesystem::path& file, double time, double rate);
    const std::vector<uint32_t>& pixels() const { return pixels_; } // RGBA bytes, row by row
    void forget() { *this = {}; } // (another project: its file may have the same name)

private:
    std::filesystem::path file_;
    std::vector<uint8_t>  bytes_;
    std::vector<size_t>   starts_; // where each picture begins, and the end
    int                   shown_ = -1;
    Picture               picture_;
    std::vector<uint32_t> pixels_;
};
